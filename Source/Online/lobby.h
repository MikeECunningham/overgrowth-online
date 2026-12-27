//-----------------------------------------------------------------------------
//           Name: lobby.h
//    Description: Overgrowth Online lobbies, "the camp" (docs_lobby_plan.md).
//                 The host opens a camp: a level every player waits in as
//                 their own character, with the lobby board over it. The host
//                 keeps this state (who is here, who is ready, the next
//                 expedition's card, the countdown) and sends all of it as one
//                 JSON snapshot; guests keep the last snapshot and only ask
//                 (LobbyRequest). Start and the way back are level changes.
//        License: Apache-2.0
//-----------------------------------------------------------------------------
#pragma once

#include <JSON/json.h>

#include <map>
#include <set>
#include <Game/connection_closed_reason.h>
#include <mutex>
#include <string>
#include <vector>

class Lobby {
   public:
    enum class State {
        kNone,       // no lobby: a session hosted the old way (straight into a level)
        kCamp,       // gathering in the camp
        kCountdown,  // leaving in a few seconds (an un-ready cancels it)
        kResults,    // back at the fire, last expedition frozen
        kPlaying     // on the expedition; the camp comes back when the host ends it
    };

    static const int kSnapshotVersion = 1;
    static constexpr double kCountdownMs = 5000.0;

    struct Member {
        int player = -1;   // the script API's id (the host is 0)
        std::string name;
        int ping = -1;     // the host's round trip to them, ms
    };

    // ---- both sides --------------------------------------------------------------
    bool Active() const;
    State GetState() const;
    static std::string StateName(State state);
    std::string CampPath() const;
    bool IsCampLevel(const std::string& level_path) const;  // (by file name: paths come in several spellings)
    std::string Snapshot() const;                            // JSON; guests: the last one received
    double CountdownLeftMs(double now_ms) const;
    std::string Card() const;                                // the card's JSON

    // ---- host -------------------------------------------------------------------
    void Open(const std::string& camp_path, const std::string& card_json);
    void Close();
    bool IsHost() const;
    int InsaneAI() const;  // a camp's game: 1 its enemies have the Insane AI, 0 not; -1 no such game (our own setting)
    int Difficulty() const;
    Json::Value Rules() const;
    bool MayBuild(int player) const;
    std::string Preset(const std::string& action, const std::string& name);
    void SetCard(const std::string& card_json);
    // Private admission state never enters LobbyState. Only Access() is called
    // by local UI. Remote players have the narrower Request() interface.
    std::string Access(const std::string& action, int id, const std::string& value);
    std::string Challenge(int id);
    std::string Answer(const std::string& nonce);
    bool Admitted(int id) const;
    // Reserve one slot atomically with pending network admissions.
    bool AddLocal(int leader, int player);
    bool SupportsLocalPlayers() const;
    bool Spectator(int id) const;
    bool Watching(int id) const;
    std::string Population() const;
    bool Muted(int id) const;
    void Depart(int id);
    ConnectionClosedReason Admit(int id, const std::string& identity, const std::string& name, int ping,
                                 const std::string& proof, const std::string& ticket, double now);
    static std::string RandomKey();
    // Host transfer (phase 5): the old host's private settings for the new one; the new
    // host takes them with a one-time token, and those who come back with it skip the
    // password, the queue and the limit (a ban still holds)
    std::string TransferSettings() const;
    void ApplyTransfer(const std::string& settings, const std::string& token);
    void JoinTransfer(const std::string& token);  // guest: before connecting to the new host
    void SetSite(const std::string& key, const std::string& value);  // the camp's own facts (the fire)
    bool Start(bool force, double now_ms, std::string* why);
    std::string Opposition() const;  // arena card: "" when someone faces someone, else why not
    void Cancel();
    void Launched(double now_ms);
    void Stat(int player, const std::string& key, int value);
    void StatsPaused(bool paused);  // arena: KOs, kills, downs and deaths count only in the fight
    // The arena's frozen match result (host, from FinishMatch): ranked here with each player's KOs of
    // that match, leavers added; the series tally counts wins across Continue's matches
    void ArenaResult(const std::string& json, double now_ms);
    void Saved(const std::string& path);
    void BackToCamp(double now_ms);
    void Request(int player, const std::string& kind, const std::string& value, double now_ms);
    // Each frame with the players present; true when the snapshot changed
    bool UpdateHost(const std::vector<Member>& present, double now_ms);
    void RebuildSnapshot(double now_ms);  // (before a level is announced: the latest state goes with it)

    // ---- guest ------------------------------------------------------------------
    void Receive(const std::string& json, double now_ms);

   private:
    std::string BuildSnapshot(double now_ms) const;  // (locked)
    struct Applicant {
        std::string name;
        int ping = -1;
        double deadline = 0;
        int decision = 0;
    };
    struct AccessState {
        std::string password, visibility = "public", invite;
        std::string prompt, reply;
        std::string transfer;       // host: the handover's token
        bool transferring = false;  // guest: coming back with it (no password prompt)
        bool ask = false, waiting = false;
        int limit = 8;
        int spectator_limit = 4;
        std::set<int> spectators;
        std::map<int, std::string> challenges, members;
        std::map<int, int> locals;  // player -> leader, not separate connections
        bool supports_local = false;
        int Playing() const { return 1 + int(members.size()) + int(locals.size()) - int(spectators.size()); }
        int Leader(int player) const {
            auto it = locals.find(player);
            return it == locals.end() ? player : it->second;
        }
        std::map<int, Applicant> queue;
        std::set<std::string> banned;
        std::set<int> muted;
    } access_;
    std::map<int, double> activity_;
    std::set<int> away_;
    bool Participating(int id) const;  // locked
    int PresentPlayers() const;
    std::string OppositionLocked() const;  // "" or why nobody would face anybody (arena)
    void Balance(bool shuffle);
    std::map<int, int> teams_;
    std::map<int, bool> builders_;
    bool AllReady() const;                           // (locked)

    mutable std::mutex lock_;
    bool active_ = false;
    bool host_ = false;
    State state_ = State::kNone;
    std::string camp_path_;
    Json::Value card_ = Json::Value(Json::objectValue);
    Json::Value site_ = Json::Value(Json::objectValue);
    Json::Value results_;
    std::map<int, Json::Value> scores_;
    std::map<int, Json::Value> match_base_;  // scores_ when the arena's last match ended
    bool stats_paused_ = false;
    double match_from_ms_ = 0;  // the arena match under way started (a leaver since then is marked)
    double launched_ms_ = 0;
    std::vector<Member> roster_;
    std::map<int, bool> ready_;
    std::map<int, double> joined_ms_;
    double countdown_end_ms_ = 0.0;
    bool forced_ = false;
    bool dirty_ = true;
    std::string snapshot_;
    double received_ms_ = 0.0;
    double received_countdown_ms_ = 0.0;
};
