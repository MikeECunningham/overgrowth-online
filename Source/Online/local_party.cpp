// SPDX-License-Identifier: Apache-2.0
// A camp admits connections. Each admitted connection can bring additional
// local players. They get separate characters and scores but share one vote.
#include <Online/online.h>
#include <Online/clock_sync.h>

#include <Editors/map_editor.h>
#include <Graphics/camera.h>
#include <Main/engine.h>
#include <Main/scenegraph.h>
#include <Objects/movementobject.h>
#include <UserInput/input.h>

bool Online::PlayerForSeat(PlayerID owner, unsigned index, PlayerID& player) const {
    if (!online_session || index >= kLocalPlayers) return false;
    const auto& states = online_session->player_states;
    auto leader = states.find(owner);
    if (leader == states.end() || leader->second.local_index != 0) return false;
    if (!index) {
        player = owner;
        return true;
    }
    for (const auto& entry : states) {
        if (entry.second.local_index == index && entry.second.leader == owner) {
            player = entry.first;
            return true;
        }
    }
    return false;
}

unsigned Online::LocalPlayerCount() const {
    unsigned n = 1;
    if (online_session) {
        for (const auto& it : online_session->player_states) {
            const auto& seat = it.second;
            if (seat.local_index && seat.leader == online_session->local_player_id)
                n = std::max(n, 1u + seat.local_index);
        }
    }
    return n;
}

unsigned Online::LocalViewCount() const {
    // The fire, board and editor always get the full window. A late client
    // can receive a player record before the matching character is created.
    if (!online_session || InCamp()) return 1;
    unsigned n = 1;
    for (const auto& it : online_session->player_states) {
        const auto& seat = it.second;
        if (seat.local_index && seat.leader == online_session->local_player_id && seat.object_id >= 0)
            n = std::max(n, 1u + seat.local_index);
    }
    return n;
}

// Only the host creates characters. A fresh level clears possessions while
// retaining player IDs, teams and the relationship to the transport.
void Online::RestoreParty(PlayerID leader) {
    if (!IsHosting() || !online_session || loading) return;
    auto& states = online_session->player_states;
    auto primary = states.find(leader);
    if (primary == states.end() || primary->second.object_id < 0) return;
    for (unsigned i = 1; i < kLocalPlayers; ++i) {
        PlayerID player;
        if (!PlayerForSeat(leader, i, player)) break;
        if (states.at(player).object_id >= 0) continue;
        ObjectID avatar = GetFreeAvatarID();
        if (avatar < 0) avatar = CreateCharacter();
        if (avatar >= 0) PossessAvatar(player, avatar);
    }
}

// One step per request. Duplicate messages and delayed packets cannot add a
// second copy of a seat. The sender chooses neither a player ID nor an owner.
void Online::ChangeParty(PlayerID leader, unsigned seats) {
    if (!IsHosting() || loading || !InCamp() || lobby.GetState() != Lobby::State::kCamp ||
        seats == 0 || seats > kLocalPlayers) return;
    PlayerID player;
    if (!PlayerForSeat(leader, 0, player)) return;
    auto& states = online_session->player_states;
    if (states.at(leader).object_id < 0 || lobby.Spectator(ApiPlayerID(leader))) return;
    unsigned count = 1;
    while (count < kLocalPlayers && PlayerForSeat(leader, count, player)) ++count;
    if (count == seats + 1) {
        RemoveSeat(player);
        return;
    }
    if (count + 1 != seats) return;
    for (int id = kFirstGuestSeat; id < 255; ++id) {
        if (states.count(PlayerID(id))) continue;
        if (!lobby.AddLocal(ApiPlayerID(leader), id)) return;
        PlayerState seat;
        seat.object_id = -1;
        seat.local_index = uint8_t(count);
        seat.leader = leader;
        // Keep the pad number visible when camp and score panels clip a long name.
        seat.playername = "P" + std::to_string(seats) + " " + states.at(leader).playername;
        player = PlayerID(id);
        states.emplace(player, seat);
        if (leader != online_session->local_player_id) AssignNewControllerForPlayer(player);
        RestoreParty(leader);
        if (states.at(player).object_id < 0) RemoveSeat(player);
        return;
    }
}

void Online::RemoveSeat(PlayerID player) {
    auto& states = online_session->player_states;
    auto it = states.find(player);
    if (it == states.end()) return;
    const auto seat = it->second;
    auto* graph = Engine::Instance()->GetSceneGraph();
    Object* object = graph && seat.object_id >= 0 ? graph->GetObjectFromID(seat.object_id) : nullptr;
    if (object) {
        if (object->created_on_the_fly) {
            graph->map_editor->RemoveObject(object, graph);
        } else {
            online_session->free_avatars.push_back(seat.object_id);
            if (object->GetType() == _movement_object) {
                auto* actor = static_cast<MovementObject*>(object);
                actor->remote = false;
                actor->controlled = false;
            }
        }
    }
    if (seat.camera_id >= 255) ActiveCameras::Instance()->FreeVirtualCameraInstance(seat.camera_id);
    if (seat.controller_id >= 4) Input::Instance()->FreeRemotePlayerInput(seat.controller_id);
    if (seat.local_index) lobby.Depart(ApiPlayerID(player));
    online_session->player_inputs.erase(player);
    states.erase(player);
    Send<OnlineMessages::RemovePlayerState>(player);
}

// CampAction is local UI. Send only the desired player count over the wire,
// keeping the device IDs and controller state private to this machine.
std::string Online::LocalParty(const std::string& action) {
    if (!online_session || !lobby.SupportsLocalPlayers()) return "";
    auto& session = *online_session;
    auto* input = Input::Instance();
    const unsigned seats = LocalPlayerCount();
    if (action == "status") {
        if (input->Pairing()) return "Press a button on another controller";
        if (session.requested_seats) return "Waiting for the host";
        return session.seat_feedback;
    }
    if (action == "cancel") {
        input->CancelPairing();
        session.seat_feedback.clear();
        return "";
    }
    if (session.requested_seats || !InCamp() || lobby.GetState() != Lobby::State::kCamp) return "";
    if (lobby.Spectator(OwnApiPlayerID())) return "Join the players first";
    session.seat_feedback.clear();
    if (action == "add" && seats < kLocalPlayers) {
        input->BeginPairing();
        session.seat_deadline_ms = OnlineClockMs() + 15000.0;
    } else if (action == "remove" && seats > 1) {
        input->CancelPairing();
        session.requested_seats = seats - 1;
        session.seat_deadline_ms = OnlineClockMs() + 8000.0;
        SendLobbyRequest("seats", std::to_string(seats - 1));
    }
    return "";
}

void Online::UpdateParty() {
    if (!online_session) return;
    auto* input = Input::Instance();
    auto& s = *online_session;
    if (!input->Pairing() && !s.requested_seats && input->PartySize() == 1) return;
    if (lobby.GetState() != Lobby::State::kCamp || !InCamp()) {
        input->CancelPairing();
        return;
    }
    const unsigned count = LocalPlayerCount();
    const double now = OnlineClockMs();
    if (input->Pairing()) {
        if (now >= s.seat_deadline_ms) input->CancelPairing();
        return;
    }
    if (!s.requested_seats && input->PartySize() == count + 1 && now < s.seat_deadline_ms) {
        s.requested_seats = count + 1;
        s.seat_deadline_ms = now + 8000.0;
        SendLobbyRequest("seats", std::to_string(count + 1));
    }
    if (s.requested_seats) {
        if (count != s.requested_seats && now < s.seat_deadline_ms) return;
        if (count != s.requested_seats) s.seat_feedback = "Could not change the party. Check the player limit.";
        s.requested_seats = 0;
        s.seat_deadline_ms = 0;
        for (auto& previous : client_key_down_map_state) previous.clear();
        input->TrimParty(count);
    }
}
