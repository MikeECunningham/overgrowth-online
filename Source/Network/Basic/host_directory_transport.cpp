// Read a direct host's TCP greeting without blocking the browser on connect or recv.
// License: Apache-2.0
#ifdef USE_BASIC_NETWORK_FRAMEWORK
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <Network/Basic/basic_net_framework.h>
#include <Online/host_directory.h>

namespace {
#ifdef _WIN32
using Socket = SOCKET;
const Socket invalid = INVALID_SOCKET;
bool Nonblocking(Socket fd) { u_long yes = 1; return ioctlsocket(fd, FIONBIO, &yes) == 0; }
void Close(Socket fd) { closesocket(fd); }
bool Pending() { int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
bool Writable(Socket fd) {
    fd_set write, error;
    FD_ZERO(&write); FD_SET(fd, &write);
    FD_ZERO(&error); FD_SET(fd, &error);
    timeval zero{};
    return select(0, nullptr, &write, &error, &zero) > 0;
}
using SockLen = int;
#else
using Socket = int;
const Socket invalid = -1;
bool Nonblocking(Socket fd) { return fcntl(fd, F_SETFL, O_NONBLOCK) == 0; }
void Close(Socket fd) { close(fd); }
bool Pending() { return errno == EINPROGRESS || errno == EAGAIN || errno == EWOULDBLOCK; }
bool Writable(Socket fd) { pollfd wait{fd, POLLOUT, 0}; return poll(&wait, 1, 0) > 0; }
using SockLen = socklen_t;
#endif
}

unsigned BasicNetFramework::BeginHostProbe(const std::string& address) {
    auto split = address.find(':');
    if (split == std::string::npos || split != address.rfind(':')) return 0;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    if (inet_pton(AF_INET, address.substr(0, split).c_str(), &addr.sin_addr) != 1) return 0;
    addr.sin_port = htons(uint16_t(std::stoi(address.substr(split + 1))));
    Socket fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd == invalid) return 0;
    if (!Nonblocking(fd) || (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 && !Pending())) {
        Close(fd);
        return 0;
    }
    do { ++next_probe; } while (!next_probe || probes.count(next_probe));
    probes[next_probe] = {static_cast<uintptr_t>(fd), SDL_GetTicks(), -1, {}};
    return next_probe;
}
int BasicNetFramework::PollHostProbe(unsigned id, Json::Value& status) {
    auto it = probes.find(id);
    if (it == probes.end()) return -1;
    auto& p = it->second;
    Socket fd = static_cast<Socket>(p.socket);
    if (p.ping < 0) {
        if (!Writable(fd)) return 0;
        int err = 0;
        SockLen len = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&err), &len) != 0 || err) return -1;
        p.ping = int(SDL_GetTicks() - p.started);
    }
    char buf[2052];
    int count = recv(fd, buf, sizeof(buf), 0);
    if (count <= 0) return count < 0 && Pending() ? 0 : -1;
    p.data.insert(p.data.end(), buf, buf + count);
    if (p.data.size() < 4) return 0;
    size_t size = uint8_t(p.data[0]) * 256u + uint8_t(p.data[1]);
    if (size > 2048 || !size || p.data[2] || p.data[3]) return -1;
    if (p.data.size() < size + 4) return 0;
    if (!HostDirectory::ReadHello(p.data.data() + 4, size, status)) status["state"] = "unknown";
    status["ping"] = p.ping;
    return 1;
}
void BasicNetFramework::CloseHostProbe(unsigned id) {
    auto it = probes.find(id);
    if (it == probes.end()) return;
    Close(static_cast<Socket>(it->second.socket));
    probes.erase(it);
}
#endif
