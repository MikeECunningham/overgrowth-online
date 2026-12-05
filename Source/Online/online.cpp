//-----------------------------------------------------------------------------
//           Name: online.cpp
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
#include <Online/match_score.h>
#include <Online/local_profiles.h>
#include <Online/host_directory.h>
#include <thread>
#include <chrono>
#include "online.h"
#include <Online/friendly_progression.h>
#include <Online/session_saves.h>
#include <Online/session_mods.h>
#include <Scripting/angelscript/ascontext.h>
#include <algorithm>

#include <Game/level.h>
#include <Game/connection_closed_reason.h>

#include <Math/vec3math.h>
#include <Math/vec4math.h>

#include <Steam/steamworks.h>
#include <Steam/steamworks_util.h>

#include <Objects/object.h>
#include <Objects/envobject.h>
#include <Objects/itemobject.h>
#include <Objects/movementobject.h>
#include <Objects/envobjectattach.h>
#include <Objects/riggedobject.h>
#include <Objects/cameraobject.h>
#include <Objects/hotspot.h>

#include <Editors/map_editor.h>
#include <Editors/actors_editor.h>

#include <Online/online_file_transfer_handler.h>
#include <Online/online_utility.h>
#include <Online/package_header.h>
#include <Online/network_scheduling.h>
#include <Online/bot_follow_assignments.h>
#include <unordered_set>

#include <Compat/compat.h>
#include <Compat/time.h>

#include <Graphics/pxdebugdraw.h>
#include <Internal/filesystem.h>
#include <Compat/fileio.h>
#include <XML/level_loader.h>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <iterator>
#include <cctype>
#include <Objects/reflectioncaptureobject.h>
#include <Editors/map_editor.h>
#include <Game/level.h>
#include <Graphics/graphics.h>
#include <Main/scenegraph.h>
#include <Internal/config.h>
#include <Internal/modloading.h>
#include <Game/scriptablecampaign.h>
#include <Physics/bulletworld.h>

std::string g_launch_lobby;  // (online.h)
#include <Logging/logdata.h>

#if ENABLE_STEAMWORKS
#include <isteamnetworkingutils.h>
#include <isteamfriends.h>
#endif

#include <zstd.h>
#include <zstd-1.5.0/lib/common/zstd_common.c>

#include <limits>

extern Timer game_timer;

OnlineMessageHandler message_handler;

OnlineMessageRef::OnlineMessageRef() : message_id(std::numeric_limits<OnlineMessageID>::max()) {
}

OnlineMessageRef::OnlineMessageRef(const OnlineMessageID message_id) : message_id(message_id) {
    message_handler.Acquire(message_id);
}

OnlineMessageRef::OnlineMessageRef(const OnlineMessageRef& rhs) {
    // Debug the fact that this RHS is corrupt sometimes when loading in debug.
    message_id = rhs.message_id;
    message_handler.Acquire(message_id);
}

OnlineMessageRef::~OnlineMessageRef() {
    if (IsValid()) {
        message_handler.Release(message_id);
    }
}

OnlineMessageRef& OnlineMessageRef::operator=(const OnlineMessageRef& rhs) {
    if (IsValid()) {
        message_handler.Release(message_id);
    }

    message_id = rhs.message_id;

    message_handler.Acquire(message_id);
    return *this;
}

OnlineMessageID OnlineMessageRef::GetID() const {
    return this->message_id;
}

void* OnlineMessageRef::GetData() const {
    return message_handler.GetMessageData(*this);
}

bool OnlineMessageRef::IsValid() const {
    return message_id != std::numeric_limits<OnlineMessageID>::max();
}

void Online::GetConnectionStatus(const Peer& peer, ConnectionStatus* status) const {
    return net.GetConnectionStatus(peer.conn_id, status);
}

void Online::RegisterHostObjectID(CommonObjectID hostid, ObjectID clientid) {
    // Local object numbers can be recycled independently on each machine.
    const auto old_local = to_object_id.find(hostid);
    if (old_local != to_object_id.end()) to_common_id.erase(old_local->second);
    const auto old_host = to_common_id.find(clientid);
    if (old_host != to_common_id.end()) to_object_id.erase(old_host->second);
    to_object_id[hostid] = clientid;
    to_common_id[clientid] = hostid;
}

void Online::DeRegisterHostClientIDTranslation(ObjectID clientid) {
    // A removed party actor must not leave a cinematic hold behind if a new
    // character later receives the same local object ID on this replica.
    coop_cutscene_players.erase(clientid);
    coop_hidden.erase(std::remove(coop_hidden.begin(), coop_hidden.end(), clientid), coop_hidden.end());
    const auto translation = to_common_id.find(clientid);
    if (translation != to_common_id.end()) {
        to_object_id.erase(translation->second);
        to_common_id.erase(translation);
    }
}

ObjectID Online::GetObjectID(CommonObjectID hostid) const {
    auto it = to_object_id.find(hostid);
    if (it != to_object_id.end()) {
        return it->second;
    } else {
        return hostid;
    }
}

CommonObjectID Online::GetOriginalID(ObjectID clientid) const {
    auto it = to_common_id.find(clientid);
    if (it != to_common_id.end()) {
        return it->second;
    } else {
        return clientid;
    }
}

void Online::ClearIDTranslations() {
    to_object_id.clear();
    to_common_id.clear();
    // This hook runs after scene disposal on hosts and clients, including
    // same-map retries. Object IDs can be reused by the next scene; saved
    // cutscene physics and ownership must never follow those numeric IDs.
    ResetCampaignDifficulty(true);
    progression_equipment.reset();
    ChallengeSceneChanged();
    FriendlyProgression::NewWorld();
    ResetCampaignFactions();
    coop_cutscene_players.clear();
    coop_hidden.clear();
    coop_cutscene = false;
    coop_regroup_pending = coop_regroup_ready = false;
    coop_regroup_anchor = -1; coop_regroup_waiting.clear(); coop_regroup_next_ms = 0.0;
    coop_restart_avatar = -1;
    campaign_main_avatar_id_ = static_cast<ObjectID>(-1);
    held_hits.clear(); pending_revives.clear(); pending_avatar_characters.clear();
    pending_unsticks.clear(); pending_drop_orders.clear(); pending_item_launches.clear();
    owner_overrides.clear(); handed_back_ms.clear();
    stream_latest.clear(); stream_sent.clear(); stream_owned.clear(); stream_next_capture_ms = 0.0;
    item_stream_sent.clear(); pending_hit_requests.clear();
    last_safe_ground.clear(); coop_lost_since_ms = -1.0; client_player_key_states_.clear();
    own_character_applied.clear();
    if (online_session) {
        online_session->player_inputs.clear();
        online_session->free_avatars.clear(); online_session->taken_avatars.clear();
        for (auto& player : online_session->player_states) player.second.object_id = static_cast<ObjectID>(-1);
    }
    // remote_cutscene_active_ is authoritative session metadata. A late
    // joiner's snapshot may arrive before its level; retain that render/input
    // guard until the host explicitly ends the cutscene.
}

bool Online::SendingRemovePackages() const {
    return !loading && !lobby_waiting_;
}

void Online::RemoveObject(Object* o, ObjectID my_id) {
    if (NetworkRemoveableType(o) && SendingRemovePackages()) {
        Send<OnlineMessages::RemoveObject>(my_id, o->GetType());
    }
}

bool Online::NetworkRemoveableType(Object* o) const {
    if (o->online_local) {
        return false;  // (each machine's script made its own: another object has this id there)
    }
    EntityType type = o->GetType();
    return type == _env_object || type == _movement_object || type == _item_object;
}

// Overgrowth Online: what arrives from another machine is finite, or it is
// dropped (a NaN there must not reach the physics here)
static bool Finite3(const vec3& v) {
    return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}

static std::string CampaignForLevel(const Online& online, const std::string& path) {
    // Freeplay can launch a map also listed in a campaign. Peers must use
    // the lobby's selected rules even when both modes share the same XML.
    if (online.LobbyMode() == "freeplay" || online.LobbyMode() == "sandbox" || online.IsSurvivalMode() || online.IsCompetitive())
        return online.LobbyCampaign();
    return ModLoading::Instance().WhichCampaignLevelBelongsTo(path);
}

void Online::ChangeLevel(const string& id) {
    mode_teams_.clear();
    campaign_id = CampaignForLevel(*this, id);
    host_started_level = false;
    lobby_start_pending_ = true;
    campaign_main_avatar_id_ = static_cast<ObjectID>(-1);
    level_name = id;

    RemoveAllAvatarIds();
    loading = true;
    held_hits.clear();
    coop_cutscene = false;  // (the new level's objects)
    remote_cutscene_active_ = false;
    coop_hidden.clear();
    coop_regroup_pending = coop_regroup_ready = false;
    coop_regroup_anchor = -1; coop_regroup_waiting.clear(); coop_regroup_next_ms = 0.0;
    coop_restart_avatar = -1;
    last_safe_ground.clear();

    online_session->outgoing_messages_lock.lock();
    // Clear out Level persistent messages
    for (int i = online_session->persistent_outgoing_messages.size() - 1; i >= 0; i--) {
        OnlineMessageBase* message_base = (OnlineMessageBase*)online_session->persistent_outgoing_messages[i].GetData();
        if (message_base->cat == OnlineMessageCategory::LEVEL_PERSISTENT) {
            online_session->persistent_outgoing_messages.erase(online_session->persistent_outgoing_messages.begin() + i);
        }
    }
    online_session->outgoing_messages_lock.unlock();

    // Reset every player's possession
    online_session->connected_peers_lock.lock();
    for (auto& it : online_session->player_states) {
        it.second.object_id = -1;
    }
    online_session->connected_peers_lock.unlock();
    client_player_key_states_.clear();
    BroadcastLobby();

    // Overgrowth Online: the clients load it now, together with us (the
    // network thread sends it while we load); the handshake that follows
    // used to tell them only once we had finished
    SendLevelFile(0, level_name);  // (a level of the host's own: the file first)
    Send<OnlineMessages::PCSFileTransferMetadataMessage>(level_name, campaign_id, true);
    // Queue the preload before the admitted peers' map-sync confirmation, so
    // the latter acknowledges the same load instead of scheduling it twice.
    online_session->client_connection_manager.ResetConnections();
}

// Logging takes these integral constants by reference, requiring storage.
const size_t Online::kScriptChannelMax;
const size_t Online::kScriptTextMax;

Online::Online() : mode(MultiplayerMode::NoMultiplayer),
                   initial_ts(0),
                   next_available_state_id(1),
                   next_free_peer_id(1),
                   attach_avatar_camera(true),
                   loading(false),
                   default_hot_join_characte_path("Data/Objects/IGF_Characters/IGF_TurnerActor.xml"),
                   compression_level(10),
                   net(this),
                   host_started_level(false) {
    zstdCContext = ZSTD_createCCtx();
    zstdDContext = ZSTD_createDCtx();
}

void Online::Dispose() {
    CloseHostBrowser();
    StopMultiplayer();
}

bool Online::IsClient() const {
    return mode == MultiplayerMode::Client;
}

void Online::SendAvatarPaletteChange(const OGPalette& palette, ObjectID object_id) {
    for (const auto& it : palette) {
        Send<OnlineMessages::SetAvatarPalette>(object_id, it.color, it.channel);
    }
}

bool Online::IsAvatarPossessed(ObjectID object_id) {
    Object* object = Engine::Instance()->GetSceneGraph()->GetObjectFromID(object_id);
    if (object != nullptr && object->GetType() == EntityType::_movement_object) {
        MovementObject* mov = (MovementObject*)object;
        return mov->controlled;
    }

    LOGW << "IsAvatarPossessed was called with invalid id: " << object_id << endl;
    return false;
}

void Online::PossessAvatar(PlayerID player_id, ObjectID object_id) {
    // LOGI << std::to_string(player_id) << " possessed " << std::to_string(object_id) << std::endl;
    online_session->player_states[player_id].object_id = object_id;
    Send<OnlineMessages::SetPlayerState>(player_id, &online_session->player_states[player_id]);
}

ObjectID Online::CreateCharacter() {
    SceneGraph* scenegraph = Engine::Instance()->GetSceneGraph();

    std::string team = "";
    vec3 position = vec3(0.0f);
    ObjectID course_anchor = -1;

    // Attempt to move character close to an existing one.
    vector<ObjectID> local_avatar_ids = GetLocalAvatarIDs();
    if (local_avatar_ids.empty() && CampaignMainAvatarID() != static_cast<ObjectID>(-1)) local_avatar_ids.push_back(CampaignMainAvatarID());
    if (local_avatar_ids.size() > 0) {
        Object* anchor = scenegraph->GetObjectFromID(local_avatar_ids[0]);
        if (!anchor || anchor->GetType() != _movement_object) return static_cast<ObjectID>(-1);
        MovementObject* mymo = static_cast<MovementObject*>(anchor);
        if (mymo->GetScriptParams()->HasParam("Teams")) team = mymo->GetScriptParams()->GetStringVal("Teams");
        // Overgrowth Online: near the host's character on solid ground (not in the water)
        position = mymo->position;  // a safe fallback, never the world's origin
        course_anchor = mymo->GetID();
        bool placed = false;
        for (const auto& entry : online_session->player_states) {
            Object* object = scenegraph->GetObjectFromID(entry.second.object_id);
            if (!object || object->GetType() != _movement_object) continue;
            MovementObject* anchor = static_cast<MovementObject*>(object);
            for (int candidate = 1; candidate <= 8; ++candidate) {
                vec3 spot;
                if (!FindSafeSpot(anchor->position, anchor->GetFacing(), candidate, &spot, anchor->GetID())) continue;
                bool occupied = false;
                for (Object* character : scenegraph->movement_objects_) {
                    vec3 d = static_cast<MovementObject*>(character)->position - spot;
                    if (std::fabs(d.y()) < 1.5f && d.x()*d.x() + d.z()*d.z() < 1.0f) { occupied = true; break; }
                }
                if (!occupied) { position = spot; course_anchor = anchor->GetID(); placed = true; break; }
            }
            if (placed) break;
        }
    } else {
        LOGW << "Unable to find locally controlled character while creating character for new connection, using fallback parameters" << std::endl;
    }

    const ObjectID id = scenegraph->map_editor->CreateObject(default_hot_join_characte_path);
    Object* created = scenegraph->GetObjectFromID(id);
    if (!created || created->GetType() != _movement_object) return static_cast<ObjectID>(-1);
    MovementObject* mo = static_cast<MovementObject*>(created);
    mo->SetTranslation(position);
    mo->is_player = true;
    mo->created_on_the_fly = true;
    mo->exclude_from_save = true;
    mo->exclude_from_undo = true;

    // Overgrowth Online: create it everywhere first, or the clients drop its Teams update
    Send<OnlineMessages::CreateEntity>(default_hot_join_characte_path, position, id);
    if (course_anchor >= 0 && scenegraph->level) {
        scenegraph->level->Message("coop_course_rebase " + to_string(id) + " " + to_string(course_anchor));
    }

    ScriptParams* sp = mo->GetScriptParams();
    sp->ASSetString("Teams", team);

    // Set player color for new character
    OGPalette* palettes = mo->GetPalette();
    for (auto& palette : *palettes) {
        if (palette.label == "Cloth") {
            palette.color = vec3(1.0f, 0.0f, 0.0f);
        }
    }
    mo->ApplyPalette(*palettes);
    return id;
}

ObjectID Online::CreateLobbyBot(PlayerID id) {
    if (!IsHosting() || !online_session) return static_cast<ObjectID>(-1);
    const auto player = online_session->player_states.find(id);
    if (player == online_session->player_states.end() || !player->second.is_bot) return static_cast<ObjectID>(-1);
    SceneGraph* graph = Engine::Instance()->GetSceneGraph();
    if (!graph || !graph->level) return static_cast<ObjectID>(-1);
    const ObjectID main = CampaignMainAvatarID();
    Object* anchor_object = graph->GetObjectFromID(main != static_cast<ObjectID>(-1) ? main : HostAvatarID());
    if (!anchor_object || anchor_object->GetType() != _movement_object) return static_cast<ObjectID>(-1);
    auto* anchor = static_cast<MovementObject*>(anchor_object);
    vec3 position = anchor->position;
    bool placed = false;
    for (const auto& entry : online_session->player_states) {
        Object* object = graph->GetObjectFromID(entry.second.object_id);
        if (!object || object->GetType() != _movement_object) continue;
        auto* beside = static_cast<MovementObject*>(object);
        for (int candidate = 1; candidate <= 8; ++candidate) {
            vec3 spot;
            if (!FindSafeSpot(beside->position, beside->GetFacing(), candidate, &spot, beside->GetID())) continue;
            bool occupied = false;
            for (Object* character : graph->movement_objects_) {
                const vec3 offset = static_cast<MovementObject*>(character)->position - spot;
                if (std::fabs(offset.y()) < 1.5f && offset.x() * offset.x() + offset.z() * offset.z() < 1.0f) {
                    occupied = true;
                    break;
                }
            }
            if (!occupied) { position = spot; placed = true; break; }
        }
        if (placed) break;
    }

    const std::string path = "Data/Objects/IGF_Characters/IGF_GuardActor.xml";
    EntityDescriptionList descriptions;
    std::string file_type;
    Path source;
    ActorsEditor_LoadEntitiesFromFile(path, descriptions, &file_type, &source);
    for (auto& description : descriptions) {
        if (GetTypeFromDesc(description) != _movement_object) continue;
        // Set position and NPC status before physics and script initialization.
        description.fields.erase(std::remove_if(description.fields.begin(), description.fields.end(), [](const EntityDescriptionField& field) {
            return field.type == EDF_TRANSLATION || field.type == EDF_IS_PLAYER;
        }), description.fields.end());
        description.AddVec3(EDF_TRANSLATION, position);
        description.AddBool(EDF_IS_PLAYER, false);
        Object* object = MapEditor::AddEntityFromDesc(graph, description, false);
        if (!object || object->GetType() != _movement_object) return static_cast<ObjectID>(-1);
        auto* bot = static_cast<MovementObject*>(object);
        bot->is_player = false;
        bot->controlled = false;
        bot->controller_id = -1;
        // NPC eye animation reads a valid view camera, as stock NPCs do.
        // This references the existing camera; it allocates no player view.
        bot->camera_id = 0;
        bot->created_on_the_fly = true;
        bot->exclude_from_save = true;
        bot->exclude_from_undo = true;
        bot->SetRotation(anchor->GetRotation());
        bot->SetName(player->second.playername);
        bot->ChangeControlScript(graph->level->GetNPCScript(bot));
        if (bot->ASHasVar("lobby_pvp_ai")) bot->ASSetBoolVar("lobby_pvp_ai", LobbyBotUsesPvP(id));
        if (bot->ASHasVar("lobby_bot_difficulty")) bot->ASSetFloatVar("lobby_bot_difficulty", LobbyBotBaseDifficulty(id));
        // The ordinary host NPC stream owns its AI, combat, ragdolls and sound.
        Send<OnlineMessages::CreateEntity>(path, position, bot->GetID());
        ScriptParams* params = bot->GetScriptParams();
        if (anchor->GetScriptParams()->HasParam("Teams"))
            params->ASSetString("Teams", anchor->GetScriptParams()->GetStringVal("Teams"));
        params->ASSetString("Bot Name", player->second.playername);
        params->ASAddIntCheckbox("No Save", true);
        bot->UpdateScriptParams();
        if (lobby_mode_ == "com-wolfire-arena" || lobby_campaign_ == "com-wolfire-arena")
            bot->ReceiveScriptMessage("set_combat_allowed false");
        PossessAvatar(id, bot->GetID());  // roster association only; no possession/input slot
        ApplyAssignedTeam(bot->GetID());
        const bool escorts = !IsCompetitive() && lobby_mode_ != "com-wolfire-arena" && lobby_campaign_ != "com-wolfire-arena";
        if (bot->ASHasVar("lobby_escort_bot")) bot->ASSetBoolVar("lobby_escort_bot", escorts);
        if (bot->ASHasVar("lobby_escort_player_id")) {
            ObjectID buddy = -1;
            if (escorts) for (const auto& member : online_session->player_states) {
                if (member.second.is_bot || !member.second.connected) continue;
                Object* candidate = graph->GetObjectFromID(member.second.object_id);
                if (!candidate || candidate->GetType() != _movement_object || !candidate->enabled_) continue;
                auto* human = static_cast<MovementObject*>(candidate);
                if (human->ASHasVar("knocked_out") && human->ASGetIntVar("knocked_out") == 0 && bot->ASOnSameTeam(human)) {
                    buddy = human->GetID(); break;
                }
            }
            bot->ASSetIntVar("lobby_escort_player_id", buddy);
        }
        // Intro dialogue and paused menus can render a new bot before its
        // first ordinary script Update selects an animation. Seed a real pose
        // without running AI or moving it while the world is held.
        if (bot->HasFunction("void ApplyIdle(float, bool)"))
            bot->Execute("if(this_mo.rigged_object().anim_client().GetCurrAnim()==\"\"){ApplyIdle(5.0f,true);FixDiscontinuity();}");
        return bot->GetID();
    }
    return static_cast<ObjectID>(-1);
}

void Online::AssignLobbyBots() {
    if (!IsHosting() || !online_session || loading || lobby_waiting_ || !Engine::Instance()->IsLevelLoaded()) return;
    SceneGraph* graph = Engine::Instance()->GetSceneGraph();
    if (!graph || !graph->level) return;
    bool changed = false;
    const bool escorts = !IsCompetitive() && lobby_mode_ != "com-wolfire-arena" && lobby_campaign_ != "com-wolfire-arena";
    for (auto& entry : online_session->player_states) {
        if (!entry.second.is_bot) continue;
        Object* object = graph->GetObjectFromID(entry.second.object_id);
        if (!object || object->GetType() != _movement_object) {
            entry.second.object_id = static_cast<ObjectID>(-1);
            changed = CreateLobbyBot(entry.first) != static_cast<ObjectID>(-1) || changed;
        }
        object = graph->GetObjectFromID(entry.second.object_id);
        if (object && object->GetType() == _movement_object) {
            auto* bot = static_cast<MovementObject*>(object);
            if (bot->ASHasVar("lobby_pvp_ai")) bot->ASSetBoolVar("lobby_pvp_ai", LobbyBotUsesPvP(entry.first));
            if (bot->ASHasVar("deathmatch_roamer")) bot->ASSetBoolVar("deathmatch_roamer", IsDeathmatch());
            if (bot->ASHasVar("lobby_escort_bot")) bot->ASSetBoolVar("lobby_escort_bot", escorts);
            if (!escorts && bot->ASHasVar("lobby_escort_player_id")) bot->ASSetIntVar("lobby_escort_player_id", -1);
        }
    }
    if (changed) BroadcastLobby();

    // Reuse the game's escort/navigation behavior outside Arena, whose match
    // controller decides when AI may fight. Resume following after combat,
    // without interrupting an attack, investigation, weapon pickup or ragdoll.
    static double next_escort_ms = 0.0;
    const double now = OnlineClockMs();
    if (!host_started_level || coop_cutscene || FriendlyProgression::ShopOpen() || graph->level->DialogueCameraControl() ||
        lobby_mode_ == "com-wolfire-arena" || lobby_campaign_ == "com-wolfire-arena" || IsCompetitive() || now < next_escort_ms) return;
    next_escort_ms = now + 500.0;
    // Keep logical-player assignments across combat and chapter changes. The
    // current escort_id alone is insufficient while AI temporarily investigates
    // or attacks, and proximity must not concentrate every bot on one couch seat.
    static std::map<PlayerID, PlayerID> escort_assignments;
    std::map<PlayerID, MovementObject*> humans, bots;
    for (const auto& entry : online_session->player_states) {
        Object* object = graph->GetObjectFromID(entry.second.object_id);
        if (!object || object->GetType() != _movement_object) continue;
        auto* actor = static_cast<MovementObject*>(object);
        if (!actor->enabled_ || !actor->ASHasVar("knocked_out") || actor->ASGetIntVar("knocked_out") != 0) continue;
        if (entry.second.is_bot) {
            if (actor->ASHasVar("goal") && actor->ASHasVar("escort_id")) bots[entry.first] = actor;
        } else if (entry.second.connected) {
            humans[entry.first] = actor;
        }
    }
    std::vector<BotFollowAssignments::Follower> followers;
    for (const auto& entry : bots) {
        BotFollowAssignments::Follower follower;
        follower.bot = entry.first;
        const auto previous = escort_assignments.find(entry.first);
        if (previous != escort_assignments.end()) follower.previous = previous->second;
        for (const auto& human : humans) {
            if (!entry.second->ASOnSameTeam(human.second)) continue;
            follower.candidates.push_back({human.first, distance_squared(entry.second->position, human.second->position)});
            if (previous == escort_assignments.end() && entry.second->ASGetIntVar("escort_id") == human.second->GetID())
                follower.previous = human.first;
        }
        followers.push_back(follower);
    }
    escort_assignments = BotFollowAssignments::Assign(followers);
    for (const auto& entry : bots) {
        MovementObject* bot = entry.second;
        const auto assignment = escort_assignments.find(entry.first);
        MovementObject* leader = assignment != escort_assignments.end() ? humans.at(assignment->second) : nullptr;
        // The buddy survives temporary combat/investigation goals, whose
        // ordinary escort_id may be cleared by the game's AI state machine.
        if (bot->ASHasVar("lobby_escort_player_id"))
            bot->ASSetIntVar("lobby_escort_player_id", leader ? leader->GetID() : -1);
        const int previous_escort = bot->ASGetIntVar("escort_id");
        bool previous_available = false;
        for (const auto& human : humans)
            previous_available = previous_available || (human.second->GetID() == previous_escort && bot->ASOnSameTeam(human.second));
        // Do not retain a stale return-to-escort target during combat either;
        // clearing its ID leaves the current attack/investigation goal intact.
        if (previous_escort >= 0 && !previous_available) bot->ASSetIntVar("escort_id", -1);
        // enemycontrol.as AIGoal: _patrol=0, _escort=4. Other AI goals keep
        // their normal priorities; an idle ally resumes its assigned escort.
        const int goal = bot->ASGetIntVar("goal");
        if (leader && (goal == 0 || (goal == 4 && bot->ASGetIntVar("escort_id") != leader->GetID())))
            bot->ReceiveScriptMessage("escort_me " + to_string(leader->GetID()));
        else if (!leader && goal == 4)
            // Death, disconnection and team changes must not retain an escort
            // character that is unavailable or now belongs to an enemy.
            bot->Execute("escort_id = -1; SetGoal(_patrol);");
    }
}

void Online::SetNoDataInterpStepOverRide(float override) {
    no_data_interpstep_override = override;
}

float Online::GetNoDataInterpStepOverRide() const {
    return no_data_interpstep_override;
}

// Client side sending camera info to host
void Online::SendPlayerCameraState() {
    for (const auto& player : GetLocalPlayerStates()) {
        Camera* camera = ActiveCameras::GetCamera(std::max(0, player.screen - 1));
        if (camera == nullptr || player.object_id == static_cast<ObjectID>(-1)) continue;
        Send<OnlineMessages::CameraTransformMessage>(camera->GetPos(), camera->GetFlatFacing(), camera->GetFacing(),
            camera->GetUpVector(), camera->GetXRotation(), camera->GetYRotation(), player.player_id,
            online_session->host_supports_compact_camera);
    }
}

void Online::SendPlayerInputState() {
    for (const auto& player : GetLocalPlayerStates()) {
        const int input_id = Input::Instance()->GetLocalPlayerInputID(player.local_index);
        PlayerInput* input = Input::Instance()->GetController(input_id);
        if (input == nullptr || player.object_id == static_cast<ObjectID>(-1)) continue;
        const bool menu_open = Engine::Instance()->PlayerHasMenu(input_id) ||
            ((CoopCutscene() || RemoteCutsceneActive()) && player.object_id != CampaignMainAvatarID());
        auto& previous = client_player_key_states_[player.player_id];
        // The handshake already supplies the actions this host can decode.
        for (const auto& action : online_session->binding_id_map_) {
            const string& binding = action.first;
            if (binding == "look_left" || binding == "look_right" || binding == "look_up" || binding == "look_down") continue;
            KeyState local;
            const auto key = input->key_down.find(binding);
            if (!menu_open && key != input->key_down.end()) local = key->second;
            KeyState remote = previous[binding];
            if (std::fabs(local.depth - remote.depth) > 0.05f || (local.depth == 0.0f) != (remote.depth == 0.0f) ||
                (local.count > 0) != (remote.count > 0) || (local.depth_count > 0) != (remote.depth_count > 0)) {
                Send<OnlineMessages::PlayerInputMessage>(local.depth, local.depth_count, local.count,
                    action.second, player.player_id);
                previous[binding] = local;
            }
        }
    }
}

void Online::LateUpdate(SceneGraph* scenegraph) {
    if (!online_session) HostDirectory::Update(net);
    if (IsClient()) UpdateDirectConnection();
    UpdateLobbyHostMigration();
    UpdateRespawnTeams(scenegraph);
    MatchScore::Update(scenegraph);
    FriendlyProgression::Update();
    UpdateScriptApi();  // (Overgrowth Online: the script API's sends, deliveries and player events)
    UpdateEditing(scenegraph);  // (Overgrowth Online: building a level together)

    // Overgrowth Online: the session is over: the level scripts go back to
    // offline, and we to our own game speed
    if (sent_role && !IsActive()) {
        sent_role = false;
        last_role_message_ms = -1e9;
        Engine::Instance()->FollowGameSpeed(config["global_time_scale_mult"].toNumber<float>());
        if (scenegraph != nullptr && scenegraph->level != nullptr) {
            scenegraph->level->Message("mp_role none");
        }
    }

    if (IsActive()) {
        // Ping twice a second: round trip and clock offset per peer (clock_sync.h)
        if (online_session != nullptr && game_timer.wall_time > online_session->last_ping_time + 0.5f) {
            online_session->last_ping_id = online_session->ping_counter++;
            online_session->last_ping_time = game_timer.wall_time;
            Send<OnlineMessages::Ping>(online_session->last_ping_id, OnlineClockMs());
        }

        {
            // GNS admission adds peers on its network thread. Keep map/state
            // transitions serialized with those additions and queue readers.
            lock_guard<mutex> guard(online_session->connected_peers_lock);
            online_session->client_connection_manager.Update();
        }
        if (IsHosting() && lobby_start_pending_ && !lobby_waiting_ && !loading &&
            Engine::Instance()->IsLevelLoaded() && AllClientsReady()) {
            SessionStarted(true);
            Engine::Instance()->waiting_for_input_ = false;
            lobby_start_pending_ = false;
        }
        if (lobby_waiting_ || scenegraph == nullptr || scenegraph->level == nullptr) {
            if (IsHosting()) {
                HandleConnectionsToBeClosed();
                SyncHostSessionFlags();
                if (OnlineClockMs() - last_role_message_ms > 2000.0) {
                    last_role_message_ms = OnlineClockMs();
                    OpenToFriends(false);
                    UpdateFriendPresence(nullptr);
                }
            }
            return;
        }

        if (OnlineClockMs() - last_link_log_ms > 10000.0) {
            last_link_log_ms = OnlineClockMs();
            LogLinks();
        }

        UpdateTakeOvers(scenegraph);

        // Overgrowth Online: level scripts learn whether they run on the host or a client
        if (scenegraph != nullptr && scenegraph->level != nullptr && host_started_level &&
            OnlineClockMs() - last_role_message_ms > 2000.0) {
            last_role_message_ms = OnlineClockMs();
            sent_role = true;
            int mine = GetOwnPlayerState().object_id;
            string role = string("mp_role ") + (IsHosting() ? "host" : "client") + " #" + to_string(mine) + " " +
                          to_string(GetPlayerCount());
            for (const PlayerState& player : GetPlayerStates()) {
                string name = player.playername.empty() ? "Player" : player.playername;
                for (char& c : name) {
                    if (c == ' ' || c == '\t' || c == '#') {
                        c = '_';
                    }
                }
                role += " #" + to_string((int)player.object_id) + " " + name;
            }
            scenegraph->level->Message(role);

            if (IsHosting()) {
                Send<OnlineMessages::SendLevelMessage>("ohg speed " + to_string(Engine::Instance()->GameSpeed()));
                OpenToFriends(false);
                UpdateFriendPresence(scenegraph);
            }
        }

        AssignLobbyBots();
        if (CoopCampaign()) {
            RefreshCampaignFactions();
            for (const auto& player : GetPlayerStates()) if (player.object_id >= 0) ApplyAssignedTeam(player.object_id);
        }
        CoopUpdate(scenegraph);
        UpdateModeChallenge(scenegraph);
        UpdateCampaignDifficulty(scenegraph);
        ApplyProgressionEquipment(scenegraph);
        CoopSpectateUpdate(scenegraph);
        ResolveHeldHits();

        // Characters: a client's switch goes on to everyone (kept for late
        // joiners), then our own choice
        for (const auto& c : pending_avatar_characters) {
            Send<OnlineMessages::AvatarCharacter>(c.first, c.second);
        }
        pending_avatar_characters.clear();
        ApplyOwnCharacter(scenegraph);

        for (const auto& u : pending_unsticks) {
            Send<OnlineMessages::ItemUnstick>(u.first, u.second);
        }
        pending_unsticks.clear();

        for (const auto& order : pending_drop_orders) {
            SendToOwnerOf(order.first, message_handler.Create<OnlineMessages::ItemDrop>(GetOriginalID(order.first), GetOriginalID(order.second)), false);
        }
        pending_drop_orders.clear();

        if (IsHosting()) {
            HandleConnectionsToBeClosed();  // on the main thread: it deletes characters
            SyncHostSessionFlags();
        }
    }
}

void Online::SyncHostSessionFlags() {
    lock_guard<mutex> guard(online_session->connected_peers_lock);
    for (auto& conn : online_session->connected_peers) {
        for (auto& flag : online_session->host_session_flags) {
            if (conn.host_session_flags.find(flag.first) == conn.host_session_flags.end() || conn.host_session_flags.find(flag.first)->second != flag.second) {
                SendTo<OnlineMessages::HostSessionFlag>(conn.conn_id, flag.first, flag.second);
                conn.host_session_flags[flag.first] = flag.second;
            }
        }
    }
}

void Online::GenerateStateForNewConnection(NetConnectionID conn) {
    SceneGraph* graph = Engine::Instance()->GetSceneGraph();
    if (graph != nullptr) {
        GenerateMovementSyncPackages(conn, graph);
        GenerateEnvObjectSyncPackages(conn, graph);
    }
}

void Online::GenerateEnvObjectSyncPackages(NetConnectionID conn, SceneGraph* graph) {
    std::vector<Object*> envobjects = graph->GetObjectsOfType(EntityType::_env_object);

    for (const auto& it : envobjects) {
        EnvObject* eo = static_cast<EnvObject*>(it);
        SendTo<OnlineMessages::EnvObjectUpdate>(conn, eo);
    }
}

void Online::GenerateMovementSyncPackages(NetConnectionID conn, SceneGraph* graph) {
    std::vector<Object*> movobjects = graph->GetObjectsOfType(EntityType::_movement_object);

    for (const auto& it : movobjects) {
        MovementObject* mov = static_cast<MovementObject*>(it);
        ObjectID avatarid = mov->GetID();

        // riggedbody blood?
        std::vector<MorphTargetStateStorage> network_morphs = mov->rigged_object()->network_morphs;

        for (const auto& it : network_morphs) {
            SendTo<OnlineMessages::MorphTargetUpdate>(conn, avatarid, it);
        }
    }
}

bool Online::CheckLoadedMapAndCampaignState(const string& campagin, const string& level_name) {
    Engine* engine = Engine::Instance();
    SceneGraph* graph = engine->GetSceneGraph();

    ScriptableCampaign* loaded_campagin = engine->GetCurrentCampaign();
    if (loaded_campagin == nullptr || graph == nullptr) {
        return false;
    }

    string current_campaign = loaded_campagin->GetCampaignID();
    string campaignId = engine->GetCurrentCampaign()->GetCampaignID();
    string current_level = graph->level_path_.GetOriginalPathStr();
    return (current_campaign == campagin) && (level_name == current_level);
}

void Online::SetLevelLoaded() {
    if (IsClient()) {
        loading = false;
        // We notify the host about having loaded, the host can only finish loading if we have.
        // From the client's perspective! The host might already be ingame, client doesn't know.
        Send<OnlineMessages::PCSLoadingCompletedMessage>();
        preload_loaded = !preloaded_level.empty() && preloaded_level == level_name;
    }

    // Host finished loading
    if (IsHosting()) {
        loading = false;
        SceneGraph* graph = Engine::Instance()->GetSceneGraph();
        if (local_only_session_ && graph) level_name = graph->level_path_.GetOriginalPathStr();
        RemoveAllAvatarIds();
        AddFreeAvatarsIds();
        campaign_main_avatar_id_ = online_session->free_avatars.empty() ? static_cast<ObjectID>(-1) : online_session->free_avatars.front();
        if (!online_session->player_states.count(campaign_main_player_id_)) campaign_main_player_id_ = LobbyPlayerIDForLocalIndex(0);
        AssignPeerAvatars(LocalPeerID());
        BroadcastLobby();

        campaign_id = CampaignForLevel(*this, level_name);
        // Empty levels have no source path. Some stock campaign manifests use
        // different capitalization from the resolved level on disk.
        const Path& loaded_path = graph->level_path_;
        LOG_ASSERT(!loaded_path.isValid() || level_name == loaded_path.GetOriginalPathStr() ||
                   FindFilePath(level_name, kAnyPath, false).GetFullPathStr() == loaded_path.GetFullPathStr());
    }
}

uint32_t Online::IncomingMessageCount() const {
    if (IsActive()) {
        return online_session->incoming_messages.size();
    }
    return 0;
}

uint32_t Online::OutgoingMessageCount() const {
    if (IsActive()) {
        return online_session->outgoing_messages.size();
    }
    return 0;
}

bool Online::GetIfPendingAngelScriptUpdates() {
    return online_session->peer_queued_level_updates.empty() == false;
}

bool Online::GetIfPendingAngelScriptStates() {
    return online_session->peer_queued_sync_updates.empty() == false;
}

AngelScriptUpdate Online::GetAngelScriptUpdate() {
    if (online_session->peer_queued_level_updates.empty() == false) {
        return online_session->peer_queued_level_updates.front();
    }
    return AngelScriptUpdate();
}

void Online::MoveAngelScriptQueueForward() {
    online_session->peer_queued_level_updates.pop();
}

void Online::MoveAngelStateQueueForward() {
    online_session->peer_queued_sync_updates.pop();
}

AngelScriptUpdate Online::GetAngelScriptStates() {
    if (online_session->peer_queued_sync_updates.empty() == false) {
        return online_session->peer_queued_sync_updates.front();
    }
    return AngelScriptUpdate();
}

uint32_t Online::AddSyncState(uint32_t state, const vector<char>& data) {
    AngelScriptUpdate temp;

    temp.state = state;
    temp.data = data;

    lock_guard<mutex> guard(online_session->state_packages_lock);
    online_session->state_packages[state] = temp;

    return state;
}

uint32_t Online::RegisterMPState(const string& state) {
    if (states.find(state) != states.end()) {
        return states[state];
    }

    states[state] = next_available_state_id++;
    return states[state];
}

void Online::SetTickperiod(const uint32_t& tickperiod) {
    tick_period = tickperiod;
}

bool Online::IsActive() const {
    return (IsHosting() || IsClient()) && online_session != nullptr;
}

bool Online::IsHosting() const {
    return mode == MultiplayerMode::Host;
}

bool Online::IsAwaitingShutdown() const {
    return mode == MultiplayerMode::AwaitingShutdown;
}

void Online::StartMultiplayer(MultiplayerMode multiplayerMode, bool adopting_world) {
    CloseHostBrowser();
    local_only_session_ = false;
    campaign_main_player_id_ = LobbyAuthority::InvalidPlayer;
    campaign_main_avatar_id_ = static_cast<ObjectID>(-1);
    remote_cutscene_active_ = false;
    lobby_migration_transport_lost_ = false;
    client_player_key_states_.clear();
    if (local_lobby_profiles_.empty()) {
        LocalLobbyProfile profile; profile.name = OnlineUtility::GetPlayerName();
        local_lobby_profiles_.push_back(profile);
    }
    if (multiplayerMode == MultiplayerMode::Client) lobby_waiting_ = true;
    // for(string binding : Input::Instance()->GetAllAvailableBindings()) {
    //     LOGI << binding << " " << (int)Input::Instance()->GetBindID(binding) << endl;
    // }

    // for(string binding_cat : Input::Instance()->GetAvailableBindingCategories()) {
    //     LOGI << binding_cat << endl;
    // }

    if (online_session != nullptr) {
        LOGE << "Attempting to start multiplayer while the previous session is still valid!" << endl;
        // TODO can we close the application here with a big error? This should be a fatal issue!
    }

    if (OnlineUtility::HasActiveIncompatibleMods()) {
        LOGE << "Online multiplayer was enabled despite using unsupported mods, this might cause issues!" << std::endl;
        LOGE << "Incompatible mods: " << OnlineUtility::GetActiveIncompatibleModsString() << std::endl;
    }

    if (!adopting_world && !SessionSaves::Loading()) SessionMods::Clear();
    FriendlyProgression::NewSession();
    LocalProfiles::ResetLobby();
    lobby_slots_.clear();
    lobby_ai_style_ = BotAIStyle::Mode;
    lobby_auto_admission_ = true;
    lobby_allow_latecomers_ = true;
    lobby_honour_mode_ = false;
    online_session = new OnlineSession();

    host_started_level = false;
    online_session->host_session_flags[OnlineFlags::ALLOWSEDITOR] = false;

    mode = multiplayerMode;
    Input::Instance()->SetUpForXPlayers(static_cast<unsigned>(LocalLobbyNames().size()), true);

    Engine* engine = Engine::Instance();
    SceneGraph* graph = engine->GetSceneGraph();

    string mpcachedir = string(write_path) + string("multiplayercache/");

    CreateParentDirs(mpcachedir);

    AddPath(mpcachedir.c_str(), PathFlags::kDataPaths);

    if (mode == MultiplayerMode::Host) {
        // assert(scenegraph);
        // TODO this might never be true due to how we handle starting multiplayer now
        if (engine->IsLevelLoaded() && engine->GetSceneGraph() != nullptr) {
            RemoveAllAvatarIds();
            AddFreeAvatarsIds();
            host_started_level = true;

            // index 0 is probably not correct
            ScriptableCampaign* sc = engine->GetCurrentCampaign();
            if (sc != nullptr) {
                campaign_id = sc->GetCampaignID();
            } else {
                campaign_id = "";
            }

            // you can check with scenegraph
            level_name = graph->level_path_.GetOriginalPathStr();
        }

        // Assign mappings for input bindings.
        for (const string& binding : Input::Instance()->GetAllAvailableBindings()) {
            AssignBindID(binding);
        }

        online_session->local_player_id = 255;
        next_local_player_id_ = 256;
        EstablishPeerPlayers(255, LocalLobbyNames());
    }

    net.Initialize();

    engine->menu_paused = false;
    engine->CommitPause();

    tick_period = 30;
    socket_thread = (thread(&Online::NetworkDataThread, this));
}

void Online::StartHostingMultiplayer() {
    if (!IsActive()) {
        StartMultiplayer(MultiplayerMode::Host);
        CreateListenSocketIP("");
    } else if (IsHosting() && local_only_session_) {
        const NetListenSocketID socket = net.CreateListenSocketIP("");
        if (socket != 0) {
            listen_sockets.insert(socket);
            local_only_session_ = false;
        }
    }
}

void Online::PerformLevelChangeCleanUp() {
    loading = true;
    if (online_session) for (auto& player : online_session->player_states)
        player.second.object_id = static_cast<ObjectID>(-1);
    lock_guard<mutex> guard(online_session->state_packages_lock);
    online_session->state_packages.clear();
}

const vector<Peer> Online::GetPeers() {
    lock_guard<mutex> guard(online_session->connected_peers_lock);
    return online_session->connected_peers;
}

Peer* Online::GetPeerFromConnection(NetConnectionID conn_id) {
    for (auto& connected_peer : online_session->connected_peers) {
        if (connected_peer.conn_id == conn_id) {
            return &connected_peer;
        }
    }
    return nullptr;
}

Peer* Online::GetPeerFromID(PeerID peer_id) {
    for (auto& connected_peer : online_session->connected_peers) {
        if (connected_peer.peer_id == peer_id) {
            return &connected_peer;
        }
    }
    return nullptr;
}

vector<Peer>::iterator Online::GetPeerIt(NetConnectionID conn_id) {
    for (int i = 0; i < online_session->connected_peers.size(); i++) {
        if (online_session->connected_peers[i].conn_id == conn_id) {
            return online_session->connected_peers.begin() + i;
        }
    }
    return online_session->connected_peers.end();
}

void Online::QueueStopMultiplayer(bool transport_lost) {
    lobby_migration_transport_lost_ = transport_lost;
    // Explicit Leave/Cancel also cancels a handoff while it is temporarily
    // between sessions. It must not be mistaken for a recoverable link loss.
    if (!transport_lost) OnLobbySessionStopping();
    MultiplayerMode expected = mode.load();
    while (expected == MultiplayerMode::Host || expected == MultiplayerMode::Client) {
        if (mode.compare_exchange_weak(expected, MultiplayerMode::AwaitingShutdown)) break;
    }
}

void Online::StopMultiplayer() {
    direct_lookup_.reset();
    direct_address_.clear();
    direct_candidates_.clear();
    direct_alternative_ = false;
    retry_direct_ = false;
    SessionMods::Clear();
    SessionSaves::LeaveLobby();
    remote_lobby_save_slot_ = -1;
    OnLobbySessionStopping();
    lobby_waiting_ = false;
    lobby_start_pending_ = false;
    local_only_session_ = false;
    remote_cutscene_active_ = false;
    client_player_key_states_.clear();
    if (IsActive() || mode == MultiplayerMode::AwaitingShutdown) {
        mode = MultiplayerMode::CleanUp;

        // The worker may still be finishing a callback or a receive/send pass.
        // Stop it before closing its handles or touching script-owned objects
        // and session queues. Cancel used to dismantle these underneath it.
        if (socket_thread.joinable()) {
            socket_thread.join();
        }
        // Connection IDs may be reused by the next attempt. Delayed packets
        // from the cancelled session must never be delivered to that attempt.
        net_sim_queue.clear();

        {  // Immediately disconnect all clients
            lock_guard<mutex> guard(online_session->connected_peers_lock);
            for (auto& it : online_session->connected_peers) {
                // We kill the connection on the socket directly, we no longer want to keep track of any connection changes
                // We can't call CloseConnectionImmediate here, as it modifies the array we are iterating over and uses the same lock
                net.CloseConnection(it.conn_id, ConnectionClosedReason::HOST_STOPPED_HOSTING);
            }
            online_session->connected_peers.clear();  // We shouldn't have to clear this, since we plan on getting rid of online_session shortyly
            StopListening();

            // Overgrowth Online: a connection still being made (the player
            // cancelled, or it never answered) is closed too; it went on forever
            if (has_pending_connection) {
                net.CloseConnection(pending_connection, ConnectionClosedReason::DISCONNECTED);
                has_pending_connection = false;
            }
        }

        // Also retire direct-IP greetings that never became gameplay peers.
        // The migration listener and handoff probes have their own lifetime.
        net.Dispose();

        // Clear up on the fly
        SceneGraph* graph = Engine::Instance()->GetSceneGraph();
        if (graph != nullptr) {
            vector<Object*> objects = graph->GetObjectsOfType(EntityType::_movement_object);

            for (auto it : objects) {
                if (it->created_on_the_fly) {
                    const ObjectID removed_id = it->GetID();
                    graph->map_editor->RemoveObject(it, graph, true);
                    DeRegisterHostClientIDTranslation(removed_id);
                }
            }
        }

        next_available_state_id = 1;
        next_free_peer_id = 1;

        host_started_level = false;
        loading = false;
        p2p_sockets_active = false;
        held_hits.clear();

#if ENABLE_STEAMWORKS
        if (Steamworks::Instance()->GetMatchmaking() != nullptr) {
            Steamworks::Instance()->GetMatchmaking()->LeaveAll();  // the lobby and the "Join Game" presence
        }
#endif

        // Make sure we get booted into the main menu, if we aren't there already.
        if (Engine::Instance()->current_engine_state_.type != EngineStateType::kEngineScriptableUIState) {
            Engine::Instance()->ScriptableUICallback("back_to_main_menu");
        }

        mode = MultiplayerMode::NoMultiplayer;

        delete online_session;
        online_session = nullptr;
    }
}

bool Online::IsLocalAvatar(const ObjectID avatar_id) const {
    if (online_session == nullptr) {
        // Everything is local when playing offline
        return true;
    }

    // Handed to a machine for a throw, choke or drag (Overgrowth Online)
    auto ov = owner_overrides.find(GetOriginalID(avatar_id));
    if (ov != owner_overrides.end()) {
        return ov->second.owner == online_session->local_player_id;
    }

    // Is this avatar controlled by a playerstate? If yes, is it us?
    for (const auto& it : online_session->player_states) {
        if (it.second.object_id == avatar_id) {
            return it.second.peer_id == LocalPeerID();
        }
    }

    // As a host, everything not convered in a playerstate is local
    // As a client, everything not controlled by us playerstate is remote
    return IsHosting();
}

void Online::TestSendMalformed(int mode) {
    if (online_session == nullptr) {
        return;
    }
    NetConnectionID conn;
    {
        lock_guard<mutex> guard(online_session->connected_peers_lock);
        if (online_session->connected_peers.empty()) {
            return;
        }
        conn = online_session->connected_peers[0].conn_id;
    }
    vector<char> raw, buf;
    if (mode == 0) {
        raw.assign(64, (char)0xAB);
    } else if (mode == 1) {
        vector<char> junk(40, 'x');
        size_t n = CompressData(buf, junk.data(), (uint32_t)junk.size());
        raw.assign(buf.begin(), buf.begin() + n);
    } else {
        binn* l = binn_list();
        binn_list_add_int8(l, (int8_t)PackageHeader::Type::MESSAGE_OBJECT);
        binn_list_add_int8(l, mode == 2 ? (int8_t)100 : (int8_t)-5);
        binn* o = binn_object();
        binn_list_add_object(l, o);
        binn_free(o);
        size_t n = CompressData(buf, binn_ptr(l), (uint32_t)binn_size(l));
        raw.assign(buf.begin(), buf.begin() + n);
        binn_free(l);
    }
    SendMessageToConnection(conn, raw.data(), (uint32_t)raw.size(), true, true);
}

bool Online::PeerMayChange(PeerID from, ObjectID id) const {
    if (!IsHosting() || online_session == nullptr || from == online_session->local_player_id) {
        return true;
    }
    if (build_session_ && IsBuilder(ApiPlayerID(from)) && !IsPlayerCharacter(id)) {
        // (a builder in a build session: anything but a player's character, or what another builder holds)
        return !ClaimedByOther((int)GetOriginalID(id), ApiPlayerID(from));
    }
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    Object* o = sg != nullptr ? sg->GetObjectFromID(id) : nullptr;
    if (o == nullptr) {
        return false;
    }
    if (o->GetType() == _item_object) {
        ObjectID holder = static_cast<ItemObject*>(o)->HeldByWhom();
        return holder != -1 && GetAvatarOwner(holder) == from;
    }
    return o->GetType() == _movement_object && GetAvatarOwner(id) == from;
}

// What only the host sends: the world, the session, the players' states
bool Online::HostOnlyMessage(OnlineMessageType type) const {
    static const OnlineMessageType kHostOnly[] = {
        message_handler.GetMessageType<OnlineMessages::TestMessage>(),
        message_handler.GetMessageType<OnlineMessages::SetObjectEnabledMessage>(),
        message_handler.GetMessageType<OnlineMessages::PCSSessionParametersMessage>(),
        message_handler.GetMessageType<OnlineMessages::PCSAssignPlayerID>(),
        message_handler.GetMessageType<OnlineMessages::PCSFileTransferMetadataMessage>(),
        message_handler.GetMessageType<OnlineMessages::SetPlayerState>(),
        message_handler.GetMessageType<OnlineMessages::RemovePlayerState>(),
        message_handler.GetMessageType<OnlineMessages::MorphTargetUpdate>(),
        message_handler.GetMessageType<OnlineMessages::ItemUpdate>(),
        message_handler.GetMessageType<OnlineMessages::EnvObjectUpdate>(),
        message_handler.GetMessageType<OnlineMessages::CutLine>(),
        message_handler.GetMessageType<OnlineMessages::AngelscriptData>(),
        message_handler.GetMessageType<OnlineMessages::HostSessionFlag>(),
        message_handler.GetMessageType<OnlineMessages::CampaignScale>(),
        message_handler.GetMessageType<OnlineMessages::TimedSlowMotion>(),
        message_handler.GetMessageType<OnlineMessages::CreateEntity>(),
        message_handler.GetMessageType<OnlineMessages::RemoveObject>(),
        message_handler.GetMessageType<OnlineMessages::BuildStateMessage>(),
        message_handler.GetMessageType<OnlineMessages::LevelFileChunk>(),
        message_handler.GetMessageType<OnlineMessages::ItemHit>(),
        message_handler.GetMessageType<OnlineMessages::ItemDrop>(),
    };
    for (OnlineMessageType t : kHostOnly) {
        if (t == type) {
            return true;
        }
    }
    return false;
}

bool Online::IsPlayerCharacter(ObjectID id) const {
    if (online_session == nullptr) {
        return false;
    }
    for (const auto& it : online_session->player_states) {
        if (it.second.object_id == id) {
            return true;
        }
    }
    return false;
}

PlayerID Online::GetAvatarOwner(const ObjectID avatar_id) const {
    auto ov = owner_overrides.find(GetOriginalID(avatar_id));
    if (ov != owner_overrides.end()) {
        return ov->second.owner;
    }

    if (online_session != nullptr) {
        for (const auto& it : online_session->player_states) {
            if (it.second.object_id == avatar_id) {
                return it.second.peer_id;
            }
        }
    }

    // Not a player's character: the host's (NPCs, free avatars)
    return IsHosting() && online_session != nullptr ? online_session->local_player_id : 0;
}

// Overgrowth Online: ownership streaming. Every machine captures the characters
// it simulates (30 Hz) and sends them: a client to the host; the host to every
// client, along with the players' characters it relays. The rate per receiver
// falls with the distance to that receiver's character; a record that did not
// change (a still character, a settled ragdoll) goes out once a second.
namespace {
const double kStreamCaptureMs = 1000.0 / 30.0;
const double kStreamHeartbeatMs = 1000.0;
const double kStreamSlackMs = 8.0;  // captures land on frames, not exactly on the grid
const size_t kStreamBundleBytes = 1000;  // about one packet: a loss costs a few characters
const int kStreamMorphRefresh = 30;  // captures between full morph sets (a lost change heals within a second)

// The host's snapshots, all receivers together: 1.2 Mbit/s (stress_8: 8
// players and 30 NPCs within 1.5 Mbit/s with everything else)
const double kSnapshotBudget = 150000.0;  // bytes a second

// How much a receiver wants a character, 0..1 (times 30 Hz)
double StreamPriority(float dist, bool in_view, bool engaged) {
    double w = dist < 5.0f ? 1.0 : dist < 12.0f ? 0.6 : dist < 25.0f ? 0.35 : dist < 50.0f ? 0.2 : 0.08;
    if (!in_view) {
        w *= 0.5;  // at most half: a rate jump on turning the camera re-times the playback (a snap)
    }
    if (engaged) {
        w = 1.0;  // fighting each other: full rate
    }
    return w;
}

int MorphStep(float v) {
    return (int)std::round(v * 50.0f);  // changes under 2 % wait for the next refresh
}
}  // namespace

void Online::StreamCharacters(SceneGraph* sg) {
    if (local_only_session_ || !host_started_level || online_session == nullptr) {
        stream_latest.clear();
        stream_sent.clear();
        stream_owned.clear();
        owner_overrides.clear();
        handed_back_ms.clear();
        return;
    }

    double now = OnlineClockMs();
    PlayerID me = online_session->local_player_id;

    // 1. Capture the characters we simulate
    if (now >= stream_next_capture_ms) {
        stream_next_capture_ms = std::max(stream_next_capture_ms + kStreamCaptureMs, now - kStreamCaptureMs);

        for (Object* o : sg->movement_objects_) {
            MovementObject* mo = static_cast<MovementObject*>(o);
            if (mo->network_proxy) {
                auto was = stream_owned.find(GetOriginalID(mo->GetID()));
                if (was != stream_owned.end()) {
                    was->second.has_last = false;  // someone else streams it now: ours starts fresh
                }
                continue;
            }

            CommonObjectID cid = GetOriginalID(mo->GetID());
            StreamOwned& owned = stream_owned[cid];
            bool all_morphs = owned.captures % kStreamMorphRefresh == 0;
            ++owned.captures;

            CharSnapshot::Frame frame;
            mo->CaptureNetworkPose(frame, true);
            frame.src_ms = (uint32_t)now;
            if (now < test_nan_stream_until_ms) {
                frame.position = vec3(std::numeric_limits<float>::quiet_NaN());  // (test bridge: a blow-up here)
            }

            // Morphs: only the ones that moved since we last sent them
            owned.sent_morphs.resize(frame.morphs.size() * 2, std::numeric_limits<int>::min());
            bool morphs_moved = all_morphs;
            for (size_t i = 0; i < frame.morphs.size() && !morphs_moved; ++i) {
                morphs_moved = MorphStep(frame.morphs[i].disp_weight) != owned.sent_morphs[i * 2] ||
                               MorphStep(frame.morphs[i].mod_weight) != owned.sent_morphs[i * 2 + 1];
            }

            // Only breathing since the last one sent: keep that one (the
            // morph refresh above still goes out about once a second)
            if (!morphs_moved && owned.has_last && CharSnapshot::Similar(frame, owned.last_sent)) {
                ++snapshot_idle_skips;
                owned.idle = true;
                continue;
            }
            frame.resumed = owned.idle;  // it stood still until now: receivers hold, not glide
            owned.idle = false;
            owned.last_sent = frame;
            owned.last_sent.morphs.clear();
            owned.has_last = true;

            size_t kept = 0;
            for (size_t i = 0; i < frame.morphs.size(); ++i) {
                int d = MorphStep(frame.morphs[i].disp_weight);
                int w = MorphStep(frame.morphs[i].mod_weight);
                if (all_morphs || d != owned.sent_morphs[i * 2] || w != owned.sent_morphs[i * 2 + 1]) {
                    owned.sent_morphs[i * 2] = d;
                    owned.sent_morphs[i * 2 + 1] = w;
                    frame.morphs[kept++] = frame.morphs[i];
                }
            }
            frame.morphs.resize(kept);
            frame.has_morphs = kept > 0;

            if (!CharSnapshot::SameVitals(frame.vitals, owned.last_vitals)) {
                owned.last_vitals = frame.vitals;
                ++owned.vitals_version;
            }

            StreamRecord& r = stream_latest[cid];
            r.bytes.clear();
            r.lite.clear();
            int positions = 0;
            CharSnapshot::Write(r.bytes, frame, &mo->rigged_object()->NetworkRig(), &positions,
                                IsHosting() && frame.vitals.valid ? &r.lite : nullptr);
            r.vitals_version = owned.vitals_version;
            r.target = frame.vitals.valid ? frame.vitals.target_id : -1;
            r.attacker = frame.vitals.valid ? frame.vitals.attacked_by : -1;
            snapshot_positions_sent += positions;
            snapshot_bones_captured += frame.bones.size();
            r.src_ms = frame.src_ms;
            r.hash = CharSnapshot::Hash(r.bytes.data() + CharSnapshot::kContentOffset, r.bytes.size() - CharSnapshot::kContentOffset);
            r.position = mo->position;
            r.owner = me;
            r.player = IsPlayerCharacter(mo->GetID());
        }
    }

    // 2. Send what each receiver is due: a client sends to the host only
    struct ViewInterest {
        vec3 pos;
        bool has_cam;
        vec3 cam_pos, cam_dir;
        CommonObjectID avatar;
    };
    struct Receiver {
        PeerID peer;
        NetConnectionID conn;
        bool has_pos;
        vec3 pos;
        bool has_cam;
        vec3 cam_pos;
        vec3 cam_dir;
        CommonObjectID avatar;
        std::vector<ViewInterest> views;
    };
    vector<Receiver> receivers;
    {
        lock_guard<mutex> guard(online_session->connected_peers_lock);
        for (const Peer& peer : online_session->connected_peers) {
            receivers.push_back({peer.peer_id, peer.conn_id, false, vec3(0.0f), false, vec3(0.0f), vec3(0.0f), -1});
        }
    }
    double budget = kSnapshotBudget / std::max<size_t>(1, receivers.size());  // bytes a second each
    std::unordered_set<CommonObjectID> players_in_stream;
    for (const auto& entry : online_session->player_states) {
        if (!entry.second.is_bot && entry.second.object_id >= 0)
            players_in_stream.insert(GetOriginalID(entry.second.object_id));
    }

    for (Receiver& rc : receivers) {
        if (IsHosting()) for (const auto& entry : online_session->player_states) {
            const PlayerState& player = entry.second;
            if (player.peer_id != rc.peer) continue;
            Object* object = sg->GetObjectFromID(player.object_id);
            if (object == nullptr || object->GetType() != _movement_object) continue;
            ViewInterest view;
            view.pos = static_cast<MovementObject*>(object)->position;
            view.cam_pos = view.pos;
            view.cam_dir = vec3(0.0f, 0.0f, 1.0f);
            view.avatar = GetOriginalID(player.object_id);
            Camera* camera = player.camera_id >= 0 ? ActiveCameras::GetCamera(player.camera_id) : nullptr;
            view.has_cam = camera != nullptr;
            if (camera) { view.cam_pos = camera->GetPos(); view.cam_dir = camera->GetFacing(); }
            rc.views.push_back(view);
        }

        std::vector<uint8_t> bundle;
        int records = 0;

        // What they'd like (30 Hz times the priority), and the scale that fits their share
        struct Want {
            CommonObjectID cid;
        };
        vector<Want> wants;
        std::vector<NetworkScheduling::Demand> demands;
        for (auto& it : stream_latest) {
            const StreamRecord& r = it.second;
            if (r.owner == rc.peer || r.bytes.empty()) {
                continue;  // their own character
            }
            float dist = rc.views.empty() ? 10.0f : 1e30f;
            double priority = rc.views.empty() ? 1.0 : 0.0;
            bool critical = !IsHosting();
            // One network connection watches all of its local cameras. A fight
            // next to P2 must retain the same stream priority as one next to P1.
            for (const auto& view : rc.views) {
                const float view_distance = distance(view.pos, r.position);
                dist = std::min(dist, view_distance);
                const vec3 direction = r.position - view.cam_pos;
                const bool visible = !view.has_cam || length_squared(direction) < 144.0f || dot(normalize(direction), view.cam_dir) > 0.0f;
                const auto observer = stream_latest.find(view.avatar);
                const bool engaged = r.target == view.avatar || r.attacker == view.avatar ||
                    (observer != stream_latest.end() && (observer->second.target == it.first || observer->second.attacker == it.first));
                critical = critical || engaged || (players_in_stream.count(it.first) != 0 && view_distance < 12.0f);
                priority = std::max(priority, StreamPriority(view_distance, visible, engaged));
            }
            // Players, and whoever fights one (a friend's fight is watched):
            // a few of them; full rate within 25 m, smooth however far (the
            // budget below still rules)
            bool fights_player = players_in_stream.count(r.target) != 0 ||
                                 players_in_stream.count(r.attacker) != 0;
            if (r.player || fights_player) {
                priority = std::max(priority, dist < 25.0f ? 1.0 : 0.5);
            }
            if (!IsHosting()) {
                priority = 1.0;  // to the host: its AI, its hit checks and every relay run on this stream
            }
            double rate = 30.0 * priority;
            wants.push_back({it.first});
            demands.push_back({rate, critical ? 20.0 : 1.0, (double)(r.lite.empty() ? r.bytes.size() : r.lite.size()), critical});
        }
        const auto rates = NetworkScheduling::Rates(demands, budget);

        for (size_t wi = 0; wi < wants.size(); ++wi) {
            const Want& want = wants[wi];
            if (rates[wi] <= 0.0) continue;
            const StreamRecord& r = stream_latest[want.cid];
            StreamSent& sent = stream_sent[std::make_pair(rc.peer, want.cid)];
            if (r.src_ms == sent.src_ms) {
                continue;
            }

            double interval = 1000.0 / std::min(30.0, rates[wi]);
            if (now - sent.sent_ms < interval - kStreamSlackMs) {
                continue;
            }
            if (r.hash == sent.hash && now - sent.sent_ms < kStreamHeartbeatMs) {
                continue;
            }

            // Vitals when they changed for them (and twice more), and once a second
            bool vitals = r.lite.empty();
            if (!vitals) {
                if (sent.vitals_version != r.vitals_version) {
                    sent.vitals_version = r.vitals_version;
                    sent.vitals_repeats = 3;
                }
                if (sent.vitals_repeats > 0 || now - sent.vitals_ms > 1000.0) {
                    vitals = true;
                    sent.vitals_repeats = std::max(0, sent.vitals_repeats - 1);
                    sent.vitals_ms = now;
                }
            }
            const std::vector<uint8_t>& bytes = vitals ? r.bytes : r.lite;

            if (!bundle.empty() && bundle.size() + bytes.size() > kStreamBundleBytes) {
                snapshot_bytes_out += bundle.size();
                snapshot_records_out += records;
                SendTo<OnlineMessages::CharacterSnapshots>(rc.conn, bundle);
                bundle.clear();
                records = 0;
            }

            bundle.insert(bundle.end(), bytes.begin(), bytes.end());
            ++records;
            sent.src_ms = r.src_ms;
            sent.hash = r.hash;
            sent.sent_ms = now;
        }

        if (!bundle.empty()) {
            snapshot_bytes_out += bundle.size();
            snapshot_records_out += records;
            SendTo<OnlineMessages::CharacterSnapshots>(rc.conn, bundle);
        }
    }
}

void Online::ReceiveSnapshots(PeerID from, const uint8_t* data, size_t size) {
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    if (sg == nullptr || !host_started_level) {
        return;
    }

    double now = OnlineClockMs();
    size_t offset = 0;
    CharSnapshot::Frame frame;

    while (offset < size) {
        size_t begin = offset;
        if (!CharSnapshot::Read(data, size, offset, frame)) {
            LOGW << "Malformed character snapshot from peer " << (int)from << std::endl;
            return;
        }

        ObjectID id = GetObjectID(frame.id);
        Object* o = sg->GetObjectFromID(id);
        if (o == nullptr || o->GetType() != _movement_object || IsLocalAvatar(id)) {
            continue;  // gone, or ours: we simulate it
        }
        if (IsHosting() && GetAvatarOwner(id) != from) {
            continue;  // only a character's owner streams it
        }

        MovementObject* mo = static_cast<MovementObject*>(o);
        auto relay = [&]() {  // the host passes a player's record on to the others
            StreamRecord& r = stream_latest[frame.id];
            r.bytes.assign(data + begin, data + offset);
            r.src_ms = frame.src_ms;
            r.hash = CharSnapshot::Hash(r.bytes.data() + CharSnapshot::kContentOffset, r.bytes.size() - CharSnapshot::kContentOffset);
            r.position = frame.position;
            r.owner = from;
            r.player = IsPlayerCharacter(id);
            r.lite.clear();
            if (frame.vitals.valid) {
                r.target = frame.vitals.target_id;
                r.attacker = frame.vitals.attacked_by;
            }
        };

        // A pose of another body than this copy has: a species switch whose
        // message hasn't come yet, or the old body's poses still on the way.
        // Shown on this rig its bones (and morphs, by index) land on the wrong
        // parts; hold the last pose instead. The host still passes it on.
        uint32_t here = mo->rigged_object()->network_skeleton_id;
        if (frame.skeleton != 0 && here != 0 && frame.skeleton != here) {
            if (snapshot_other_skeleton++ % 100 == 0) {
                LOGW << "Overgrowth Online: a record of character " << id << " for another skeleton than it has here, not shown" << std::endl;
            }
            if (IsHosting() && CharSnapshot::Finite(frame)) {
                relay();
            }
            continue;
        }

        if (!CharSnapshot::Resolve(frame, mo->rigged_object()->NetworkRig())) {
            continue;  // a different skeleton here: nothing sensible to show
        }
        if (!CharSnapshot::Finite(frame)) {
            if (snapshot_non_finite++ % 100 == 0) {
                LOGW << "Overgrowth Online: a non-finite record of character " << id << " from peer " << (int)from << " dropped" << std::endl;
            }
            continue;  // its owner's physics blew up: hold the last good pose here
        }
        mo->net_buffer.Push(frame, now);

        // Who holds what, as soon as it arrives (a throw or drop can't wait for the playback delay)
        if (frame.vitals.valid && frame.src_ms >= mo->net_slots_src_ms && mo->network_proxy && mo->NetworkVitalsSupported()) {
            mo->net_slots_src_ms = frame.src_ms;
            mo->ReconcileNetworkItems(frame.vitals);
            // Disabled campaign opponents have no Update/playback tick. Their
            // owner's revive must still reach the scripts before the host can
            // confirm placement and enable the next encounter's deployment.
            if (!mo->enabled_) {
                // Start playback at the confirmed placement, rather than
                // replaying a buffered corpse after the character is enabled.
                mo->net_buffer.Clear();
                mo->net_buffer.Push(frame, now);
                mo->ApplyNetworkPose(frame);
                mo->ApplyNetworkVitals(frame.vitals);
            }
        }
        ++snapshot_records_in;

        if (frame.has_morphs) {
            RiggedObject* rig = mo->rigged_object();
            for (const CharSnapshot::Morph& morph : frame.morphs) {
                if (morph.index < rig->morph_targets.size()) {
                    const std::string& name = rig->morph_targets[morph.index].name;
                    MorphTargetStateStorage& m = rig->incoming_network_morphs[name];
                    m.name = name;
                    m.disp_weight = morph.disp_weight;
                    m.mod_weight = morph.mod_weight;
                    m.dirty = false;
                }
            }
        }

        if (IsHosting()) {  // relay to the other players
            relay();
        }
    }
}

// Overgrowth Online, Phase 4: a message about a character goes to the machine
// that runs it. A client sends to the host; the host forwards what it doesn't
// run to that player's connection. (Inside message handling the peers lock
// is already held.)
void Online::SendToOwnerOf(ObjectID id, const OnlineMessageRef& ref, bool peers_locked) {
    if (!IsActive() || online_session == nullptr) {
        return;
    }

    if (IsClient()) {
        Send(ref);
        return;
    }

    PlayerID owner = GetAvatarOwner(id);
    if (owner == online_session->local_player_id) {
        return;  // ours: the caller handles it here
    }

    NetConnectionID conn = 0;
    bool found = false;
    {
        std::unique_lock<mutex> guard(online_session->connected_peers_lock, std::defer_lock);
        if (!peers_locked) {
            guard.lock();
        }
        for (const Peer& peer : online_session->connected_peers) {
            if (peer.peer_id == owner) {
                conn = peer.conn_id;
                found = true;
            }
        }
    }

    if (found) {
        SendTo(conn, ref);
    }
}

// Host, inside message handling (peers lock held): pass a client's message on
// to every other client
// ---- Overgrowth Online: building a level together (edit_sync.h) -------------------------------

bool Online::IsBuilder(int player) const {
    if (!IsActive()) {
        return false;
    }
    return player == 0 || std::find(builders_.begin(), builders_.end(), player) != builders_.end();
}

bool Online::MayUseEditor() const {
    if (!IsActive() || IsHosting()) {
        return true;
    }
    return build_session_ && IsBuilder(OwnApiPlayerID());
}

// A build session: builders may use the editor; the game runs on (realtime). Its end closes the
// guests' editors (Engine: MayUseEditor)
void Online::SetBuildSession(bool on) {
    if (!IsHosting() || on == build_session_) {
        return;
    }
    build_session_ = on;
    build_state_dirty_ = true;
    if (!on) {
        FlushEditTallies(true);
        SetTimeFrozen(false);
    }
    LOGI << "Overgrowth Online editing: building " << (on ? "allowed" : "off") << " in this session" << std::endl;
}

// Freeze time: the session paused for everyone (builders' editors work on)
void Online::SetTimeFrozen(bool on) {
    if (!IsHosting()) return;
    menu_pausers_.clear();
    if (on == time_frozen_) {
        return;
    }
    time_frozen_ = on;
    build_state_dirty_ = true;
    Engine::Instance()->CommitPause();
    LOGI << "Overgrowth Online editing: time " << (on ? "frozen" : "runs again") << std::endl;
}

void Online::ReleaseMenuPause(PlayerID player) {
    if (menu_pausers_.erase(player) && menu_pausers_.empty()) SetTimeFrozen(false);
}

void Online::RestartLevel(SceneGraph* sg) {
    if (!IsHosting() || sg == nullptr || sg->level == nullptr) {
        return;
    }
    FlushEditTallies(true);
    MaybeRebuildNavMesh(sg);  // (before the reset: the AI starts on the new paths)
    rebaseline_at_ms_ = OnlineClockMs() + 1000.0;
    sg->level->Message("reset");  // (to the guests too: the host's level messages go to everyone)
    LOGI << "Overgrowth Online editing: the level restarted" << std::endl;
}

bool Online::NavMeshOutOfDate(SceneGraph* sg) const {
    if (sg == nullptr || sg->level == nullptr || (sg->GetNavMesh() == nullptr && !sg->level->nav_mesh_parameters_.generate)) {
        return false;
    }
    return edit_sync.batches_sent + edit_sync.batches_applied != nav_mark_;
}

// F1 in a session: the editor opens or closes here only (the game runs on). A guest's refused F1
// says why
void Online::EditorKeyPressed(bool open, bool done) {
    if (!IsActive() || IsHosting() || !open || done) {
        return;
    }
    std::string host = ApiPlayerName(0);
    host = host.empty() ? std::string("the host") : host;
    Hint(!build_session_ ? std::string("Building is off in this session (") + host + " turns it on)"
                         : "You can't build: " + host + " decides who builds");
}

void Online::Hint(const std::string& text) {
    if (OnlineClockMs() - last_hint_ms_ < 1500.0) {
        return;
    }
    last_hint_ms_ = OnlineClockMs();
    AddLocalChatMessage(text);
}

std::string Online::SessionBanner() const {
    if (!IsActive() || !build_session_) {
        return "";
    }
    const char* kSep = "     |     ";
    std::string host = ApiPlayerName(0);
    host = host.empty() ? std::string("the host") : host;
    bool editor_open = Engine::Instance()->current_engine_state_.type == kEngineEditorLevelState;
    std::string editor = editor_open ? "F1: close the editor" : "F1: open the editor";
    if (IsHosting()) {
        int guests = 0;
        for (int player : builders_) {
            guests += player > 0 ? 1 : 0;
        }
        std::string who = guests == 0 ? std::string("only you build") : guests == 1 ? std::string("1 guest builds") : std::to_string(guests) + " guests build";
        return std::string("BUILD SESSION") + kSep + editor + kSep + "Ctrl+S: save" + kSep + (time_frozen_ ? "TIME FROZEN" : "time runs") + kSep + who;
    }
    std::string time = time_frozen_ ? "TIME FROZEN by " + host : std::string("time runs");
    if (!IsBuilder(OwnApiPlayerID())) {
        return "BUILD SESSION with " + host + kSep + host + " decides who builds" + kSep + time;
    }
    return "BUILD SESSION with " + host + kSep + editor + kSep + "Ctrl+S: ask " + host + " to save" + kSep + time;
}

void Online::SetBuilder(int player, bool on) {
    if (!IsHosting() || player <= 0) {
        return;
    }
    auto found = std::find(builders_.begin(), builders_.end(), player);
    if (on && found == builders_.end()) {
        builders_.push_back(player);
    } else if (!on && found != builders_.end()) {
        builders_.erase(found);
    } else {
        return;
    }
    build_state_dirty_ = true;
    LOGI << "Overgrowth Online editing: player " << player << (on ? " may build" : " may not build") << std::endl;
}

void Online::ReceiveBuildState(bool building, const std::vector<int>& builders, int saved_ago, int autosaved_ago, int unsaved, bool frozen) {
    int me = OwnApiPlayerID();
    bool builder = std::find(builders.begin(), builders.end(), me) != builders.end();
    bool session_changed = building != build_session_;
    builders_ = builders;
    build_session_ = building;
    if (!build_state_seen_ && building) {
        std::string host = ApiPlayerName(0);
        host = host.empty() ? std::string("the host") : host;
        AddLocalChatMessage("You joined " + host + "'s build session: " +
                            (builder ? std::string("F1 opens the editor; the game runs on while anyone builds") : host + " decides who builds"));
    }
    build_state_seen_ = true;
    guest_saved_ago_ = saved_ago;
    guest_autosaved_ago_ = autosaved_ago;
    guest_unsaved_ = unsaved;
    guest_save_state_ms_ = OnlineClockMs();
    if (frozen != time_frozen_) {
        time_frozen_ = frozen;
        Engine::Instance()->CommitPause();
        LOGI << "Overgrowth Online editing: the host " << (frozen ? "froze time" : "let time run again") << std::endl;
    }
    if (session_changed) {
        LOGI << "Overgrowth Online editing: the host " << (building ? "allows building" : "turned building off") << std::endl;
    }
}

void Online::SendEditBatch(int origin, const std::string& blob, int to) {
    if (!IsActive() || blob.empty()) {
        return;
    }
    if (IsClient() || to == -1) {
        Send<OnlineMessages::EditBatch>(origin, blob);
        return;
    }
    OnlineMessageRef ref = message_handler.Create<OnlineMessages::EditBatch>(origin, blob);
    lock_guard<mutex> guard(online_session->connected_peers_lock);
    for (const Peer& peer : online_session->connected_peers) {
        if ((int)peer.peer_id == to) {
            SendTo(peer.conn_id, ref);
        }
    }
}

void Online::LinkEditedObject(CommonObjectID host, ObjectID local) {
    auto common = to_common_id.find(local);
    if (common != to_common_id.end() && common->second != host) {
        auto object = to_object_id.find(common->second);
        if (object != to_object_id.end() && object->second == local) {
            to_object_id.erase(object);
        }
    }
    auto object = to_object_id.find(host);
    if (object != to_object_id.end() && object->second != local) {
        auto stale = to_common_id.find(object->second);
        if (stale != to_common_id.end() && stale->second == host) {
            to_common_id.erase(stale);
        }
    }
    to_object_id[host] = local;
    to_common_id[local] = host;
}

void Online::UnlinkEditedObject(ObjectID local) {
    auto common = to_common_id.find(local);
    if (common != to_common_id.end()) {
        auto object = to_object_id.find(common->second);
        if (object != to_object_id.end() && object->second == local) {
            to_object_id.erase(object);
        }
        to_common_id.erase(common);
    }
}

void Online::ReceivePresence(int player, const vec3& camera, bool editing, const std::vector<int>& selection) {
    Presence& p = presence_[player];
    p.camera = camera;
    p.editing = editing;
    p.selection = editing ? selection : std::vector<int>();
    p.ms = OnlineClockMs();
    if (!IsHosting()) {
        return;
    }
    // Claims: what it selected is its own unless someone selecting it already has it; what it let
    // go of is free
    for (auto it = claims_.begin(); it != claims_.end();) {
        bool still = it->second != player || std::find(p.selection.begin(), p.selection.end(), it->first) != p.selection.end();
        it = still ? std::next(it) : claims_.erase(it);
    }
    for (int id : p.selection) {
        auto claim = claims_.find(id);
        if (claim == claims_.end() || !ClaimedByOther(id, player)) {
            claims_[id] = player;
        }
    }
}

bool Online::ClaimedByOther(int shared_id, int player) const {
    auto claim = claims_.find(shared_id);
    if (claim == claims_.end() || claim->second == player) {
        return false;
    }
    auto p = presence_.find(claim->second);
    return p != presence_.end() && p->second.editing && OnlineClockMs() - p->second.ms < 3000.0 &&
           std::find(p->second.selection.begin(), p->second.selection.end(), shared_id) != p->second.selection.end();
}

namespace {
vec4 BuilderColor(int player) {
    static const vec4 colors[] = {vec4(1.0f, 0.75f, 0.2f, 1.0f), vec4(0.3f, 0.8f, 1.0f, 1.0f), vec4(0.5f, 1.0f, 0.4f, 1.0f),
                                  vec4(1.0f, 0.45f, 0.8f, 1.0f), vec4(0.75f, 0.55f, 1.0f, 1.0f), vec4(1.0f, 0.5f, 0.35f, 1.0f)};
    return colors[(player < 0 ? 0 : player) % 6];
}

void DrawObjectBox(Object* obj, const vec4& color) {
    mat4 transform = obj->GetTransform();
    const Box& box = obj->box_;
    vec3 corners[8];
    for (int i = 0; i < 8; ++i) {
        vec3 local((i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.5f : -0.5f, (i & 4) ? 0.5f : -0.5f);
        local = box.center + vec3(local[0] * box.dims[0], local[1] * box.dims[1], local[2] * box.dims[2]);
        corners[i] = transform * local;
    }
    static const int edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (const auto& e : edges) {
        DebugDraw::Instance()->AddLine(corners[e[0]], corners[e[1]], color, _delete_on_update);
    }
}
}  // namespace

void Online::UpdateEditing(SceneGraph* sg) {
    if (!IsActive() || sg == nullptr) {
        menu_pausers_.clear();
        if (time_frozen_) {
            time_frozen_ = false;
            Engine::Instance()->CommitPause();
        }
        builders_.clear();
        edit_caught_up_.clear();
        editor_was_open_ = false;
        everyone_builds = false;
        build_session_ = false;
        build_state_seen_ = false;
        auto_builders_.clear();
        received_levels_.clear();
        incoming_parts_.clear();
        return;
    }
    edit_sync.ApplyQueued(sg);

    // Reflection captures see the level as it was: re-rendered on every machine once the edits
    // pause (1.5 s), like a newly placed capture is
    {
        int mark = edit_sync.batches_sent + edit_sync.batches_applied;
        if (mark != refl_mark_) {
            refl_mark_ = mark;
            refl_edit_ms_ = OnlineClockMs();
            refl_pending_ = true;
        }
        if (refl_pending_ && OnlineClockMs() - refl_edit_ms_ > 1500.0) {
            refl_pending_ = false;
            int count = 0;
            for (Object* obj : sg->objects_) {
                if (obj->GetType() == _reflection_capture_object) {
                    static_cast<ReflectionCaptureObject*>(obj)->dirty = true;
                    ++count;
                }
            }
            ++refl_refreshes;
            refl_last_count = count;
            if (count > 0) {
                LOGI << "Overgrowth Online editing: " << count << " reflection capture(s) to re-render" << std::endl;
            }
        }
    }

    // Build mode switched a second ago (the level reset since): that's the baseline
    if (rebaseline_at_ms_ >= 0.0 && OnlineClockMs() >= rebaseline_at_ms_) {
        rebaseline_at_ms_ = -1.0;
        edit_sync.Rebaseline(sg);
    }

    // The editor here: opened, it starts from what's there; open, a scan a second (what the
    // editor changed without an undo save)
    bool editor_open = Engine::Instance()->current_engine_state_.type == kEngineEditorLevelState;
    if (editor_open && !editor_was_open_) {
        edit_sync.Rebaseline(sg);
    }
    editor_was_open_ = editor_open;
    // (not mid-operation: a drag goes once, when it ends, as one step to undo; and an operation
    // just done is scanned as one, with its history save: a character placed counted as the
    // game's (known, never sent) when this scan fell between the placing and that save)
    bool mid_operation = sg->map_editor != nullptr && (sg->map_editor->HistorySavePending() ||
                                                       (sg->map_editor->state_ != MapEditor::kIdle && sg->map_editor->state_ != MapEditor::kInGame));
    if (editor_open && !mid_operation && OnlineClockMs() - last_edit_scan_ms_ > 1000.0) {
        last_edit_scan_ms_ = OnlineClockMs();
        edit_sync.Scan(sg, false);  // (between editor operations: see EditSync::Scan)
    }

    // Our presence while building: where we look from and what we hold, five times a second; once
    // more when we leave the editor
    bool editing = editor_open && MayUseEditor();
    if ((editing && OnlineClockMs() - last_presence_ms_ > 200.0) || (!editing && presence_sent_editing_)) {
        last_presence_ms_ = OnlineClockMs();
        presence_sent_editing_ = editing;
        std::vector<int> selection;
        if (editing) {
            for (Object* obj : sg->objects_) {
                if (obj->Selected() && !obj->parent) {
                    selection.push_back((int)GetOriginalID(obj->GetID()));
                }
            }
        }
        vec3 camera = ActiveCameras::Get() ? ActiveCameras::Get()->GetPos() : vec3(0.0f);
        int me = OwnApiPlayerID();
        if (IsHosting()) {
            ReceivePresence(me, camera, editing, selection);
        }
        Send<OnlineMessages::BuilderPresence>(me, camera, editing, selection);
    }

    // The others' presence, drawn while we edit: a marker with the name where each looks from, and
    // what each holds outlined in its colour
    if (editor_open) {
        for (const auto& entry : presence_) {
            const Presence& p = entry.second;
            if (entry.first == OwnApiPlayerID() || !p.editing || OnlineClockMs() - p.ms > 3000.0) {
                continue;
            }
            vec4 color = BuilderColor(entry.first);
            DebugDraw::Instance()->AddWireSphere(p.camera, 0.35f, color, _delete_on_update);
            std::string name = ApiPlayerName(entry.first);
            DebugDraw::Instance()->AddText(p.camera + vec3(0.0f, 0.6f, 0.0f), name.empty() ? "Builder" : name, 1.0f, _delete_on_update, _DD_NO_FLAG, color);
            for (int shared : p.selection) {
                int local = (int)GetObjectID(shared);
                if (sg->DoesObjectWithIdExist(local)) {
                    DrawObjectBox(sg->GetObjectFromID(local), color);
                }
            }
        }
    }

    if (IsHosting()) {
        // A build session: no "Press any key to continue" after a level loads (the level isn't drawn
        // behind it, and the editor opened over it showed only black); guests still loading come in
        // as late joiners do
        if ((build_on_load_ || build_session_) && sg->level != nullptr && !loading && !host_started_level) {
            SessionStarted(true);
            Engine::Instance()->waiting_for_input_ = false;
            LOGI << "Overgrowth Online editing: the session starts without the key press (building)" << std::endl;
        }
        // Build a level: the hosted level is here; a build session, the host's editor open, joiners
        // may build; the game runs
        if (build_on_load_ && sg->level != nullptr) {
            build_on_load_ = false;
            everyone_builds = true;
            SetBuildSession(true);
            Engine::Instance()->SetEditorOpen(true);
            LOGI << "Overgrowth Online editing: building " << level_name << std::endl;
        }
        if (everyone_builds) {
            for (int player : ApiPlayerIDs()) {
                if (player > 0 && auto_builders_.insert(player).second) {
                    SetBuilder(player, true);
                    std::string who = ApiPlayerName(player);
                    AddLocalChatMessage((who.empty() ? std::string("A player") : who) + " joined and can build");
                }
            }
        }
        if (build_state_dirty_ || OnlineClockMs() - last_build_state_ms_ > 2000.0) {
            build_state_dirty_ = false;
            last_build_state_ms_ = OnlineClockMs();
            Send<OnlineMessages::BuildStateMessage>(build_session_, builders_, SavedAgo(), AutosavedAgo(), UnsavedCount(), time_frozen_);
        }
        FlushEditTallies(false);

        // A builder asked to save: at once when builders may and no dialog is needed; otherwise
        // the host is asked (the prompt in the editor's Multiplayer window, a chat line here)
        if (save_request_from_ >= 0) {
            if (!IsBuilder(save_request_from_)) {
                save_request_from_ = -1;
            } else if (builders_may_save && !LevelLoader::SaveNeedsDialog(*sg)) {
                AnswerSaveRequest(true);
            } else if (!save_request_told_) {
                save_request_told_ = true;
                std::string who = ApiPlayerName(save_request_from_);
                AddLocalChatMessage((who.empty() ? std::string("A builder") : who) + " asks you to save the level");
            }
        }
        // An autosave while building, every five minutes when something changed: to the write
        // folder (Data/Levels/autosave/<level>_autosave.xml), never over the level's file
        int mark = edit_sync.batches_sent + edit_sync.batches_applied;
        if (build_session_ && mark != autosave_mark_ && OnlineClockMs() - last_autosave_ms_ > 300000.0) {
            last_autosave_ms_ = OnlineClockMs();
            autosaved_ms_ = OnlineClockMs();
            build_state_dirty_ = true;
            autosave_mark_ = mark;
            std::string name = sg->level_name_.empty() ? std::string("level") : sg->level_name_;
            std::string path = GetWritePath(CoreGameModID) + "Data/Levels/autosave/" + name + "_autosave.xml";
            LevelLoader::SaveLevelCopy(*sg, path);
            LOGI << "Overgrowth Online editing: autosaved to " << path << std::endl;
        }

        // A guest who loaded the level file: the edits since it was loaded or saved
        lock_guard<mutex> guard(online_session->connected_peers_lock);
        std::set<PeerID> present;
        for (const Peer& peer : online_session->connected_peers) {
            present.insert(peer.peer_id);
            if (edit_caught_up_.count(peer.peer_id) == 0 &&
                online_session->client_connection_manager.IsClientLoaded(peer.peer_id) &&
                online_session->client_connection_manager.HasClientGottenPersistentQueue(peer.peer_id)) {
                edit_caught_up_.insert(peer.peer_id);
                std::string blob = edit_sync.CatchUpBlob(sg);
                if (!blob.empty()) {
                    SendTo(peer.conn_id, message_handler.Create<OnlineMessages::EditBatch>(-1, blob));
                    LOGI << "Overgrowth Online editing: player " << (int)peer.peer_id << " gets " << edit_sync.edited_count() << " edit(s)" << std::endl;
                }
            }
        }
        for (auto it = edit_caught_up_.begin(); it != edit_caught_up_.end();) {
            it = present.count(*it) ? std::next(it) : edit_caught_up_.erase(it);
        }
    }
}

// ---- Building together: saving, chat lines, the navmesh, reflection captures ------------------

void Online::NoteLevelLoaded(SceneGraph* sg) {
    saved_ms_ = autosaved_ms_ = -1.0;
    guest_saved_ago_ = guest_autosaved_ago_ = -1;
    guest_unsaved_ = 0;
    edit_tallies_.clear();
    int mark = edit_sync.batches_sent + edit_sync.batches_applied;
    refl_mark_ = nav_mark_ = autosave_mark_ = mark;
    refl_pending_ = nav_current_unsaved_ = false;
    save_request_from_ = -1;
    rebaseline_at_ms_ = -1.0;
    build_state_dirty_ = true;
}

void Online::NoteHostSaved(SceneGraph* sg) {
    if (!IsActive() || !IsHosting()) {
        return;
    }
    saved_ms_ = OnlineClockMs();
    build_state_dirty_ = true;
    // A guest joining from now on loads the file as saved (the edits since come with it); saved
    // somewhere new, that's the level's name from now on
    if (sg != nullptr && sg->level_path_.isValid() && sg->level_path_.GetOriginalPathStr() != level_name) {
        level_name = sg->level_path_.GetOriginalPathStr();
        campaign_id = CampaignForLevel(*this, level_name);
        LOGI << "Overgrowth Online editing: joiners now load " << level_name << std::endl;
    }
    if (nav_current_unsaved_ && sg != nullptr && sg->GetNavMesh() != nullptr) {
        sg->SaveNavMesh();  // (rebuilt after the edits: it belongs with the file now)
        nav_current_unsaved_ = false;
    }
    std::string me = ApiPlayerName(OwnApiPlayerID());
    SendRawChatMessage((me.empty() ? std::string("The host") : me) + " saved the level");
}

int Online::SavedAgo() const {
    if (IsHosting()) {
        return saved_ms_ < 0.0 ? -1 : (int)((OnlineClockMs() - saved_ms_) / 1000.0);
    }
    return guest_saved_ago_ < 0 ? -1 : guest_saved_ago_ + (int)((OnlineClockMs() - guest_save_state_ms_) / 1000.0);
}

int Online::AutosavedAgo() const {
    if (IsHosting()) {
        return autosaved_ms_ < 0.0 ? -1 : (int)((OnlineClockMs() - autosaved_ms_) / 1000.0);
    }
    return guest_autosaved_ago_ < 0 ? -1 : guest_autosaved_ago_ + (int)((OnlineClockMs() - guest_save_state_ms_) / 1000.0);
}

int Online::UnsavedCount() const {
    return IsHosting() ? edit_sync.unsaved_count() : guest_unsaved_;
}

static std::string AgoText(int seconds) {
    if (seconds < 60) {
        return "just now";
    }
    if (seconds < 3600) {
        return std::to_string(seconds / 60) + " min ago";
    }
    return std::to_string(seconds / 3600) + " h " + std::to_string(seconds / 60 % 60) + " min ago";
}

std::string Online::SaveStateText() const {
    if (!IsActive()) {
        return std::string();
    }
    int saved = SavedAgo(), autosaved = AutosavedAgo(), unsaved = UnsavedCount();
    std::string text = saved < 0 ? "Not saved since the level loaded" : "Saved " + AgoText(saved);
    if (unsaved > 0) {
        text += ", " + std::to_string(unsaved) + (unsaved == 1 ? " unsaved change" : " unsaved changes");
    } else if (saved >= 0) {
        text += ", no changes since";
    }
    if (autosaved >= 0) {
        text += " (autosaved " + AgoText(autosaved) + ")";
    }
    return text;
}

void Online::TallyEdits(int player, const std::vector<EditSync::Entry>& entries) {
    if (!IsHosting() || entries.empty()) {
        return;
    }
    EditTally& t = edit_tallies_[player];
    if (t.first_ms <= 0.0) {
        t.first_ms = OnlineClockMs();
    }
    t.last_ms = OnlineClockMs();
    for (const EditSync::Entry& e : entries) {
        switch (e.kind) {
            case EditSync::kNew:
            case EditSync::kRestore:
                t.placed.insert(e.id);
                t.removed.erase(e.id);
                break;
            case EditSync::kChanged:
                if (!t.placed.count(e.id)) {
                    t.changed.insert(e.id);
                }
                break;
            case EditSync::kRemoved:
                t.changed.erase(e.id);
                if (!t.placed.erase(e.id)) {
                    t.removed.insert(e.id);  // (placed and gone again: neither)
                }
                break;
            case EditSync::kSky:
                t.sky = true;
                break;
            case EditSync::kLevelParams:
                t.params = true;
                break;
        }
    }
}

// The chat line once a player's edits pause (3 s), or every 15 s while it keeps editing
void Online::FlushEditTallies(bool all) {
    for (auto it = edit_tallies_.begin(); it != edit_tallies_.end();) {
        const EditTally& t = it->second;
        if (!all && OnlineClockMs() - t.last_ms < 3000.0 && OnlineClockMs() - t.first_ms < 15000.0) {
            ++it;
            continue;
        }
        auto objects = [](const char* verb, size_t n) {
            return std::string(verb) + " " + std::to_string(n) + (n == 1 ? " object" : " objects");
        };
        std::vector<std::string> parts;
        if (!t.placed.empty()) parts.push_back(objects("placed", t.placed.size()));
        if (!t.changed.empty()) parts.push_back(objects("changed", t.changed.size()));
        if (!t.removed.empty()) parts.push_back(objects("removed", t.removed.size()));
        if (t.sky) parts.push_back("changed the sky");
        if (t.params) parts.push_back("changed the level settings");
        if (!parts.empty() && edit_chat && IsActive()) {
            std::string who = ApiPlayerName(it->first);
            std::string line = who.empty() ? std::string("A builder") : who;
            for (size_t i = 0; i < parts.size(); ++i) {
                line += (i == 0 ? " " : (i + 1 == parts.size() ? " and " : ", ")) + parts[i];
            }
            SendRawChatMessage(line);
        }
        it = edit_tallies_.erase(it);
    }
}

void Online::TellPlayer(int player, const std::string& text) {
    if (!IsActive() || text.empty()) {
        return;
    }
    const PeerID recipient = ApiPlayerPeer(player);
    if (recipient != 0 && recipient == LocalPeerID()) {
        AddLocalChatMessage(text);
        return;
    }
    if (!IsHosting()) {
        return;
    }
    OnlineMessageRef ref = message_handler.Create<OnlineMessages::ChatEntryMessage>(text);
    lock_guard<mutex> guard(online_session->connected_peers_lock);
    for (const Peer& peer : online_session->connected_peers) {
        if (peer.peer_id == recipient) {
            SendTo(peer.conn_id, ref);
        }
    }
}

int Online::ClaimHolder(int shared_id) const {
    auto found = claims_.find(shared_id);
    return found == claims_.end() ? -1 : found->second;
}

void Online::RequestSave() {
    if (!IsClient()) {
        return;
    }
    if (OnlineClockMs() - last_save_request_ms_ < 3000.0) {
        return;  // (Ctrl+S held, or pressed again: one request)
    }
    last_save_request_ms_ = OnlineClockMs();
    Send<OnlineMessages::BuildRequest>(1);
    AddLocalChatMessage("Asked the host to save the level");
}

void Online::ReceiveBuildRequest(int player, int what) {
    if (what == 1 && IsBuilder(player) && player != 0) {
        if (save_request_from_ != player) {
            save_request_told_ = false;
        }
        save_request_from_ = player;
    }
}

void Online::AnswerSaveRequest(bool save) {
    int player = save_request_from_;
    save_request_from_ = -1;
    if (player < 0) {
        return;
    }
    if (save) {
        SceneGraph* sg = Engine::Instance()->GetSceneGraph();
        if (sg != nullptr && sg->map_editor != nullptr) {
            sg->map_editor->SaveLevel(LevelLoader::kSaveInPlace);  // (everyone is told it's saved)
        }
    } else {
        TellPlayer(player, "The host didn't save the level now");
    }
}

// Going to Play: the AI walks the navmesh, and only the host runs the AI. Rebuilt when anything
// changed since it was built, for levels that have one (or make one when loading)
void Online::MaybeRebuildNavMesh(SceneGraph* sg) {
    int mark = edit_sync.batches_sent + edit_sync.batches_applied;
    if (sg == nullptr || sg->level == nullptr || mark == nav_mark_) {
        return;
    }
    if (sg->GetNavMesh() == nullptr && !sg->level->nav_mesh_parameters_.generate) {
        return;  // (a level without AI)
    }
    if (sg->map_editor != nullptr && sg->map_editor->GetTerrainPreviewMode()) {
        return;  // (CreateNavMesh refuses with a dialog then)
    }
    nav_mark_ = mark;
    double start = OnlineClockMs();
    sg->CreateNavMesh();
    nav_build_ms = OnlineClockMs() - start;
    ++nav_builds;
    nav_current_unsaved_ = true;
    LOGI << "Overgrowth Online editing: navmesh rebuilt for Play in " << (int)nav_build_ms << " ms" << std::endl;
}

// ---- Level files from the host ----------------------------------------------------------------

static const size_t kLevelFileMaxBytes = 64u << 20;  // (as written; the biggest stock level is ~3 MB)
static const size_t kLevelChunkBytes = 256u << 10;

void Online::SendLevelFile(NetConnectionID conn, const std::string& level) {
    if (!IsHosting() || level.empty()) {
        return;
    }
    if (conn != 0 && level == level_file_broadcast_ && level_file_broadcast_to_.count(conn)) {
        return;  // (it came with the level change)
    }
    if (conn == 0) {
        level_file_broadcast_.clear();
        level_file_broadcast_to_.clear();
    }
    Path path = FindFilePath(level, kAnyPath, false);
    if (!path.isValid()) {
        path = FindFilePath("Data/Levels/" + level, kAnyPath, false);
    }
    // The game's levels and the mods' every player has (the same mods are a must)
    if (!path.isValid() || !(path.source & (kWriteDir | kAbsPath))) {
        return;
    }
    // (my_fopen: the path is UTF-8; an ifstream read it in the ANSI code page and found nothing in a
    // user folder like "Документы", so no level of the host's own was ever sent)
    std::string raw;
    if (FILE* file = my_fopen(path.GetFullPath(), "rb")) {
        char buffer[65536];
        size_t got;
        while ((got = fread(buffer, 1, sizeof(buffer), file)) > 0 && raw.size() <= kLevelFileMaxBytes) {
            raw.append(buffer, got);
        }
        fclose(file);
    }
    if (raw.empty() || raw.size() > kLevelFileMaxBytes) {
        LOGW << "Overgrowth Online: the level file " << path.GetFullPath() << " isn't sent (" << raw.size() << " bytes)" << std::endl;
        return;
    }
    std::string packed(ZSTD_compressBound(raw.size()), '\0');
    size_t size = ZSTD_compress(&packed[0], packed.size(), raw.data(), raw.size(), 9);
    if (ZSTD_isError(size)) {
        return;
    }
    packed.resize(size);
    int parts = (int)((packed.size() + kLevelChunkBytes - 1) / kLevelChunkBytes);
    for (int i = 0; i < parts; ++i) {
        std::string bytes = packed.substr((size_t)i * kLevelChunkBytes, kLevelChunkBytes);
        if (conn == 0) {
            Send<OnlineMessages::LevelFileChunk>(level, i, parts, bytes);
        } else {
            SendTo<OnlineMessages::LevelFileChunk>(conn, level, i, parts, bytes);
        }
    }
    if (conn == 0) {
        level_file_broadcast_ = level;
        lock_guard<mutex> guard(online_session->connected_peers_lock);
        for (const Peer& peer : online_session->connected_peers) {
            level_file_broadcast_to_.insert(peer.conn_id);
        }
    }
    ++level_files_sent;
    LOGI << "Overgrowth Online: sent the level file " << level << " (" << raw.size() << " bytes, " << packed.size() << " packed)" << std::endl;
}

void Online::ReceiveLevelChunk(const std::string& name, int part, int parts, const std::string& bytes) {
    if (parts <= 0 || parts > (int)(kLevelFileMaxBytes / kLevelChunkBytes) || part < 0 || part >= parts || bytes.size() > kLevelChunkBytes) {
        return;
    }
    if (name != incoming_level_ || (int)incoming_parts_.size() != parts) {
        incoming_level_ = name;
        incoming_parts_.assign((size_t)parts, std::string());
    }
    incoming_parts_[(size_t)part] = bytes;
    for (const std::string& p : incoming_parts_) {
        if (p.empty()) {
            return;  // (more to come)
        }
    }
    std::string packed;
    for (const std::string& p : incoming_parts_) {
        packed += p;
    }
    incoming_parts_.clear();
    unsigned long long raw_size = ZSTD_getFrameContentSize(packed.data(), packed.size());
    if (raw_size == ZSTD_CONTENTSIZE_UNKNOWN || raw_size == ZSTD_CONTENTSIZE_ERROR || raw_size == 0 || raw_size > kLevelFileMaxBytes) {
        LOGW << "Overgrowth Online: a level file that doesn't read: " << name << std::endl;
        return;
    }
    std::string raw((size_t)raw_size, '\0');
    size_t size = ZSTD_decompress(&raw[0], raw.size(), packed.data(), packed.size());
    if (ZSTD_isError(size) || size != raw.size()) {
        LOGW << "Overgrowth Online: a level file that doesn't read: " << name << std::endl;
        return;
    }
    // Ours under its own name (a name only: nothing from the host chooses a folder)
    std::string base = name.substr(name.find_last_of("/\\") == std::string::npos ? 0 : name.find_last_of("/\\") + 1);
    for (char& c : base) {
        if (!(isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.')) {
            c = '_';
        }
    }
    if (base.size() < 5 || base.compare(base.size() - 4, 4, ".xml") != 0 || base[0] == '.') {
        base += ".xml";
    }
    std::string rel = "Data/Levels/_online/" + base;
    std::string full = GetWritePath(CoreGameModID) + rel;
    CreateParentDirs(full);
    FILE* out = my_fopen(full.c_str(), "wb");  // (UTF-8 path: see SendLevelFile)
    bool written = out != nullptr && fwrite(raw.data(), 1, raw.size(), out) == raw.size();
    if (out != nullptr && fclose(out) != 0) {
        written = false;
    }
    if (!written) {
        LOGE << "Overgrowth Online: couldn't write the level file to " << full << std::endl;
        return;
    }
    received_levels_[name] = rel;
    ++level_files_received;
    ClearFileLookups();  // (a file that wasn't there before: no remembered miss)
    LOGI << "Overgrowth Online: got the level file " << name << " (" << raw.size() << " bytes) as " << rel << std::endl;
}

std::string Online::ReceivedLevel(const std::string& name) const {
    auto found = received_levels_.find(name);
    return found == received_levels_.end() ? std::string() : found->second;
}

std::vector<std::string> Online::SavedLevels() {
    std::string dir = GetWritePath(CoreGameModID) + "Data/Levels";
    std::vector<std::string> files, levels;
    if (fileExist(dir.c_str())) {
        getDeepManifest(dir.c_str(), "", files);
    }
    for (const std::string& f : files) {
        if (f.size() > 4 && f.compare(f.size() - 4, 4, ".xml") == 0 && f.compare(0, 8, "_online/") != 0) {
            levels.push_back("Data/Levels/" + f);
        }
    }
    std::sort(levels.begin(), levels.end());
    return levels;
}

// ---- Overgrowth Online: the script API (see online.h) ----------------------------------------

int Online::OwnApiPlayerID() const {
    if (!IsActive()) {
        return -1;
    }
    return ApiPlayerID(LocalLobbyLeaderPlayerID());
}

PeerID Online::ApiPlayerPeer(int player) const {
    if (IsActive() && online_session != nullptr) {
        const PlayerID id = player == 0 ? LobbyHostPlayerID() : static_cast<PlayerID>(player);
        const auto found = online_session->player_states.find(id);
        if (found != online_session->player_states.end()) return found->second.peer_id;
    }
    return 0;
}

std::vector<int> Online::ApiPlayerIDs() const {
    std::vector<int> ids;
    if (IsActive()) {
        for (const auto& entry : online_session->player_states) {
            ids.push_back(ApiPlayerID(entry.first));
        }
        std::sort(ids.begin(), ids.end());
    }
    return ids;
}

std::string Online::ApiPlayerName(int player) const {
    if (IsActive()) {
        for (const auto& entry : online_session->player_states) {
            if (ApiPlayerID(entry.first) == player) {
                return entry.second.playername;
            }
        }
    }
    return std::string();
}

ObjectID Online::ApiPlayerCharacter(int player) const {
    if (!IsActive()) {
        return -1;
    }
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    for (const auto& entry : online_session->player_states) {
        if (ApiPlayerID(entry.first) == player) {
            ObjectID id = entry.second.object_id;
            if (sg != nullptr && sg->DoesObjectWithIdExist(id) && sg->GetObjectFromID(id)->GetType() == _movement_object) {
                return id;
            }
            return -1;  // (no character yet)
        }
    }
    return -1;
}

int Online::CharacterApiPlayer(ObjectID character) const {
    if (IsActive() && character != -1) {
        for (const auto& entry : online_session->player_states) {
            if (entry.second.object_id == character) {
                return ApiPlayerID(entry.first);
            }
        }
    }
    return -1;
}

bool Online::SendScriptMessage(int to, const std::string& channel, const std::string& text) {
    if (!IsActive()) {
        return false;
    }
    if (channel.empty() || channel.size() > kScriptChannelMax || text.size() > kScriptTextMax ||
        channel.compare(0, 7, "online:") == 0) {
        LOGW << "Overgrowth Online script API: a message refused (channel \"" << channel.substr(0, 80) << "\", "
             << text.size() << " bytes; channels 1-" << kScriptChannelMax << " characters, not \"online:...\", text up to "
             << kScriptTextMax << " bytes)" << std::endl;
        return false;
    }
    script_api_outgoing.push_back({to, channel, text});
    return true;
}

// The host about a guest's message: its channel and size, and at most 240 a second from one guest
bool Online::AcceptScriptMessage(PeerID from, const std::string& channel, const std::string& text) {
    bool ok = !channel.empty() && channel.size() <= kScriptChannelMax && text.size() <= kScriptTextMax &&
              channel.compare(0, 7, "online:") != 0;
    std::pair<double, int>& rate = script_api_rate[from];
    double now = OnlineClockMs();
    if (now - rate.first > 1000.0) {
        rate = {now, 0};
    }
    ok = ok && ++rate.second <= 240;
    if (!ok && script_api_dropped++ % 100 == 0) {
        LOGW << "Overgrowth Online script API: player " << (int)from << "'s messages refused (" << script_api_dropped
             << " so far: a reserved or oversized channel or text, or over 240 a second)" << std::endl;
    }
    return ok;
}

void Online::QueueScriptDelivery(int from, const std::string& channel, const std::string& text) {
    script_api_deliveries.push_back({from, channel, text});
}

void Online::RelayScriptMessage(const OnlineMessageRef& ref, PeerID from) {
    OnlineMessages::ScriptMessage* m = static_cast<OnlineMessages::ScriptMessage*>(ref.GetData());
    if (m->to == OnlineMessages::ScriptMessage::kEveryone) {
        RelayFromPeer(ref, from);
    } else if (m->to > 0) {
        const PeerID recipient = ApiPlayerPeer(m->to);
        for (const Peer& peer : online_session->connected_peers) {
            if (peer.peer_id == recipient) {
                SendTo(peer.conn_id, ref);
            }
        }
    }
}

void Online::UpdateScriptApi() {
    // What scripts sent since the last update (queued: a script may run inside message handling,
    // with the peers locked)
    if (IsActive() && !script_api_outgoing.empty()) {
        const int me = OwnApiPlayerID();
        std::vector<ScriptApiOutgoing> outgoing;
        outgoing.swap(script_api_outgoing);
        lock_guard<mutex> guard(online_session->connected_peers_lock);
        for (const ScriptApiOutgoing& out : outgoing) {
            const PeerID recipient = ApiPlayerPeer(out.to);
            if (recipient != 0 && recipient == LocalPeerID()) {
                QueueScriptDelivery(me, out.channel, out.text);  // (to ourselves: next update, like the rest)
            } else if (IsClient()) {
                Send<OnlineMessages::ScriptMessage>(out.to, me, out.channel, out.text);  // (the host passes it on)
            } else if (out.to == OnlineMessages::ScriptMessage::kEveryone) {
                Send<OnlineMessages::ScriptMessage>(out.to, me, out.channel, out.text);
            } else {
                OnlineMessageRef ref = message_handler.Create<OnlineMessages::ScriptMessage>(out.to, me, out.channel, out.text);
                for (const Peer& peer : online_session->connected_peers) {
                    if (peer.peer_id == recipient) {
                        SendTo(peer.conn_id, ref);
                    }
                }
            }
        }
    } else if (!IsActive()) {
        script_api_outgoing.clear();
        script_api_rate.clear();
    }

    // Players who came and went since the last update: the "online:joined" / "online:left" events
    // (everyone left when the session ends)
    std::map<int, std::string> now;
    if (IsActive()) {
        for (int id : ApiPlayerIDs()) {
            now[id] = ApiPlayerName(id);
        }
    }
    for (const auto& known : script_api_players) {
        if (now.find(known.first) == now.end()) {
            QueueScriptDelivery(known.first, "online:left", known.second);
        }
    }
    for (const auto& player : now) {
        if (script_api_players.find(player.first) == script_api_players.end()) {
            QueueScriptDelivery(player.first, "online:joined", player.second);
        }
    }
    script_api_players.swap(now);

    // Deliveries: to every script listening on the channel (a script may queue more meanwhile:
    // those go with the next update)
    if (!script_api_deliveries.empty()) {
        std::vector<ScriptApiDelivery> deliveries;
        deliveries.swap(script_api_deliveries);
        for (const ScriptApiDelivery& d : deliveries) {
            ASContext::DeliverOnlineMessage(d.from, d.channel, d.text);
        }
    }
}

void Online::RelayFromPeer(const OnlineMessageRef& ref, PeerID from) {
    if (!IsHosting() || online_session == nullptr) {
        return;
    }

    for (const Peer& peer : online_session->connected_peers) {
        if (peer.peer_id != from) {
            SendTo(peer.conn_id, ref);
        }
    }
}

void Online::SendHitRequest(ObjectID target, const string& type, const string& attack_path, vec3 dir, vec3 pos,
                            ObjectID attacker, float damage_mult, float knockback_mult, float max_range) {
    if (!IsActive() || IsLocalAvatar(target)) {
        return;
    }

    OnlineMessageRef ref = message_handler.Create<OnlineMessages::HitRequest>(
        GetOriginalID(attacker), GetOriginalID(target), type, attack_path, dir, pos, damage_mult, knockback_mult, max_range);
    auto* request = static_cast<OnlineMessages::HitRequest*>(ref.GetData());
    request->src_ms = (uint32_t)OnlineClockMs();
    pending_hit_requests[std::make_tuple(request->attacker, request->target, type)] = request->src_ms;
    SendToOwnerOf(target, ref, false);
    ++hits_requested;
}

namespace {
bool KnownHitType(const string& type) {
    return type == "blockprepare" || type == "attackimpact" || type == "attackblocked" || type == "grabbed";
}

MovementObject* CharacterByID(ObjectID id) {
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    Object* o = sg != nullptr ? sg->GetObjectFromID(id) : nullptr;
    return (o != nullptr && o->GetType() == _movement_object) ? static_cast<MovementObject*>(o) : nullptr;
}

const float kHitRangeSlack = 0.75f;  // both machines see the other a little late
const float kMaxMeleeReach = 5.5f;   // the longest weapon, a lunge and the lag: no hit from farther
}  // namespace

// A script of ours hit a character another machine runs: ask its owner, and
// give the attack the usual guess meanwhile (aschar.as values: _miss 0,
// _hit 2, _block_impact 3). The reach the defender checks against is ours.
int Online::NetworkWasHit(MovementObject* target, const string& type, const string& attack_path, vec3 dir, vec3 pos,
                          ObjectID attacker, float damage_mult, float knockback_mult) {
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    Object* a = sg != nullptr ? sg->GetObjectFromID(attacker) : nullptr;
    float reach = a != nullptr ? distance(a->GetTranslation(), target->position) : 0.0f;

    SendHitRequest(target->GetID(), type, attack_path, dir, pos, attacker, damage_mult, knockback_mult, reach);

    if (type == "attackimpact") {
        return target->NetworkVitalsSupported() && target->ASGetIntVar("knocked_out") != 0 ? 0 : 2;
    } else if (type == "attackblocked") {
        return 3;  // we switched to the blocked attack because it said it would block
    }
    return 0;  // blockprepare: no block until it says so
}

// We run the defender: decide the hit on its own state, as its player saw it
void Online::ReceiveHitRequest(const OnlineMessageRef& ref, OnlineMessages::HitRequest* m, PeerID from) {
    if (!host_started_level || !KnownHitType(m->type)) {
        return;
    }

    ObjectID target_id = GetObjectID(m->target);
    ObjectID attacker_id = GetObjectID(m->attacker);
    MovementObject* target = CharacterByID(target_id);
    MovementObject* attacker = CharacterByID(attacker_id);

    if (target == nullptr || attacker == nullptr || !Finite3(m->dir) || !Finite3(m->pos) || !std::isfinite(m->damage_mult) ||
        !std::isfinite(m->knockback_mult) || (!m->attack_path.empty() && !OnlineUtility::IsSafeAssetPath(m->attack_path))) {
        return;
    }
    m->damage_mult = std::max(0.0f, std::min(m->damage_mult, 4.0f));  // (a guest's word: no one-hit kills)
    m->knockback_mult = std::max(0.0f, std::min(m->knockback_mult, 4.0f));

    if (IsHosting() && GetAvatarOwner(attacker_id) != from) {
        return;  // only the attacker's owner asks about its attacks
    }

    if (!IsLocalAvatar(target_id)) {
        if (IsHosting()) {
            SendToOwnerOf(target_id, ref, true);  // a player's character: its machine decides
        }
        return;
    }

    // Shown in the past here (a proxy): hold it until we see the attacker land it
    const double kMaxHoldMs = 250.0;
    if (attacker->network_proxy && m->src_ms != 0) {
        double wait = (double)m->src_ms - attacker->net_buffer.RenderSrcMs();
        if (wait > 1.0) {
            held_hits.push_back({ref, from, OnlineClockMs() + std::min(wait, kMaxHoldMs)});
            return;
        }
    }

    ResolveHitRequest(m, true);
}

// Every 10 s: how each connection does (a drop shows what led to it)
void Online::LogLinks() {
    lock_guard<mutex> guard(online_session->connected_peers_lock);
    for (const Peer& peer : online_session->connected_peers) {
        ConnectionStatus s;
        GetConnectionStatus(peer, &s);
        LOGI << "Link peer " << (int)peer.peer_id << ": ping " << s.ms_ping << " ms, quality " << s.connection_quality_local << "/"
             << s.connection_quality_remote << ", out " << (int)s.out_bytes_per_sec << " B/s, in " << (int)s.in_bytes_per_sec
             << " B/s, rate " << s.send_rate_bytes_per_second << ", pending " << s.pending_reliable << "+" << s.pending_unreliable
             << " (unacked " << s.sent_unacked_reliable << "), queue " << s.usec_queue_time / 1000 << " ms" << std::endl;
    }
}

// Held hits whose attacker we now show landing them (main thread, LateUpdate)
void Online::ResolveHeldHits() {
    double now = OnlineClockMs();
    for (auto it = held_hits.begin(); it != held_hits.end();) {
        if (it->resolve_at_ms > now) { ++it; continue; }
        ResolveHitRequest(static_cast<OnlineMessages::HitRequest*>(it->ref.GetData()), false);
        it = held_hits.erase(it);
    }
}

void Online::ResolveHitRequest(OnlineMessages::HitRequest* m, bool peers_locked) {
    ObjectID target_id = GetObjectID(m->target);
    ObjectID attacker_id = GetObjectID(m->attacker);
    MovementObject* target = CharacterByID(target_id);
    MovementObject* attacker = CharacterByID(attacker_id);
    if (target == nullptr || attacker == nullptr || !IsLocalAvatar(target_id)) {
        return;  // gone, or not ours any more
    }

    int result = 0;  // _miss
    // Within the attacker's reach as it saw it, and within any melee reach here
    // whatever it claims (a guest's word: no hits from across the map)
    vec3 attacker_position = attacker->position;
    bool expired_pose = false;
    if (attacker->network_proxy && m->src_ms != 0) {
        // Validate against the received owner pose at this attack, rather than
        // the older pose chosen solely to make visual playback smooth.
        uint32_t oldest = 0, newest = 0;
        if (attacker->net_buffer.SourceTimeRange(oldest, newest)) {
            expired_pose = (m->src_ms < oldest && oldest - m->src_ms > CharSnapshot::Buffer::kMaxExtrapolateMs) ||
                           (m->src_ms < newest && newest - m->src_ms > 1500);
        }
        if (!expired_pose) attacker->net_buffer.PositionAt(m->src_ms, attacker_position);
    }
    float d = distance(attacker_position, target->position);
    bool in_melee = !expired_pose && d <= kMaxMeleeReach;
    bool reaches = in_melee && (m->max_range <= 0.0f || d <= m->max_range + kHitRangeSlack);

    if (!reaches) {
        ++hits_out_of_range;
    }
    if (reaches || (m->type == "attackblocked" && in_melee)) {
        ++owned_script_depth;  // the defender's sounds are everyone's
        result = target->ResolveRemoteHit(m->type, m->attack_path, m->dir, m->pos, attacker_id, m->damage_mult, m->knockback_mult);
        --owned_script_depth;
    }

    ++hits_resolved;
    SendToOwnerOf(attacker_id, message_handler.Create<OnlineMessages::HitResult>(m->attacker, m->target, m->type, result, m->src_ms), peers_locked);
}

// We run the attacker: act on the defender's answer (a block or dodge staggers us)
void Online::ReceiveHitResult(const OnlineMessageRef& ref, OnlineMessages::HitResult* m, PeerID from) {
    if (!host_started_level || !KnownHitType(m->type)) {
        return;
    }

    ObjectID attacker_id = GetObjectID(m->attacker);
    ObjectID target_id = GetObjectID(m->target);
    MovementObject* attacker = CharacterByID(attacker_id);

    if (attacker == nullptr || (IsHosting() && GetAvatarOwner(target_id) != from)) {
        return;
    }

    if (!IsLocalAvatar(attacker_id)) {
        if (IsHosting()) {
            SendToOwnerOf(attacker_id, ref, true);
        }
        return;
    }

    const auto key = std::make_tuple(m->attacker, m->target, m->type);
    const auto pending = pending_hit_requests.find(key);
    if (pending == pending_hit_requests.end() ||
        (m->request_ms != 0 && pending->second != m->request_ms) ||
        static_cast<uint32_t>(static_cast<uint32_t>(OnlineClockMs()) - pending->second) > 1500) {
        ++stale_hit_results;
        return;
    }
    pending_hit_requests.erase(pending);
    ++hit_results;

    string t = to_string(target_id), r = to_string(m->result);

    if (attacker->HasFunction("void OnHitResult(int target, const string &in type, int result)")) {
        attacker->Execute("OnHitResult(" + t + ", \"" + m->type + "\", " + r + ");");
    } else if (m->type == "blockprepare") {
        // aschar.as (1.4 and later): a block switches the attack to its
        // blocked animation while the impact is still ahead; a dodge staggers
        attacker->Execute(
            "if(state == _attack_state && target_id == " + t + ") {"
            " if(" + r + " == _going_to_block && attack_getter.GetAsLayer() != 1 && knife_layer_id == -1 &&"
            " this_mo.rigged_object().anim_client().GetTimeUntilEvent(\"attackimpact\") > 0.0f) {"
            " HandleAIEvent(_attack_failed); SwitchToBlockedAnim(); }"
            " else if(" + r + " == _going_to_dodge) { HandleAIEvent(_attack_failed); block_stunned = 0.5f; block_stunned_by_id = " + t + "; } }");
    } else {
        // A delayed impact from a previous opponent cannot grant that opponent
        // a fresh counter-throw after this attack has ended or changed target.
        attacker->Execute(
            "if(state == _attack_state && target_id == " + t + ") {"
            " if(" + r + " == _block_impact) { block_stunned = 0.5f; block_stunned_by_id = " + t + "; }"
            " else if(" + r + " == _going_to_dodge) { HandleAIEvent(_attack_failed); block_stunned = 0.5f; block_stunned_by_id = " + t + "; } }");
    }
}

// ---- temporary ownership (throws, chokes, drags) ----------------------------------

void Online::BroadcastOwnerOverride(CommonObjectID cid, PlayerID owner, bool active, float max_seconds, PeerID except, bool peers_locked, CommonObjectID choke_actor) {
    OnlineMessageRef ref = message_handler.Create<OnlineMessages::OwnerOverride>(cid, (int32_t)owner, active, max_seconds);
    static_cast<OnlineMessages::OwnerOverride*>(ref.GetData())->choke_actor = choke_actor;

    if (IsClient()) {
        Send(ref);
        return;
    }

    vector<NetConnectionID> conns;
    {
        std::unique_lock<mutex> guard(online_session->connected_peers_lock, std::defer_lock);
        if (!peers_locked) {
            guard.lock();
        }
        for (const Peer& peer : online_session->connected_peers) {
            if (peer.peer_id != except) {
                conns.push_back(peer.conn_id);
            }
        }
    }

    for (NetConnectionID conn : conns) {
        SendTo(conn, ref);
    }
}

// Take a character another machine runs, for a throw, choke or drag that
// starts now on ours. True if we run it now (or always did).
bool Online::TakeOver(ObjectID id, float max_seconds, ObjectID choke_actor) {
    if (!IsActive() || online_session == nullptr) {
        return true;
    }

    if (IsLocalAvatar(id)) {
        return true;
    }

    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    Object* o = sg != nullptr ? sg->GetObjectFromID(id) : nullptr;
    if (o == nullptr || o->GetType() != _movement_object) {
        return false;
    }
    {
        // A copy gone non-finite here isn't taken over: run here, its NaN
        // would reach this machine's physics (a user's crash, 2026-10-19)
        MovementObject* mo = static_cast<MovementObject*>(o);
        bool finite = Finite3(mo->position) && Finite3(mo->velocity);
        for (const PhysicsBone& b : mo->rigged_object()->skeleton_.physics_bones) {
            finite = finite && (b.bullet_object == nullptr || Finite3(b.bullet_object->transform.GetTranslationPart()));
        }
        if (!finite) {
            LOGW << "Overgrowth Online: character " << id << " is non-finite here: not taken over" << std::endl;
            return false;
        }
    }

    // Just handed back (a revived teammate's body goes home to get up): a hand
    // still on the grab key doesn't take it again for a moment
    CommonObjectID cid = GetOriginalID(id);
    auto back = handed_back_ms.find(cid);
    if (back != handed_back_ms.end() && OnlineClockMs() - back->second < 2000.0) {
        return false;
    }

    OwnerOverrideEntry& e = owner_overrides[cid];
    e.owner = online_session->local_player_id;
    e.since_ms = OnlineClockMs();
    e.max_ms = max_seconds * 1000.0;
    static_cast<MovementObject*>(o)->SetNetworkProxy(false);  // now, not next update: the caller acts on it at once
    BroadcastOwnerOverride(cid, e.owner, true, max_seconds, online_session->local_player_id, false,
                           choke_actor == -1 ? -1 : GetOriginalID(choke_actor));
    ++takeovers;
    LOGI << "Took over character " << id << " for up to " << max_seconds << " s" << std::endl;
    return true;
}

void Online::ReleaseTakeOver(ObjectID id) {
    CommonObjectID cid = GetOriginalID(id);
    auto it = owner_overrides.find(cid);

    if (it == owner_overrides.end() || online_session == nullptr || it->second.owner != online_session->local_player_id) {
        return;
    }

    owner_overrides.erase(it);
    handed_back_ms[cid] = OnlineClockMs();
    BroadcastOwnerOverride(cid, online_session->local_player_id, false, 0.0f, online_session->local_player_id, false);
    LOGI << "Handed back character " << id << std::endl;
}

static bool CanStartRemoteGrab(MovementObject& holder, MovementObject& victim, bool rear_choke, float seconds) {
    vec3 position = holder.position;
    uint32_t oldest, latest;
    if (holder.net_buffer.SourceTimeRange(oldest, latest)) holder.net_buffer.PositionAt(latest, position);
    const vec3 delta = position - victim.position;
    if (&holder == &victim || !Finite3(delta) || length_squared(delta) > 25.0f) return false;
    // Legacy tether requests have no explicit holder. A long lease on a
    // standing, conscious character also needs to satisfy the stealth check.
    const bool standing = victim.NetworkVitalsSupported() &&
                          victim.ASGetIntVar("state") != 4 && victim.ASGetIntVar("knocked_out") == 0;
    if (!rear_choke && (seconds <= 5.0f || !standing)) return true;
    if (!standing || length_squared(delta) > 9.0f || std::abs(delta.y()) > 0.75f) return false;
    const int species = victim.ASHasVar("species") ? victim.ASGetIntVar("species") : -1;
    if (species == 1 || species == 2 || !victim.HasFunction("int IsUnaware()") ||
        victim.QueryIntFunction("int IsUnaware()") != 1) return false;
    return (victim.ASHasVar("asleep") && victim.ASGetBoolVar("asleep")) || dot(victim.GetFacing(), delta) < 0.0f;
}

void Online::ReceiveOwnerOverride(CommonObjectID cid, PlayerID owner, bool active, float max_seconds, PeerID from, CommonObjectID choke_actor) {
    if (!host_started_level || online_session == nullptr) {
        return;
    }

    auto it = owner_overrides.find(cid);
    max_seconds = std::isfinite(max_seconds) ? std::max(0.0f, std::min(max_seconds, 60.0f)) : 0.0f;  // (a choke holds 60 s at most)

    if (IsHosting() && active && from != online_session->local_player_id) {
        MovementObject* victim = CharacterByID(GetObjectID(cid));
        bool nearby_owner = false;
        if (victim) {
            for (const auto& entry : online_session->player_states) {
                const PlayerState& player = entry.second;
                if (!player.connected || player.is_bot || player.peer_id != from ||
                    (choke_actor != -1 && GetOriginalID(player.object_id) != choke_actor)) continue;
                MovementObject* holder = CharacterByID(player.object_id);
                if (holder && CanStartRemoteGrab(*holder, *victim, choke_actor != -1, max_seconds)) {
                    nearby_owner = true;
                    break;
                }
            }
        }
        if (!nearby_owner) {
            // Roll back the requester's optimistic lease. Other peers did not take it.
            if (Peer* peer = GetPeerFromID(from)) {
                bool held = it != owner_overrides.end();
                auto answer = message_handler.Create<OnlineMessages::OwnerOverride>(cid, held ? it->second.owner : 0,
                    held, held ? (float)(it->second.max_ms / 1000.0) : 0.0f);
                static_cast<OnlineMessages::OwnerOverride*>(answer.GetData())->choke_actor = choke_actor;
                SendTo(peer->conn_id, answer);
            }
            return;
        }
    }

    if (IsHosting()) {
        // The host keeps the table: the first taker holds it until it lets go
        if (active && it != owner_overrides.end() && it->second.owner != from) {
            BroadcastOwnerOverride(cid, it->second.owner, true, (float)(it->second.max_ms / 1000.0), 0, true, choke_actor);  // tells the latecomer
            return;
        }
        if (!active && (it == owner_overrides.end() || it->second.owner != from)) {
            return;
        }
        owner = from;
    } else if (choke_actor != -1 && (!active || owner != online_session->local_player_id)) {
        auto* holder = CharacterByID(GetObjectID(choke_actor));
        if (holder && IsLocalAvatar(holder->GetID()) && holder->NetworkVitalsSupported() &&
            holder->ASGetIntVar("tethered") == 1 && holder->ASGetIntVar("tether_id") == GetObjectID(cid)) {
            holder->Execute("SetTetherID(-1); UnTether();");
            handed_back_ms[cid] = OnlineClockMs();
        }
    }

    if (active) {
        OwnerOverrideEntry& e = owner_overrides[cid];
        e.owner = owner;
        e.since_ms = OnlineClockMs();
        e.max_ms = max_seconds * 1000.0;
    } else if (it != owner_overrides.end()) {
        owner_overrides.erase(it);
    }

    if (IsHosting()) {
        BroadcastOwnerOverride(cid, owner, active, max_seconds, from, true);
    }
}

// Ours to hand back: when the grabbed one is free and settled, or the time is up
void Online::UpdateTakeOvers(SceneGraph* sg) {
    if (online_session == nullptr || sg == nullptr) {
        return;
    }

    const int kMovementState = 0, kRagdollState = 4, kAwake = 0, kTetheredFree = 0;  // aschar.as
    double now = OnlineClockMs();
    vector<ObjectID> release;

    for (auto& it : owner_overrides) {
        if (it.second.owner != online_session->local_player_id) {
            continue;
        }

        ObjectID id = GetObjectID(it.first);
        Object* o = sg->GetObjectFromID(id);
        double held = now - it.second.since_ms;

        if (o == nullptr || o->GetType() != _movement_object || held > it.second.max_ms) {
            release.push_back(id);
            continue;
        }

        MovementObject* mo = static_cast<MovementObject*>(o);
        if (held < 600.0 || !mo->NetworkVitalsSupported() || mo->ASGetIntVar("tethered") != kTetheredFree) {
            it.second.settled_ms = -1.0;
            continue;
        }

        int state = mo->ASGetIntVar("state");
        bool settled = state == kMovementState || mo->ASGetIntVar("knocked_out") != kAwake ||
                       (state == kRagdollState && length(mo->velocity) < 1.5f);

        // Settled for a second: its last state (a teammate got it up: awake)
        // has reached its machine before it takes the character back
        if (!settled) {
            it.second.settled_ms = -1.0;
        } else if (it.second.settled_ms < 0.0) {
            it.second.settled_ms = now;
        } else if (now - it.second.settled_ms > 1000.0) {
            release.push_back(id);
        }
    }

    for (ObjectID id : release) {
        ReleaseTakeOver(id);
    }
}

// ---- thrown weapons ---------------------------------------------------------------

void Online::QueueItemLaunch(ObjectID item) {
    if (IsClient() && std::find(pending_item_launches.begin(), pending_item_launches.end(), item) == pending_item_launches.end()) {
        pending_item_launches.push_back(item);
    }
}

// Client, end of the step: the throw's velocity and spin are set by now
void Online::SendPendingItemLaunches(SceneGraph* sg) {
    for (ObjectID id : pending_item_launches) {
        Object* o = sg->GetObjectFromID(id);
        if (o == nullptr || o->GetType() != _item_object) {
            continue;
        }

        ItemObject* item = static_cast<ItemObject*>(o);
        if (item->IsHeld()) {
            continue;
        }

        OnlineMessageRef ref = message_handler.Create<OnlineMessages::ItemLaunch>();
        OnlineMessages::ItemLaunch* m = static_cast<OnlineMessages::ItemLaunch*>(ref.GetData());
        mat4 t = item->GetPhysicsTransform();
        m->item = GetOriginalID(id);
        m->thrower = item->last_held_char_id_ == -1 ? -1 : GetOriginalID(item->last_held_char_id_);
        m->position = t.GetTranslationPart();
        m->rotation_x = t.GetColumnVec3(0);
        m->rotation_y = t.GetColumnVec3(1);
        m->linear_velocity = item->GetLinearVelocity();
        m->angular_velocity = item->GetAngularVelocity();
        m->straight = item->IsThrownStraight();
        Send(ref);
        ++item_launches;
    }

    pending_item_launches.clear();
}

void Online::ReceiveItemLaunch(OnlineMessages::ItemLaunch* m, PeerID from) {
    if (!IsHosting() || !host_started_level) {
        return;
    }

    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    Object* o = sg != nullptr ? sg->GetObjectFromID(GetObjectID(m->item)) : nullptr;
    if (o == nullptr || o->GetType() != _item_object) {
        return;
    }

    ItemObject* item = static_cast<ItemObject*>(o);
    ObjectID thrower = m->thrower == -1 ? -1 : GetObjectID(m->thrower);
    if (!Finite3(m->position) || !Finite3(m->rotation_x) || !Finite3(m->rotation_y) || !Finite3(m->linear_velocity) ||
        !Finite3(m->angular_velocity) || length_squared(cross(m->rotation_x, m->rotation_y)) < 1e-6f) {
        return;  // a broken throw there: it stays where it is here
    }

    if (item->IsHeld()) {
        Object* holder = sg->GetObjectFromID(item->HeldByWhom());
        if (holder == nullptr || item->HeldByWhom() != thrower || holder->GetType() != _movement_object) {
            return;  // someone else holds it here
        }
        static_cast<MovementObject*>(holder)->NetworkDetachItem(item->GetID());  // its record saying so is on the way
    }
    item->net_released_ms = OnlineClockMs();
    UnstickHere(sg, item);  // pulled out there and thrown: out of the body here too

    vec3 z = normalize(cross(m->rotation_x, m->rotation_y));
    mat4 t;
    t.SetColumn(0, m->rotation_x);
    t.SetColumn(1, m->rotation_y);
    t.SetColumn(2, z);
    t.SetTranslationPart(m->position);
    item->SetPhysicsTransform(t);  // (puts it out of the physics world, as for a held item)
    item->ActivatePhysics();       // back in: it flies from here
    item->SetLinearVelocity(m->linear_velocity);
    item->SetAngularVelocity(m->angular_velocity);
    item->WakeUpPhysics();
    if (m->thrower != -1) {
        item->SetHolderID(GetObjectID(m->thrower));
    }
    if (m->straight) {
        item->SetThrownStraight();
    } else {
        item->SetThrown();
    }
    ++item_launches;
}

// Host: our thrown item hit a character. Everyone sticks it in; its owner takes the hit.
void Online::SendItemHit(ObjectID character, ObjectID item, const vec3& point, const string& material, int type, const vec3& velocity,
                         const vec3& stick_start, const vec3& stick_end, const mat4& stick_transform) {
    if (!IsHosting()) {
        return;
    }

    OnlineMessageRef ref = message_handler.Create<OnlineMessages::ItemHit>();
    OnlineMessages::ItemHit* m = static_cast<OnlineMessages::ItemHit*>(ref.GetData());
    m->character = GetOriginalID(character);
    m->item = GetOriginalID(item);
    m->point = point;
    m->material = material;
    m->type = type;
    m->velocity = velocity;
    m->stick_start = stick_start;
    m->stick_end = stick_end;
    m->stick_pos = stick_transform.GetTranslationPart();
    m->stick_x = stick_transform.GetColumnVec3(0);
    m->stick_y = stick_transform.GetColumnVec3(1);
    Object* co = Engine::Instance()->GetSceneGraph()->GetObjectFromID(character);
    if (type == 2 && co != nullptr && co->GetType() == _movement_object) {
        for (const AttachedItem& a : static_cast<MovementObject*>(co)->rigged_object()->stuck_items.items) {
            if (a.item->GetID() == item) {  // stuck here a moment ago: that bone, that place
                m->bone = a.bone_id;
                m->rel_pos = a.rel_mat.GetTranslationPart();
                m->rel_x = a.rel_mat.GetColumnVec3(0);
                m->rel_y = a.rel_mat.GetColumnVec3(1);
            }
        }
    }
    Send(ref);
    ++item_hits;
}

void Online::ReceiveItemHit(OnlineMessages::ItemHit* m) {
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    if (sg == nullptr || !host_started_level) {
        return;
    }

    ObjectID char_id = GetObjectID(m->character);
    ObjectID item_id = GetObjectID(m->item);
    Object* co = sg->GetObjectFromID(char_id);
    Object* io = sg->GetObjectFromID(item_id);
    if (co == nullptr || io == nullptr || co->GetType() != _movement_object || io->GetType() != _item_object) {
        return;
    }

    MovementObject* mo = static_cast<MovementObject*>(co);
    ItemObject* item = static_cast<ItemObject*>(io);
    if (!Finite3(m->point) || !Finite3(m->velocity) || !Finite3(m->stick_pos) || !Finite3(m->stick_x) || !Finite3(m->stick_y) ||
        !Finite3(m->rel_pos) || !Finite3(m->rel_x) || !Finite3(m->rel_y)) {
        return;
    }
    if (m->bone >= 0 && length_squared(cross(m->rel_x, m->rel_y)) < 1e-6f) {
        m->bone = -1;  // no usable place on the bone: the ray
    }

    if (m->type == 2 && item->IsHeld()) {
        // The thrower's record letting go is still on its way here: the host's flight decides
        Object* h = sg->GetObjectFromID(item->HeldByWhom());
        if (h != nullptr && h->GetType() == _movement_object && static_cast<MovementObject*>(h)->network_proxy) {
            static_cast<MovementObject*>(h)->NetworkDetachItem(item_id);
            item->net_released_ms = OnlineClockMs();
        }
    }
    if (m->type == 2 && item->StuckInWhom() != -1 && item->StuckInWhom() != char_id) {
        UnstickHere(sg, item);
    }
    if (m->type == 2 && !item->IsHeld() && item->StuckInWhom() == -1) {
        bool on_bone = false;
        if (m->bone >= 0) {
            mat4 rel;
            rel.SetColumn(0, m->rel_x);
            rel.SetColumn(1, m->rel_y);
            rel.SetColumn(2, normalize(cross(m->rel_x, m->rel_y)));
            rel.SetTranslationPart(m->rel_pos);
            on_bone = mo->rigged_object()->StickItemOnBone(item_id, m->bone, rel);
        }
        if (!on_bone) {
            vec3 z = normalize(cross(m->stick_x, m->stick_y));
            mat4 t;
            t.SetColumn(0, m->stick_x);
            t.SetColumn(1, m->stick_y);
            t.SetColumn(2, z);
            t.SetTranslationPart(m->stick_pos);
            mo->rigged_object()->StickItem(item_id, m->stick_start, m->stick_end, t);
        }
    }

    if (IsLocalAvatar(char_id)) {
        item->SetLinearVelocity(m->velocity);  // its script weighs the blow by the item's speed
        ++owned_script_depth;
        mo->HitByItem(item_id, m->point, m->material, m->type);
        --owned_script_depth;
        ++item_hits;
    }
}

// Host: the character's machine lets go of an item someone else got first
void Online::SendItemDrop(ObjectID character, ObjectID item) {
    if (IsHosting()) {
        pending_drop_orders.push_back(std::make_pair(character, item));  // sent from LateUpdate (the peers lock is held here)
    }
}

void Online::ReceiveItemDrop(CommonObjectID character, CommonObjectID item) {
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    ObjectID char_id = GetObjectID(character);
    ObjectID item_id = GetObjectID(item);
    Object* co = sg != nullptr ? sg->GetObjectFromID(char_id) : nullptr;
    Object* io = sg != nullptr ? sg->GetObjectFromID(item_id) : nullptr;

    if (co == nullptr || io == nullptr || co->GetType() != _movement_object || io->GetType() != _item_object || !IsLocalAvatar(char_id)) {
        return;
    }

    MovementObject* mo = static_cast<MovementObject*>(co);
    if (static_cast<ItemObject*>(io)->HeldByWhom() == char_id) {
        mo->NetworkDetachItem(item_id);
        mo->Execute("NotifyItemDetach(" + to_string(item_id) + ");");
        LOGI << "Dropped item " << item_id << ": someone else got it first" << std::endl;
    }
}

// A weapon came out of a character here (a script's UnStickItem)
void Online::SendItemUnstick(ObjectID character, ObjectID item) {
    if (!IsActive() || !host_started_level || applying_unstick) {
        return;
    }
    pending_unsticks.push_back(std::make_pair(GetOriginalID(character), GetOriginalID(item)));  // sent from LateUpdate
}

void Online::ReceiveItemUnstick(const OnlineMessageRef& ref, CommonObjectID character, CommonObjectID item, PeerID from) {
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    if (sg == nullptr || !host_started_level) {
        return;
    }
    if (IsHosting()) {
        RelayFromPeer(ref, from);  // (the peers lock is held here)
    }

    ObjectID char_id = GetObjectID(character);
    ObjectID item_id = GetObjectID(item);
    Object* co = sg->GetObjectFromID(char_id);
    Object* io = sg->GetObjectFromID(item_id);
    if (co == nullptr || io == nullptr || co->GetType() != _movement_object || io->GetType() != _item_object ||
        static_cast<ItemObject*>(io)->StuckInWhom() != char_id) {
        return;
    }

    MovementObject* mo = static_cast<MovementObject*>(co);
    applying_unstick = true;
    if (IsLocalAvatar(char_id) && mo->HasFunction("void WeaponRemovedFromBody(int weapon_id, int remover_id)")) {
        int remover = static_cast<ItemObject*>(io)->HeldByWhom();
        mo->Execute("WeaponRemovedFromBody(" + to_string(item_id) + ", " + to_string(remover) + ");");  // its blood, its damage
    }
    mo->rigged_object()->UnStickItem(item_id);  // (if the script didn't)
    applying_unstick = false;
}

// An item another machine has in a hand or the air, still stuck in a body here
// (its unstick message is on the way): out, quietly
void Online::UnstickHere(SceneGraph* sg, ItemObject* item) {
    ObjectID in = item->StuckInWhom();
    Object* o = in == -1 ? nullptr : sg->GetObjectFromID(in);
    if (o != nullptr && o->GetType() == _movement_object) {
        applying_unstick = true;
        static_cast<MovementObject*>(o)->rigged_object()->UnStickItem(item->GetID());
        applying_unstick = false;
    }
}

vector<ObjectID> Online::GetLocalAvatarIDs() const {
    vector<ObjectID> result;
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    if (sg == nullptr) return result;
    if (online_session != nullptr) {
        for (const auto& player : GetLocalPlayerStates()) {
            if (player.object_id != static_cast<ObjectID>(-1) && sg->GetObjectFromID(player.object_id)) result.push_back(player.object_id);
        }
    } else {
        for (const auto& character : sg->GetControllableMovementObjects()) if (IsLocalAvatar(character->GetID())) result.push_back(character->GetID());
    }
    return result;
}

PlayerState Online::GenerateHostPlayerState() const {
    if (!IsHosting()) {
        LOGW << "Called GenerateHostPlayerState(), but wasn't hosting. Only the host should generate playerstates, especially his own!" << std::endl;
        PlayerState player_state;
        return player_state;
    }

    PlayerState host_player_state;
    host_player_state.player_id = 255;
    host_player_state.peer_id = 255;
    host_player_state.ping = 0;
    host_player_state.playername = OnlineUtility::GetPlayerName();
    host_player_state.object_id = -1;
    return host_player_state;
}

void Online::AddLocalChatMessage(string chat_message) {
    lock_guard<mutex> guard(online_session->chat_messages_lock);
    online_session->chat_messages.push_back({game_timer.game_time, chat_message});
    chat_log.push_back(chat_message);
    if (chat_log.size() > 64) {
        chat_log.erase(chat_log.begin());
    }
}

void Online::RemoveOldChatMessages(float threshold) {
    lock_guard<mutex> guard(online_session->chat_messages_lock);
    online_session->chat_messages.erase(remove_if(online_session->chat_messages.begin(), online_session->chat_messages.end(),
                                                  [threshold](ChatMessage i) { return game_timer.game_time - i.time > threshold; }),
                                        online_session->chat_messages.end());
}

const vector<ChatMessage>& Online::GetChatMessages() const {
    return online_session->chat_messages;
}

void Online::AddPeer(NetFrameworkConnectionStatusChanged* data, bool greeted) {
    if (IsHosting()) {
        if (IsLobbyFull()) {
            CloseConnection(data->conn_id, ConnectionClosedReason::LOBBY_FULL);
            AddLocalChatMessage(string("Somebody tried connecting but we don't have any slots free"));
        } else {
            Peer peer;
            peer.conn_id = data->conn_id;
            peer.peer_id = next_free_peer_id++;
            peer.m_info = data->conn_info;
            {
                lock_guard<mutex> guard(online_session->connected_peers_lock);
                online_session->connected_peers.push_back(peer);
                online_session->client_connection_manager.AddConnection(peer.peer_id, data->conn_id, greeted);
            }
        }
    } else {
        Peer peer;
        peer.conn_id = data->conn_id;
        peer.peer_id = 0;
        peer.m_info = data->conn_info;
        {
            lock_guard<mutex> guard(online_session->connected_peers_lock);
            online_session->connected_peers.push_back(peer);
        }
    }
}

/// Queue termination of a connection
void Online::CloseConnection(NetConnectionID conn_id, ConnectionClosedReason reason) {
    if (online_session != nullptr) {
        ConnectionToBeClosed temp;
        temp.conn_id = conn_id;
        temp.reason = reason;

        lock_guard<mutex> guard(close_queue_lock);
        online_session->connections_waiting_to_be_closed.push(temp);
    } else {
        LOGW << "Attempted to close a connection without a valid online session" << endl;
        assert(online_session != nullptr);  // Kill the application for now, this should not be happening!
    }
}

/// Close a connection right away, possibly unsafe to call from anywhere
void Online::CloseConnectionImmediate(NetConnectionID conn_id, ConnectionClosedReason reason) {
    lock_guard<mutex> guard(online_session->connected_peers_lock);

    net.CloseConnection(conn_id, reason);

    vector<Peer>::iterator peer = GetPeerIt(conn_id);
    if (peer != online_session->connected_peers.end()) {
        const PeerID departed = peer->peer_id;
        SyncLobbySlotDefinitions();
        std::vector<PlayerID> removed;
        for (const auto& entry : online_session->player_states) if (entry.second.peer_id == departed) removed.push_back(entry.first);
        SceneGraph* graph = Engine::Instance()->GetSceneGraph();
        for (PlayerID id : removed) {
            const PlayerState state = online_session->player_states[id];
            if (graph != nullptr) {
                Object* object = graph->GetObjectFromID(state.object_id);
                if (object != nullptr) {
                    if (object->created_on_the_fly) graph->map_editor->RemoveObject(object, graph);
                    else {
                        online_session->free_avatars.push_back(state.object_id);
                        static_cast<MovementObject*>(object)->remote = false;
                        static_cast<MovementObject*>(object)->controlled = false;
                    }
                }
            }
            if (PlayerInput* input = Input::Instance()->GetController(state.controller_id)) {
                input->enabled = false;
                input->key_down.clear();
            }
            ActiveCameras::Instance()->FreeVirtualCameraInstance(state.camera_id);
            online_session->player_inputs.erase(id);
            ReleaseMenuPause(id);
            // Keep the slot and its upgrades available for a replacement human.
            online_session->player_states.erase(id);
            Send<OnlineMessages::RemovePlayerState>(id);
        }
        for (auto ov = owner_overrides.begin(); ov != owner_overrides.end();) {
            if (ov->second.owner == departed) {
                BroadcastOwnerOverride(ov->first, 0, false, 0.0f, departed, true);
                ov = owner_overrides.erase(ov);
            } else ++ov;
        }
        RefreshLobbyAuthorities();
        BroadcastLobby();

        online_session->client_connection_manager.RemoveConnection(peer->peer_id);
        online_session->connected_peers.erase(peer);
    } else {
        LOGW << "Tried closing a connection, but there is no peer assigned to NetConnectionID: " << conn_id << std::endl;
    }
}

void Online::CheckPendingMessages() {
    // Locking online_session->connected_peers_lock here because it's used in some arrays here, and if done more specifically
    // theres a risk for overlapping locks with CheckNewMessages(), causing a full lockup.
    // TODO: Reduce number of locks in multiplayer.
    lock_guard<mutex> guard(online_session->connected_peers_lock);

    {
        lock_guard<mutex> guard(online_session->incoming_messages_lock);

        for (auto& it : online_session->incoming_messages) {
            const auto category = static_cast<OnlineMessageBase*>(it.message.GetData())->cat;
            if (lobby_waiting_ && category != OnlineMessageCategory::TRANSIENT) continue;
            // Overgrowth Online: a guest sending what only the host sends: refused
            if (IsHosting() && HostOnlyMessage(message_handler.GetMessageType(it.message))) {
                if (net_refused++ % 50 == 0) {
                    LOGW << "Overgrowth Online: peer " << (int)it.from << " sent a host's message (type "
                         << (int)message_handler.GetMessageType(it.message) << "): refused" << std::endl;
                }
                continue;
            }
            message_handler.Execute(it.message, it.from);

            // Overgrowth Online: a client's character sounds go to the other clients too
            if (IsHosting()) {
                OnlineMessageType type = message_handler.GetMessageType(it.message);
                if (type == message_handler.GetMessageType<OnlineMessages::AudioPlaySoundLocationMessage>() ||
                    type == message_handler.GetMessageType<OnlineMessages::AudioPlaySoundGroupMessage>() ||
                    type == message_handler.GetMessageType<OnlineMessages::AudioPlayGroupPriorityMessage>() ||
                    type == message_handler.GetMessageType<OnlineMessages::AudioPlaySoundGroupGainMessage>() ||
                    type == message_handler.GetMessageType<OnlineMessages::AudioPlaySoundGroupVoiceMessage>() ||
                    type == message_handler.GetMessageType<OnlineMessages::MaterialSoundEvent>()) {
                    RelayFromPeer(it.message, it.from);
                    ++sounds_from_clients;
                } else if (type == message_handler.GetMessageType<OnlineMessages::SetAvatarPalette>()) {
                    Send(it.message);  // to everyone, and kept for late joiners (its sender ignores its own)
                } else if (type == message_handler.GetMessageType<OnlineMessages::ScriptMessage>()) {
                    RelayScriptMessage(it.message, it.from);  // (a guest's script message: on to its readers)
                } else if (type == message_handler.GetMessageType<OnlineMessages::EditorTransformChange>() &&
                           build_session_ && IsBuilder(ApiPlayerID(it.from)) &&
                           !ClaimedByOther((int)static_cast<OnlineMessages::EditorTransformChange*>(it.message.GetData())->Target(), ApiPlayerID(it.from))) {
                    RelayFromPeer(it.message, it.from);  // (a builder dragging: the others see it move)
                } else if (type == message_handler.GetMessageType<OnlineMessages::BuilderPresence>() && IsBuilder(ApiPlayerID(it.from))) {
                    RelayFromPeer(it.message, it.from);  // (a builder's camera and selection, stamped)
                }
            }
        }

        online_session->incoming_messages.clear();
    }

    if (host_started_level) {
        ApplyPlayerInput();
    }
}

void Online::ApplyPlayerInput() {
    for (auto& it : online_session->player_inputs) {
        // We don't want to apply two inputs of the same key on the same frame
        // Releasing and pressing down the key should not be processed on the same frame
        unordered_map<uint8_t, int> depth;

        for (list<OnlineMessageRef>::iterator i = it.second.begin(); i != it.second.end();) {
            PlayerInputMessage* piks = static_cast<PlayerInputMessage*>(i->GetData());

            // Get player involved in the input, discard input if missing
            if (online_session->player_states.find(it.first) == online_session->player_states.end()) {
                break;
            }

            int controller_id = online_session->player_states[it.first].controller_id;
            PlayerInput* player_input = Input::Instance()->GetController(controller_id);
            if (player_input == nullptr) {
                break;
            }

            if (depth.find(piks->id) != depth.end()) {
                int velocity = piks->count - depth[piks->id];

                // a negative velocity mean't that we pressed and release
                // process this later.
                if (velocity < 0) {
                    i++;
                    continue;
                }

                // this is a first frame down, process all other inputs on the next frame
                if (depth[piks->id] == 1) {
                    i++;
                    continue;
                }
            }

            // process the input
            KeyState& key_state = player_input->key_down[online_session->binding_name_map_[piks->id]];
            depth[piks->id] = piks->count;
            key_state.count = piks->count;
            key_state.depth_count = piks->depth_count;
            key_state.depth = piks->depth;

            // we are done with this input
            it.second.erase(i++);
        }
    }
}

PlayerState Online::GetOwnPlayerState() {
    PlayerState fallback;
    fallback.object_id = -1;
    if (online_session == nullptr) {
        return fallback;
    }
    std::lock_guard<std::mutex> guard(online_session->connected_peers_lock);

    const PeerID own_peer = LocalPeerID();
    auto it = online_session->player_states.find(LocalLobbyLeaderPlayerID());
    if (it != online_session->player_states.end() && it->second.peer_id == own_peer) {
        own_state_missing_logged = false;
        return it->second;
    }
    // A couch's original primary may have left. Transport peer IDs remain
    // stable; they are not logical player IDs after removal or host migration.
    for (const auto& entry : online_session->player_states) {
        if (!entry.second.is_bot && entry.second.peer_id == own_peer) {
            own_state_missing_logged = false;
            return entry.second;
        }
    }

    // Overgrowth Online: a joining client has none until the host assigns it,
    // and the per-frame callers ask meanwhile: said once, not every frame. No
    // character (a default PlayerState's object_id is 1, a real object)
    if (!own_state_missing_logged) {
        own_state_missing_logged = true;
        LOGW << "Tried to get own players state, but there is no state registered for player id: " << std::to_string(online_session->local_player_id) << std::endl;
    }
    return fallback;
}

bool Online::TryGetPlayerState(PlayerState& player_state, ObjectID object_id) const {
    if (IsActive()) {
        for (auto& it : online_session->player_states) {
            if (it.second.object_id == object_id) {
                player_state = it.second;
                return true;
            }
        }
    }

    return false;
}

void Online::AssignNewControllerForPlayer(PlayerID player_id) {
    online_session->player_states[player_id].controller_id = Input::Instance()->AllocateRemotePlayerInput();
    online_session->player_states[player_id].camera_id = ActiveCameras::Instance()->CreateVirtualCameraInstance();
}

size_t Online::CompressData(vector<char>& target_buffer, const void* source_buffer, uint32_t source_size) {
    size_t maxSize = ZSTD_compressBound(source_size);

    if (target_buffer.size() < maxSize) {
        target_buffer.resize(maxSize);
    }

    size_t compressedSize = ZSTD_compressCCtx(zstdCContext,
                                              target_buffer.data(),
                                              target_buffer.size(),
                                              source_buffer,
                                              source_size,
                                              compression_level);

    if (compressedSize > maxSize) {
        LOGE << "Failed to compress data, assumed size was smaller than the real size" << endl;
    }

    target_buffer.resize(compressedSize);

    return compressedSize;
}

// Overgrowth Online: 0 for anything unusable (no size, too big, broken); the
// size a package claims comes from whoever sent it
size_t Online::DecompressData(vector<char>& target_buffer, const void* source_buffer, size_t source_size) {
    const size_t kMaxPackageBytes = 4u << 20;
    size_t decompressed_size = ZSTD_getFrameContentSize(source_buffer, source_size);

    if (decompressed_size == ZSTD_CONTENTSIZE_UNKNOWN || decompressed_size == ZSTD_CONTENTSIZE_ERROR || decompressed_size == 0 ||
        decompressed_size > kMaxPackageBytes) {
        return 0;
    }
    if (target_buffer.size() < decompressed_size) {
        target_buffer.resize(decompressed_size);
    }

    size_t final_decompressed_size = ZSTD_decompressDCtx(zstdDContext, target_buffer.data(), target_buffer.size(), source_buffer, source_size);
    if (ZSTD_isError(final_decompressed_size) || final_decompressed_size != decompressed_size) {
        return 0;
    }
    return final_decompressed_size;
}

uint32_t Online::GetPlayerCount() {
    lock_guard<mutex> guard(online_session->connected_peers_lock);
    return online_session->player_states.size();
}

/// Hosts will add their name here, clients will have their name added by the host later
void Online::BroadcastChatMessage(const string& chat_message) {
    if (IsActive()) {
        if (IsHosting()) {
            if (OnlineUtility::IsCommand(chat_message)) {
                OnlineUtility::HandleCommand(online_session->local_player_id, chat_message);
                AddLocalChatMessage(OnlineUtility::GetPlayerName() + ": " + chat_message);
            } else {
                SendRawChatMessage(OnlineUtility::GetPlayerName() + ": " + chat_message);
            }
        } else {
            SendRawChatMessage(chat_message);
        }
    }
}

void Online::SendRawChatMessage(const string& raw_chat_entry) {
    if (IsActive()) {
        Send<OnlineMessages::ChatEntryMessage>(raw_chat_entry);
        if (IsHosting()) {
            AddLocalChatMessage(raw_chat_entry);
        }
    }
}

vector<PlayerState> Online::GetPlayerStates() {
    if (IsActive()) {
        vector<PlayerState> player_states;
        for (const auto& it : online_session->player_states) {
            player_states.push_back(it.second);
            player_states.back().player_id = it.first;
        }
        std::sort(player_states.begin(), player_states.end(), [](const PlayerState& a, const PlayerState& b) {
            return a.peer_id != b.peer_id ? (a.peer_id == 255 || (b.peer_id != 255 && a.peer_id < b.peer_id)) : a.local_index < b.local_index;
        });
        return player_states;
    }

    vector<PlayerState> empty;
    return empty;
}

void Online::Send(const OnlineMessageRef& message_ref) {
    if (IsActive()) {
        lock_guard<mutex> guard(online_session->outgoing_messages_lock);
        online_session->outgoing_messages.push_back({true, 0, message_ref});
    }
}

void Online::SendTo(NetConnectionID target, const OnlineMessageRef& message_ref) {
    if (IsActive()) {
        lock_guard<mutex> guard(online_session->outgoing_messages_lock);
        online_session->outgoing_messages.push_back({false, target, message_ref});
    }
}

void Online::SendIntFloatScriptParam(uint32_t id, const string& key, const ScriptParam& param) {
    if (param.IsFloat()) {
        Send<OnlineMessages::SPUnionMessage>(id, key, param.GetFloat(), ScriptParam::ScriptParamType::FLOAT, param.editor().type(), param.editor().GetDetails());
    } else {
        Send<OnlineMessages::SPUnionMessage>(id, key, param.GetInt(), ScriptParam::ScriptParamType::INT, param.editor().type(), param.editor().GetDetails());
    }
}

void Online::SendStringScriptParam(uint32_t id, const string& key, const ScriptParam& param) {
    Send<OnlineMessages::SPStringMessage>(id, key, param.GetStringForSocket(), param.editor().type(), param.editor().GetDetails());
}

void Online::SendScriptParam(uint32_t id, const string& key, const ScriptParam& param) {
    if (param.IsString()) {
        SendStringScriptParam(id, key, param);
    } else {
        SendIntFloatScriptParam(id, key, param);
    }
}

void Online::SendScriptParamMap(uint32_t id, const ScriptParamMap& param) {
    for (auto& it : param) {
        SendScriptParam(id, it.first, it.second);
    }
}

bool Online::GetHostAllowsClientEditor() const {
    if (online_session == nullptr)
        return false;
    return online_session->host_session_flags[OnlineFlags::ALLOWSEDITOR];
}

void Online::SetIfHostAllowsClientEditor(bool mode) {
    if (online_session != nullptr) {
        online_session->host_session_flags[OnlineFlags::ALLOWSEDITOR] = mode;
    }
}

void Online::SetDefaultHotJoinCharacter(const string& path) {
    default_hot_join_characte_path = path;
}

string Online::GetDefaultHotJoinCharacter() const {
    return default_hot_join_characte_path;
}

void Online::SessionStarted(bool host_started_the_level) {
    host_started_level = host_started_the_level;
}

bool Online::ForceMapStartOnLoad() const {
    return host_started_level;
}

bool Online::AllClientsReady() {
    lock_guard<mutex> guard(online_session->connected_peers_lock);
    return online_session->client_connection_manager.IsEveryClientLoaded();
}

ScriptParams* Online::GetScriptParamsFromID(ObjectID id) {
    if (Engine::Instance()->GetSceneGraph() != nullptr) {
        if (id == numeric_limits<uint32_t>::max())
            return &Engine::Instance()->GetSceneGraph()->level->script_params();

        Object* o = Engine::Instance()->GetSceneGraph()->GetObjectFromID(id);
        if (o != nullptr)
            return o->GetScriptParams();
    }
    return nullptr;
}

void Online::UpdateMovementObjectFromID(uint32_t id) {
    if (id != numeric_limits<uint32_t>::max()) {
        Object* o = Engine::Instance()->GetSceneGraph()->GetObjectFromID(id);
        if (o != nullptr && o->GetType() == EntityType::_movement_object) {
            ((MovementObject*)o)->UpdateScriptParams();
        }
    }
}

bool Online::SetAvatarCameraAttachedMode(bool mode) {
    return attach_avatar_camera = mode;
}

bool Online::IsAvatarCameraAttached() const {
    return attach_avatar_camera && Engine::Instance()->GetSceneGraph()->map_editor->state_ == MapEditor::kInGame;
}

void Online::SendLevelMessage(const string& msg) {
    int restart_peer = -1, restart_avatar = -1;
    char trailing = 0;
    const int restart_fields = sscanf(msg.c_str(), "ohr %d coop_checkpoint_restart #%d %c", &restart_peer, &restart_avatar, &trailing);
    if (restart_fields >= 2) {
        // SendLevelMessage::Execute inserts the authenticated sender's peer
        // and translates its #avatar token before this local dispatch.
        if (restart_fields == 2 && IsHosting() && delivering_network_level_message && restart_peer >= 0 && restart_peer <= 255 &&
            CanCoopCheckpointRestart(static_cast<PeerID>(restart_peer), restart_avatar)) {
            coop_restart_peer = static_cast<PeerID>(restart_peer);
            coop_restart_avatar = restart_avatar;
        }
        return;
    }
    if (msg.compare(0, 24, "coop_checkpoint_regroup ") == 0) {
        // This notification comes only from the host's authored CheckReset,
        // after its human checkpoint transforms have been restored. Never
        // accept a network request or reflect this private hook to clients.
        int anchor = -1;
        if (IsHosting() && !delivering_network_level_message && coop_regroup_pending &&
            CoopCampaign() && sscanf(msg.c_str() + 24, "%d", &anchor) == 1 && CampaignCharacterOnMainTeam(anchor)) {
            coop_regroup_anchor = anchor;
            coop_regroup_waiting.clear();
            for (const auto& player : GetPlayerStates())
                if (player.object_id >= 0 && player.object_id != anchor && CampaignPlayerOnMainTeam(player.player_id))
                    coop_regroup_waiting.insert(player.object_id);
            coop_regroup_ready = true;
            coop_regroup_next_ms = 0.0;
        }
        return;
    }
    if (msg == "reset" && IsHosting() && !delivering_network_level_message) {
        coop_restart_avatar = -1;
        coop_regroup_pending = host_started_level && CoopCampaign() && CampaignPartySize() > 1;
        coop_regroup_ready = false;
        coop_regroup_anchor = -1; coop_regroup_waiting.clear(); coop_regroup_next_ms = 0.0;
        pending_revives.clear();
    }
    // Overgrowth Online: level scripts' own channel to the clients ("ohl ...")
    if (msg.compare(0, 4, "ohl ") == 0) {
        Send<OnlineMessages::SendLevelMessage>(msg);  // the host's ids are the common ones
        return;
    }

    // we currently only want start_dialogue
    if (msg.find("reset") == string::npos)
        return;  // tutorial is very spammy

    Send<OnlineMessages::SendLevelMessage>(msg);
}

// "#<id>" tokens: our ids to the host's (to_common) or the host's to ours
string Online::TranslateIDs(const string& msg, bool to_common) const {
    string out;
    size_t i = 0;

    while (i < msg.size()) {
        if (msg[i] == '#' && i + 1 < msg.size() && (isdigit((unsigned char)msg[i + 1]) || msg[i + 1] == '-')) {
            size_t j = i + 1;
            if (msg[j] == '-') {
                ++j;
            }
            while (j < msg.size() && isdigit((unsigned char)msg[j])) {
                ++j;
            }
            int id = atoi(msg.substr(i + 1, j - i - 1).c_str());
            if (id >= 0) {
                id = to_common ? GetOriginalID(id) : GetObjectID(id);
            }
            out += "#" + to_string(id);
            i = j;
        } else {
            out += msg[i++];
        }
    }

    return out;
}

// A standing character's position over its ground (aschar.as: legs and char sphere)
static const float kStandHeight = 0.75f;

// A point in a hotspot's box (its local -2..2 on each axis; Hotspot::UpdateCollisionShape)
static vec3 HotspotLocal(Hotspot* h, const vec3& p) {
    return invert(h->GetTransform()) * p;
}

static bool InBox(const vec3& l) {
    return std::fabs(l.x()) <= 2.0f && std::fabs(l.y()) <= 2.0f && std::fabs(l.z()) <= 2.0f;
}

// A fall death checkpoint kills only once the level's progress has reached it (its
// level script acts on the message only then). Before, its box is air over the climb:
// Sky Ark's checkpoint 7 box holds checkpoints 0-4, and every spot there was refused
static bool FallDeathActive(SceneGraph* sg, Hotspot* h, ObjectID context) {
    ScriptParams* params = h->GetScriptParams();
    if (!params->HasParam("checkpoint_id") || !params->HasParam("level_hotspot_id")) {
        return true;
    }
    Object* o = sg->GetObjectFromID(params->ASGetInt("level_hotspot_id"));
    if (o == nullptr || o->GetType() != _hotspot_object) {
        return true;
    }
    Hotspot* level = static_cast<Hotspot*>(o);
    if (!level->HasScript() || !level->ASHasVar("progress")) {
        return true;
    }
    if (context >= 0 && level->HasFunction("int CoopCourseProgressForCharacter(int)")) {
        return level->QueryIntFunction("int CoopCourseProgressForCharacter(int)", context) >= params->ASGetInt("checkpoint_id");
    }
    return level->ASGetIntVar("progress") >= params->ASGetInt("checkpoint_id");
}

bool Online::GroundHazard(const vec3& ground, ObjectID context) const {
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    if (sg == nullptr) {
        return false;
    }
    for (Object* o : sg->hotspots_) {
        if (o == nullptr || o->GetType() != _hotspot_object || !o->enabled_) {
            continue;
        }
        Hotspot* h = static_cast<Hotspot*>(o);
        const string& file = h->GetScriptFile();
        bool water = file.find("wet_cube") != string::npos || file.find("wet_cylinder") != string::npos;
        bool lethal = file.find("kill") != string::npos || file.find("spike") != string::npos ||
                      (file.find("checkpoint") != string::npos && h->GetScriptParams()->HasParam("fall_death") && FallDeathActive(sg, h, context));
        if (water) {
            // Deeper than a wade (the surface is the top of the box), or lethal water
            vec3 l = HotspotLocal(h, ground);
            bool inside = file.find("wet_cylinder") != string::npos ? l.x() * l.x() + l.z() * l.z() <= 4.0f
                                                                      : std::fabs(l.x()) <= 2.0f && std::fabs(l.z()) <= 2.0f;
            if (inside && l.y() <= 2.0f && l.y() >= -2.5f) {
                float surface = (h->GetTransform() * vec3(l.x(), 2.0f, l.z())).y();
                if (surface - ground.y() > 0.5f || h->GetScriptParams()->HasParam("Lethal")) {
                    return true;
                }
            }
        } else if (lethal) {
            // The feet or the body in it
            if (InBox(HotspotLocal(h, ground)) || InBox(HotspotLocal(h, ground + vec3(0.0f, 1.0f, 0.0f)))) {
                return true;
            }
        }
    }
    return false;
}

bool Online::FindSafeSpot(const vec3& base, const vec3& facing, int index, vec3* spot, ObjectID context) {
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    if (sg == nullptr || sg->bullet_world_ == nullptr) {
        return false;
    }
    BulletWorld* world = sg->bullet_world_;
    const vec3 up(0.0f, 1.0f, 0.0f);

    // The ground under the base point (a jump or a step off a ledge: further down)
    vec3 hit;
    if (world->CheckRayCollision(base + up * 0.5f, base - up * 6.0f, &hit) == nullptr) {
        return false;
    }
    const float ground = hit.y();
    float above = base.y() - ground;  // how high a standing character's position sits over its ground
    if (above < 0.3f || above > 1.3f) {
        above = kStandHeight;  // (the base wasn't a standing character)
    }

    vec3 f = facing;
    f.y() = 0.0f;
    f = length_squared(f) > 1e-6f ? normalize(f) : vec3(0.0f, 0.0f, 1.0f);
    vec3 right(-f.z(), 0.0f, f.x());

    // Index 0: the base itself first. Then beside, behind, in front, in three
    // rings; each player starts at its own place in the first
    const float kSide[] = {1.0f, -1.0f, 0.0f, 1.0f, -1.0f, 0.0f, 1.0f, -1.0f};
    const float kBack[] = {0.0f, 0.0f, -1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f};
    const float kRing[] = {1.2f, 2.4f, 3.6f};
    vector<vec3> candidates;
    if (index <= 0) {
        candidates.push_back(vec3(base.x(), ground, base.z()));
    }
    for (float r : kRing) {
        for (int t = 0; t < 8; ++t) {
            int k = (std::max(0, index - 1) + t) % 8;
            vec3 d = right * kSide[k] + f * kBack[k];
            candidates.push_back(vec3(base.x(), ground, base.z()) + normalize(d) * r);
        }
    }

    const vec3 from(base.x(), ground, base.z());
    for (const vec3& c : candidates) {
        bool is_base = length_squared(c - from) < 1e-4f;

        // Nothing in between (a wall, a rock)
        if (!is_base && (world->CheckRayCollision(from + up * 0.6f, c + up * 0.6f) != nullptr ||
                         world->CheckRayCollision(from + up * 1.3f, c + up * 1.3f) != nullptr)) {
            continue;
        }
        // Solid ground at about the same height (no drop, no sea floor)
        vec3 g;
        if (world->CheckRayCollision(c + up * 1.5f, c - up * 2.5f, &g) == nullptr) {
            continue;
        }
        if (!is_base && std::fabs(g.y() - ground) > 0.6f) {
            continue;
        }
        // Room to stand
        if (world->CheckRayCollision(g + up * 0.1f, g + up * 1.8f) != nullptr) {
            continue;
        }
        // Ground all around it (not on the very edge of a drop)
        bool footing = true;
        for (int s = 0; s < 4 && footing; ++s) {
            vec3 o = (s < 2 ? right : f) * (s % 2 == 0 ? 0.45f : -0.45f);
            vec3 g2;
            footing = world->CheckRayCollision(g + o + up * 0.6f, g + o - up * 0.9f, &g2) != nullptr;
        }
        if (!footing || GroundHazard(g, context)) {
            continue;
        }
        *spot = vec3(g.x(), g.y() + above, g.z());
        return true;
    }
    return false;
}

vec3 Online::SafeSpotNear(const vec3& base, const vec3& facing, int index) {
    vec3 spot;
    return FindSafeSpot(base, facing, index, &spot) ? spot : base;
}

// Every quarter second: where each player's character stands safely
void Online::TrackSafeGround(SceneGraph* sg) {
    if (sg == nullptr || sg->bullet_world_ == nullptr || OnlineClockMs() - last_safe_ground_ms < 250.0) {
        return;
    }
    last_safe_ground_ms = OnlineClockMs();
    if (last_safe_level != level_name) {  // (a client may not see ChangeLevel)
        last_safe_level = level_name;
        last_safe_ground.clear();
    }
    for (ObjectID id : PlayerAvatarIDs()) {
        Object* o = sg->GetObjectFromID(id);
        if (o == nullptr || o->GetType() != _movement_object) {
            continue;
        }
        MovementObject* mo = static_cast<MovementObject*>(o);
        if (mo->ASGetIntVar("knocked_out") != 0 || !mo->ASGetBoolVar("on_ground") || mo->ASGetBoolVar("dialogue_control")) {
            continue;
        }
        vec3 g;
        if (sg->bullet_world_->CheckRayCollision(mo->position, mo->position - vec3(0.0f, 1.5f, 0.0f), &g) != nullptr && !GroundHazard(g, mo->GetID())) {
            last_safe_ground[id] = mo->position;
        }
    }
}

// A spot for player number `index` beside the character `anchor_id` (where it
// is, else where it last stood safely), and the way it faces
static bool SpotBeside(Online* online, SceneGraph* sg, ObjectID anchor_id, int index, vec3* spot, vec3* facing) {
    Object* o = sg != nullptr ? sg->GetObjectFromID(anchor_id) : nullptr;
    if (o == nullptr || o->GetType() != _movement_object) {
        return false;
    }
    MovementObject* anchor = static_cast<MovementObject*>(o);
    *facing = anchor->GetFacing();
    if (online->FindSafeSpot(anchor->position, *facing, index, spot, anchor_id)) {
        return true;
    }
    auto it = online->last_safe_ground.find(anchor_id);
    return it != online->last_safe_ground.end() && online->FindSafeSpot(it->second, *facing, index, spot, anchor_id);
}

ObjectID Online::HostAvatarID() const {
    if (online_session == nullptr) {
        return -1;
    }
    // Logical IDs survive host migration; the server's transport peer remains
    // 255. Prefer its decision host, then any surviving seat on that couch.
    auto it = online_session->player_states.find(LobbyHostPlayerID());
    if (it != online_session->player_states.end() && it->second.peer_id == 255 && it->second.object_id >= 0) {
        return it->second.object_id;
    }
    const PlayerState* first = nullptr;
    for (const auto& entry : online_session->player_states) {
        const PlayerState& state = entry.second;
        if (!state.is_bot && state.peer_id == 255 && state.object_id >= 0 &&
            (first == nullptr || state.local_index < first->local_index)) {
            first = &state;
        }
    }
    return first != nullptr ? first->object_id : -1;
}

int Online::GuestIndex(ObjectID id) const {
    if (online_session == nullptr) {
        return 0;
    }
    ObjectID host = HostAvatarID();
    vector<PlayerID> guests;
    for (const auto& it : online_session->player_states) {
        if (it.second.object_id >= 0 && it.second.object_id != host) {
            guests.push_back(it.first);
        }
    }
    std::sort(guests.begin(), guests.end());
    for (size_t k = 0; k < guests.size(); ++k) {
        if (online_session->player_states.at(guests[k]).object_id == id) {
            return (int)k + 1;
        }
    }
    return 0;
}

// ---- Your online character -----------------------------------------------------

void Online::SendAvatarCharacter(ObjectID character, const string& path) {
    if (IsActive() && host_started_level) {
        Send<OnlineMessages::AvatarCharacter>(GetOriginalID(character), path);
    }
}

void Online::ReceiveAvatarCharacter(CommonObjectID character, const string& path, PeerID from) {
    // At once, before the colours sent after it (they are the new character's channels)
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    ObjectID id = GetObjectID(character);
    if (!OnlineUtility::IsSafeCharacterPath(path) || !PeerMayChange(from, id)) {
        LOGW << "Overgrowth Online: a character change from peer " << (int)from << " refused" << std::endl;
        return;
    }
    Object* o = sg != nullptr ? sg->GetObjectFromID(id) : nullptr;
    if (o != nullptr && o->GetType() == _movement_object && !IsLocalAvatar(id)) {
        static_cast<MovementObject*>(o)->ApplyNetworkCharacter(path);
    }
    if (IsHosting()) {
        pending_avatar_characters.push_back(std::make_pair(character, path));  // sent on from LateUpdate
    }
}

void Online::ApplyOwnCharacter(SceneGraph* sg) {
    ApplyLobbyAppearances(sg);
}

// ---- Co-op rules (story campaigns) -------------------------------------------

vector<ObjectID> Online::PlayerAvatarIDs() {
    vector<ObjectID> ids;
    for (const PlayerState& player : GetPlayerStates()) {
        if (player.object_id >= 0) {
            ids.push_back(player.object_id);
        }
    }
    return ids;
}

static bool AvatarUp(SceneGraph* sg, ObjectID id) {
    Object* o = sg != nullptr ? sg->GetObjectFromID(id) : nullptr;
    return o != nullptr && o->GetType() == _movement_object &&
           static_cast<MovementObject*>(o)->ASGetIntVar("knocked_out") == 0;  // aschar.as _awake
}

int Online::CoopRosterSize() const {
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    int count = 0;
    if (sg && online_session) for (const auto& entry : online_session->player_states) {
        Object* object = sg->GetObjectFromID(entry.second.object_id);
        if (object && object->GetType() == _movement_object) ++count;
    }
    return count;
}

bool Online::CanCoopCheckpointRestart(PeerID peer, ObjectID avatar) {
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    if (!IsHosting() || !online_session || !host_started_level || !sg || !sg->level || !CoopCampaign()) return false;
    bool requester = false, main_human = false;
    for (const auto& entry : online_session->player_states) {
        const PlayerState& player = entry.second;
        if (player.is_bot) continue;
        Object* object = sg->GetObjectFromID(player.object_id);
        if (!object || object->GetType() != _movement_object) continue;
        const bool up = AvatarUp(sg, player.object_id);
        if (!up && player.connected && player.peer_id == peer && player.object_id == avatar) requester = true;
        if (CampaignPlayerOnMainTeam(entry.first)) {
            main_human = true;
            if (up) return false;
        }
    }
    return requester && main_human;
}

bool Online::RequestCoopCheckpointRestart(ObjectID avatar) {
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    if (!IsActive() || !host_started_level || !sg || !CoopCampaign()) return false;
    bool mine = false;
    for (const auto& player : GetLocalPlayerStates()) {
        if (player.is_bot || !player.connected ||
            (avatar >= 0 && player.object_id != avatar)) continue;
        Object* object = sg->GetObjectFromID(player.object_id);
        if (object && object->GetType() == _movement_object && !AvatarUp(sg, player.object_id)) {
            avatar = player.object_id; mine = true; break;
        }
    }
    if (!mine) return false;
    if (IsClient()) return SendLevelRequest("ohr coop_checkpoint_restart #" + to_string(avatar));
    if (!CanCoopCheckpointRestart(LocalPeerID(), avatar)) return false;
    coop_restart_peer = LocalPeerID(); coop_restart_avatar = avatar;
    return true;
}

static float CoopPlacementRadius(MovementObject* actor) {
    return 0.1f + 0.35f * std::max(0.1f, actor->rigged_object()->GetCharScale());
}

static bool CoopRegroupSpot(Online* online, SceneGraph* sg, MovementObject* anchor, MovementObject* member, int index,
                           const std::set<ObjectID>& moving, const vector<std::pair<vec3, float>>& reserved, vec3* position) {
    if (!sg->bullet_world_ || !Finite3(anchor->position)) return false;
    const float radius = CoopPlacementRadius(member);
    const vec3 up(0, 1, 0);
    for (int attempt = 0; attempt < 32; ++attempt) {
        vec3 base = anchor->position;
        if (attempt >= 8) {
            const float ring = 1.8f + 1.4f * ((attempt - 8) / 8);
            const float angle = ((index + attempt) % 8) * 0.7853981634f;
            base += vec3(std::cos(angle) * ring, 0, std::sin(angle) * ring);
        }
        vec3 candidate;
        if (!online->FindSafeSpot(base, anchor->GetFacing(), attempt < 8 ? index + attempt : 0, &candidate, anchor->GetID()) ||
            std::fabs(candidate.y() - anchor->position.y()) > 0.6f ||
            sg->bullet_world_->CheckRayCollision(anchor->position, candidate) ||
            sg->bullet_world_->CheckRayCollision(anchor->position + up * 0.6f, candidate + up * 0.6f)) continue;
        bool occupied = false;
        for (Object* object : sg->movement_objects_) {
            auto* actor = static_cast<MovementObject*>(object);
            if (!actor->enabled_ || moving.count(actor->GetID())) continue;
            const vec3 offset = actor->position - candidate;
            const float clearance = radius + CoopPlacementRadius(actor);
            if (std::fabs(offset.y()) < 1.8f && offset.x() * offset.x() + offset.z() * offset.z() < clearance * clearance) { occupied = true; break; }
        }
        if (occupied) continue;
        for (const auto& spot : reserved) {
            const vec3 offset = spot.first - candidate;
            const float clearance = radius + spot.second;
            if (std::fabs(offset.y()) < 1.8f && offset.x() * offset.x() + offset.z() * offset.z() < clearance * clearance) { occupied = true; break; }
        }
        if (!occupied) { *position = candidate; return true; }
    }
    return false;
}

void Online::CoopResetRegroup(SceneGraph* sg) {
    if (!coop_regroup_pending || !coop_regroup_ready || !IsHosting() || !host_started_level ||
        !sg || !sg->level || coop_cutscene || sg->level->DialogueCameraControl() || OnlineClockMs() < coop_regroup_next_ms) return;
    coop_regroup_next_ms = OnlineClockMs() + 350.0;
    MovementObject* anchor = nullptr;
    for (const auto& player : GetPlayerStates()) {
        if (player.is_bot || !CampaignPlayerOnMainTeam(player.player_id) || !AvatarUp(sg, player.object_id)) continue;
        auto* human = static_cast<MovementObject*>(sg->GetObjectFromID(player.object_id));
        if (!anchor || player.object_id == coop_regroup_anchor) anchor = human;
    }
    // Surviving bots may still be at their creation transforms. A human at
    // the authored checkpoint, never a bot, anchors the whole regroup.
    if (!anchor) return;
    const std::set<ObjectID> moving = coop_regroup_waiting;
    vector<std::pair<vec3, float>> reserved;
    int index = 1;
    for (auto it = coop_regroup_waiting.begin(); it != coop_regroup_waiting.end();) {
        const ObjectID id = *it;
        Object* object = sg->GetObjectFromID(id);
        if (!object || object->GetType() != _movement_object || id == anchor->GetID() || !IsPlayerCharacter(id) || !CampaignCharacterOnMainTeam(id)) {
            it = coop_regroup_waiting.erase(it);
            continue;
        }
        auto* member = static_cast<MovementObject*>(object);
        vec3 position;
        if (!CoopRegroupSpot(this, sg, anchor, member, index++, moving, reserved, &position)) { ++it; continue; }
        reserved.push_back({position, CoopPlacementRadius(member)});
        PlaceAvatar(id, position, anchor->GetFacing(), anchor->GetID());
        LOGI << "Overgrowth Online: checkpoint regroup, player character " << id << " beside " << anchor->GetID() << std::endl;
        it = coop_regroup_waiting.erase(it);
    }
    if (coop_regroup_waiting.empty()) coop_regroup_pending = coop_regroup_ready = false;
}

bool Online::AllowScriptReset() {
    if (!IsActive() || !host_started_level) {
        return true;
    }
    if (!IsHosting()) {
        LOGI << "Overgrowth Online: a client does not reset the level, the host does" << std::endl;
        return false;
    }

    // The host's death prompt: not while someone else is still fighting
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    vector<ObjectID> mine = GetLocalAvatarIDs();
    if (!mine.empty() && AvatarUp(sg, mine[0])) {
        return true;  // the host stands: Retry or a script, on purpose
    }
    for (const auto& player : GetPlayerStates()) {
        if (!player.is_bot && CampaignCharacterOnMainTeam(player.object_id) && (mine.empty() || player.object_id != mine[0]) && AvatarUp(sg, player.object_id)) {
            LOGI << "Overgrowth Online: reset held, player character " << player.object_id << " is still up" << std::endl;
            return false;
        }
    }
    return true;
}

bool Online::CoopCampaign() {
    if (coop_campaign_for != level_name + "|" + campaign_id) {
        coop_campaign_for = level_name + "|" + campaign_id;
        coop_campaign = false;
        for (ModInstance* mod : ModLoading::Instance().GetAllMods()) {
            if (!mod->IsActive()) {
                continue;
            }
            for (const ModInstance::Campaign& c : mod->campaigns) {
                if (!campaign_id.empty() && campaign_id == c.id.str()) {
                    // (and Drika's Story and Therium-2: therium_campaign.as)
                    coop_campaign = string(c.main_script.str()).find("linear_campaign") != string::npos || campaign_id == "com-wolfire-drika" ||
                                    campaign_id == "com-wolfire-timbles-therium";
                }
            }
        }
        LOGI << "Overgrowth Online: " << level_name << " (campaign \"" << campaign_id << "\"): co-op story rules "
             << (coop_campaign ? "on" : "off") << std::endl;
    }
    return coop_campaign;
}

void Online::CoopUpdate(SceneGraph* sg) {
    if (host_started_level) {
        CoopCampaign();  // (cached; decided and logged as each level starts, on every machine)
    }
    TrackSafeGround(sg);
    CoopCutsceneUpdate(sg);
    CoopResetRegroup(sg);

    // Revives: a client's own character, as the host asked
    // (one a teammate still drags comes back first: wait for it, a while)
    double now_ms = OnlineClockMs();
    vector<PendingRevive> waiting;
    for (const auto& r : pending_revives) {
        Object* o = sg != nullptr ? sg->GetObjectFromID(r.id) : nullptr;
        if (o == nullptr || o->GetType() != _movement_object) {
            continue;
        }
        if (coop_cutscene && OwnPlayerCharacter(r.id)) {
            waiting.push_back(r);  // after the cutscene (held still in it; its end places us)
        } else if (IsLocalAvatar(r.id)) {
            MovementObject* mo = static_cast<MovementObject*>(o);
            mo->SetNetworkProxy(false);  // (now: its update would only do it later)
            if (now_ms - mo->net_local_since_ms < 350.0 && now_ms - r.queued_ms < 5000.0) {
                // Just home from a teammate's drag: its own script lays the body
                // down first (its ragdoll was the stream's). Stood up at once, its
                // ragdoll stayed where the body lay and pulled it back there (out
                // of the world: dead again)
                waiting.push_back(r);
                continue;
            }
            if (r.course_anchor >= 0 && sg->level) sg->level->Message("coop_course_rebase " + to_string(r.id) + " " + to_string(r.course_anchor));
            ReviveAvatar(mo, r.pos, r.facing);
            if (r.vitals.knocked_out >= 0 && mo->ASHasVar("knocked_out")) {
                if (r.vitals.knocked_out && mo->HasFunction("void Ragdoll(RagdollType)")) mo->Execute("Ragdoll(_RGDL_LIMP);");
                mo->ASSetIntVar("knocked_out", r.vitals.knocked_out);
                mo->ASSetFloatVar("temp_health", r.vitals.temp_health);
                mo->ASSetFloatVar("blood_health", r.vitals.blood_health);
                mo->ASSetFloatVar("permanent_health", r.vitals.permanent_health);
            }
        } else if (OwnPlayerCharacter(r.id) && now_ms - r.queued_ms < 5000.0) {
            waiting.push_back(r);
        }
    }
    pending_revives.swap(waiting);
    CoopZoneRespawn(sg);

    if (!IsHosting() || !host_started_level || sg == nullptr || sg->level == nullptr) {
        coop_all_down_ms = -1.0;
        return;
    }

    if (coop_restart_avatar >= 0) {
        const ObjectID avatar = coop_restart_avatar;
        coop_restart_avatar = -1;
        if (CanCoopCheckpointRestart(coop_restart_peer, avatar)) {
            coop_all_down_ms = -1.0;
            LOGI << "Overgrowth Online: down human " << avatar << " requested a checkpoint restart" << std::endl;
            sg->level->Message("reset");
            sg->level->Message("skip_dialogue");
            return;
        }
    }

    vector<ObjectID> players;
    for (const auto& player : GetPlayerStates())
        if (!player.is_bot && player.object_id >= 0 && CampaignCharacterOnMainTeam(player.object_id)) players.push_back(player.object_id);

    // Every human down for 5 s in a story level: restart the checkpoint. AI cannot
    // revive humans and must not trap them watching a surviving escort bot.
    if (CoopRosterSize() < 2 || players.empty() || !CoopCampaign()) {
        coop_all_down_ms = -1.0;
        return;
    }
    for (ObjectID id : players) {
        if (AvatarUp(sg, id)) {
            coop_all_down_ms = -1.0;
            return;
        }
    }
    if (coop_all_down_ms < 0.0) {
        coop_all_down_ms = OnlineClockMs();
    } else if (OnlineClockMs() - coop_all_down_ms > 5000.0) {
        coop_all_down_ms = -1.0;
        LOGI << "Overgrowth Online: all human teammates are down; restarting the checkpoint" << std::endl;
        sg->level->Message("reset");
        sg->level->Message("skip_dialogue");
    }
}

// Host, from the level's "coop_checkpoint" message (Level::Message): everyone
// who is down gets up beside the one who reached the checkpoint (else the
// host, else another human up), on safe ground. Surviving AI cannot rescue a
// human-team wipe; downed bots are revived beside the same human anchors.
void Online::CoopCheckpoint(ObjectID by) {
    SceneGraph* sg = Engine::Instance()->GetSceneGraph();
    if (!IsHosting() || !host_started_level || sg == nullptr) {
        return;
    }
    vector<ObjectID> players = PlayerAvatarIDs();
    players.erase(std::remove_if(players.begin(), players.end(), [this](ObjectID id) { return !CampaignCharacterOnMainTeam(id); }), players.end());
    std::set<ObjectID> humans;
    for (const auto& player : GetPlayerStates()) if (!player.is_bot && CampaignCharacterOnMainTeam(player.object_id)) humans.insert(player.object_id);
    vector<ObjectID> anchors;
    if (humans.count(by) && AvatarUp(sg, by)) {
        anchors.push_back(by);
    }
    vector<ObjectID> mine = GetLocalAvatarIDs();
    if (!mine.empty() && CampaignCharacterOnMainTeam(mine[0]) && AvatarUp(sg, mine[0])) {
        anchors.push_back(mine[0]);
    }
    for (ObjectID id : players) {
        if (humans.count(id) && AvatarUp(sg, id)) {
            anchors.push_back(id);
        }
    }
    int k = 0;
    for (ObjectID id : players) {
        Object* o = sg->GetObjectFromID(id);
        if (anchors.empty() || o == nullptr || o->GetType() != _movement_object || AvatarUp(sg, id)) {
            continue;
        }
        ++k;
        vec3 pos, facing;
        ObjectID beside = -1;
        for (ObjectID a : anchors) {
            if (SpotBeside(this, sg, a, k, &pos, &facing)) {
                beside = a;
                break;
            }
        }
        if (beside < 0) {
            LOGW << "Overgrowth Online: checkpoint, no safe ground for player character " << id << " (stays down)" << std::endl;
            continue;
        }
        LOGI << "Overgrowth Online: checkpoint, player character " << id << " back up beside " << beside << std::endl;
        if (sg->level) sg->level->Message("coop_course_rebase " + to_string(id) + " " + to_string(beside));
        if (IsLocalAvatar(id)) {
            ReviveAvatar(static_cast<MovementObject*>(o), pos, facing);
        } else {
            Send<OnlineMessages::SendLevelMessage>("ohg revive " + to_string((int)GetOriginalID(id)) + " " +
                                                   to_string(pos.x()) + " " + to_string(pos.y()) + " " + to_string(pos.z()) + " " +
                                                   to_string(facing.x()) + " " + to_string(facing.z()) + " " + to_string((int)GetOriginalID(beside)));
        }
    }
}

void Online::CoopZoneRespawn(SceneGraph* sg) {
    const double kRespawnMs = 4000.0;
    static std::map<ObjectID, double> lost_since;
    if (sg == nullptr || !host_started_level || coop_cutscene || PlayerAvatarIDs().size() < 2 || !CoopCampaign()) {
        lost_since.clear();
        return;
    }
    const double now = OnlineClockMs();
    for (const auto& player : GetLocalPlayerStates()) {
        const ObjectID me = player.object_id;
        if (!CampaignCharacterOnMainTeam(me)) { lost_since.erase(me); continue; }
        Object* object = IsLocalAvatar(me) ? sg->GetObjectFromID(me) : nullptr;
        auto* mo = object && object->GetType() == _movement_object ? static_cast<MovementObject*>(object) : nullptr;
        const bool lost = mo && mo->NetworkVitalsSupported() && mo->ASHasVar("zone_killed") && mo->ASHasVar("fall_death") &&
            mo->ASGetIntVar("knocked_out") != 0 &&
            (mo->ASGetIntVar("zone_killed") != 0 || mo->ASGetBoolVar("fall_death") || mo->position[1] < -90.0f);
        if (!lost) { lost_since.erase(me); continue; }
        auto timer = lost_since.emplace(me, now).first;
        if (now - timer->second < kRespawnMs) continue;
        vector<std::pair<float, ObjectID>> anchors;
        for (const auto& teammate : GetPlayerStates()) {
            const ObjectID id = teammate.object_id;
            if (!teammate.is_bot && id != me && CampaignPlayerOnMainTeam(teammate.player_id) && AvatarUp(sg, id))
                anchors.push_back({distance_squared(static_cast<MovementObject*>(sg->GetObjectFromID(id))->position, mo->position), id});
        }
        std::sort(anchors.begin(), anchors.end());
        bool revived = false;
        for (const auto& anchor : anchors) {
            vec3 position, facing;
            if (SpotBeside(this, sg, anchor.second, std::max(1, GuestIndex(me)), &position, &facing)) {
                if (sg->level) sg->level->Message("coop_course_rebase " + to_string(me) + " " + to_string(anchor.second));
                ReviveAvatar(mo, position, facing);
                lost_since.erase(me);
                revived = true;
                break;
            }
        }
        if (!revived) timer->second = now - kRespawnMs + 1000.0;
    }
}

// Every machine, every frame. The authored story actor keeps its scripted
// choreography. Extra humans, including later joins, wait outside that scene.
void Online::CoopCutsceneUpdate(SceneGraph* sg) {
    const bool cutscene = sg != nullptr && sg->level != nullptr &&
        (sg->level->DialogueCameraControl() || (IsClient() && RemoteCutsceneActive()));
    const ObjectID main = CampaignMainAvatarID();
    // ChangeLevel clears the old objects/hidden IDs before the new scene can
    // reuse their IDs. Its saved state must never be applied to those objects.
    if (!coop_cutscene && coop_hidden.empty()) coop_cutscene_players.clear();
    if (cutscene && main >= 0) {
        for (ObjectID id : PlayerAvatarIDs()) {
            Object* o = id != main ? sg->GetObjectFromID(id) : nullptr;
            if (o == nullptr || o->GetType() != _movement_object) {
                continue;
            }
            MovementObject* actor = static_cast<MovementObject*>(o);
            auto saved = coop_cutscene_players.find(id);
            if (saved == coop_cutscene_players.end()) {
                CutscenePlayerState state;
                state.visible = actor->visible;
                state.position = actor->position;
                if (actor->ASHasVar("dialogue_control")) state.dialogue_control = actor->ASGetBoolVar("dialogue_control");
                if (actor->ASHasVar("coop_cutscene_hold")) state.hold = actor->ASGetBoolVar("coop_cutscene_hold");
                if (auto* position = static_cast<vec3*>(actor->as_context->GetVarPtr("dialogue_position"))) state.dialogue_position = *position;
                if (actor->ASHasVar("dialogue_rotation")) state.dialogue_rotation = actor->ASGetFloatVar("dialogue_rotation");
                if (actor->rigged_object()) {
                    const auto& bones = actor->rigged_object()->skeleton_.physics_bones;
                    state.bones.resize(bones.size());
                    for (size_t bone = 0; bone < bones.size(); ++bone)
                        if (bones[bone].bullet_object) state.bones[bone] = bones[bone].bullet_object->GetTransform();
                }
                saved = coop_cutscene_players.emplace(id, state).first;
                coop_hidden.push_back(id);
                LOGI << "Overgrowth Online: cutscene, player character " << id << " hidden" << std::endl;
            }
            // Do not depend on an enter event: resets and joins can happen in
            // the middle of a dialogue, and received snapshots can show a proxy.
            actor->visible = false;
            actor->position = saved->second.position;
            actor->velocity = vec3(0.0f);
            if (actor->ASHasVar("coop_cutscene_hold")) actor->ASSetBoolVar("coop_cutscene_hold", true);
            if (actor->rigged_object() && !actor->rigged_object()->animated) {
                auto& bones = actor->rigged_object()->skeleton_.physics_bones;
                for (size_t bone = 0; bone < std::min(bones.size(), saved->second.bones.size()); ++bone) {
                    if (BulletObject* body = bones[bone].bullet_object) {
                        body->SetTransform(saved->second.bones[bone]);
                        body->SetLinearVelocity(vec3(0.0f));
                        body->SetAngularVelocity(vec3(0.0f));
                        body->UpdateTransform();
                    }
                }
            }
        }
    }
    const bool changed = coop_cutscene != cutscene;
    coop_cutscene = cutscene;
    if (changed && IsHosting()) BroadcastLobby();
    if (cutscene) return;
    if (coop_cutscene_players.empty()) return;

    std::map<PlayerID, ObjectID> ordered_players;
    for (const auto& player : GetPlayerStates())
        if (player.object_id != main && player.object_id != static_cast<ObjectID>(-1)) ordered_players[player.player_id] = player.object_id;
    std::map<ObjectID, int> placement_slots;
    int placement_index = 1;
    for (const auto& player : ordered_players) placement_slots[player.second] = placement_index++;
    for (const auto& entry : coop_cutscene_players) {
        const ObjectID id = entry.first;
        Object* o = sg != nullptr ? sg->GetObjectFromID(id) : nullptr;
        if (o == nullptr || o->GetType() != _movement_object) continue;
        MovementObject* actor = static_cast<MovementObject*>(o);
        const CutscenePlayerState& saved = entry.second;
        if (actor->ASHasVar("coop_cutscene_hold")) actor->ASSetBoolVar("coop_cutscene_hold", saved.hold);
        if (actor->ASHasVar("dialogue_control")) {
            actor->ASSetBoolVar("dialogue_control", saved.dialogue_control);
        }
        if (auto* position = static_cast<vec3*>(actor->as_context->GetVarPtr("dialogue_position"))) *position = saved.dialogue_position;
        if (actor->ASHasVar("dialogue_rotation")) actor->ASSetFloatVar("dialogue_rotation", saved.dialogue_rotation);
        actor->visible = saved.visible;
        if (!IsLocalAvatar(id) || id == main || saved.dialogue_control || saved.hold || !CampaignCharacterOnMainTeam(id)) continue;
        // Every local extra is placed, not just the client's first player.
        // Keep its combat/health state; this is a teleport, not a revive.
        vec3 position, facing;
        const auto slot = placement_slots.find(id);
        if (SpotBeside(this, sg, main, slot != placement_slots.end() ? slot->second : placement_index++, &position, &facing)) {
            if (sg->level) sg->level->Message("coop_course_rebase " + to_string(id) + " " + to_string(main));
            const vec3 offset = position - actor->position;
            if (actor->rigged_object() && !actor->rigged_object()->animated) {
                for (auto& bone : actor->rigged_object()->skeleton_.physics_bones) {
                    if (BulletObject* body = bone.bullet_object) {
                        mat4 transform = body->GetTransform();
                        transform.SetTranslationPart(transform.GetTranslationPart() + offset);
                        body->SetTransform(transform);
                        body->SetLinearVelocity(vec3(0.0f));
                        body->SetAngularVelocity(vec3(0.0f));
                        body->UpdateTransform();
                    }
                }
            }
            actor->position = position;
            actor->velocity = vec3(0.0f);
            actor->SetRotationFromFacing(facing);
            actor->Execute("SetCameraFromFacing(); FixDiscontinuity();");
        }
        pending_revives.erase(std::remove_if(pending_revives.begin(), pending_revives.end(),
                                             [id](const PendingRevive& revive) { return revive.id == id; }),
                              pending_revives.end());
    }
    coop_hidden.clear();
    coop_cutscene_players.clear();
}

// Every machine, once a frame after the game updates: while our own character
// is down and another player's is up, the camera looks at theirs. The
// character script still turns it (mouse look); only its centre moves, set
// twice so the smoothing goes from our last centre to this one
void Online::CoopSpectateUpdate(SceneGraph* sg) {
    ObjectID me = IsHosting() ? HostAvatarID() : GetOwnPlayerState().object_id;
    Object* mine = sg != nullptr && me >= 0 ? sg->GetObjectFromID(me) : nullptr;
    bool down = mine != nullptr && mine->GetType() == _movement_object &&
                static_cast<MovementObject*>(mine)->ASGetIntVar("knocked_out") != 0;

    vector<ObjectID> up;
    if (down && host_started_level && !coop_cutscene) {
        for (ObjectID id : PlayerAvatarIDs()) {
            if (id != me && AvatarUp(sg, id)) {
                up.push_back(id);
            }
        }
    }
    if (up.empty()) {
        if (spectate_target != -1) {
            LOGI << "Overgrowth Online: spectating stopped" << std::endl;
        }
        spectate_target = -1;
        spectate_name.clear();
        spectate_next = spectate_previous = false;
        return;
    }

    // Keep the same target while it stays up; previous/next wrap the roster.
    auto at = std::find(up.begin(), up.end(), spectate_target);
    ObjectID target = spectate_target;
    if (at == up.end()) {
        float best = 1e30f;
        for (ObjectID id : up) {
            float d = distance_squared(static_cast<MovementObject*>(sg->GetObjectFromID(id))->position,
                                       static_cast<MovementObject*>(mine)->position);
            if (d < best) {
                best = d;
                target = id;
            }
        }
    } else if (spectate_next) {
        target = *(++at == up.end() ? up.begin() : at);
    } else if (spectate_previous) {
        target = *(at == up.begin() ? up.end() - 1 : at - 1);
    }
    spectate_next = spectate_previous = false;

    MovementObject* mo = static_cast<MovementObject*>(sg->GetObjectFromID(target));
    Camera* cam = ActiveCameras::GetCamera(0);  // (ours: a host's other cameras are its players' virtual ones)
    if (cam == nullptr || mo == nullptr) {
        return;
    }
    vec3 center = mo->position + vec3(0.0f, 0.6f, 0.0f);  // (aschar.as: the camera centre over a standing character)
    vec3 facing = cam->GetFacing();
    float dist = std::max(1.5f, std::min(6.0f, cam->GetChaseDistance()));
    vec3 hit;
    if (sg->bullet_world_ != nullptr && sg->bullet_world_->CheckRayCollision(center, center - facing * dist, &hit) != nullptr) {
        dist = std::max(0.4f, distance(center, hit) - 0.25f);  // (a wall behind them: closer)
    }

    if (target != spectate_target) {
        spectate_target = target;
        spectate_name.clear();
        for (const auto& it : online_session->player_states) {
            if (it.second.object_id == target) {
                spectate_name = it.second.playername;
            }
        }
        LOGI << "Overgrowth Online: spectating " << spectate_name << " (character " << target << ")" << std::endl;
        spectate_center = center;  // (a cut, not a glide)
        spectate_distance = dist;
    }
    cam->SetPos(spectate_center);
    cam->SetPos(center);
    cam->SetDistance(spectate_distance);
    cam->SetDistance(dist);
    spectate_center = center;
    spectate_distance = dist;
}

// Client: "ohg revive <common id> x y z"; runs in LateUpdate
void Online::CoopReviveRequest(const string& msg) {
    int cid = 0, anchor = -1;
    float x = 0.0f, y = 0.0f, z = 0.0f, fx = 0.0f, fz = 0.0f;
    SavedVitals vitals;
    int n = sscanf(msg.c_str(), "ohg revive %d %f %f %f %f %f %d %d %f %f %f", &cid, &x, &y, &z, &fx, &fz, &anchor,
                   &vitals.knocked_out, &vitals.temp_health, &vitals.blood_health, &vitals.permanent_health);
    if (n == 11 && (vitals.knocked_out < 0 || vitals.knocked_out > 2 || !std::isfinite(vitals.temp_health) ||
                    !std::isfinite(vitals.blood_health) || !std::isfinite(vitals.permanent_health))) return;
    if (n == 4 || n == 6 || n == 7 || n == 11) {
        pending_revives.push_back({GetObjectID(cid), vec3(x, y, z), vec3(fx, 0.0f, fz), OnlineClockMs(), anchor >= 0 ? GetObjectID(anchor) : -1, vitals});
    }
}

static MovementObject* RestoreCharacter(ObjectID id) {
    SceneGraph* graph = Engine::Instance()->GetSceneGraph();
    Object* object = graph && id >= 0 ? graph->GetObjectFromID(id) : nullptr;
    return object && object->GetType() == _movement_object ? static_cast<MovementObject*>(object) : nullptr;
}

bool Online::CanProgressionRestoreHealth(PlayerID player) const {
    if (!online_session) return false;
    auto seat = online_session->player_states.find(player);
    if (seat == online_session->player_states.end()) return false;
    auto* character = RestoreCharacter(seat->second.object_id);
    return character && character->GetHealthRestoreState().Injured();
}

bool Online::ProgressionRestoreHealth(PlayerID player, float fraction) {
    if (!IsHosting() || !(fraction > 0 && fraction <= 1) || !CanProgressionRestoreHealth(player)) return false;
    auto* character = RestoreCharacter(online_session->player_states.at(player).object_id);
    const bool phase = !character->net_restore_phase;
    character->RequestHealthRestore(phase, fraction);
    if (!local_only_session_) {
        // All peers remember the request in case another machine takes over
        // the character for a throw or a grab while it is in flight.
        std::ostringstream command;
        command << "ohg heal " << GetOriginalID(character->GetID()) << ' ' << int(phase) << ' '
                << std::setprecision(std::numeric_limits<float>::max_digits10) << fraction;
        Send<OnlineMessages::SendLevelMessage>(command.str());
    }
    return true;
}

void Online::ReceiveHealthRestore(CommonObjectID id, bool phase, float fraction) {
    if (!IsClient() || !(fraction > 0 && fraction <= 1)) return;
    if (auto* character = RestoreCharacter(GetObjectID(id))) character->RequestHealthRestore(phase, fraction);
}

// Our player's character (by the player states: a teammate dragging it runs it for now)
bool Online::OwnPlayerCharacter(ObjectID id) const {
    if (online_session == nullptr) {
        return true;
    }
    for (const auto& it : online_session->player_states) {
        if (it.second.object_id == id) {
            return it.second.peer_id == LocalPeerID();
        }
    }
    return false;
}

static bool OwnPlayerCharacterOfAnyone(ObjectID id) {
    Online* online = Online::Instance();
    for (const PlayerState& p : online->GetPlayerStates()) {
        if (p.object_id == id) {
            return true;
        }
    }
    return false;
}

// Host: a player's character up at `pos` (facing `facing`, if any) on the
// machine whose player it is (online arenas: round starts; co-op revives)
void Online::PlaceAvatar(ObjectID id, const vec3& pos, const vec3& facing, ObjectID course_anchor, const SavedVitals* vitals) {
    if (!IsHosting()) {
        return;
    }
    if (!vitals || vitals->knocked_out <= 0) {
        PlayerState seat;
        if (TryGetPlayerState(seat, id)) CommitRespawnTeam(seat.player_id);
    }
    if (OwnPlayerCharacter(id) || (IsLocalAvatar(id) && !OwnPlayerCharacterOfAnyone(id))) {
        pending_revives.push_back({id, pos, facing, OnlineClockMs(), course_anchor, vitals ? *vitals : SavedVitals{}});  // (CoopUpdate, outside the calling script)
    } else {
        std::string message = "ohg revive " + to_string((int)GetOriginalID(id)) + " " + to_string(pos.x()) + " " +
                              to_string(pos.y()) + " " + to_string(pos.z()) + " " + to_string(facing.x()) + " " +
                              to_string(facing.z()) + " " + to_string(course_anchor >= 0 ? (int)GetOriginalID(course_anchor) : -1);
        if (vitals) message += " " + to_string(vitals->knocked_out) + " " + to_string(vitals->temp_health) +
                               " " + to_string(vitals->blood_health) + " " + to_string(vitals->permanent_health);
        Send<OnlineMessages::SendLevelMessage>(message);
    }
}

void Online::ReviveAvatar(MovementObject* mo, const vec3& pos, const vec3& facing) {
    // Stock calls: full health (tutorial.as revive_all), dialogue control on
    // and off stands the body up, then the spot. Hotspots leave it alone a
    // moment (a lethal zone's list of who touches it still has the body)
    mo->net_revive_grace_ms = OnlineClockMs() + 1500.0;
    std::string spot = "vec3(" + to_string(pos.x()) + ", " + to_string(pos.y()) + ", " + to_string(pos.z()) + ")";
    mo->Execute("Recover();");
    if (mo->position[1] < -90.0f || distance(mo->position, pos) > 2.0f) {
        // A body away from the spot: dialogue control's end runs one update
        // where it lies (standing up from the ragdoll puts it there). Out of
        // the world that kills it again (aschar's y < -99), and a body still
        // falling (a kill zone over a drop) or through the floor takes the
        // guest down with it. The whole ragdoll goes to the spot first
        vec3 offset = pos - mo->position;
        for (PhysicsBone& b : mo->rigged_object()->skeleton_.physics_bones) {
            if (b.bullet_object != nullptr) {
                mat4 t = b.bullet_object->GetTransform();
                t.SetTranslationPart(t.GetTranslationPart() + offset);
                b.bullet_object->SetTransform(t);
                b.bullet_object->SetLinearVelocity(vec3(0.0f));
                b.bullet_object->SetAngularVelocity(vec3(0.0f));
                b.bullet_object->UpdateTransform();
            }
        }
        mo->Execute("this_mo.position = " + spot + "; this_mo.velocity = vec3(0.0f);");
    }
    mo->ReceiveScriptMessage("set_dialogue_control true");
    mo->ReceiveScriptMessage("set_dialogue_control false");
    mo->Execute("this_mo.position = " + spot + "; this_mo.velocity = vec3(0.0f);");
    if (length_squared(facing) > 0.01f) {  // turned that way, the camera behind
        vec3 f = normalize(facing);
        mo->Execute("this_mo.SetRotationFromFacing(vec3(" + to_string(f.x()) + ", 0.0f, " + to_string(f.z()) +
                    ")); " + (mo->controlled ? "SetCameraFromFacing(); " : "") + "SetOnGround(true); FixDiscontinuity();");
    }
}

// Client: a level script's request to the host ("ohr ...")
bool Online::SendLevelRequest(const string& msg) {
    if (!IsClient() || msg.compare(0, 4, "ohr ") != 0) {
        return false;
    }
    Send<OnlineMessages::SendLevelMessage>(TranslateIDs(msg, true));
    return true;
}

void Online::UpdateObjects(SceneGraph* scenegraph_) {
    uint32_t wall_ticks = game_timer.GetWallTicks();
    uint32_t tick_delta = wall_ticks - last_update_wall_ticks;
    uint32_t quarter_tick_delta = wall_ticks - last_quarter_update_wall_ticks;

    bool is_quarter_tick = quarter_tick_delta >= tick_period / 4;
    bool is_tick = tick_delta >= tick_period;

    StreamCharacters(scenegraph_);

    // Test bridge tracking (only while a test asks for it)
    if (!track_samples.empty()) {
        double now = OnlineClockMs();

        for (auto& it : track_samples) {
            Object* o = scenegraph_->GetObjectFromID(it.first);
            if (o == nullptr || o->GetType() != _movement_object || it.second.size() >= 20000) {
                continue;
            }

            MovementObject* mo = static_cast<MovementObject*>(o);
            TrackSample s;
            s.clock_ms = now;
            s.render_src_ms = mo->network_proxy ? mo->net_buffer.RenderSrcMs() : now;
            s.position = mo->position;
            s.bones = vec3(0.0f);
            int n = 0;

            for (const PhysicsBone& bone : mo->rigged_object()->skeleton_.physics_bones) {
                if (bone.bullet_object != nullptr) {
                    s.bones += bone.bullet_object->transform.GetTranslationPart();
                    ++n;
                }
            }

            if (n > 0) {
                s.bones /= (float)n;
            }
            it.second.push_back(s);
        }
    }

    if (IsHosting()) {
        if (is_tick) {
            for (auto it = item_stream_sent.begin(); it != item_stream_sent.end();) {
                Object* item = scenegraph_->GetObjectFromID(it->first);
                if (!item || item->GetType() != _item_object) it = item_stream_sent.erase(it);
                else ++it;
            }
            for (Object* o : scenegraph_->objects_) {
                switch (o->GetType()) {
                    case _env_object:
                        // (gear on a character follows its bones everywhere; what a script made
                        // here alone is each machine's own, under other ids there)
                        if (o->online_transform_dirty && !o->online_local && (o->parent == nullptr || o->parent->GetType() != _movement_object)) {
                            Send<OnlineMessages::EnvObjectUpdate>(static_cast<EnvObject*>(o));
                        }
                        break;

                    case _item_object: {
                        ItemObject* item = static_cast<ItemObject*>(o);
                        if (!item->IsHeld() && item->StuckInWhom() == -1) {
                            const mat4 transform = item->GetNetworkTransform();
                            auto previous = item_stream_sent.find(item->GetID());
                            bool changed = previous == item_stream_sent.end();
                            if (!changed) for (int i = 0; i < 16; ++i) {
                                if (std::fabs(transform.entries[i] - previous->second.transform.entries[i]) > 0.0005f) changed = true;
                            }
                            if (changed || OnlineClockMs() - previous->second.sent_ms >= 1000.0) {
                                Send<OnlineMessages::ItemUpdate>(item);
                                item_stream_sent[item->GetID()] = {transform, OnlineClockMs()};
                                ++item_updates_sent;
                            } else {
                                ++item_updates_idle_skipped;
                            }
                        } else {
                            item_stream_sent.erase(item->GetID());
                        }
                        break;
                    }
                }
                o->online_transform_dirty = false;
            }
        }
    } else if (IsClient()) {
        SendPendingItemLaunches(scenegraph_);

        // Ownership: the host does not steer our character by our camera
        // any more; its scripts get a coarse view of it (5 Hz)
        static double last_camera_ms = -1e9;
        if (OnlineClockMs() - last_camera_ms >= 200.0) {
            last_camera_ms = OnlineClockMs();
            SendPlayerCameraState();
        }
        // Send input information every frame, we want to make sure we get the latest.
        SendPlayerInputState();
    }

    if (is_tick) {
        last_update_wall_ticks += tick_delta;
    }

    if (is_quarter_tick) {
        last_quarter_update_wall_ticks += quarter_tick_delta;
    }
}

bool Online::HasFreeAvatars() const {
    return !online_session->free_avatars.empty();
}

uint32_t Online::GetNumberOfFreeAvatars() const {
    return online_session->free_avatars.size();
}

uint8_t Online::GetPlayerLimit() {
    if (Engine::Instance()->GetSceneGraph() != nullptr && Engine::Instance()->GetSceneGraph()->level != nullptr) {
        if (Engine::Instance()->GetSceneGraph()->level->script_params().HasParam("Player Limit")) {
            return Engine::Instance()->GetSceneGraph()->level->script_params().ASGetInt("Player Limit");
        }
        return 8;  // Default to 8 players (arbitrary limit)
    }
    return 1;  // No level, no players
}

bool Online::IsLobbyFull() {
    size_t peers = 0;
    if (online_session != nullptr) {
        lock_guard<mutex> guard(online_session->connected_peers_lock);
        peers = online_session->connected_peers.size();
    }
    // Overgrowth Online: connections still joining count too (a flood of
    // half-open ones can't go past the limit; connection ids are 8 bits)
    return peers >= 254;  // transport peer IDs are bytes; local player IDs are independent
}

void Online::AddFreeAvatarsIds() {
    Engine::Instance()->GetAvatarIds(online_session->free_avatars);
}

void Online::RemoveAllAvatarIds() {
    online_session->free_avatars.clear();
    online_session->taken_avatars.clear();
}

void Online::RemoveFreeAvatarId(uint32_t id) {
    vector<ObjectID>::iterator it = find(online_session->free_avatars.begin(), online_session->free_avatars.end(), id);

    if (it != online_session->free_avatars.end()) {
        online_session->free_avatars.erase(it);
    }
}

void Online::AddFreeAvatarId(uint32_t id) {
    vector<ObjectID>::iterator it = find(online_session->taken_avatars.begin(), online_session->taken_avatars.end(), id);

    if (it == online_session->taken_avatars.end()) {
        online_session->free_avatars.push_back(id);
    }
}

ObjectID Online::GetFreeAvatarID() {
    ObjectID avatarID = -1;
    if (!online_session->free_avatars.empty()) {
        auto front = online_session->free_avatars.begin();
        avatarID = *front;
        online_session->taken_avatars.push_back(avatarID);
        online_session->free_avatars.erase(front);
    }

    return avatarID;
}

void Online::OnConnectionChange(NetFrameworkConnectionStatusChanged* data, bool greeted) {
    if (!IsActive()) {
        // Callbacks already queued by GNS/Steam can arrive after Cancel or a
        // terminal callback. They belong to the retiring session, not a new
        // peer, and must not touch its shutdown queues.
        net.CloseConnection(data->conn_id, ConnectionClosedReason::DISCONNECTED);
        return;
    }
    switch (data->conn_info.connection_state) {
        case NetFrameworkConnectionState::Connecting: {
            if (IsHosting()) {
                bool accept_connection = true;
                if (accept_connection) {
                    int accept_connection_result;
                    bool is_ok = net.AcceptConnection(data->conn_id, &accept_connection_result);

                    if (is_ok) {
                        AddLocalChatMessage(string("Accepted connection: ") + to_string(data->conn_id));
                    } else {
                        string error_string = to_string(data->conn_id) + " failed to accept connection: (" + net.GetResultString(accept_connection_result) + ")";
                        AddLocalChatMessage(error_string);
                        LOGW << error_string << endl;
                    }
                } else {
                    net.CloseConnection(data->conn_id, ConnectionClosedReason::UNSPECIFIED);
                }
            } else {
                // We come here when we have an outward connection from the client.
            }
            break;
        }

        case NetFrameworkConnectionState::ClosedByPeer: {
            ConnectionClosedReason reason = data->conn_info.end_reason;
            CloseConnection(data->conn_id, reason);
            if (IsClient()) {
                QueueStopMultiplayer(true);  // preserve an unfinished handoff for rollback

                if (ConnectionClosedReasonUtil::IsUnusualReason(reason)) {
                    string error = ConnectionClosedReasonUtil::GetErrorMessage(reason);
                    LOGI << "Connection closed by the host: " << error << std::endl;  // (what the player was told)
                    Engine::Instance()->QueueErrorMessage("Connection Closed", error);
                }
            }
            break;
        }

        case NetFrameworkConnectionState::ProblemDetectedLocally: {
            if (IsClient() && direct_alternative_.exchange(false)) {
                net.CloseConnection(data->conn_id, ConnectionClosedReason::DISCONNECTED);
                retry_direct_ = true;
                break;
            }
            ConnectionClosedReason reason = data->conn_info.end_reason;
            CloseConnection(data->conn_id, reason);

            if (IsClient()) {
                // Lost the host: leave the session (it used to stay half open)
                QueueStopMultiplayer(true);

                if (ConnectionClosedReasonUtil::IsUnusualReason(reason)) {
                    string error = ConnectionClosedReasonUtil::GetErrorMessage(reason);
                    Engine::Instance()->QueueErrorMessage("Connection Lost", error);
                }
            }

            break;
        }

        case NetFrameworkConnectionState::FindingRoute: {
            // packages will be dropped in here
            break;
        }

        case NetFrameworkConnectionState::Connected: {
            direct_alternative_ = false;
            AddPeer(data, greeted);
            break;
        }

        default: {
            LOGE << "Online::OnConnectionChange: Connection has unhandeld state" << endl;
            LOGE << data->conn_info.connection_state << endl;
        }
    }
}

void Online::StopListening() {
    for (auto& socket : listen_sockets) {
        net.CloseListenSocket(socket);
    }

    listen_sockets.clear();
}

bool Online::NetFrameworkHasFriendInviteOverlay() const {
    return net.HasFriendInviteOverlay();
}

void Online::ActivateGameOverlayInviteDialog() {
    if (!IsActive()) {
        LOGW << "Attempted to show Game Overlay Invite dialogue while offline!" << std::endl;
        return;
    }

#if ENABLE_STEAMWORKS
    if (!OpenToFriends(true)) {
        LOGE << "Couldn't open invite overlay page" << endl;
    }
#else
    LOGW << "Tried opening a game invite overlay, but we haven't compiled in any support for one." << endl;
#endif
}

// Overgrowth Online (host, Steam): friends reach us through Steam (P2P), the
// lobby carries the invite and "Join Game"; open from the level's start, so
// friends can join without one (Join a friend)
bool Online::OpenToFriends(bool overlay) {
    if (local_only_session_) return false;
#if ENABLE_STEAMWORKS
    SteamworksMatchmaking* matchmaking = Steamworks::Instance()->GetMatchmaking();
    if (matchmaking == nullptr || !IsHosting()) {
        return false;
    }
    if (!p2p_sockets_active) {
        NetListenSocketID listen = net.CreateListenSocketP2P();
        if (listen != 0) {
            listen_sockets.insert(listen);
            p2p_sockets_active = true;
        }
    }
    matchmaking->OpenToFriends(overlay);
    return true;
#else
    return false;
#endif
}

// Overgrowth Online (host, Steam): what friends see in Join a friend: the
// campaign and level, the player count, our mods (they must match)
void Online::UpdateFriendPresence(SceneGraph* scenegraph) {
    if (local_only_session_) return;
#if ENABLE_STEAMWORKS
    SteamworksMatchmaking* matchmaking = Steamworks::Instance()->GetMatchmaking();
    Engine* engine = Engine::Instance();
    ScriptableCampaign* sc = engine->GetCurrentCampaign();
    string game;

    if (matchmaking == nullptr) {
        return;
    }
    if (sc != nullptr) {
        string id = sc->GetCampaignID();
        string level_id = engine->GetCurrentLevelID();
        ModInstance::Campaign campaign = ModLoading::Instance().GetCampaign(id);

        game = campaign.title.str();
        for (const ModInstance::Level& level : campaign.levels) {
            if (level.id.str() == level_id && !level.title.str().empty()) {
                game += (game.empty() ? "" : ": ") + level.title.str();
            }
        }
    }
    if (game.empty() && lobby_waiting_) game = lobby_mode_.empty() ? "Lobby" : "Lobby: " + lobby_mode_;
    if (game.empty() && scenegraph != nullptr) {
        game = scenegraph->level_name_;
    }
    matchmaking->SetHostPresence(game, GetPlayerCount(), OnlineUtility::GetActiveModsDigest(), OnlineUtility::GetActiveModsList());
#endif
}

// Overgrowth Online: Join a friend works (Steam runs, we are signed in)
bool Online::SteamFriendsAvailable() const {
#if ENABLE_STEAMWORKS
    return Steamworks::Instance()->IsConnected() && Steamworks::Instance()->GetMatchmaking() != nullptr;
#else
    return false;
#endif
}

// Overgrowth Online: Join a friend (see SteamworksMatchmaking::FriendGames)
string Online::FriendGames() {
#if ENABLE_STEAMWORKS
    SteamworksMatchmaking* matchmaking = Steamworks::Instance()->GetMatchmaking();
    if (matchmaking != nullptr) {
        return matchmaking->FriendGames(OnlineUtility::GetActiveModsDigest());
    }
#endif
    return "";
}

// Overgrowth Online: the server browser (public games of Overgrowth Online)
void Online::RequestPublicGames() {
#if ENABLE_STEAMWORKS
    SteamworksMatchmaking* matchmaking = Steamworks::Instance()->GetMatchmaking();
    if (matchmaking != nullptr) {
        matchmaking->RequestPublicGames();
    }
#endif
}

string Online::PublicGames() {
#if ENABLE_STEAMWORKS
    SteamworksMatchmaking* matchmaking = Steamworks::Instance()->GetMatchmaking();
    if (matchmaking != nullptr) {
        return matchmaking->PublicGames(OnlineUtility::GetActiveModsDigest());
    }
#endif
    return "none";
}

bool Online::JoinPublicGame(const string& lobby) {
#if ENABLE_STEAMWORKS
    SteamworksMatchmaking* matchmaking = Steamworks::Instance()->GetMatchmaking();
    if (matchmaking != nullptr && !IsActive()) {
        matchmaking->JoinLobby(lobby);
        return true;
    }
#endif
    return false;
}

bool Online::JoinFriend(const string& steam_id) {
#if ENABLE_STEAMWORKS
    SteamworksMatchmaking* matchmaking = Steamworks::Instance()->GetMatchmaking();
    if (matchmaking != nullptr && !IsActive()) {
        return matchmaking->JoinFriend(steam_id);
    }
#endif
    return false;
}

void Online::CreateListenSocketIP(const string& local_address) {
    NetListenSocketID listen_socket = net.CreateListenSocketIP(local_address);
    listen_sockets.insert(listen_socket);
}

void Online::ConnectP2P(uint64_t steam_id) {
    if (!IsActive()) {
        StartMultiplayer(MultiplayerMode::Client);

        NetConnectionID conn_id;

        if (net.ConnectP2P(steam_id, &conn_id) == false) {
            StopMultiplayer();
        } else {
            pending_connection = conn_id;  // (closed if the player cancels: StopMultiplayer)
            has_pending_connection = true;
        }
    }
}

void Online::CloseHostBrowser() { HostDirectory::Close(net); }

void Online::ConnectByIPAddress(const string& address) {
    if (IsActive() || online_session) return;
    StartMultiplayer(MultiplayerMode::Client);
    direct_address_ = address;
    direct_lookup_ = HostDirectory::Resolve(address);
    UpdateDirectConnection();
}

void Online::UpdateDirectConnection() {
    if (direct_lookup_) {
        if (!HostDirectory::Resolved(direct_lookup_, direct_candidates_)) return;
        direct_lookup_.reset();
    } else if (!retry_direct_.exchange(false)) return;
    has_pending_connection = false;
    while (!direct_candidates_.empty()) {
        auto candidate = direct_candidates_.front();
        direct_candidates_.erase(direct_candidates_.begin());
        direct_alternative_ = !direct_candidates_.empty();
#ifdef USE_GNS_NETWORK_FRAMEWORK
        // Leave time for other DNS answers inside the connecting menu deadline.
        bool opened = net.ConnectByIPAddress(candidate, &pending_connection, direct_candidates_.empty() ? 0 : 3000);
#else
        bool opened = net.ConnectByIPAddress(candidate, &pending_connection);
#endif
        if (opened) {
            has_pending_connection = true;
            return;
        }
    }
    Engine::Instance()->QueueErrorMessage("Connection failed", "Could not resolve or connect to " + direct_address_);
    QueueStopMultiplayer();
}

uint8_t Online::GetBindID(string binding_name) {
    return online_session->binding_id_map_[binding_name];
}

void Online::AssignBindID(string binding_name) {
    if (online_session->binding_id_map_.find(binding_name) == online_session->binding_id_map_.end()) {
        online_session->binding_id_map_[binding_name] = ++online_session->binding_id_map_counter_;
        online_session->binding_name_map_[online_session->binding_id_map_[binding_name]] = binding_name;
    } else {
        LOGW << "Binding \"" << binding_name << "\" has been assigned multiple times!" << std::endl;
    }
}

void Online::NetworkDataThread() {
    while (IsActive()) {
        uint64_t sent_before = net_msgs_out.load();
        net.Update();
        // A terminal connection callback can queue shutdown inside Update.
        // Its socket is already closed; do not receive or send on it again.
        if (!IsActive()) break;
        int received = CheckNewMessages();
        if (!IsActive()) break;
        SendMessages();
        if (!IsActive()) break;
        FlushDelayedSends();

        if (received == 0 && net_msgs_out.load() == sent_before) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        message_handler.FreeUnreferencedMessagesOnePass();
    }
}

void Online::ClearOnlineSession() {
    delete online_session;
    online_session = new OnlineSession();
}

void Online::SendMessages() {
    SendMessageObjects();
    if (IsHosting()) {
        SendStateMessages();
    }
}

namespace {
int MessageLane(OnlineMessageType type) {
    static const std::vector<OnlineMessageType> state = {
        message_handler.GetMessageType<OnlineMessages::CharacterSnapshots>(),
        message_handler.GetMessageType<OnlineMessages::ItemUpdate>(),
        message_handler.GetMessageType<OnlineMessages::EnvObjectUpdate>(),
        message_handler.GetMessageType<OnlineMessages::MorphTargetUpdate>(),
        message_handler.GetMessageType<OnlineMessages::CameraTransformMessage>()};
    static const std::vector<OnlineMessageType> cosmetic = {
        message_handler.GetMessageType<OnlineMessages::AudioPlaySoundGroupMessage>(),
        message_handler.GetMessageType<OnlineMessages::AudioPlaySoundGroupGainMessage>(),
        message_handler.GetMessageType<OnlineMessages::AudioPlaySoundGroupRelativeMessage>(),
        message_handler.GetMessageType<OnlineMessages::AudioPlaySoundGroupRelativeGainMessage>(),
        message_handler.GetMessageType<OnlineMessages::AudioPlaySoundGroupVoiceMessage>(),
        message_handler.GetMessageType<OnlineMessages::AudioPlayGroupPriorityMessage>(),
        message_handler.GetMessageType<OnlineMessages::AudioPlaySoundLocationMessage>(),
        message_handler.GetMessageType<OnlineMessages::AudioPlaySoundImpactItemMessage>(),
        message_handler.GetMessageType<OnlineMessages::AudioPlaySoundMessage>(),
        message_handler.GetMessageType<OnlineMessages::MaterialSoundEvent>(),
        message_handler.GetMessageType<OnlineMessages::WhooshSoundMessage>()};
    if (std::find(state.begin(), state.end(), type) != state.end()) return 1;
    if (std::find(cosmetic.begin(), cosmetic.end(), type) != cosmetic.end()) return 2;
    return 0;
}
bool ImmediateControl(OnlineMessageType type) {
    return type == message_handler.GetMessageType<OnlineMessages::HitRequest>() ||
           type == message_handler.GetMessageType<OnlineMessages::HitResult>() ||
           type == message_handler.GetMessageType<OnlineMessages::OwnerOverride>() ||
           type == message_handler.GetMessageType<OnlineMessages::ItemLaunch>();
}
}

void Online::SendMessageObjects() {
    online_session->connected_peers_lock.lock();

    online_session->outgoing_messages_lock.lock();

    // First, send persistent packages, if we see there's a new client who isn't up to date.
    if (host_started_level && IsHosting()) {
        for (auto& peer : online_session->connected_peers) {
            if (online_session->client_connection_manager.IsClientLoaded(peer.peer_id) && online_session->client_connection_manager.HasClientGottenPersistentQueue(peer.peer_id) == false) {
                for (auto& persistent_outgoing_message : online_session->persistent_outgoing_messages) {
                    OnlineMessageBase* omb = static_cast<OnlineMessageBase*>(message_handler.GetMessageData(persistent_outgoing_message));

                    if (omb != nullptr) {
                        PackageHeader package_header;

                        package_header.package_type = PackageHeader::Type::MESSAGE_OBJECT;
                        package_header.message_ref = persistent_outgoing_message;

                        binn* l = package_header.Serialize();

                        size_t compressed_size = CompressData(compressed_serialization_buffer, binn_ptr(l), binn_size(l));

                        binn_free(l);

                        SendMessageToConnection(peer.conn_id, compressed_serialization_buffer.data(), compressed_size, true, false);
                    } else {
                        LOGE << "Package data pointer was null, this is unexpected and odd." << endl;
                    }
                }
                online_session->client_connection_manager.SetClientGottenPersistentQueue(peer.peer_id);
            }
        }
    }

    // Send the standard message queues. Store away persistent messages for future client peers if we are host.
    for (int i = 0; i < online_session->outgoing_messages.size(); i++) {
        OnlineSession::OutgoingMessage& outgoing_message = online_session->outgoing_messages[i];
        OnlineMessageBase* omb = static_cast<OnlineMessageBase*>(message_handler.GetMessageData(outgoing_message.message));

        if (omb != nullptr) {
            PackageHeader package_header;

            package_header.package_type = PackageHeader::Type::MESSAGE_OBJECT;
            package_header.message_ref = outgoing_message.message;

            binn* l = package_header.Serialize();

            size_t compressed_size = CompressData(compressed_serialization_buffer, binn_ptr(l), binn_size(l));

            binn_free(l);

            for (auto& peer : online_session->connected_peers) {
                bool send_message = true;

                if (outgoing_message.broadcast == false && outgoing_message.target != peer.conn_id) {
                    send_message = false;
                    // Don't send packags to client peers who have recently connected, but hasn't loaded the level, or finished getting the persistent queue yet.
                } else if (IsHosting() && omb->cat != OnlineMessageCategory::TRANSIENT && online_session->client_connection_manager.HasClientGottenPersistentQueue(peer.peer_id) == false) {
                    send_message = false;
                }

                if (send_message) {
                    const auto type = message_handler.GetMessageType(outgoing_message.message);
                    const int lane = MessageLane(type);
                    SendMessageToConnection(peer.conn_id, compressed_serialization_buffer.data(), compressed_size,
                                            omb->reliable_delivery && lane != 2,
                                            ImmediateControl(type) || i + 1 == online_session->outgoing_messages.size(), lane);
                }
            }

            if (IsHosting()) {
                if (omb->cat == OnlineMessageCategory::LEVEL_PERSISTENT) {
                    // Overgrowth Online: a joiner needs a character's latest file only,
                    // not every one it had (the arena randomizer switches each round:
                    // a late joiner rebuilt every rig of every round, then crashed)
                    const OnlineMessageType avatar_character = message_handler.GetMessageType<OnlineMessages::AvatarCharacter>();
                    if (message_handler.GetMessageType(outgoing_message.message) == avatar_character) {
                        CommonObjectID character = static_cast<OnlineMessages::AvatarCharacter*>(omb)->character;
                        std::vector<OnlineMessageRef>& stored = online_session->persistent_outgoing_messages;
                        for (int k = (int)stored.size() - 1; k >= 0; --k) {
                            if (message_handler.GetMessageType(stored[k]) == avatar_character &&
                                static_cast<OnlineMessages::AvatarCharacter*>(message_handler.GetMessageData(stored[k]))->character == character) {
                                stored.erase(stored.begin() + k);
                            }
                        }
                    }
                    if (message_handler.GetMessageType(outgoing_message.message) == message_handler.GetMessageType<OnlineMessages::CampaignScale>()) {
                        auto& stored = online_session->persistent_outgoing_messages;
                        const auto character = static_cast<OnlineMessages::CampaignScale*>(omb)->character;
                        stored.erase(std::remove_if(stored.begin(), stored.end(), [character](const OnlineMessageRef& old) {
                            return message_handler.GetMessageType(old) == message_handler.GetMessageType<OnlineMessages::CampaignScale>() &&
                                static_cast<OnlineMessages::CampaignScale*>(old.GetData())->character == character;
                        }), stored.end());
                    }
                    online_session->persistent_outgoing_messages.push_back(outgoing_message.message);
                }
            }
        } else {
            LOGE << "Package data pointer was null, this is unexpected and odd." << endl;
        }
    }

    online_session->outgoing_messages.clear();
    online_session->outgoing_messages_lock.unlock();
    online_session->connected_peers_lock.unlock();
}

// Main thread only (LateUpdate): CloseConnectionImmediate removes the player's
// character from the scene (scripts, GL resources). It used to run on the
// network thread, which crashed the host when a player dropped.
void Online::HandleConnectionsToBeClosed() {
    vector<ConnectionToBeClosed> todo;
    {
        lock_guard<mutex> guard(close_queue_lock);

        while (online_session->connections_waiting_to_be_closed.empty() == false) {
            todo.push_back(online_session->connections_waiting_to_be_closed.front());
            online_session->connections_waiting_to_be_closed.pop();
        }
    }

    for (const ConnectionToBeClosed& connection : todo) {
        CloseConnectionImmediate(connection.conn_id, connection.reason);
    }
}

static double NetSimNowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Online::SendMessageToConnection(NetConnectionID conn_id, char* buffer, uint32_t bytes, bool reliable, bool flush, int lane) {
    int latency = net_sim_latency_ms.load() + net_sim_conn_latency_ms[conn_id].load();
    int jitter = net_sim_jitter_ms.load() + net_sim_conn_jitter_ms[conn_id].load();
    float loss = net_sim_loss.load();

    if (latency <= 0 && jitter <= 0 && loss <= 0.0f && net_sim_queue.empty()) {
        net_bytes_out += bytes;
        ++net_msgs_out;
#ifdef USE_GNS_NETWORK_FRAMEWORK
        net.SendMessageToConnection(conn_id, buffer, bytes, reliable, flush, lane);
#else
        net.SendMessageToConnection(conn_id, buffer, bytes, reliable, flush);
#endif
        return;
    }

    if (!reliable && loss > 0.0f && (float)rand() / (float)RAND_MAX < loss) {
        ++net_sim_dropped;
        return;
    }

    double release = NetSimNowMs() + latency + (jitter > 0 ? rand() % (jitter + 1) : 0);

    for (auto it = net_sim_queue.rbegin(); it != net_sim_queue.rend(); ++it) {
        if (it->conn_id == conn_id && it->lane == lane) {
            release = std::max(release, it->release_ms);  // keep order within each lane
            break;
        }
    }

    net_sim_queue.push_back({conn_id, std::vector<char>(buffer, buffer + bytes), reliable, release, lane});
}

void Online::FlushDelayedSends() {
    if (net_sim_queue.empty()) {
        return;
    }

    double now = NetSimNowMs();
    lock_guard<mutex> guard(online_session->connected_peers_lock);

    for (auto it = net_sim_queue.begin(); it != net_sim_queue.end();) {
        if (it->release_ms > now) {
            ++it;
            continue;
        }

        bool connected = false;

        for (auto& peer : online_session->connected_peers) {
            connected = connected || peer.conn_id == it->conn_id;
        }

        if (connected) {
            net_bytes_out += it->data.size();
            ++net_msgs_out;
#ifdef USE_GNS_NETWORK_FRAMEWORK
            net.SendMessageToConnection(it->conn_id, it->data.data(), (uint32_t)it->data.size(), it->reliable, true, it->lane);
#else
            net.SendMessageToConnection(it->conn_id, it->data.data(), (uint32_t)it->data.size(), it->reliable, true);
#endif
        }

        it = net_sim_queue.erase(it);
    }
}

void Online::SendStateMessages() {
    lock_guard<mutex> guard(online_session->connected_peers_lock);
    for (auto& conn : online_session->connected_peers) {
        if (conn.should_send_state_messages) {
            {
                lock_guard<mutex> guard(online_session->state_packages_lock);
                for (auto& package : online_session->state_packages) {
                    SendTo<OnlineMessages::AngelscriptData>(conn.conn_id, package.first, package.second.data, true);
                }
            }

            conn.should_send_state_messages = false;
        }
    }
}

int Online::CheckNewMessages() {
    int received = 0;
    // we are locking over a big segment and I/O, but it's not dangerous
    // calls that could be waiting are not time sensitive.
    lock_guard<mutex> guard(online_session->connected_peers_lock);

    // static SteamNetworkingMessage_t ** msg = (SteamNetworkingMessage_t **)malloc(sizeof(SteamNetworkingMessage_t*) * 1);
    NetworkingMessage msg;

    for (auto& it : online_session->connected_peers) {
      for (int pass = 0; pass < 1024; ++pass) {
        int nrOfMessages = net.ReceiveMessageOnConnection(it.conn_id, &msg);

        if (nrOfMessages == -1) {
            LOGE << "Invalid connection handle: " << it.conn_id << endl;
        }

        if (nrOfMessages <= 0) {
            break;
        }

        received += nrOfMessages;

        for (int i = 0; i < nrOfMessages; i++) {
            net_bytes_in += msg.GetSize();
            ++net_msgs_in;
            PackageHeader package_header;
            static vector<char> data;
            size_t bytes = DecompressData(data, msg.GetData(), msg.GetSize());
            int binn_bytes = (int)bytes;
            if (bytes == 0 || !binn_is_valid_ex(data.data(), nullptr, nullptr, &binn_bytes)) {
                if (net_malformed++ % 100 == 0) {
                    LOGW << "Overgrowth Online: a malformed package from peer " << (int)it.peer_id << " dropped" << endl;
                }
                msg.Release();
                continue;  // (not parsed: the size and the structure are the sender's word)
            }
            package_header.Deserialize(data.data());

            if (package_header.package_type == PackageHeader::Type::MESSAGE_OBJECT) {
                online_session->incoming_messages_lock.lock();
                online_session->incoming_messages.push_back({it.peer_id, package_header.message_ref});
                online_session->incoming_messages_lock.unlock();
            } else {
                LOGE << "Unrecognized package type: " << (int)package_header.package_type << endl;
            }
            msg.Release();
        }
      }
    }

    return received;
}

int Online::GetPeerTransportPing(NetConnectionID conn_id) {
    ConnectionStatus status;
    net.GetConnectionStatus(conn_id, &status);
    return status.ms_ping;
}

binn* PackageHeader::Serialize() {
    binn* l = binn_list();

    binn_list_add_int8(l, (int8_t)package_type);
    if (package_type == Type::MESSAGE_OBJECT) {
        binn_list_add_int8(l, (int8_t)message_handler.GetMessageType(message_ref));
        binn* serialized_object = message_handler.Serialize(message_ref);
        if (serialized_object != nullptr) {
            binn_list_add_object(l, serialized_object);
        } else {
            LOGE << "Serialization of PackageHeader message resulted in a nullptr" << endl;
        }
        binn_free(serialized_object);
    }

    return l;
}

void PackageHeader::Deserialize(void* data) {
    // Do a raw read, don't worry about copying the data first.
    binn* l = (binn*)data;

    int pos = 1;

    int8_t v_package_type;
    if (binn_list_get_int8(l, pos++, &v_package_type) == false) {
        LOGE << "Failed to read package type from binn message" << endl;
    }
    this->package_type = (Type)v_package_type;

    if (package_type == Type::MESSAGE_OBJECT) {
        int8_t message_type = -1;
        void* serialized_object = nullptr;
        // Overgrowth Online: the type indexes the handlers: in range or nothing
        if (!binn_list_get_int8(l, pos++, &message_type) || message_type < 0 || message_type >= OnlineMessageHandler::COUNT ||
            !binn_list_get_object(l, pos++, &serialized_object)) {
            package_type = (Type)-1;
            return;
        }

        if (serialized_object != nullptr) {
            message_ref = message_handler.Deserialize((OnlineMessageType)message_type, (binn*)serialized_object);
        } else {
            LOGE << "Got a nullptr when trying to fetch a MESSAGE_OBJECT binn from a PackageHeader" << endl;
        }
    }
}
