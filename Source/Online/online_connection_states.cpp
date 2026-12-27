//-----------------------------------------------------------------------------
//           Name: online_connection_states.cpp
//      Developer: Wolfire Games LLC
//    Modified By: Overgrowth Online (crxhvrd)
//    Description:
//        License: Read below
//-----------------------------------------------------------------------------
//
//   Copyright 2022 Wolfire Games LLC
//
//   Licensed under the Apache License, Version 2.0 (the "License");
//   you may not use this file except in compliance with the License.
//   You may obtain a copy of the License at
//
//       http://www.apache.org/licenses/LICENSE-2.0
//
//   Unless required by applicable law or agreed to in writing, software
//   distributed under the License is distributed on an "AS IS" BASIS,
//   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
//   See the License for the specific language governing permissions and
//   limitations under the License.
//
//-----------------------------------------------------------------------------
#include "online_connection_states.h"

#include <Online/online.h>
#include <Online/clock_sync.h>
#include <Online/online_utility.h>

#include <Main/engine.h>
#include <Version/version.h>

// ---------------- StateStateSuspended ----------------

BaseState<PendingConnection>* StateSuspended::OnUpdate() {
    return this;
}

// ---------------- StateVersionCheck ----------------

void StateVersionCheck::OnEnter() {
    Online* online = Online::Instance();
    Peer* peer = online->GetPeerFromConnection(actor->net_connection_id);
    if (!peer) return;
    actor->expires = OnlineClockMs() + 90000;
    online->SendTo<OnlineMessages::PCSBuildVersionRequestMessage>(actor->net_connection_id, online->lobby.Challenge(peer->peer_id));
}

BaseState<PendingConnection>* StateVersionCheck::OnUpdate() {
    if (OnlineClockMs() > actor->expires && !actor->received_client_params) {
        Online::Instance()->CloseConnection(actor->net_connection_id, ConnectionClosedReason::ASK_TIMEOUT);
        return new StateSuspended();
    }
    if (actor->received_version) {
        // Does the client have the same version as us?
        bool same_build = actor->build_id == GetBuildID();

        // Is there an editor build doing the version check? Allow it, but send a warning.
        if (!same_build && (actor->build_id == -1 || GetBuildID() == -1)) {
            Online::Instance()->SendRawChatMessage("[Warning] Client with another version connected, but was granted access since the host or client is running a Development version");
            same_build = true;
        }

        if (same_build) {
            // Overgrowth Online: every build of ours has the same build id; the
            // package version decides (an older client sends none)
            const std::string ours = OnlineUtility::GetOvergrowthOnlineVersion();
            if (actor->oo_version == ours) {
                return new StateHandshake();
            }

            const std::string theirs = actor->oo_version.empty() ? "an older version" : actor->oo_version;
            Online::Instance()->AddLocalChatMessage("A player with Overgrowth Online " + theirs + " tried to join; you have " +
                                                    (ours.empty() ? std::string("no version") : ours) + ". Everyone needs the same version.");
            LOGI << "Overgrowth Online version mismatch: client " << theirs << ", host " << ours << std::endl;
            bool client_older = OnlineUtility::CompareVersions(actor->oo_version, ours) < 0;
            Online::Instance()->CloseConnection(actor->net_connection_id, client_older ? ConnectionClosedReason::CLIENT_OUTDATED
                                                                                       : ConnectionClosedReason::SERVER_OUTDATED);
            return nullptr;
        }

        // Failed version check, close connection
        ConnectionClosedReason reason = (actor->build_id < GetBuildID()) ? ConnectionClosedReason::CLIENT_OUTDATED : ConnectionClosedReason::SERVER_OUTDATED;
        Online::Instance()->CloseConnection(actor->net_connection_id, reason);
        return nullptr;
    }
    return this;
}

// ---------------- StateHandshake ----------------

void StateHandshake::OnEnter() {
    // Send session parameters
    Online::Instance()->SendTo<OnlineMessages::PCSSessionParametersMessage>(actor->net_connection_id, Online::Instance()->online_session->binding_id_map_);
}

BaseState<PendingConnection>* StateHandshake::OnUpdate() {
    if (OnlineClockMs() > actor->expires && !actor->received_client_params) {
        Online::Instance()->CloseConnection(actor->net_connection_id, ConnectionClosedReason::ASK_TIMEOUT);
        return new StateSuspended();
    }
    if (actor->received_client_params) {
        if (!OnlineUtility::IsValidPlayerName(actor->player_name)) {
            actor->player_name = "InvalidName";
        }

        if (actor->active_mods_string != OnlineUtility::GetActiveModsString()) {
            const std::string ours = OnlineUtility::GetActiveModsString();
            Online::Instance()->AddLocalChatMessage(actor->player_name + " couldn't join: other mods than yours");
            Online::Instance()->AddLocalChatMessage(" - Yours: " + (ours.empty() ? "none" : ours));
            Online::Instance()->AddLocalChatMessage(" - Theirs: " + (actor->active_mods_string.empty() ? "none" : actor->active_mods_string));

            Online::Instance()->CloseConnection(actor->net_connection_id, ConnectionClosedReason::MOD_MISMATCH);
            return new StateSuspended();
        }

        Online* online = Online::Instance();
        Peer* peer = online->GetPeerFromConnection(actor->net_connection_id);
        if (!peer) return new StateSuspended();
        auto result = online->lobby.Admit(peer->peer_id, peer->m_info.identity, actor->player_name,
                                          online->GetPeerTransportPing(peer->conn_id), actor->password_hash,
                                          actor->ticket, OnlineClockMs());
        if (result == ConnectionClosedReason::UNSPECIFIED) return this;
        if (result != ConnectionClosedReason::ADMITTED) {
            online->CloseConnection(peer->conn_id, result);
            return new StateSuspended();
        }
        return new StateSync();
    }
    return this;
}

// ---------------- StateSync ----------------

void StateSync::OnEnter() {
    // TODO This package is a placeholder, we don't actually send any level files here right now, as this would require a bigger refactor to file transfer
    // For now, we simply tell the client what map to load and *pray* the client loads the exact same map as the host! (pretty much like it did before)
    // Overgrowth Online: a level of the host's own (its write folder) goes as a file first
    Online::Instance()->SendLevelFile(actor->net_connection_id, Online::Instance()->level_name);
    Online::Instance()->SendLobbySnapshotTo(actor->net_connection_id);  // (the camp or not, before its level)
    Online::Instance()->SendTo<OnlineMessages::PCSFileTransferMetadataMessage>(actor->net_connection_id, Online::Instance()->level_name, Online::Instance()->campaign_id);

    // TODO initiate level file transfers to client
}

BaseState<PendingConnection>* StateSync::OnUpdate() {
    if (actor->finished_loading)
        return new StateWaiting();
    return this;
}

// ---------------- StateWaiting ----------------

void StateWaiting::OnEnter() {
}

BaseState<PendingConnection>* StateWaiting::OnUpdate() {
    if (Online::Instance()->ForceMapStartOnLoad())
        return new StateEstablished();
    return this;
}

// ---------------- StateEstablished ----------------

void StateEstablished::OnEnter() {
    actor->player_id = Online::Instance()->GetPeerFromConnection(actor->net_connection_id)->peer_id;  // TODO We assume that peer_id == player_id here
    Online::Instance()->SendTo<OnlineMessages::PCSAssignPlayerID>(actor->net_connection_id, actor->player_id);

    // Create player state for the new player
    PlayerState player_state;
    player_state.playername = actor->player_name;
    player_state.object_id = -1;  // no character yet (ownership looks avatars up by id)
    // The same connection goes through establishment on every map. Preserve
    // its input and view slots while its level-local avatar is being replaced.
    auto& state = Online::Instance()->online_session->player_states[actor->player_id];
    player_state.camera_id = state.camera_id;
    player_state.controller_id = state.controller_id;
    state = player_state;
    Online::Instance()->Send<OnlineMessages::SetPlayerState>(actor->player_id, &player_state);

    Online::Instance()->Send<OnlineMessages::PCSLoadingCompletedMessage>();

    // Create new controllers, assign them via player_id
    Online::Instance()->AssignNewControllerForPlayer(actor->player_id);

    // Everyone sits in the camp. Spectators have no actor in an expedition.
    if (!Online::Instance()->lobby.Watching(actor->player_id)) {
        ObjectID free_id = Online::Instance()->GetFreeAvatarID();
        if (free_id == -1) free_id = Online::Instance()->CreateCharacter();
        Online::Instance()->PossessAvatar(actor->player_id, free_id);
    }

    // Display Join Message
    Online::Instance()->SendRawChatMessage(actor->player_name + " just joined!");

    // Dump playerstates onto new player
    for (const auto& it : Online::Instance()->online_session->player_states) {
        Online::Instance()->SendTo<OnlineMessages::SetPlayerState>(actor->net_connection_id, it.first, &it.second);
    }

    // This seems to be an important package
    Online::Instance()->GenerateStateForNewConnection(actor->net_connection_id);
}

BaseState<PendingConnection>* StateEstablished::OnUpdate() {
    return nullptr;
}
