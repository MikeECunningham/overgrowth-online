//-----------------------------------------------------------------------------
//           Name: lobby.cpp
//    Description: Overgrowth Online lobbies, "the camp" (lobby.h).
//        License: Apache-2.0
//-----------------------------------------------------------------------------
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "lobby.h"
#ifdef _WIN32
#include <windows.h>
#undef GetObject
#undef GetMessage
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#else
#include <openssl/evp.h>
#include <openssl/rand.h>
#endif

#include <algorithm>
#include <random>
#include <Internal/filesystem.h>
#include <Internal/modloading.h>
#include <Compat/compat.h>
#include <Compat/fileio.h>
#include <cstdlib>
#include <cctype>

namespace {
std::string FileName(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return name;
}

std::string Write(const Json::Value& value) {
    Json::FastWriter writer;
    std::string text = writer.write(value);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
        text.pop_back();
    }
    return text;
}

std::string HexBytes(const unsigned char* bytes, size_t size) {
    const char* hex = "0123456789abcdef";
    std::string result;
    for (size_t i = 0; i < size; ++i) {
        result += hex[bytes[i] >> 4];
        result += hex[bytes[i] & 15];
    }
    return result;
}

std::string Proof(const std::string& password, const std::string& nonce) {
    unsigned char hash[32];
    if (nonce.size() != 32 || password.empty()) return "";
#ifdef _WIN32
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0) return "";
    auto result = BCryptDeriveKeyPBKDF2(alg, (PUCHAR)password.data(), (ULONG)password.size(),
                                      (PUCHAR)nonce.data(), (ULONG)nonce.size(), 100000, hash, sizeof(hash), 0);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (result < 0) return "";
#else
    if (PKCS5_PBKDF2_HMAC(password.data(), password.size(), (const unsigned char*)nonce.data(), nonce.size(),
                          100000, EVP_sha256(), sizeof(hash), hash) != 1) return "";
#endif
    return HexBytes(hash, sizeof(hash));
}

// Text from another machine: nested too deep, the reader throws
bool ReadObject(const std::string& json, Json::Value* out) {
    try {
        return Json::Reader().parse(json, *out) && out->isObject();
    } catch (const std::exception&) {
        return false;
    }
}

bool Normalize(Json::Value& card) {
    if (!card.isObject()) return false;
    for (auto key : {"mode", "level", "campaign", "level_id", "title", "thumb"}) {
        if (!card.isMember(key)) card[key] = "";
        if (!card[key].isString()) return false;
    }
    // These fields are optional for the stock camp and existing presets.
    for (auto key : {"variant_of", "variant_name"}) {
        if (card[key].isNull()) card[key] = "";
        if (!card[key].isString()) return false;
    }
    auto path = card["level"].asString();
    auto mode = card["mode"].asString();
    if (mode.empty() && path.empty()) return true;
    if (mode != "arena" && mode != "story" && mode != "build") return false;
    if (path.find("Data/Levels/") != 0 || path.find("..") != std::string::npos ||
        FileName(path).size() < 5 || FileName(path).substr(FileName(path).size() - 4) != ".xml") return false;
    auto number = [&](const char* key, int low, int high, int fallback) {
        auto& n = card[key];
        if (!n.isInt() || n.asInt() < low || n.asInt() > high) n = fallback;
    };
    number("teams", 0, 4, 0);
    number("bots", 0, 8, 2);
    number("skill", 0, 3, 1);  // (3: Insane)
    number("shields", 0, 5, 5);
    number("difficulty", 0, 3, 1);
    number("auto", 0, 8, 0);
    // These controls offer Off or a count starting at two, including on restored cards.
    for (auto key : {"teams", "bots", "auto"}) {
        if (card[key].asInt() == 1) card[key] = 0;
    }
    number("limit", 3, 10, 3);
    if (card["limit"].asInt() != 5 && card["limit"].asInt() != 10) card["limit"] = 3;
    for (auto key : {"locked", "random", "chosen", "frozen", "continue", "ladder"}) {
        if (!card[key].isBool()) card[key] = false;
    }
    if (mode == "arena" && card["ladder"].asBool()) card["teams"] = 0;
    auto choice = [&](const char* key, const char* first, const char* second, const char* third) {
        auto& v = card[key];
        if (!v.isString() || (v.asString() != second && v.asString() != third)) v = first;
    };
    choice("match", "points", "rounds", "minutes");
    choice("look", "both", "clothes", "off");  // (how teams are told apart: dyed clothes and an edge light)
    {  // (Data/Scripts/arena/weapons.as: a rule, or "one:<id>", the same weapon for everybody)
        auto& w = card["weapons"];
        auto v = w.isString() ? w.asString() : std::string();
        bool one = v.compare(0, 4, "one:") == 0 && v.size() < 40 &&
                   v.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789", 4) == std::string::npos;
        if (v != "none" && v != "fixed" && v != "center" && v != "random" && v != "same" && !one) w = "map";
    }
    choice("late", "player", "spectator", "closed");
    // The host's character in the expedition: their own look, or the game's (the story's hero)
    if (!card["hero"].isString() || card["hero"].asString() != "game") card["hero"] = "own";
    return true;
}

Lobby::State StateFromName(const std::string& name) {
    if (name == "results") return Lobby::State::kResults;
    if (name == "camp") return Lobby::State::kCamp;
    if (name == "countdown") return Lobby::State::kCountdown;
    if (name == "playing") return Lobby::State::kPlaying;
    return Lobby::State::kNone;
}
}  // namespace

std::string Lobby::StateName(State state) {
    switch (state) {
        case State::kResults: return "results";
        case State::kCamp: return "camp";
        case State::kCountdown: return "countdown";
        case State::kPlaying: return "playing";
        default: return "";
    }
}

bool Lobby::Active() const {
    std::lock_guard<std::mutex> guard(lock_);
    return active_;
}

Lobby::State Lobby::GetState() const {
    std::lock_guard<std::mutex> guard(lock_);
    return state_;
}

std::string Lobby::CampPath() const {
    std::lock_guard<std::mutex> guard(lock_);
    return camp_path_;
}

bool Lobby::IsCampLevel(const std::string& level_path) const {
    std::lock_guard<std::mutex> guard(lock_);
    return active_ && !camp_path_.empty() && FileName(level_path) == FileName(camp_path_);
}

std::string Lobby::Snapshot() const {
    std::lock_guard<std::mutex> guard(lock_);
    return snapshot_;
}

std::string Lobby::Card() const {
    std::lock_guard<std::mutex> guard(lock_);
    return Write(card_);
}

double Lobby::CountdownLeftMs(double now_ms) const {
    std::lock_guard<std::mutex> guard(lock_);
    if (state_ != State::kCountdown) {
        return 0.0;
    }
    if (host_) {
        return std::max(0.0, countdown_end_ms_ - now_ms);
    }
    return std::max(0.0, received_countdown_ms_ - (now_ms - received_ms_));
}

bool Lobby::IsHost() const {
    std::lock_guard<std::mutex> guard(lock_);
    return active_ && host_;
}

// ---- host ---------------------------------------------------------------------------------

void Lobby::Open(const std::string& camp_path, const std::string& card_json) {
    std::lock_guard<std::mutex> guard(lock_);
    away_.clear();
    activity_.clear();
    access_ = AccessState();
    access_.invite = RandomKey();
    active_ = true;
    host_ = true;
    state_ = State::kCamp;
    camp_path_ = camp_path;
    card_ = Json::Value(Json::objectValue);
    Json::Value card;
    if (!card_json.empty() && ReadObject(card_json, &card) && Normalize(card)) {
        card_ = card;
    }
    site_ = Json::Value(Json::objectValue);
    results_ = Json::Value();
    scores_.clear();
    roster_.clear();
    teams_.clear();
    builders_.clear();
    ready_.clear();
    joined_ms_.clear();
    forced_ = false;
    dirty_ = true;
    snapshot_.clear();
}

void Lobby::Close() {
    std::lock_guard<std::mutex> guard(lock_);
    away_.clear();
    activity_.clear();
    access_ = AccessState();
    active_ = false;
    host_ = false;
    state_ = State::kNone;
    camp_path_.clear();
    card_ = Json::Value(Json::objectValue);
    site_ = Json::Value(Json::objectValue);
    results_ = Json::Value();
    scores_.clear();
    roster_.clear();
    teams_.clear();
    builders_.clear();
    ready_.clear();
    joined_ms_.clear();
    snapshot_.clear();
}

void Lobby::SetCard(const std::string& card_json) {
    std::lock_guard<std::mutex> guard(lock_);
    Json::Reader reader;
    Json::Value card;
    if (!host_ || !reader.parse(card_json, card) || !Normalize(card) || card_json.size() > 8192) {
        return;
    }
    if (state_ == State::kResults) {
        state_ = State::kCamp;
        dirty_ = true;
    }
    if (state_ == State::kCamp && card != card_) {
        ready_.clear();
        if (card["teams"] != card_["teams"] || card["mode"] != card_["mode"]) teams_.clear();
        card_ = card;
        Balance(false);
        dirty_ = true;
    }
}

Json::Value Lobby::Rules() const {
    std::lock_guard<std::mutex> guard(lock_);
    return card_;
}

int Lobby::Difficulty() const {
    std::lock_guard<std::mutex> guard(lock_);
    return state_ == State::kPlaying && card_["mode"] == "story" ? card_["difficulty"].asInt() : -1;
}

int Lobby::InsaneAI() const {
    std::lock_guard<std::mutex> guard(lock_);
    if (state_ != State::kPlaying) return -1;
    if (card_["mode"] == "story") return card_["difficulty"].asInt() == 3;
    if (card_["mode"] == "arena") return card_["skill"].asInt() == 3;
    return -1;
}

bool Lobby::MayBuild(int player) const {
    std::lock_guard<std::mutex> guard(lock_);
    return !access_.spectators.count(player) && (!card_["chosen"].asBool() || (builders_.count(player) && builders_.at(player)));
}

std::string Lobby::Preset(const std::string& action, const std::string& name) {
    if (!IsHost() || GetState() != State::kCamp) return "";
    const bool rules_only = action.compare(0, 6, "rules_") == 0;
    const std::string op = rules_only ? action.substr(6) : action;
    auto card = Rules();
    const auto mode = card.get("mode", "").asString();
    if (rules_only && mode != "arena" && mode != "story" && mode != "build") return "";
    const std::string folder = rules_only ? "lobby_rules/" + mode : "lobby_presets";
    const std::string dir = GetWritePath(CoreGameModID) + "Data/OvergrowthOnline/" + folder + "/";
    auto valid = [](const std::string& s) {
        if (s.empty() || s.size() > 24 || s.find_first_not_of(' ') == std::string::npos || s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-") != std::string::npos) return false;
        const std::string lower = FileName(s);
        if (lower == "con" || lower == "prn" || lower == "aux" || lower == "nul") return false;
        return lower.size() != 4 || (lower.substr(0, 3) != "com" && lower.substr(0, 3) != "lpt") || lower[3] < '1' || lower[3] > '9';
    };
    if (op == "list") {
        std::vector<std::string> files;
        if (fileExist(dir.c_str())) getDeepManifest(dir.c_str(), "", files);
        std::sort(files.begin(), files.end());
        std::string list;
        for (const auto& file : files) {
            if (file.size() > 5 && file.substr(file.size()-5) == ".json" && valid(file.substr(0, file.size()-5))) {
                if (!list.empty()) list += "|";
                list += file.substr(0, file.size()-5);
            }
        }
        return list;
    }
    if (!valid(name)) return "";
    const std::string path = dir + name + ".json";
    if (op == "exists") return fileExist(path.c_str()) ? name : "";
    if (op == "delete") return os_deletefile(path.c_str()) == 0 ? name : "";

    // Full expedition presets include the map. Rule sets travel to any other
    // map of the same mode, including the user's selected build of that map.
    const char* identity[] = {"level", "level_id", "campaign", "title", "thumb", "variant_of", "variant_name"};
    if (op == "save" || op == "replace") {
        if (mode.empty() || (op == "save" && fileExist(path.c_str()))) return "";
        if (rules_only) {
            for (const auto* field : identity) card.removeMember(field);
        }
        std::string data = Write(card);
        if (data.size() > 8192) return "";
        CreateParentDirs(path);
        const auto pending = path + ".tmp";
        FILE* file = my_fopen(pending.c_str(), "wb");
        if (!file) return "";
        bool ok = fwrite(data.data(), 1, data.size(), file) == data.size();
        if (fclose(file) == 0 && ok && os_movefile(pending.c_str(), path.c_str()) == 0) return name;
        os_deletefile(pending.c_str());
        return "";
    }
    if (op == "load") {
        FILE* file = my_fopen(path.c_str(), "rb");
        if (!file) return "";
        char buf[8193];
        size_t n = fread(buf, 1, sizeof(buf), file);
        const bool ok = !ferror(file);
        fclose(file);
        Json::Value parsed;
        if (!ok || n > 8192 || !ReadObject(std::string(buf, n), &parsed)) return "";
        if (rules_only) {
            if (parsed["mode"] != mode) return "";
            for (const auto* field : identity) {
                if (card.isMember(field))
                    parsed[field] = card[field];
                else
                    parsed.removeMember(field);
            }
        }
        if (!Normalize(parsed)) return "";
        const std::string data = Write(parsed);
        if (data.size() > 8192) return "";
        SetCard(data);
        return name;
    }
    return "";
}

void Lobby::Balance(bool shuffle) {
    int count = card_["mode"] == "arena" ? card_["teams"].asInt() : 0;
    if (count < 2) { teams_.clear(); return; }
    std::vector<int> order;
    if (shuffle) teams_.clear();
    std::vector<int> sizes(count, 0);
    for (auto& m : roster_) {
        if (access_.spectators.count(m.player)) continue;
        int side = teams_[m.player];
        if (side > 0 && side <= count) ++sizes[side - 1];
        else order.push_back(m.player);
    }
    if (shuffle) std::shuffle(order.begin(), order.end(), std::mt19937(std::random_device{}()));
    for (int id : order) {
        auto least = std::min_element(sizes.begin(), sizes.end());
        teams_[id] = (int)(least - sizes.begin()) + 1;
        ++*least;
    }
}

void Lobby::SetSite(const std::string& key, const std::string& value) {
    std::lock_guard<std::mutex> guard(lock_);
    if (host_ && key.size() <= 64 && value.size() <= 512 && site_.get(key, "").asString() != value) {
        site_[key] = value;
        dirty_ = true;
    }
}

bool Lobby::AddLocal(int leader, int player) {
    std::lock_guard<std::mutex> guard(lock_);
    if (!host_ || state_ != State::kCamp || access_.Playing() >= access_.limit ||
        (leader && !access_.members.count(leader)) || access_.spectators.count(leader) ||
        access_.locals.count(player) || player == leader) return false;
    access_.locals.emplace(player, leader);
    ready_[leader] = false;
    dirty_ = true;
    return true;
}

bool Lobby::SupportsLocalPlayers() const {
    std::lock_guard<std::mutex> guard(lock_);
    return active_ && (host_ || access_.supports_local);
}

bool Lobby::Participating(int id) const {
    id = access_.Leader(id);
    return !access_.spectators.count(id) && !away_.count(id);
}

int Lobby::PresentPlayers() const {
    return (int)std::count_if(roster_.begin(), roster_.end(), [this](const Member& m) { return Participating(m.player); });
}

bool Lobby::Spectator(int id) const {
    std::lock_guard<std::mutex> guard(lock_);
    return access_.spectators.count(id) != 0;
}

bool Lobby::Watching(int id) const {
    std::lock_guard<std::mutex> guard(lock_);
    return state_ == State::kPlaying && access_.spectators.count(id);
}

std::string Lobby::Population() const {
    std::lock_guard<std::mutex> guard(lock_);
    return std::to_string(access_.Playing()) + "/" +
           std::to_string(access_.limit);
}

// An arena needs opposition: the players who fight (not spectators) and the bots that fill up to
// the card's "Fill to", the bots on the smallest sides (as online_arena.as ArenaSides puts them).
// Free for all: two fighters; with sides: two sides with someone on them
std::string Lobby::OppositionLocked() const {
    if (card_.get("mode", "").asString() != "arena") return "";
    const int sides = card_["teams"].asInt();
    std::vector<int> per_side(std::max(sides, 0) + 1, 0);
    int humans = 0;
    for (const Member& m : roster_) {
        if (access_.spectators.count(m.player)) continue;
        ++humans;
        if (sides >= 2) {
            auto it = teams_.find(m.player);
            int side = it != teams_.end() ? it->second : 0;
            if (side < 1 || side > sides) {  // (not placed yet: the smallest side, as Balance does)
                side = (int)(std::min_element(per_side.begin() + 1, per_side.end()) - per_side.begin());
            }
            ++per_side[side];
        }
    }
    const int fill = card_["bots"].asInt();
    const int bots = fill > 0 ? std::max(0, fill - humans) : 0;
    if (sides < 2) {
        return humans + bots >= 2 ? "" : "an arena needs two fighters: add bots (Fill to) or wait for a player";
    }
    for (int b = 0; b < bots; ++b) {
        ++*std::min_element(per_side.begin() + 1, per_side.end());
    }
    int used = (int)std::count_if(per_side.begin() + 1, per_side.end(), [](int n) { return n > 0; });
    return used >= 2 ? "" : "everyone is on one side: switch sides, Shuffle, or add bots (Fill to)";
}

std::string Lobby::Opposition() const {
    std::lock_guard<std::mutex> guard(lock_);
    return OppositionLocked();
}

bool Lobby::AllReady() const {
    for (const Member& m : roster_) {
        if (!Participating(m.player)) continue;
        auto it = ready_.find(access_.Leader(m.player));
        if (it == ready_.end() || !it->second) {
            return false;
        }
    }
    return PresentPlayers() > 0;
}

// Start: everyone ready, or forced (the host alone, or anyone else ready)
bool Lobby::Start(bool force, double now_ms, std::string* why) {
    std::lock_guard<std::mutex> guard(lock_);
    if (!host_ || state_ != State::kCamp) {
        if (why) *why = "not in the camp";
        return false;
    }
    if (!card_.isMember("mode") || card_.get("level", "").asString().empty()) {
        if (why) *why = "no expedition chosen";
        return false;
    }
    if (!AllReady()) {
        bool other_ready = false;
        for (const auto& r : ready_) {
            other_ready = other_ready || (access_.Leader(r.first) != 0 && Participating(r.first) && r.second);
        }
        // A couch party has one decision. A second pad must not supply
        // the other connection's vote when the host forces a start.
        const bool another_party = std::any_of(roster_.begin(), roster_.end(), [&](const Member& m) {
            return Participating(m.player) && access_.Leader(m.player) != 0;
        });
        if (!force || (another_party && !other_ready)) {
            if (why) *why = force ? "nobody else is ready" : "not everyone is ready";
            return false;
        }
    }
    std::string alone = OppositionLocked();
    if (!alone.empty()) {
        if (why) *why = alone;
        return false;
    }
    state_ = State::kCountdown;
    forced_ = force;
    countdown_end_ms_ = now_ms + kCountdownMs;
    dirty_ = true;
    return true;
}

void Lobby::Cancel() {
    std::lock_guard<std::mutex> guard(lock_);
    if (host_ && state_ == State::kCountdown) {
        state_ = State::kCamp;
        ready_[0] = false;
        dirty_ = true;
    }
}

void Lobby::Launched(double now_ms) {
    std::lock_guard<std::mutex> guard(lock_);
    if (!host_ || state_ != State::kCountdown || now_ms < countdown_end_ms_) return;
    state_ = State::kPlaying;
    away_.clear();
    activity_.clear();
    launched_ms_ = now_ms;
    scores_.clear();
    match_base_.clear();
    match_from_ms_ = now_ms;
    stats_paused_ = false;
    results_ = Json::Value(Json::objectValue);
    results_["card"] = card_;
    results_["chapters"] = 0;
    results_["matches"] = 0;
    dirty_ = true;
}

void Lobby::Stat(int player, const std::string& key, int value) {
    std::lock_guard<std::mutex> guard(lock_);
    if (!host_ || state_ != State::kPlaying) return;
    if (key == "chapter") {
        results_["chapters"] = results_["chapters"].asInt() + 1;
    } else if (key == "points") {
        scores_[player][key] = value;
    } else if (stats_paused_ && (key == "kos" || key == "kills" || key == "deaths" || key == "downs")) {
        return;  // (the arena outside its fight: intro, banners, between rounds)
    } else if (key == "kos" || key == "kills" || key == "deaths" || key == "downs" ||
               key == "revives" || key == "edits") {
        auto& total = scores_[player][key];
        total = total.asInt() + value;
    }
}

void Lobby::StatsPaused(bool paused) {
    std::lock_guard<std::mutex> guard(lock_);
    stats_paused_ = paused;
}

// {"outcome":"win"|"draw", "winner":label, "text":banner, "sides":[side 1's points, ...] (teams only),
//  "fighters":[{"player":id (-1 a bot), "name", "side", "points", "bot"}]}
void Lobby::ArenaResult(const std::string& json, double now_ms) {
    std::lock_guard<std::mutex> guard(lock_);
    Json::Value in;
    if (!host_ || state_ != State::kPlaying || !Json::Reader().parse(json, in) || !in.isObject()) return;
    static const char* kKeys[] = {"kos", "kills", "deaths", "downs"};
    auto delta = [this](int player, const char* key) {  // this match's share of the expedition's tally
        auto now = scores_.find(player);
        auto before = match_base_.find(player);
        return (now == scores_.end() ? 0 : now->second[key].asInt()) -
               (before == match_base_.end() ? 0 : before->second[key].asInt());
    };
    const Json::Value& sides = in["sides"];
    bool teams = sides.isArray() && sides.size() >= 2;
    std::vector<Json::Value> rows;
    std::set<int> seen;
    for (const auto& f : in["fighters"]) {
        Json::Value row(Json::objectValue);
        row["name"] = f["name"].asString();
        row["side"] = f["side"].asInt();
        row["points"] = f["points"].asInt();
        int player = f.isMember("player") ? f["player"].asInt() : -1;
        if (f["bot"].asBool() || player < 0) {
            row["bot"] = true;
        } else {
            row["id"] = player;
            seen.insert(player);
            for (auto key : kKeys) row[key] = delta(player, key);
        }
        rows.push_back(row);
    }
    // Who fought in this match and left before its end: listed, without a place
    for (const auto& pair : scores_) {
        const Json::Value& s = pair.second;
        if (seen.count(pair.first) || !s.isMember("name") || s["seen"].asDouble() < match_from_ms_) continue;
        if (std::any_of(roster_.begin(), roster_.end(), [&](const Member& m) { return m.player == pair.first; }))
            continue;  // (still here: a late joiner who never got in, not a leaver)
        Json::Value row(Json::objectValue);
        row["name"] = s["name"].asString();
        row["id"] = pair.first;
        row["left"] = true;
        for (auto key : kKeys) row[key] = delta(pair.first, key);
        rows.push_back(row);
    }
    // Places from points (a side's place for its members); equal points share a place
    for (auto& row : rows) {
        if (row["left"].asBool()) continue;
        int place = 1;
        if (teams) {
            int side = row["side"].asInt();
            int own = side >= 1 && side <= (int)sides.size() ? sides[side - 1].asInt() : 0;
            for (const auto& other : sides) place += other.asInt() > own;
        } else {
            for (const auto& other : rows) place += !other["left"].asBool() && other["points"].asInt() > row["points"].asInt();
        }
        row["place"] = place;
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Json::Value& a, const Json::Value& b) {
        if (a["left"].asBool() != b["left"].asBool()) return b["left"].asBool();
        if (a["place"].asInt() != b["place"].asInt()) return a["place"].asInt() < b["place"].asInt();
        if (a["kos"].asInt() != b["kos"].asInt()) return a["kos"].asInt() > b["kos"].asInt();
        return a["deaths"].asInt() < b["deaths"].asInt();
    });
    Json::Value match(Json::objectValue);
    match["outcome"] = in["outcome"].asString() == "win" ? "win" : "draw";
    match["winner"] = in["winner"].asString();
    match["text"] = in["text"].asString();
    if (teams) match["sides"] = sides;
    match["rows"] = Json::Value(Json::arrayValue);
    for (const auto& row : rows) match["rows"].append(row);
    results_["arena"] = match;
    results_["matches"] = results_["matches"].asInt() + 1;
    if (match["outcome"] == "win") {
        Json::Value& wins = results_["series"][match["winner"].asString()];
        wins = wins.asInt() + 1;
    }
    match_base_ = scores_;
    match_from_ms_ = now_ms;
    dirty_ = true;
}

void Lobby::Saved(const std::string& path) {
    std::lock_guard<std::mutex> guard(lock_);
    if (host_ && state_ == State::kPlaying)
        results_["file"] = path.substr(path.find_last_of("/\\") + 1);
}

void Lobby::BackToCamp(double now_ms) {
    std::lock_guard<std::mutex> guard(lock_);
    if (!host_ || state_ != State::kPlaying) return;
    state_ = State::kResults;
    results_["seconds"] = (int)((now_ms - launched_ms_) / 1000.0);
    std::vector<Json::Value> rows;
    for (const auto& pair : scores_) {
        if (pair.second.isMember("name")) rows.push_back(pair.second);
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Json::Value& a, const Json::Value& b) {
        for (auto key : {"points", "kos", "kills", "revives", "edits"}) {
            if (a[key].asInt() != b[key].asInt()) return a[key].asInt() > b[key].asInt();
        }
        return a["deaths"].asInt() < b["deaths"].asInt();
    });
    if (card_["mode"] == "arena") {
        // The arena's own ranking of its last finished match (places, bots, leavers); none: it
        // ended before a result (the host left it)
        if (results_["arena"].isObject()) {
            rows.clear();
            for (const auto& row : results_["arena"]["rows"]) rows.push_back(row);
        } else results_["arena"]["outcome"] = "aborted";
    }
    for (const auto& row : rows) results_["rows"].append(row);
    ready_.clear();
    dirty_ = true;
}

// A player's own request (guests through LobbyRequest; the host's own as player 0)
void Lobby::Request(int player, const std::string& kind, const std::string& value, double now_ms) {
    std::lock_guard<std::mutex> guard(lock_);
    if (!host_ || std::none_of(roster_.begin(), roster_.end(),
                               [player](const Member& m) { return player == m.player; })) return;
    if ((state_ == State::kCamp || state_ == State::kCountdown) && (kind == "ready" || kind == "input" || kind == "role" || kind == "team")) {
        activity_[player] = now_ms;
        if (away_.erase(player)) dirty_ = true;
    }
    if (state_ == State::kCamp && kind == "role" && player != 0) {
        auto& a = access_;
        for (const auto& local : a.locals) {
            if (local.second == player) return;  // remove the other seats first
        }
        if (value == "spectator" && (int)a.spectators.size() < a.spectator_limit) {
            a.spectators.insert(player);
            teams_.erase(player);
            builders_.erase(player);
        } else if (value == "player" && a.Playing() < a.limit) {
            a.spectators.erase(player);
        } else
            return;
        ready_[player] = false;
        Balance(false);
        dirty_ = true;
    }
    if (access_.spectators.count(player)) return;
    if (state_ == State::kResults && player == 0 && (kind == "again" || kind == "next")) {
        Json::Value before = card_;
        if (kind == "next") {
            if (!results_["next"].isObject()) return;
            card_ = results_["next"];
        } else card_ = results_["card"];
        if (!OppositionLocked().empty()) {  // (the camp says why: Online_LobbyOpposition)
            card_ = before;
            return;
        }
        state_ = State::kCountdown;
        forced_ = false;
        for (const auto& m : roster_) ready_[access_.Leader(m.player)] = !access_.spectators.count(m.player);
        countdown_end_ms_ = now_ms + kCountdownMs;
        dirty_ = true;
        return;
    }
    if (state_ == State::kPlaying && player == 0 && kind == "chapter") {
        Json::Value next;
        results_.removeMember("next");
        if (Json::Reader().parse(value, next) && Normalize(next) && next["mode"] == "story") results_["next"] = next;
        results_["chapters"] = results_["chapters"].asInt() + 1;
        return;
    }
    if (state_ == State::kCamp && kind == "builder" && player == 0) {
        for (const auto& m : roster_) {
            if (m.player && !access_.spectators.count(m.player) && value == std::to_string(m.player)) {
                builders_[m.player] = !builders_[m.player];
                ready_[access_.Leader(m.player)] = false;
                dirty_ = true;
            }
        }
    }
    if (state_ == State::kCamp && card_["mode"] == "arena" && card_["teams"].asInt() > 1) {
        if (kind == "shuffle" && player == 0) {
            Balance(true);
            ready_.clear();
            dirty_ = true;
        } else if (kind == "local_team" && !card_["locked"].asBool() && value.size() == 5 &&
                   value[3] == ':' && value[4] >= '1' && value[4] <= '0' + card_["teams"].asInt()) {
            for (const auto& local : access_.locals) {
                if (local.second == player && std::to_string(local.first) == value.substr(0, 3)) {
                    teams_[local.first] = value[4] - '0';
                    ready_[player] = false;
                    dirty_ = true;
                }
            }
        } else if (kind == "team" && !card_["locked"].asBool() && value.size() == 1 &&
                   value[0] >= '1' && value[0] <= '0' + card_["teams"].asInt()) {
            teams_[player] = value[0] - '0';
            ready_[player] = false;
            dirty_ = true;
        }
    }
    if (state_ == State::kResults && player == 0 && kind == "gather") {
        state_ = State::kCamp;
        dirty_ = true;
    }
    if (state_ != State::kCamp && state_ != State::kCountdown) {
        return;
    }
    if (kind == "ready") {
        bool ready = value == "1" || value == "true";
        if (ready_[player] != ready) {
            ready_[player] = ready;
            dirty_ = true;
            if (!ready && state_ == State::kCountdown) {
                state_ = State::kCamp;  // (un-ready during the countdown: it stops)
            }
        }
    }
}

bool Lobby::UpdateHost(const std::vector<Member>& present, double now_ms) {
    std::lock_guard<std::mutex> guard(lock_);
    if (!host_) {
        return false;
    }
    if (state_ == State::kPlaying) {
        for (const auto& m : present) {
            if (access_.spectators.count(m.player)) continue;
            scores_[m.player]["name"] = m.name;
            scores_[m.player]["id"] = m.player;
            scores_[m.player]["seen"] = now_ms;
        }
    }
    // The roster follows the session; a leaver's ready goes with them
    bool changed = present.size() != roster_.size();
    for (size_t i = 0; !changed && i < present.size(); ++i) {
        changed = present[i].player != roster_[i].player || present[i].name != roster_[i].name ||
                  std::abs(present[i].ping - roster_[i].ping) > 15;
    }
    if (changed) {
        for (const auto& old : roster_) {
            int id = old.player;
            if (std::none_of(present.begin(), present.end(), [id](const Member& m) { return id == m.player; })) {
                teams_.erase(id);
                builders_.erase(id);
                joined_ms_.erase(id);
            }
        }
        roster_ = present;
        Balance(false);
        for (auto it = ready_.begin(); it != ready_.end();) {
            bool here = std::any_of(present.begin(), present.end(), [&](const Member& m) { return m.player == it->first; });
            it = here ? std::next(it) : ready_.erase(it);
        }
        for (const Member& m : present) {
            if (!joined_ms_.count(m.player)) {
                joined_ms_[m.player] = now_ms;
            }
        }
        dirty_ = true;
    }
    if (state_ == State::kCamp) {
        for (const auto& m : present) {
            if (access_.locals.count(m.player)) continue;
            if (!activity_.count(m.player)) activity_[m.player] = now_ms;
            if (!access_.spectators.count(m.player) && now_ms - activity_[m.player] >= 120000 &&
                away_.insert(m.player).second) {
                ready_[access_.Leader(m.player)] = false;
                dirty_ = true;
            }
        }
    }
    // A countdown whose opposition left (a side emptied, a player went) stops
    if (state_ == State::kCountdown && !OppositionLocked().empty()) {
        state_ = State::kCamp;
        dirty_ = true;
    }
    if (dirty_ && state_ == State::kCamp && card_["auto"].asInt() >= 2 &&
        PresentPlayers() >= card_["auto"].asInt() && AllReady() && OppositionLocked().empty()) {
        state_ = State::kCountdown;
        forced_ = false;
        countdown_end_ms_ = now_ms + kCountdownMs;
    }
    if (!dirty_) {
        return false;
    }
    snapshot_ = BuildSnapshot(now_ms);
    dirty_ = false;
    return true;
}

void Lobby::RebuildSnapshot(double now_ms) {
    std::lock_guard<std::mutex> guard(lock_);
    if (host_) {
        snapshot_ = BuildSnapshot(now_ms);
        dirty_ = false;
    }
}

std::string Lobby::BuildSnapshot(double now_ms) const {
    Json::Value s(Json::objectValue);
    s["v"] = kSnapshotVersion;
    s["local_players"] = true;
    s["state"] = StateName(state_);
    s["countdown_ms"] = state_ == State::kCountdown ? std::max(0.0, countdown_end_ms_ - now_ms) : 0.0;
    s["forced"] = forced_;
    s["camp"] = camp_path_;
    s["card"] = card_;
    s["site"] = site_;
    s["visibility"] = access_.visibility;
    s["password"] = !access_.password.empty();
    s["ask"] = access_.ask;
    s["limit"] = access_.limit;
    s["spectator_limit"] = access_.spectator_limit;
    s["spectators"] = (int)access_.spectators.size();
    s["waiting"] = (int)access_.queue.size();
    if (state_ == State::kResults) s["results"] = results_;
    Json::Value roster(Json::arrayValue);
    for (const Member& m : roster_) {
        Json::Value r(Json::objectValue);
        r["id"] = m.player;
        r["leader"] = access_.Leader(m.player);
        r["name"] = m.name;
        r["ping"] = m.ping;
        auto it = ready_.find(access_.Leader(m.player));
        r["ready"] = it != ready_.end() && it->second;
        r["team"] = teams_.count(m.player) ? teams_.at(m.player) : 0;
        r["spectator"] = access_.spectators.count(m.player) != 0;
        r["away"] = away_.count(access_.Leader(m.player)) != 0;
        r["builder"] = !access_.spectators.count(m.player) && (m.player == 0 || !card_["chosen"].asBool() ||
                        (builders_.count(m.player) && builders_.at(m.player)));
        r["host"] = m.player == 0;
        auto joined = joined_ms_.find(m.player);
        r["here_ms"] = joined != joined_ms_.end() ? now_ms - joined->second : 0.0;
        roster.append(r);
    }
    s["roster"] = roster;
    return Write(s);
}

// ---- guest ----------------------------------------------------------------------------------

void Lobby::Receive(const std::string& json, double now_ms) {
    {
        // The host resends an unchanged snapshot once a second: nothing new (its countdown
        // time is the one it was built with: taking it again would restart the count)
        std::lock_guard<std::mutex> guard(lock_);
        if (!host_ && active_ && json == snapshot_) {
            return;
        }
    }
    Json::Value s;
    if (json.size() > 65536 || !ReadObject(json, &s) || !s["v"].isInt() || s["v"].asInt() != kSnapshotVersion) {
        return;
    }
    // (of the kinds they must be: asString() of a list throws)
    for (auto key : {"state", "camp"}) if (!s[key].isString()) s[key] = "";
    if (!s["countdown_ms"].isNumeric()) s["countdown_ms"] = 0.0;
    std::lock_guard<std::mutex> guard(lock_);
    if (host_) {
        return;
    }
    active_ = true;
    state_ = StateFromName(s.get("state", "").asString());
    camp_path_ = s.get("camp", "").asString();
    card_ = s["card"].isObject() ? s["card"] : Json::Value(Json::objectValue);
    if (!Normalize(card_)) card_ = Json::Value(Json::objectValue);
    site_ = s["site"].isObject() ? s["site"] : Json::Value(Json::objectValue);
    received_countdown_ms_ = s.get("countdown_ms", 0.0).asDouble();
    received_ms_ = now_ms;
    access_.waiting = false;
    access_.supports_local = s["local_players"].isBool() && s["local_players"].asBool();
    access_.spectators.clear();
    if (s["roster"].isArray()) for (auto& m : s["roster"]) {
        if (m.isObject() && m["spectator"].isBool() && m["spectator"].asBool() && m["id"].isInt())
            access_.spectators.insert(m["id"].asInt());
    }
    snapshot_ = json;
}

std::string Lobby::RandomKey() {
    unsigned char bytes[16];
#ifdef _WIN32
    if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return "";
#else
    if (RAND_bytes(bytes, sizeof(bytes)) != 1) return "";
#endif
    return HexBytes(bytes, sizeof(bytes));
}

std::string Lobby::TransferSettings() const {
    std::lock_guard<std::mutex> guard(lock_);
    Json::Value s(Json::objectValue);
    if (!host_) return "";
    s["password"] = access_.password;
    s["visibility"] = access_.visibility;
    s["ask"] = access_.ask;
    s["limit"] = access_.limit;
    s["spectator_limit"] = access_.spectator_limit;
    Json::Value banned(Json::arrayValue);
    for (const auto& b : access_.banned) banned.append(b);
    s["banned"] = banned;
    return Write(s);
}

void Lobby::ApplyTransfer(const std::string& settings, const std::string& token) {
    Json::Value s;
    bool parsed = settings.size() <= 16384 && ReadObject(settings, &s);
    if (parsed) {  // (the last host's word)
        for (auto key : {"password", "visibility"}) if (!s[key].isString()) s.removeMember(key);
        if (!s["ask"].isBool()) s.removeMember("ask");
        for (auto key : {"limit", "spectator_limit"}) if (!s[key].isInt()) s.removeMember(key);
    }
    std::lock_guard<std::mutex> guard(lock_);
    if (!host_) return;
    auto& a = access_;
    a.transfer = token.size() == 32 ? token : "";
    if (parsed) {
        a.password = s.get("password", "").asString().substr(0, 48);
        std::string v = s.get("visibility", "public").asString();
        if (v == "public" || v == "friends" || v == "invite") a.visibility = v;
        a.ask = s.get("ask", false).asBool();
        int limit = s.get("limit", 8).asInt();
        if (limit >= 2 && limit <= 8) a.limit = limit;
        int spectators = s.get("spectator_limit", 4).asInt();
        if (spectators >= 0 && spectators <= 4) a.spectator_limit = spectators;
        if (s["banned"].isArray())
            for (const auto& b : s["banned"])
                if (b.isString() && a.banned.size() < 256) a.banned.insert(b.asString());
    }
    dirty_ = true;
}

void Lobby::JoinTransfer(const std::string& token) {
    std::lock_guard<std::mutex> guard(lock_);
    if (host_) return;
    access_.invite = token.substr(0, 32);
    access_.transferring = true;
}

std::string Lobby::Challenge(int id) {
    std::lock_guard<std::mutex> guard(lock_);
    if (!host_ || access_.members.count(id)) return "";
    std::string nonce;
    if (!access_.password.empty()) nonce = RandomKey();
    access_.challenges[id] = nonce;
    return nonce;
}

std::string Lobby::Answer(const std::string& nonce) {
    std::lock_guard<std::mutex> guard(lock_);
    access_.waiting = true;
    if (nonce.empty() || access_.transferring) return "";  // (a handover's token stands in for the password)
    if (nonce.size() != 32) return "invalid";
    if (access_.reply.empty()) {
        access_.prompt = nonce;
        return "prompt";
    }
    auto proof = Proof(access_.reply, nonce);
    access_.prompt.clear();
    access_.reply.clear();
    return proof;
}

bool Lobby::Admitted(int id) const {
    std::lock_guard<std::mutex> guard(lock_);
    return !host_ || access_.members.count(id) != 0;
}

bool Lobby::Muted(int id) const {
    std::lock_guard<std::mutex> guard(lock_);
    return access_.muted.count(id) != 0;
}

void Lobby::Depart(int id) {
    std::lock_guard<std::mutex> guard(lock_);
    auto seat = access_.locals.find(id);
    if (seat != access_.locals.end()) {
        ready_[seat->second] = false;
        access_.locals.erase(seat);
    }
    for (auto it = access_.locals.begin(); it != access_.locals.end();) {
        it = it->second == id ? access_.locals.erase(it) : std::next(it);
    }
    access_.members.erase(id);
    access_.spectators.erase(id);
    activity_.erase(id);
    away_.erase(id);
    access_.challenges.erase(id);
    access_.queue.erase(id);
    access_.muted.erase(id);
    dirty_ = true;
}

std::string Lobby::Access(const std::string& action, int id, const std::string& value) {
    std::lock_guard<std::mutex> guard(lock_);
    auto& a = access_;
    if (action == "mute" && id >= 0) {
        if (!a.muted.erase(id)) a.muted.insert(id);
    }
    if (action == "muted") return a.muted.count(id) ? "yes" : "";
    if (action == "prompt") return a.prompt.empty() ? (a.waiting ? "waiting" : "") : "password";
    if (action == "answer" && !host_) {
        a.reply = value.substr(0, 48);
        return a.prompt;
    }
    if (action == "ticket") return a.visibility == "public" && host_ ? "" : a.invite;
    if (action == "join" && !host_) a.invite = value.substr(0, 32);
    if (!host_) return "";
    if (action == "visibility") return a.visibility;
    if (action == "marks") {
        std::string marks = a.password.empty() ? "" : "Password";
        if (a.ask) marks += marks.empty() ? "Ask" : " + Ask";
        if (!a.spectators.empty()) marks += (marks.empty() ? "" : " / ") + std::to_string(a.spectators.size()) + " watching";
        return marks;
    }
    if (action == "queue") {
        Json::Value list(Json::arrayValue);
        for (const auto& item : a.queue) {
            Json::Value row;
            row["id"] = item.first;
            row["name"] = item.second.name;
            row["ping"] = item.second.ping;
            list.append(row);
        }
        return Write(list);
    }
    if (action == "ban" && a.members.count(id)) a.banned.insert(a.members[id]);
    else if (action == "password") a.password = value.substr(0, 48);
    else if (action == "ask") a.ask = value == "1";
    else if (action == "limit" && id >= 2 && id <= 8 && a.Playing() <= id)
        a.limit = id;
    else if (action == "spectators" && id >= (int)a.spectators.size() && id <= 4) a.spectator_limit = id;
    else if (action == "access" && (value == "friends" || value == "invite" || value == "public")) {
        if (value != a.visibility) a.invite = RandomKey();
        a.visibility = value;
    } else if ((action == "accept" || action == "decline") && a.queue.count(id)) {
        a.queue[id].decision = action == "accept" ? 1 : -1;
    } else return "";
    dirty_ = true;
    return "ok";
}

// UNSPECIFIED means the host still has a decision to make. DISCONNECTED
// is reserved for a normal disconnect, never used as an admission outcome.
ConnectionClosedReason Lobby::Admit(int id, const std::string& identity, const std::string& name, int ping,
                                    const std::string& proof, const std::string& ticket, double now) {
    using Reason = ConnectionClosedReason;
    std::lock_guard<std::mutex> guard(lock_);
    auto& a = access_;
    if (!host_ || a.members.count(id)) return Reason::ADMITTED;
    if (a.banned.count(identity)) return Reason::CLIENT_BANNED;
    if (!a.transfer.empty() && ticket == a.transfer) {  // (back after a host transfer: was let in already)
        a.challenges.erase(id);
        a.queue.erase(id);
        a.members[id] = identity;
        dirty_ = true;
        return Reason::ADMITTED;
    }
    if (state_ == State::kPlaying && card_["late"] == "closed") return Reason::LATE_CLOSED;
    if (!a.queue.count(id)) {
        if (identity.compare(0, 6, "steam:") == 0 && a.visibility != "public" &&
            (a.invite.empty() || a.invite != ticket)) return Reason::LOBBY_PRIVATE;
        if (!a.password.empty() && (proof.size() != 64 || Proof(a.password, a.challenges[id]) != proof))
            return Reason::WRONG_PASSWORD;
        a.challenges.erase(id);
        if (a.ask) {
            a.queue[id] = Applicant{name, ping, now + 60000.0, 0};
            dirty_ = true;
        }
    }
    if (a.queue.count(id)) {
        auto& entry = a.queue[id];
        if (now >= entry.deadline) return Reason::ASK_TIMEOUT;
        if (entry.decision < 0) return Reason::DECLINED;
        if (!entry.decision) return Reason::UNSPECIFIED;
        a.queue.erase(id);
    }
    if (state_ == State::kPlaying && card_["late"] == "spectator") {
        if ((int)a.spectators.size() >= a.spectator_limit) return Reason::LOBBY_FULL;
        a.spectators.insert(id);
    } else if (a.Playing() >= a.limit)
        return Reason::LOBBY_FULL;
    a.members[id] = identity;
    dirty_ = true;
    return Reason::ADMITTED;
}
