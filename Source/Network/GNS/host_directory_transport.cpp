// License: Apache-2.0
#include <Network/GNS/gns_net_framework.h>
#ifdef USE_GNS_NETWORK_FRAMEWORK
#include <Online/host_directory.h>
#include <Online/online.h>
#include <algorithm>

unsigned GNSNetFramework::BeginHostProbe(const std::string& numeric_address) {
    SteamNetworkingIPAddr addr;
    if (!isns || !addr.ParseString(numeric_address.c_str())) return 0;
    // No gameplay ID, online session, or lobby controller is allocated for a probe.
    return isns->ConnectByIPAddress(addr, 0, nullptr);
}
void GNSNetFramework::CloseHostProbe(unsigned conn) {
    if (isns && conn) isns->CloseConnection(conn, int(ConnectionClosedReason::DISCONNECTED), nullptr, false);
}
int GNSNetFramework::PollHostProbe(unsigned conn, Json::Value& status) {
    SteamNetConnectionInfo_t info{};
    if (!isns || !isns->GetConnectionInfo(conn, &info) || info.m_eState < 0 ||
        info.m_eState == k_ESteamNetworkingConnectionState_ClosedByPeer ||
        info.m_eState == k_ESteamNetworkingConnectionState_ProblemDetectedLocally) return -1;
    SteamNetworkingMessage_t* msg = nullptr;
    if (isns->ReceiveMessagesOnConnection(conn, &msg, 1) <= 0) return 0;
    if (!HostDirectory::ReadHello(msg->GetData(), msg->GetSize(), status)) status["state"] = "unknown";
    msg->Release();
    SteamNetConnectionRealTimeStatus_t link{};
    if (isns->GetConnectionRealTimeStatus(conn, &link, 0, nullptr) == k_EResultOK && link.m_nPing >= 0)
        status["ping"] = link.m_nPing;
    return 1;
}

bool GNSNetFramework::HandleGreetingStatus(SteamNetConnectionStatusChangedCallback_t* data) {
    std::lock_guard<std::recursive_mutex> guard(maps_lock);
    auto conn = data->m_hConn;
    auto it = greeting_connections.find(conn);
    if (it == greeting_connections.end()) {
        SteamNetworkingIPAddr address;
        if (data->m_info.m_eState != k_ESteamNetworkingConnectionState_Connecting ||
            data->m_info.m_hListenSocket == k_HSteamListenSocket_Invalid ||
            !isns->GetListenSocketAddress(data->m_info.m_hListenSocket, &address) ||
            std::none_of(listen_socket_map.begin(), listen_socket_map.end(), [&](const std::pair<const NetListenSocketID, HSteamListenSocket>& l) {
                return l.second == data->m_info.m_hListenSocket;
            })) return false;
        if (greeting_connections.size() >= 64 || isns->AcceptConnection(conn) != k_EResultOK)
            isns->CloseConnection(conn, int(ConnectionClosedReason::LOBBY_FULL), nullptr, false);
        else greeting_connections[conn] = {utils->GetLocalTimestamp(), false};
        return true;
    }
    if (data->m_info.m_eState == k_ESteamNetworkingConnectionState_Connected) {
        auto packet = HostDirectory::Hello();
        it->second.sent = !packet.empty() && isns->SendMessageToConnection(conn, packet.data(), uint32_t(packet.size()),
            k_nSteamNetworkingSend_ReliableNoNagle, nullptr) == k_EResultOK;
        if (!it->second.sent) {
            isns->CloseConnection(conn, 0, nullptr, false);
            greeting_connections.erase(it);
        }
    } else if (data->m_info.m_eState == k_ESteamNetworkingConnectionState_ClosedByPeer ||
               data->m_info.m_eState == k_ESteamNetworkingConnectionState_ProblemDetectedLocally) {
        isns->CloseConnection(conn, 0, nullptr, false);
        greeting_connections.erase(it);
    }
    return true;
}
void GNSNetFramework::UpdateGreetings() {
    std::lock_guard<std::mutex> dispatch(status_lock);
    std::vector<NetConnectionID> joining;
    {
        std::lock_guard<std::recursive_mutex> guard(maps_lock);
        if (greeting_connections.empty()) return;
        auto now = utils->GetLocalTimestamp();
        for (auto it = greeting_connections.begin(); it != greeting_connections.end();) {
            auto conn = it->first;
            SteamNetworkingMessage_t* msg = nullptr;
            if (it->second.sent && isns->ReceiveMessagesOnConnection(conn, &msg, 1) > 0) {
                if (connection_id_map.size() >= 254) {
                    msg->Release();
                    isns->CloseConnection(conn, int(ConnectionClosedReason::LOBBY_FULL), nullptr, false);
                } else {
                    auto id = GetFreeConnectionID();
                    connection_id_map[id] = conn;
                    connection_id_map_reverse[conn] = id;
                    first_messages[id] = msg;
                    ConfigureGameLanes(conn);
                    joining.push_back(id);
                }
            } else if (now - it->second.accepted_at > 15000000) isns->CloseConnection(conn, 0, nullptr, false);
            else { ++it; continue; }
            it = greeting_connections.erase(it);
        }
    }
    for (auto id : joining) {
        NetFrameworkConnectionStatusChanged event{};
        event.conn_id = id;
        event.conn_info.connection_state = NetFrameworkConnectionState::Connected;
        online->OnConnectionChange(&event, true);
    }
}
#endif
