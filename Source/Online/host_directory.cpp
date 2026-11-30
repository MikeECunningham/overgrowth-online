// License: Apache-2.0
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#endif
#include <Online/host_directory.h>
#include <Online/online.h>
#include <Online/package_header.h>
#include <Internal/filesystem.h>
#include <Compat/fileio.h>
#include <zstd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cctype>
#include <deque>
#include <mutex>
#include <thread>

namespace HostDirectory {
namespace {
using Clock = std::chrono::steady_clock;
struct Endpoint { std::string host; unsigned port = 0; };
std::string Format(const std::string& host, unsigned port) {
    return (host.find(':') == std::string::npos ? host : "[" + host + "]") + ":" + std::to_string(port);
}
Endpoint Parse(std::string input) {
    const auto first = input.find_first_not_of(" \t"), last = input.find_last_not_of(" \t");
    if (first == std::string::npos || last - first >= 260) return {};
    input = input.substr(first, last - first + 1);
    std::string host = input, port;
    if (input.front() == '[') {
        auto end = input.find(']');
        if (end == std::string::npos || end < 2 || (end + 1 < input.size() && input[end + 1] != ':')) return {};
        host = input.substr(1, end - 1);
        if (host.find(':') == std::string::npos) return {};
        if (end + 1 < input.size()) port = input.substr(end + 2);
    } else if (input.find(':') != std::string::npos && input.find(':') == input.rfind(':')) {
        auto split = input.find(':');
        host = input.substr(0, split); port = input.substr(split + 1);
    }
    if (host.empty() || host.size() > 253 || (input.back() == ':' && host != input) ||
        host.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.-_:") != std::string::npos) return {};
    unsigned number = NetFramework::DefaultPort();
    if (!port.empty()) {
        if (port.size() > 5 || port.find_first_not_of("0123456789") != std::string::npos) return {};
        number = std::stoul(port);
        if (!number || number > 65535) return {};
    }
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    unsigned char binary[16];
    char numeric[INET6_ADDRSTRLEN];
    int family = host.find(':') == std::string::npos ? AF_INET : AF_INET6;
    if (inet_pton(family, host.c_str(), binary) == 1) {
        if (inet_ntop(family, binary, numeric, sizeof(numeric))) host = numeric;
    } else if (family == AF_INET6) return {};
    return {host, number};
}
std::vector<std::string> LookupAddresses(const Endpoint& endpoint) {
    addrinfo hint{}, *list = nullptr;
    hint.ai_family = AF_UNSPEC;
    hint.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(endpoint.host.c_str(), nullptr, &hint, &list) != 0) return {};
    std::vector<std::string> ipv4, ipv6;
    for (auto* it = list; it; it = it->ai_next) {
        if (it->ai_family != AF_INET && it->ai_family != AF_INET6) continue;
        char ip[NI_MAXHOST];
        if (getnameinfo(it->ai_addr, it->ai_addrlen, ip, sizeof(ip), nullptr, 0, NI_NUMERICHOST)) continue;
        auto address = Format(ip, endpoint.port);
        auto& family = it->ai_family == AF_INET ? ipv4 : ipv6;
        if (std::find(family.begin(), family.end(), address) == family.end()) family.push_back(address);
    }
    freeaddrinfo(list);
    std::vector<std::string> result;
    for (size_t n = 0; n < std::max(ipv4.size(), ipv6.size()); ++n) {
        if (n < ipv4.size()) result.push_back(ipv4[n]);
        if (n < ipv6.size()) result.push_back(ipv6[n]);
    }
    return result;
}
}
struct Lookup {
    Endpoint endpoint;
    std::atomic<bool> ready{false};
    std::vector<std::string> addresses;
};
namespace {
class Resolver {
    std::mutex lock;
    std::condition_variable wake;
    std::deque<std::weak_ptr<Lookup>> queue;
    std::vector<std::thread> workers;
    bool stop = false;
  public:
    Resolver() {
        for (int i = 0; i < 3; ++i) workers.emplace_back([this] {
            for (;;) {
                std::shared_ptr<Lookup> job;
                {
                    std::unique_lock<std::mutex> guard(lock);
                    wake.wait(guard, [this] { return stop || !queue.empty(); });
                    if (stop) return;
                    job = queue.front().lock();
                    queue.pop_front();
                }
                if (job) {
                    job->addresses = LookupAddresses(job->endpoint);
                    job->ready.store(true);
                }
            }
        });
    }
    ~Resolver() {
        { std::lock_guard<std::mutex> guard(lock); stop = true; }
        wake.notify_all();
        for (auto& worker : workers) worker.join();
    }
    void Submit(const std::shared_ptr<Lookup>& lookup) {
        std::lock_guard<std::mutex> guard(lock);
        queue.erase(std::remove_if(queue.begin(), queue.end(), [](const std::weak_ptr<Lookup>& p) { return p.expired(); }), queue.end());
        queue.emplace_back(lookup);
        wake.notify_one();
    }
};
struct Entry {
    std::string label, address;
    Json::Value status;
    std::shared_ptr<Lookup> lookup;
    std::vector<std::string> candidates;
    unsigned int probe = 0;
    Clock::time_point started, next;
};
std::vector<Entry> hosts;
bool loaded = false, writable = true, browsing = false, transport = false;
constexpr size_t max_hosts = 128;
std::string File() { return GetWritePath(CoreGameModID) + "Data/saved_hosts.json"; }
void Load() {
    if (loaded) return;
    loaded = true;
    FILE* f = my_fopen(File().c_str(), "rb");
    if (!f) return;
    char buf[131072];
    size_t bytes = fread(buf, 1, sizeof(buf), f);
    bool complete = !ferror(f) && bytes < sizeof(buf);
    fclose(f);
    Json::Value rows;
    if (!complete || !Json::Reader().parse(buf, buf + bytes, rows, false) || !rows.isArray() || rows.size() > max_hosts) {
        writable = false;
        return;
    }
    for (const auto& row : rows) {
        if (!row.isObject() || !row["address"].isString() || !row["name"].isString()) continue;
        Entry e; e.address = Canonical(row["address"].asString()); e.label = row["name"].asString();
        if (!e.address.empty()) hosts.push_back(std::move(e));
    }
}
bool Write(const std::vector<Entry>& entries) {
    if (!writable) return false;
    Json::Value rows(Json::arrayValue);
    for (const auto& e : entries) {
        Json::Value row;
        row["address"] = e.address; row["name"] = e.label; rows.append(row);
    }
    const std::string path = File(), tmp = path + ".tmp", bytes = Json::FastWriter().write(rows);
    CreateParentDirs(path);
    FILE* f = my_fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    ok = fclose(f) == 0 && ok;
    if (ok && movefile(tmp.c_str(), path.c_str()) == 0) return true;
    deletefile(tmp.c_str());
    return false;
}
std::vector<unsigned> retired;
void Retire(Entry& e) {
    if (e.probe) retired.push_back(e.probe);
    e.probe = 0; e.lookup.reset(); e.candidates.clear();
}
std::mutex hello_lock;
std::vector<char> hello;
}
std::string Canonical(const std::string& address) {
    const Endpoint e = Parse(address);
    return e.port ? Format(e.host, e.port) : "";
}
std::shared_ptr<Lookup> Resolve(const std::string& address) {
    auto job = std::make_shared<Lookup>();
    job->endpoint = Parse(address);
    unsigned char binary[16];
    if (!job->endpoint.port || inet_pton(AF_INET, job->endpoint.host.c_str(), binary) == 1 ||
        inet_pton(AF_INET6, job->endpoint.host.c_str(), binary) == 1) {
        if (job->endpoint.port) job->addresses.push_back(Format(job->endpoint.host, job->endpoint.port));
        job->ready = true;
    } else {
        static Resolver resolver;
        resolver.Submit(job);
    }
    return job;
}
bool Resolved(const std::shared_ptr<Lookup>& lookup, std::vector<std::string>& addresses) {
    if (!lookup || !lookup->ready.load()) return false;
    addresses = lookup->addresses;
    return true;
}
std::string Save(const std::string& previous, const std::string& label, const std::string& address) {
    Load();
    const auto endpoint = Canonical(address);
    if (endpoint.empty()) return "Enter a hostname or IP address and a valid optional port.";
    if (label.size() > 96 || std::any_of(label.begin(), label.end(), [](unsigned char c) { return c < 32 || c == 127; }))
        return "Choose a shorter host name without control characters.";
    auto next = hosts;
    auto it = std::find_if(next.begin(), next.end(), [&](const Entry& e){ return e.address == (previous.empty() ? endpoint : previous); });
    bool replacing = it != next.end();
    if (!previous.empty() && !replacing) return "This host entry has changed.";
    if (previous != endpoint && !previous.empty() && std::any_of(next.begin(), next.end(), [&](const Entry& e){ return e.address == endpoint; }))
        return "That address is already saved.";
    if (!replacing) {
        if (next.size() >= max_hosts) return "The host list is full.";
        next.emplace_back(); it = next.end() - 1;
    }
    unsigned old_probe = 0;
    if (it->address != endpoint) { old_probe = it->probe; *it = Entry{}; }
    it->address = endpoint; it->label = label.empty() ? endpoint : label;
    if (!Write(next)) return "Could not save the host list.";
    if (old_probe) retired.push_back(old_probe);
    hosts.swap(next);
    return "";
}
bool Remove(const std::string& address) {
    Load();
    auto next = hosts;
    auto it = std::find_if(next.begin(), next.end(), [&](const Entry& e){ return e.address == address; });
    if (it == next.end()) return false;
    unsigned probe = it->probe;
    next.erase(it);
    if (!Write(next)) return false;
    if (probe) retired.push_back(probe);
    hosts.swap(next);
    return true;
}
void Remember(const std::string& address) {
    if (address.empty()) return;
    Load();
    auto endpoint = Canonical(address);
    if (std::none_of(hosts.begin(), hosts.end(), [&](const Entry& e){ return e.address == endpoint; })) Save("", "", address);
}
std::string View() {
    Load();
    Json::Value rows(Json::arrayValue);
    for (const auto& e : hosts) {
        Json::Value row = e.status;
        row["name"] = e.label; row["address"] = e.address;
        if (!row.isMember("state")) row["state"] = "checking";
        rows.append(row);
    }
    return Json::FastWriter().write(rows);
}
void Refresh() {
    Load(); browsing = true;
    for (auto& e : hosts) if (!e.lookup && !e.probe) e.next = {};
}
void Close(NetFramework& net) {
    browsing = false;
    for (auto& e : hosts) { Retire(e); e.next = {}; }
    for (unsigned id : retired) net.CloseHostProbe(id);
    retired.clear();
    if (transport) { net.Dispose(); transport = false; }
}
void Update(NetFramework& net) {
    if (!browsing) return;
    for (unsigned id : retired) net.CloseHostProbe(id);
    retired.clear();
    if (hosts.empty()) return;
    if (!transport) { net.Initialize(); transport = true; }
    net.Update();
    const auto now = Clock::now();
    std::vector<Entry*> due;
    unsigned active = 0;
    for (auto& e : hosts) {
        if (e.lookup || e.probe || !e.candidates.empty()) ++active;
        else if (e.next <= now) due.push_back(&e);
    }
    // Oldest first so unreachable entries at the front cannot starve later ones.
    std::stable_sort(due.begin(), due.end(), [](const Entry* a, const Entry* b) { return a->next < b->next; });
    for (auto* e : due) {
        if (active >= 6) break;
        ++active;
        e->lookup = Resolve(e->address);
        e->started = now;
    }
    for (auto& e : hosts) {
        if (!e.lookup && !e.probe && e.candidates.empty()) continue;
        if (e.lookup) {
            if (!Resolved(e.lookup, e.candidates) && now - e.started < std::chrono::seconds(6)) continue;
            e.lookup.reset();
        }
        while (!e.probe && !e.candidates.empty()) {
            e.probe = net.BeginHostProbe(e.candidates.front());
            e.candidates.erase(e.candidates.begin());
            e.started = now;
        }
        Json::Value reply;
        if (e.probe) {
            int result = net.PollHostProbe(e.probe, reply);
            if (!result && now - e.started < std::chrono::seconds(3)) continue;
            if (result > 0 && !reply.isMember("ping")) {
                reply["ping"] = int(std::chrono::duration_cast<std::chrono::milliseconds>(now - e.started).count());
                reply["estimated_ping"] = true;
            }
            net.CloseHostProbe(e.probe);
            e.probe = 0;
            if (result < 1 && !e.candidates.empty()) continue;
        }
        if (!reply.isMember("state")) reply["state"] = "offline";
        e.status.swap(reply);
        e.candidates.clear();
        e.next = now + std::chrono::seconds(20);
    }
}
void Publish(unsigned players, unsigned openings, bool automatic, bool late, bool waiting) {
    static unsigned previous_players = UINT32_MAX, previous_openings = 0;
    static int previous_flags = -1;
    int flags = int(automatic) | (int(late) << 1) | (int(waiting) << 2);
    std::lock_guard<std::mutex> guard(hello_lock);
    if (players == previous_players && openings == previous_openings && flags == previous_flags) return;
    // An ordinary version challenge with optional fields. Existing clients reply
    // normally. Browsers can read the greeting and disconnect without joining.
    binn* fields = binn_object();
    binn_object_set_uint32(fields, "directory", 1);
    binn_object_set_uint32(fields, "players", players);
    binn_object_set_uint32(fields, "open", openings);
    binn_object_set_bool(fields, "automatic", automatic);
    binn_object_set_bool(fields, "late", late);
    binn_object_set_bool(fields, "waiting", waiting);
    binn* packet = binn_list();
    binn_list_add_int8(packet, int8_t(PackageHeader::Type::MESSAGE_OBJECT));
    binn_list_add_int8(packet, int8_t(message_handler.GetMessageType<OnlineMessages::PCSBuildVersionRequestMessage>()));
    binn_list_add_object(packet, fields);
    std::vector<char> data(ZSTD_compressBound(binn_size(packet)));
    size_t len = ZSTD_compress(data.data(), data.size(), binn_ptr(packet), binn_size(packet), 1);
    binn_free(fields); binn_free(packet);
    if (!ZSTD_isError(len)) {
        data.resize(len);
        hello.swap(data);
        previous_players = players;
        previous_openings = openings;
        previous_flags = flags;
    }
}
std::vector<char> Hello() { std::lock_guard<std::mutex> guard(hello_lock); return hello; }
bool ReadHello(const void* data, size_t bytes, Json::Value& status) {
    alignas(uint32_t) unsigned char decoded[1024]{};
    if (bytes > 2048) return false;
    size_t size = ZSTD_decompress(decoded, sizeof(decoded), data, bytes);
    if (ZSTD_isError(size) || size < 3 || decoded[0] != BINN_LIST) return false;
    int count = int(size);
    void* fields = nullptr;
    int8_t header, type;
    uint32_t version, humans, open;
    BOOL automatic, late, waiting;
    if (!binn_is_valid_ex(decoded, nullptr, nullptr, &count) || !binn_list_get_int8(decoded, 1, &header) ||
        header != int8_t(PackageHeader::Type::MESSAGE_OBJECT) || !binn_list_get_int8(decoded, 2, &type) ||
        type != int8_t(message_handler.GetMessageType<OnlineMessages::PCSBuildVersionRequestMessage>()) ||
        !binn_list_get_object(decoded, 3, &fields) || !binn_object_get_uint32(fields, "directory", &version) || version != 1 ||
        !binn_object_get_uint32(fields, "players", &humans) || !binn_object_get_uint32(fields, "open", &open) ||
        !binn_object_get_bool(fields, "automatic", &automatic) || !binn_object_get_bool(fields, "late", &late) ||
        !binn_object_get_bool(fields, "waiting", &waiting)) return false;
    status["players"] = humans; status["open"] = open; status["automatic"] = bool(automatic);
    status["late"] = bool(late); status["waiting"] = bool(waiting); status["state"] = "online";
    return true;
}
}
