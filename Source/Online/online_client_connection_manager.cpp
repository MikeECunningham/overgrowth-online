//-----------------------------------------------------------------------------
//           Name: online_client_connection_manager.cpp
//      Developer: Wolfire Games LLC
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
#include "online_client_connection_manager.h"

#include <Online/online_datastructures.h>
#include <Online/online_connection_states.h>

#include <Online/Message/pcs_build_version_message.h>
#include <Online/Message/pcs_loading_completed_message.h>
#include <Online/Message/pcs_client_parameters_message.h>

#include <Online/online.h>

bool ClientConnectionManager::IsEveryClientLoaded() const {
    for (auto& it : connection_states) {
        if (!it.second.actor.finished_loading) {
            return false;
        }
    }
    return true;
}

bool ClientConnectionManager::HasClientGottenPersistentQueue(const PeerID peer_id) const {
    if (HasConnection(peer_id))
        return connection_states.at(peer_id).actor.finished_sending_persistent_queue;

    LOGW << "Attempted to query persistent queue state of a non-connected client. This will always return false!" << std::endl;
    return false;
}

bool ClientConnectionManager::IsClientLoaded(const PeerID peer_id) const {
    if (HasConnection(peer_id))
        return connection_states.at(peer_id).actor.finished_loading;

    LOGW << "Attempted to query loading state of a non-connected client. This will always return false!" << std::endl;
    return false;
}

bool ClientConnectionManager::HasConnection(const PeerID peer_id) const {
    return connection_states.find(peer_id) != connection_states.end();
}

void ClientConnectionManager::Update() {
    for (auto& it : connection_states) {
        it.second.Update();
    }
}

void ClientConnectionManager::RemoveConnection(const PeerID peer_id) {
    connection_states.erase(peer_id);
}

void ClientConnectionManager::AddConnection(const PeerID peer_id, const NetConnectionID net_connection_id, bool greeted) {
    connection_states.emplace(std::piecewise_construct, std::make_tuple(peer_id), std::make_tuple(new StateVersionCheck(), PendingConnection(net_connection_id, greeted)));
}

void ClientConnectionManager::ResetConnections() {
    OnlineSession* session = Online::Instance()->online_session;
    lock_guard<mutex> guard(session->connected_peers_lock);
    connection_states.clear();
    for (const auto& peer : session->connected_peers) {
        PendingConnection pending(peer.conn_id);
        bool admitted = false;
        for (const auto& player : Online::Instance()->GetPlayerStates()) if (player.peer_id == peer.peer_id) {
            admitted = true;
            if (pending.player_name.empty() || player.local_index == 0) pending.player_name = player.playername;
        }
        pending.player_id = peer.peer_id;
        // A campaign changes its world, not its membership. Repeating admission
        // discarded client rosters and temporarily reassigned local devices.
        BaseState<PendingConnection>* state = admitted ? static_cast<BaseState<PendingConnection>*>(new StateSync()) : new StateVersionCheck();
        connection_states.emplace(std::piecewise_construct, std::make_tuple(peer.peer_id), std::make_tuple(state, pending));
    }
}

void ClientConnectionManager::ParkConnectionsInLobby() {
    OnlineSession* session = Online::Instance()->online_session;
    lock_guard<mutex> guard(session->connected_peers_lock);
    connection_states.clear();
    for (const auto& peer : session->connected_peers) {
        PendingConnection pending(peer.conn_id);
        pending.player_id = peer.peer_id;
        connection_states.emplace(std::piecewise_construct, std::make_tuple(peer.peer_id),
                                  std::make_tuple(new StateLobbyWaiting(), pending));
    }
}

void ClientConnectionManager::ApplyPackage(const PeerID peer_id, PCSBuildVersionMessage* build_version) {
    connection_states[peer_id].actor.received_version = true;
    connection_states[peer_id].actor.build_id = build_version->build_id;
    connection_states[peer_id].actor.oo_version = build_version->oo_version;
}

void ClientConnectionManager::ApplyPackage(const PeerID peer_id, PCSLoadingCompletedMessage* loading_completed) {
    connection_states[peer_id].actor.finished_loading = true;
}

void ClientConnectionManager::ApplyPackage(const PeerID peer_id, PCSClientParametersMessage* client_parameters) {
    connection_states[peer_id].actor.player_name = client_parameters->player_name;
    connection_states[peer_id].actor.active_mods_string = client_parameters->enabled_mods_string;
    connection_states[peer_id].actor.local_names = client_parameters->local_names;
    connection_states[peer_id].actor.local_screens = client_parameters->local_screens;
    connection_states[peer_id].actor.migration_token = client_parameters->migration_token;
    connection_states[peer_id].actor.migration_origin_peer = client_parameters->migration_origin_peer;
    connection_states[peer_id].actor.received_client_params = true;
}

void ClientConnectionManager::SetClientGottenPersistentQueue(const PeerID peer_id) {
    connection_states[peer_id].actor.finished_sending_persistent_queue = true;
}
