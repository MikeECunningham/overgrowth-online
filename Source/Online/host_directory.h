// Local direct-connect bookmarks and read-only game-port status.
#pragma once
#include <Network/net_framework.h>
#include <memory>
#include <string>
#include <vector>
#include <JSON/json.h>

namespace HostDirectory {
struct Lookup;
std::shared_ptr<Lookup> Resolve(const std::string& address);
bool Resolved(const std::shared_ptr<Lookup>& lookup, std::vector<std::string>& addresses);
std::string Canonical(const std::string& address);
void Remember(const std::string& address);
std::string Save(const std::string& previous, const std::string& label, const std::string& address);
bool Remove(const std::string& address);
std::string View();
void Refresh();
void Update(NetFramework& net);
void Close(NetFramework& net);

void Publish(unsigned players, unsigned openings, bool automatic, bool late, bool waiting);
std::vector<char> Hello();
bool ReadHello(const void* data, size_t bytes, Json::Value& status);
}
