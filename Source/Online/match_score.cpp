// Host-authoritative combat scores, competitive rounds and deployment. Apache-2.0.
#include <Online/match_score.h>
#include <Online/competitive_spawn.h>
#include <Online/friendly_progression.h>
#include <Online/session_saves.h>
#include <Online/online.h>
#include <Main/engine.h>
#include <Main/scenegraph.h>
#include <Game/level.h>
#include <AI/navmesh.h>
#include <Objects/movementobject.h>
#include <Internal/timer.h>
#include <Editors/map_editor.h>
#include <deque>
#include <UserInput/input.h>
#include <GUI/dimgui/dimgui.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <set>
#include <map>

extern Timer game_timer;
namespace MatchScore {
namespace {
constexpr float kRoundRecapSeconds = 9.f;
struct Stats {
    int kills = 0, deaths = 0, assists = 0, captures = 0, returns = 0;
};
struct Life {
    int avatar = -1;
    float spawn_at = 0;
    bool down = false, held = false, awaiting_placement = false;
    int searches = 0;
    float placed_at = -100;
    vec3 spawn{0.f};
};
struct Base { int team; vec3 pos; float radius; };
struct State {
    std::map<PlayerID, Stats> scores;
    std::map<int, int> round_points, round_wins, team_captures;
    std::map<PlayerID, int> round_deaths;
    std::vector<Base> bases;
    std::vector<vec3> markers;
    std::vector<PlayerID> pending_deaths;
    int round = 1, round_winner = -1;
    bool teams_ready = false, bases_ready = false, final = false, pending_finish = false;
    bool round_shop_offered = false;
    std::map<PlayerID, Life> lives;
    std::set<int> defeated;
    std::string winner, objective;
    std::deque<std::pair<float, std::string>> feed;
    std::map<PlayerID, int> ping;
    float finished = 0, next_publish = 0, next_update = 0;
    bool initialized = false;
} state;
Online* Net() { return Online::Instance(); }
bool Playing() {
    auto* engine = Engine::Instance();
    if (!engine->IsLevelLoaded()) return false;
    if (Net()->IsActive()) return !Net()->LobbyWaiting() && !Net()->LobbyBuild();
    auto* graph = engine->GetSceneGraph();
    return graph && graph->map_editor && graph->map_editor->state_ == MapEditor::kInGame;
}
MovementObject* Actor(int id) {
    auto* graph = Engine::Instance()->GetSceneGraph();
    if (!graph || id < 0 || !graph->DoesObjectWithIdExist(id)) return nullptr;
    auto* obj = graph->GetObjectFromID(id);
    return obj->GetType() == _movement_object ? static_cast<MovementObject*>(obj) : nullptr;
}
bool FindSeat(int id, PlayerState& seat) {
    if (id < 0) return false;
    if (Net()->IsActive()) return Net()->TryGetPlayerState(seat, id);
    auto* actor = Actor(id);
    if (!actor || !actor->controlled) return false;
    seat.player_id = std::max(0, actor->controller_id);
    seat.object_id = id;
    seat.playername = "Player " + std::to_string(seat.player_id + 1);
    return true;
}
std::vector<PlayerState> Roster() {
    if (Net()->IsActive()) return Net()->GetPlayerStates();
    std::vector<PlayerState> rows;
    for (Object* obj : Engine::Instance()->GetSceneGraph()->movement_objects_) {
        PlayerState seat;
        if (FindSeat(obj->GetID(), seat)) rows.push_back(seat);
    }
    return rows;
}
int KillLimit() {
    const int limits[] = {5, 10, 25, 50, 100};
    return limits[Net()->ModeSetting("og-online-deathmatch.limit")];
}
int RoundCount() {
    return 1 + 2 * Net()->ModeSetting(Net()->IsCTF() ? "og-online-ctf.rounds" : "og-online-deathmatch.rounds");
}
int CaptureLimit() {
    const int limits[] = {1, 3, 5, 10};
    return limits[std::max(0, std::min(3, Net()->ModeSetting("og-online-ctf.limit")))];
}
std::string RoundKey() {
    return Net()->LobbyMode() + ":round:" + std::to_string(state.round);
}
int Group(const PlayerState& p) {
    if (Net()->IsFreeForAll()) return int(p.player_id);
    if (!Net()->IsActive()) return p.team;
    const int assigned = Net()->AssignedModeTeam(p.object_id);
    return assigned ? assigned : p.team;
}
Json::Value Snapshot() {
    Json::Value m;
    m["action"] = "match_scores";
    m["winner"] = state.winner;
    m["round"] = state.round;
    m["live"] = state.initialized && state.winner.empty();
    m["teams_ready"] = state.teams_ready;
    m["final"] = state.final;
    m["objective"] = state.objective;
    for (const auto& line : state.feed) {
        float age = game_timer.wall_time - line.first;
        if (age < 5) {
            Json::Value item;
            item.append(age);
            item.append(line.second);
            m["feed"].append(item);
        }
    }
    for (const auto& team : state.round_points) {
        Json::Value row;
        row.append(team.first);
        row.append(team.second);
        m["teams"].append(row);
    }
    for (const auto& entry : state.round_wins) {
        Json::Value row;
        row.append(entry.first); row.append(entry.second);
        m["wins"].append(row);
    }
    for (const auto& entry : state.team_captures) {
        Json::Value row;
        row.append(entry.first); row.append(entry.second);
        m["captures"].append(row);
    }
    for (const auto& pair : state.scores) {
        Json::Value row;
        row.append(pair.first);
        row.append(pair.second.kills);
        row.append(pair.second.deaths);
        row.append(pair.second.assists);
        auto ping = state.ping.find(pair.first);
        row.append(ping == state.ping.end() ? 0 : ping->second);
        row.append(pair.second.captures);
        row.append(pair.second.returns);
        m["rows"].append(row);
    }
    return m;
}
void Publish() {
    if (Net()->IsHosting()) Net()->Send<OnlineMessages::LobbyControl>(Json::FastWriter().write(Snapshot()));
}
std::string GroupName(int team) {
    if (team < 0) return "Draw";
    if (Net()->IsFreeForAll()) {
        for (const auto& seat : Roster())
            if (int(seat.player_id) == team) return seat.playername;
        return "Player " + std::to_string(team + 1);
    }
    return "Team " + std::to_string(team);
}
int MatchWinner() {
    int best = -1, wins = 0;
    for (const auto& entry : state.round_wins) {
        if (entry.second > wins) { best = entry.first; wins = entry.second; }
        else if (entry.second == wins) best = -1;
    }
    return best;
}
void Finish(int team) {
    if (!state.winner.empty()) return;
    state.round_winner = team;
    if (team >= 0) ++state.round_wins[team];
    state.final = state.round >= RoundCount();
    state.winner = GroupName(state.final ? MatchWinner() : team);
    state.finished = game_timer.wall_time;
    state.pending_finish = true;
    state.round_shop_offered = false;
}
int Lives() {
    const int budgets[] = {0, 1, 2, 3, 5, 10};
    return budgets[Net()->ModeSetting("og-online-deathmatch.lives")];
}
void Apply(int victim, int source, const std::vector<int>& contributors) {
    auto* body = Actor(victim);
    if (!body || (Net()->IsCompetitive() && !CompetitiveRoundLive()) || !state.winner.empty() || !state.defeated.insert(victim).second) return;
    PlayerState v, k;
    bool player = FindSeat(victim, v);
    if (Net()->IsCompetitive() && !player) return;
    bool credited = FindSeat(source, k);
    auto* attacker = Actor(source);
    bool enemy = attacker && attacker != body && !body->ASOnSameTeam(attacker);
    const std::string name = player ? v.playername : body->GetName().empty() ? "NPC"
                                                                             : body->GetName();
    if (player) {
        ++state.scores[v.player_id].deaths;
        if (Net()->IsCompetitive()) {
            ++state.round_deaths[v.player_id];
            state.pending_deaths.push_back(v.player_id);
        }
    }
    if (enemy && credited) ++state.scores[k.player_id].kills;
    std::set<PlayerID> assists;
    for (int id : contributors) {
        PlayerState a;
        if (id != source && id != victim && FindSeat(id, a) && Actor(id) && !body->ASOnSameTeam(Actor(id)) && assists.insert(a.player_id).second)
            ++state.scores[a.player_id].assists;
    }
    std::string feed;
    if (source == victim)
        feed = name + " died by suicide";
    else if (!attacker)
        feed = name + " fell to the environment";
    else
        feed = (credited ? k.playername : "NPC") + " defeated " + name + (enemy ? "" : " (friendly fire)");
    state.feed.emplace_back(game_timer.wall_time, feed);
    if (state.feed.size() > 4) state.feed.pop_front();
    if (Net()->IsDeathmatch() && enemy && credited) {
        const int group = Group(k);
        if (++state.round_points[group] >= KillLimit()) Finish(group);
    }
    Publish();
}
bool Spawn(const PlayerState& seat, const std::vector<PlayerState>& roster, const vec3& origin,
           const Life& life, vec3& result) {
    const auto* own_slot = Net()->GetLobbySlot(seat.player_id);
    const int team = !Net()->IsFreeForAll() && own_slot && own_slot->next_team ? own_slot->next_team : Group(seat);
    std::vector<CompetitiveSpawn::Field> fields;
    std::vector<vec3> anchors;
    for (const Base& base : state.bases) {
        if (base.radius > 0) fields.push_back({base.pos, base.radius, base.team == team, true});
        if (base.team == team) {
            anchors.push_back(base.pos);
            // An attacker-only capture point is a muster, without an exclusion field.
            if (base.radius == 0 && life.avatar < 0) fields.push_back({base.pos, 7.f, true, true});
        }
    }
    const size_t base_count = anchors.size();
    auto near_base_height = [&](const vec3& pos) {
        return !base_count || std::any_of(anchors.begin(), anchors.begin() + base_count,
            [&](const vec3& base) { return std::abs(pos.y() - base.y()) <= 4.f; });
    };
    const float now = game_timer.game_time;
    for (const auto& other : roster) {
        auto it = state.lives.find(other.player_id);
        if (other.player_id == seat.player_id || it == state.lives.end() ||
            it->second.avatar != other.object_id || it->second.down || it->second.held) continue;
        auto* body = Actor(other.object_id);
        if (!body || !body->enabled_) continue;
        // Positions on owning peers may catch up one or more ticks after deployment.
        const bool just_placed = it->second.awaiting_placement || now - it->second.placed_at < .75f;
        if (!just_placed && body->ASGetIntVar("knocked_out")) continue;
        const vec3 pos = just_placed ? it->second.spawn : body->position;
        const bool ally = Group(other) == team;
        fields.push_back({pos, 7.f, ally, false});
        if (ally) anchors.push_back(pos);
    }
    anchors.push_back(origin);
    anchors.insert(anchors.end(), state.markers.begin(), state.markers.end());
    std::vector<std::pair<float, vec3>> candidates;
    auto consider = [&](const vec3& p) {
        if (!near_base_height(p)) return;
        float score = CompetitiveSpawn::Score(p, origin, fields);
        if (std::isfinite(score)) candidates.emplace_back(score, p);
    };
    const float phase = (life.searches % 12) * .21f + (seat.player_id % 5) * .17f;
    for (const vec3& a : anchors) {
        consider(a);
        for (float radius : {3.f, 7.5f, 12.f, 20.f, 32.f, 48.f}) {
            for (int i = 0; i < 8; ++i) {
                float angle = i * .7853982f + phase;
                consider(a + vec3(std::cos(angle) * radius, 0, std::sin(angle) * radius));
            }
        }
    }
    // Probe just outside a contested field, including unusually large map-authored bases.
    for (const auto& field : fields) if (!field.friendly) {
        for (int i = 0; i < 12; ++i) {
            float angle = i * .523599f + phase;
            consider(field.pos + vec3(std::cos(angle), 0, std::sin(angle)) * (field.radius + 2.f));
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b){ return a.first > b.first; });
    // Rotate through less promising terrain if the highest-scored sector has
    // no safe footing. Never substitute an unvalidated point for a failed probe.
    auto* nav = Engine::Instance()->GetSceneGraph()->GetNavMesh();
    NavPoint anchor_nav;
    if (nav) for (size_t i = 0; i < (base_count ? base_count : anchors.size()); ++i) {
        const vec3& a = anchors[i];
        auto point = nav->GetNavPoint(a);
        if (point.IsSuccess() && distance_squared(a, point.GetPoint()) < 4.f) { anchor_nav = point; break; }
    }
    const size_t probes = std::min<size_t>(96, candidates.size());
    for (size_t i = 0; i < probes; ++i) {
        size_t index = (size_t(life.searches) * probes + i) % candidates.size();
        if (!Net()->FindSafeSpot(candidates[index].second, vec3(0, 0, 1), 0, &result, seat.object_id) ||
            !near_base_height(result) || !std::isfinite(CompetitiveSpawn::Score(result, origin, fields))) continue;
        if (anchor_nav.IsSuccess()) {
            auto dest = nav->GetNavPoint(result);
            if (!dest.IsSuccess() || distance_squared(dest.GetPoint(), result) >= 4.f) continue;
            auto path = nav->FindPath(anchor_nav.GetPoint(), dest.GetPoint(), 0xffff, 0);
            if (!path.success || path.waypoints.empty() || distance_squared(path.waypoints.back(), dest.GetPoint()) > 4.f) continue;
        }
        return true;
    }
    return false;
}
}  // namespace
Json::Value Inspect() { return Snapshot(); }
int CompetitiveRound() { return state.round; }
bool CompetitiveRoundLive() {
    return Net()->IsCompetitive() && state.initialized && state.winner.empty() &&
           !SessionSaves::ResumingGameplay() && !FriendlyProgression::CompetitiveIntermissionOpen();
}
bool CompetitiveTeamsReady() { return Net()->IsCompetitive() && state.teams_ready; }
bool ConfirmedDefeat(int avatar) { return Net()->IsHosting() && Net()->IsCompetitive() && state.defeated.count(avatar); }
bool CompetitiveSeatAlive(int seat) {
    if (seat < 0 || !Net()->IsHosting() || !Net()->IsCompetitive()) return false;
    const auto entry = state.lives.find(seat);
    if (entry == state.lives.end()) return false;
    const auto& life = entry->second;
    if (life.down || life.held || life.awaiting_placement || state.defeated.count(life.avatar)) return false;
    auto* actor = Actor(life.avatar);
    return actor && actor->enabled_ && actor->ASHasVar("knocked_out") && !actor->ASGetIntVar("knocked_out");
}
void SetCTFSpawnBase(int team, const vec3& pos, float radius) {
    if (!Net()->IsHosting() || !Net()->IsCTF() || team < 1 ||
        !std::isfinite(pos.x()) || !std::isfinite(pos.y()) || !std::isfinite(pos.z()) ||
        !std::isfinite(radius) || radius < 0) return;
    for (auto& base : state.bases) if (base.team == team && distance_squared(base.pos, pos) < .001f) {
        base.radius = std::max(base.radius, radius);
        return;
    }
    state.bases.push_back({team, pos, radius});
}
void CTFBasesReady() { if (Net()->IsHosting() && Net()->IsCTF()) state.bases_ready = true; }
void CreditCTFCapture(int team, int seat) {
    if (!Net()->IsHosting() || !Net()->IsCTF() || !CompetitiveRoundLive() || team < 1) return;
    if (seat >= 0) ++state.scores[seat].captures;
    ++state.team_captures[team];
    if (++state.round_points[team] >= CaptureLimit()) Finish(team);
    Publish();
}
void CreditCTFReturn(int seat) {
    if (!Net()->IsHosting() || !Net()->IsCTF() || !CompetitiveRoundLive() || seat < 0) return;
    ++state.scores[seat].returns;
    Publish();
}
void EndCTFDefenseRound(int team) {
    if (!Net()->IsHosting() || !Net()->IsCTF() || !CompetitiveRoundLive() || team < 0) return;
    Finish(team == 0 ? -1 : team);
    Publish();
}
void SetObjective(const std::string& description) {
    if (!Net()->IsClient()) state.objective = description.substr(0, 256);
}
Json::Value Save() {
    if (!Net()->IsHosting() || !Net()->IsCompetitive()) return {};
    Json::Value data(Json::objectValue);
    data["round"] = state.round;
    data["winner"] = state.winner;
    data["final"] = state.final;
    if (!state.winner.empty()) {
        data["recap_elapsed"] = std::max(0.f, std::min(kRoundRecapSeconds, game_timer.wall_time - state.finished));
        data["round_shop_offered"] = state.round_shop_offered;
        if (state.pending_finish) {
            data["pending_round_winner"] = Net()->IsFreeForAll() ? -1 : state.round_winner;
            if (Net()->IsFreeForAll() && state.round_winner >= 0) {
                const auto* slot = Net()->GetLobbySlot(state.round_winner);
                if (slot) data["pending_winning_slot"] = slot->uid;
            }
        }
    }
    data["players"] = Json::Value(Json::objectValue);
    for (const auto& slot : Net()->GetLobbySlots()) {
        if (slot.uid.empty()) continue;
        const auto& stats = state.scores[slot.id];
        auto& row = data["players"][slot.uid];
        for (int n : {stats.kills, stats.deaths, stats.assists, stats.captures, stats.returns,
                      state.round_deaths[slot.id]}) row.append(n);
        row.append(Net()->IsFreeForAll() ? state.round_points[slot.id] : 0);
        row.append(Net()->IsFreeForAll() ? state.round_wins[slot.id] : 0);
    }
    data["teams"] = Json::Value(Json::arrayValue);
    if (!Net()->IsFreeForAll()) {
        std::set<int> teams;
        for (const auto& e : state.round_points) teams.insert(e.first);
        for (const auto& e : state.round_wins) teams.insert(e.first);
        for (const auto& e : state.team_captures) teams.insert(e.first);
        for (int team : teams) {
            Json::Value row;
            for (int n : {team, state.round_points[team], state.round_wins[team], state.team_captures[team]}) row.append(n);
            data["teams"].append(row);
        }
    }
    return data;
}
bool ValidSave(const Json::Value& data) {
    if (data.isNull()) return true;
    if (!data.isObject() || !data["round"].isInt() || data["round"].asInt() < 1 || data["round"].asInt() > 7 ||
        !data["winner"].isString() || data["winner"].asString().size() > 256 || !data["final"].isBool() ||
        !data["players"].isObject() || data["players"].size() > 256 ||
        !data["teams"].isArray() || data["teams"].size() > 256) return false;
    if ((data.isMember("round_shop_offered") && !data["round_shop_offered"].isBool()) ||
        (data.isMember("recap_elapsed") && (!data["recap_elapsed"].isNumeric() ||
            !(data["recap_elapsed"].asDouble() >= 0 && data["recap_elapsed"].asDouble() <= kRoundRecapSeconds))) ||
        (data.isMember("pending_round_winner") && (!data["pending_round_winner"].isInt() ||
            data["pending_round_winner"].asInt() < -1 || data["pending_round_winner"].asInt() > 4096)) ||
        (data.isMember("pending_winning_slot") && (!data["pending_winning_slot"].isString() ||
            !data["players"].isMember(data["pending_winning_slot"].asString())))) return false;
    auto valid = [](const Json::Value& row, unsigned size) {
        if (!row.isArray() || row.size() != size) return false;
        for (const auto& n : row) if (!n.isInt() || n.asInt() < 0 || n.asInt() > 100000000) return false;
        return true;
    };
    for (const auto& row : data["players"]) if (!valid(row, 8)) return false;
    for (const auto& row : data["teams"]) if (!valid(row, 4) || row[0].asInt() < 1) return false;
    return true;
}
bool Restore(const Json::Value& data, const Json::Value& actors) {
    if (!ValidSave(data)) return false;
    if (data.isNull() || !Net()->IsCompetitive()) return true;
    Reset();
    state.round = data["round"].asInt();
    state.winner = data["winner"].asString();
    state.final = data["final"].asBool();
    state.finished = game_timer.wall_time - data.get("recap_elapsed", 0.f).asFloat();
    state.round_shop_offered = data.get("round_shop_offered", FriendlyProgression::ShopOpen()).asBool();
    state.pending_finish = !state.winner.empty() && data.isMember("pending_round_winner");
    state.round_winner = data.get("pending_round_winner", -1).asInt();
    for (const auto& row : data["teams"]) {
        int team = row[0].asInt();
        state.round_points[team] = row[1].asInt();
        state.round_wins[team] = row[2].asInt();
        state.team_captures[team] = row[3].asInt();
    }
    for (const auto& slot : Net()->GetLobbySlots()) {
        if (!data["players"].isMember(slot.uid)) continue;
        if (data["pending_winning_slot"] == slot.uid) state.round_winner = slot.id;
        const auto& r = data["players"][slot.uid];
        state.scores[slot.id] = {r[0].asInt(), r[1].asInt(), r[2].asInt(), r[3].asInt(), r[4].asInt()};
        state.round_deaths[slot.id] = r[5].asInt();
        if (Net()->IsFreeForAll()) {
            state.round_points[slot.id] = r[6].asInt();
            state.round_wins[slot.id] = r[7].asInt();
        }
    }
    for (const auto& seat : Roster()) {
        const auto* slot = Net()->GetLobbySlot(seat.player_id);
        if (!slot || !data["players"].isMember(slot->uid)) continue;
        // A previously empty slot can have scores from a disconnected fighter.
        // A new occupant still needs a legal deployment if no body was saved.
        if (!actors.isNull() && !actors.isMember("seat" + std::to_string(seat.player_id))) continue;
        auto* a = Actor(seat.object_id);
        if (!a || !a->enabled_) continue;
        auto& life = state.lives[seat.player_id];
        life.avatar = seat.object_id;
        life.spawn = a->position;
        life.down = a->ASGetIntVar("knocked_out") != 0;
        if (life.down) {
            state.defeated.insert(seat.object_id);
            life.spawn_at = game_timer.game_time + 3;
        }
    }
    Publish();
    return true;
}
void Reset() { state = State{}; }
bool Results() {
    return !state.winner.empty() && Playing() && !FriendlyProgression::CompetitiveIntermissionOpen() &&
           game_timer.wall_time - state.finished >= 3;
}
void Defeat(int victim, int killer, const std::vector<int>& assists) {
    if (!Playing() || !Net()->IsLocalAvatar(victim)) return;
    if (!Net()->IsActive() || Net()->IsHosting()) {
        Apply(victim, killer, assists);
        return;
    }
    Json::Value m;
    m["action"] = "match_defeat";
    m["victim"] = Net()->GetOriginalID(victim);
    m["round"] = state.round;
    m["killer"] = killer < 0 ? -1 : Net()->GetOriginalID(killer);
    for (int id : assists)
        if (id >= 0) m["assists"].append(Net()->GetOriginalID(id));
    Net()->Send<OnlineMessages::LobbyControl>(Json::FastWriter().write(m));
}
void Recover(int victim) {
    if (!Playing() || !Net()->IsLocalAvatar(victim)) return;
    if (!Net()->IsClient()) {
        state.defeated.erase(victim);
        return;
    }
    Json::Value m;
    m["action"] = "match_recover";
    m["victim"] = Net()->GetOriginalID(victim);
    m["round"] = state.round;
    Net()->Send<OnlineMessages::LobbyControl>(Json::FastWriter().write(m));
}
void Receive(unsigned peer, const Json::Value& m) {
    if (!Playing()) return;
    const auto round = m.get("round", 1);
    if (!round.isInt() || (Net()->IsHosting() && Net()->IsCompetitive() && round.asInt() != state.round)) return;
    if (Net()->IsHosting() && m["action"] == "match_recover" && m["victim"].isInt()) {
        int victim = Net()->GetObjectID(m["victim"].asInt());
        if (Net()->GetAvatarOwner(victim) == peer) state.defeated.erase(victim);
        return;
    }
    if (Net()->IsHosting() && m["action"] == "match_defeat" && m["victim"].isInt() && m["killer"].isInt()) {
        int victim = Net()->GetObjectID(m["victim"].asInt());
        if (Net()->GetAvatarOwner(victim) != peer || (!m["assists"].isNull() && !m["assists"].isArray()) || m["assists"].size() > 256) return;
        std::vector<int> ids;
        for (const auto& a : m["assists"])
            if (a.isInt()) ids.push_back(Net()->GetObjectID(a.asInt()));
        Apply(victim, Net()->GetObjectID(m["killer"].asInt()), ids);
    } else if (Net()->IsClient() && peer == 0 && m["action"] == "match_scores") {
        const auto winner = m["winner"].asString();
        if (round.asInt() != state.round || winner != state.winner) state.finished = game_timer.wall_time;
        state.winner = winner;
        state.round = round.asInt();
        state.final = m.get("final", false).asBool();
        state.initialized = m.get("live", false).asBool();
        state.teams_ready = m.get("teams_ready", false).asBool();
        state.objective = m["objective"].asString();
        state.round_points.clear();
        state.round_wins.clear();
        state.team_captures.clear();
        for (const auto& row : m["teams"]) state.round_points[row[0].asInt()] = row[1].asInt();
        for (const auto& row : m["wins"]) state.round_wins[row[0].asInt()] = row[1].asInt();
        for (const auto& row : m["captures"]) state.team_captures[row[0].asInt()] = row[1].asInt();
        state.feed.clear();
        for (const auto& line : m["feed"]) state.feed.emplace_back(game_timer.wall_time - line[0].asFloat(), line[1].asString());
        for (const auto& row : m["rows"]) {
            if (row.size() < 5) continue;
            state.scores[row[0].asUInt()] = {row[1].asInt(), row[2].asInt(), row[3].asInt(),
                                               row.size() > 5 ? row[5].asInt() : 0, row.size() > 6 ? row[6].asInt() : 0};
            state.ping[row[0].asUInt()] = row[4].asInt();
        }
    }
}
void Update(SceneGraph* graph) {
    if (!Playing() || Net()->IsClient() || !graph || SessionSaves::ResumingGameplay() || Engine::Instance()->waiting_for_input_ ||
        (Net()->IsActive() && !Net()->host_started_level)) return;
    float now = game_timer.game_time;
    if (now < state.next_update) return;
    state.next_update = now + .2f;
    for (auto it = state.defeated.begin(); it != state.defeated.end();) {
        auto* a = Actor(*it);
        if (!a || (Net()->IsLocalAvatar(*it) && a->ASHasVar("knocked_out") && !a->ASGetIntVar("knocked_out")))
            it = state.defeated.erase(it);
        else
            ++it;
    }
    if (!Net()->IsActive()) return;
    if (game_timer.wall_time >= state.next_publish) {
        state.next_publish = game_timer.wall_time + 4;
        const auto peers = Net()->GetPeers();
        if (!peers.empty()) {
            for (const auto& seat : Net()->GetPlayerStates()) {
                state.scores[seat.player_id];
                for (const auto& peer : peers)
                    if (peer.peer_id == seat.peer_id)
                        state.ping[seat.player_id] = std::lround(peer.current_ping_delta * 1000.f);
            }
            Publish();
        }
    }
    if (!Net()->IsCompetitive()) return;
    auto roster = Net()->GetPlayerStates();
    if (roster.empty()) return;
    const int budget = Net()->IsDeathmatch() ? Lives() : 0;
    if (budget && state.initialized && state.winner.empty()) {
        std::set<int> groups, remaining;
        for (const auto& seat : roster) {
            if ((!seat.connected && !seat.is_bot) || !Actor(seat.object_id)) continue;
            int group = Group(seat);
            groups.insert(group);
            if (state.round_deaths[seat.player_id] < budget) remaining.insert(group);
        }
        if (groups.size() > 1 && remaining.size() <= 1) {
            Finish(remaining.empty() ? -1 : *remaining.begin());
            Publish();
        }
    }
    // Defeat reports can arrive under the network peer lock. Deliver the
    // callbacks here. A decisive defeat uses the round intermission.
    if (state.winner.empty())
        for (PlayerID player : state.pending_deaths) FriendlyProgression::CompetitiveDeath(player);
    state.pending_deaths.clear();
    if (state.pending_finish) {
        state.pending_finish = false;
        std::vector<int> winners, match_winners;
        const int match_winner = state.final ? MatchWinner() : -1;
        bool human_win = false;
        for (const auto& seat : roster) {
            if ((!seat.connected && !seat.is_bot) || !Actor(seat.object_id)) continue;
            const int team = Group(seat);
            if (team == state.round_winner) {
                human_win |= !seat.is_bot;
                winners.push_back(seat.object_id);
            }
            if (team == match_winner) match_winners.push_back(seat.object_id);
        }
        if (Net()->ModeSetting("og-online-scaling.competitive_round")) {
            if (human_win) Net()->ChallengeEncounterWin(RoundKey());
            else if (state.round_winner >= 0) Net()->ChallengeEncounterWipe(RoundKey());
            Net()->ChallengeCompletion(RoundKey());
        }
        Net()->CompetitiveScalingBoundary(false);
        FriendlyProgression::CompetitiveRound(winners, state.final, match_winners);
    }
    if (FriendlyProgression::CompetitiveIntermissionOpen()) return;
    if (!state.winner.empty()) {
        if (game_timer.wall_time - state.finished < kRoundRecapSeconds) return;
        if (state.final) { Net()->EndLobbyGame(Net()->LobbyHostPlayerID()); return; }
        if (!state.round_shop_offered) {
            state.round_shop_offered = true;
            FriendlyProgression::BeginCompetitiveRoundShop();
            if (FriendlyProgression::CompetitiveIntermissionOpen()) return;
        }
        ++state.round;
        state.winner.clear();
        state.round_points.clear();
        state.round_deaths.clear();
        state.defeated.clear();
        state.lives.clear();
        state.bases.clear();
        state.bases_ready = false;
        state.initialized = false;
        state.teams_ready = false;
        state.round_winner = -1;
        Publish();
    }
    if (!state.teams_ready) {
        for (auto& seat : roster)
            if ((seat.connected || seat.is_bot) && !Actor(seat.object_id)) return;
        if (Net()->ModeSetting("og-online-scaling.competitive_round")) Net()->ChallengeEncounterBegin(RoundKey());
        if (state.round == 1) {
            for (Object* o : graph->movement_objects_)
                if (!Net()->IsPlayerCharacter(o->GetID()) && o->enabled_) {
                    o->SetEnabled(false);
                    Net()->Send<OnlineMessages::SetObjectEnabledMessage>(o->GetID(), false);
                }
        }
        state.markers.clear();
        for (Object* o : graph->GetObjectsOfType(_spawn_point)) state.markers.push_back(o->GetTranslation());
        for (Object* marker : graph->GetObjectsOfType(_placeholder_object)) {
            auto* params = marker->GetScriptParams();
            if (!params->HasParam("Name")) continue;
            const auto& name = params->GetStringVal("Name");
            if (name == "arena_spawn" || name == "player_spawn" || name == "character_spawn")
                state.markers.push_back(marker->GetTranslation());
        }
    }
    if (!Net()->IsFreeForAll()) {
        std::vector<std::pair<ObjectID, int>> assignments;
        std::vector<PlayerState> unassigned;
        int population[2] = {};
        bool changed = false;
        for (const auto& seat : roster) {
            if ((!seat.connected && !seat.is_bot) || !Actor(seat.object_id)) continue;
            int team = Net()->AssignedModeTeam(seat.object_id);
            const auto* slot = Net()->GetLobbySlot(seat.player_id);
            if (!team && slot && slot->team_reserved) { team = seat.team; changed = true; }
            if (!team) unassigned.push_back(seat);
            else {
                assignments.emplace_back(seat.object_id, team);
                if (team <= 2) ++population[team - 1];
            }
        }
        std::sort(unassigned.begin(), unassigned.end(), [](const PlayerState& a, const PlayerState& b) {
            if (Net()->IsLobbyHost(a.player_id) != Net()->IsLobbyHost(b.player_id)) return Net()->IsLobbyHost(a.player_id);
            return std::tie(a.is_bot, a.local_index, a.player_id) < std::tie(b.is_bot, b.local_index, b.player_id);
        });
        for (const auto& seat : unassigned) {
            int index = population[0] <= population[1] ? 0 : 1;
            ++population[index];
            assignments.emplace_back(seat.object_id, index + 1);
        }
        if (changed || !unassigned.empty()) Net()->AssignModeTeams(assignments);
    }
    state.teams_ready = true;
    if (Net()->IsCTF() && !state.bases_ready) return;
    bool deployed = false;
    for (const auto& seat : roster) {
        auto* a = Actor(seat.object_id);
        if ((!seat.connected && !seat.is_bot) || !a || !a->ASHasVar("knocked_out")) continue;
        state.scores[seat.player_id];
        auto& life = state.lives[seat.player_id];
        if (budget && state.round_deaths[seat.player_id] >= budget) continue;
        bool initial = life.avatar != seat.object_id;
        bool down = a->ASGetIntVar("knocked_out") != 0 || state.defeated.count(seat.object_id);
        if (!initial && life.awaiting_placement) {
            // The owner applies PlaceAvatar asynchronously. Interpolated proxies
            // can still be at a map start (or their previous corpse) meanwhile.
            if (!down && distance_squared(a->position, life.spawn) < 16.f) {
                life.awaiting_placement = false;
            } else if (!state.defeated.count(seat.object_id)) {
                if (now - life.placed_at >= 5.f) {
                    life.placed_at = now;
                    vec3 retry;
                    if (Spawn(seat, roster, life.spawn, life, retry)) {
                        life.spawn = retry;
                        Net()->PlaceAvatar(seat.object_id, retry, vec3(0, 0, 1));
                    } else ++life.searches;
                }
                continue;
            }
        }
        if (!initial && !down) {
            deployed = true;
            life.down = false;
            continue;
        }
        if (!initial && !life.down) {
            // Only the actor owner can report the detailed damage ledger. A
            // replacement character script without it still incurs a defeat.
            if (!state.defeated.count(seat.object_id) && !a->HasFunction("int RecordScoreDefeat()") &&
                !a->HasFunction("void RecordScoreDefeat()"))
                Apply(seat.object_id, -1, {});
            life.down = true;
            life.spawn_at = now + 3;
            continue;
        }
        if (now < life.spawn_at) continue;
        vec3 spot;
        if (!Spawn(seat, roster, initial ? a->position : life.spawn, life, spot)) {
            ++life.searches;
            life.spawn_at = now + .65f;
            if (initial && !life.held) {
                life.held = true;
                static_cast<Object*>(a)->SetEnabled(false);
                Net()->Send<OnlineMessages::SetObjectEnabledMessage>(seat.object_id, false);
            }
            continue;
        }
        if (life.held) {
            static_cast<Object*>(a)->SetEnabled(true);
            Net()->Send<OnlineMessages::SetObjectEnabledMessage>(seat.object_id, true);
        }
        Net()->CommitRespawnTeam(seat.player_id);
        if (!initial) Net()->CompetitiveScalingBoundary(true, seat.object_id);
        state.defeated.erase(seat.object_id);
        life = Life{};
        life.avatar = seat.object_id;
        life.spawn = spot;
        life.placed_at = now;
        life.awaiting_placement = seat.peer_id != Net()->LocalPeerID();
        life.spawn_at = now + 3;
        deployed = true;
        Net()->ApplyAssignedTeam(seat.object_id);
        FriendlyProgression::CompetitiveRespawn(seat.object_id);
        Net()->PlaceAvatar(seat.object_id, spot, vec3(0, 0, 1));
    }
    if (!state.initialized && deployed) { state.initialized = true; Publish(); }
}
void Draw() {
    if (!Playing() || !ImGui::GetCurrentContext() || FriendlyProgression::CompetitiveIntermissionOpen()) return;
    auto& io = ImGui::GetIO();
    bool tab = !io.WantTextInput && !IsWritingOnlineChat() && Input::Instance()->getKeyboard().isScancodeDown(SDL_SCANCODE_TAB, KIMF_PLAYING);
    auto* draw = ImGui::GetForegroundDrawList();
    auto banner = [&](std::string text, float y) {
        auto size = ImGui::CalcTextSize(text.c_str());
        float x = (io.DisplaySize.x - size.x) * .5f;
        draw->AddRectFilled({x - 10, y - 5}, {x + size.x + 10, y + size.y + 5}, IM_COL32(18, 18, 18, 225));
        draw->AddText({x, y}, IM_COL32_WHITE, text.c_str());
    };
    float feed_y = io.DisplaySize.y - 45;
    for (auto it = state.feed.rbegin(); it != state.feed.rend() && game_timer.wall_time - it->first < 5; ++it) {
        banner(it->second, feed_y);
        feed_y -= ImGui::GetTextLineHeight() + 12;
    }
    if (!state.winner.empty() && !Results()) banner(state.winner == "Draw" ? "Draw" :
        state.winner + (state.final ? " wins the match" : " wins round " + std::to_string(state.round)), io.DisplaySize.y * .45f);
    if (!tab && !Results()) return;
    auto rows = Roster();
    std::sort(rows.begin(), rows.end(), [](const PlayerState& a, const PlayerState& b) {
        if (!Net()->IsFreeForAll() && Group(a) != Group(b)) return Group(a) < Group(b);
        return state.scores[a.player_id].kills != state.scores[b.player_id].kills ? state.scores[a.player_id].kills > state.scores[b.player_id].kills : a.player_id < b.player_id;
    });
    ImGui::SetNextWindowPos({io.DisplaySize.x * .5f, io.DisplaySize.y * .5f}, ImGuiCond_Always, {.5f, .5f});
    ImGui::SetNextWindowSize({io.DisplaySize.x * .84f, io.DisplaySize.y * .69f}, ImGuiCond_Always);
    ImGui::Begin("Scoreboard", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize);
    const float scale = std::max(1.1f, std::min(2.6f, io.DisplaySize.y / 540.f));
    ImGui::SetWindowFontScale(scale);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(5 * scale, 4 * scale));
    if (!state.winner.empty()) ImGui::TextUnformatted(state.winner.c_str());
    if (Net()->IsCompetitive()) ImGui::Text("Round %d of %d", state.round, RoundCount());
    if (Net()->IsCTF()) ImGui::Text("Capture the flag   |   First to %d captures", CaptureLimit());
    if (Net()->IsDeathmatch()) {
        ImGui::Text("%s   |   First to %d kills", Net()->IsFreeForAll() ? "Free-for-all" : "Team deathmatch", KillLimit());
        if (Lives()) {
            ImGui::SameLine();
            ImGui::Text("|   %d deaths per player", Lives());
        }
    } else if (!state.objective.empty())
        ImGui::TextUnformatted(state.objective.c_str());
    else if (Net()->IsActive())
        ImGui::TextUnformatted(Net()->level_name.c_str());
    const bool player_wins = Net()->IsFreeForAll() && RoundCount() > 1;
    if (ImGui::BeginTable("scores", 7 + (Net()->IsCTF() ? 2 : 0) + (player_wins ? 1 : 0), ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Player", ImGuiTableColumnFlags_WidthStretch, 2.8f);
        for (auto title : {"Kills", "Deaths", "Assists", "+/-", "K/D", "Ping"}) ImGui::TableSetupColumn(title, ImGuiTableColumnFlags_WidthStretch, 1.f);
        if (Net()->IsCTF()) {
            ImGui::TableSetupColumn("Captures", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Returns", ImGuiTableColumnFlags_WidthStretch);
        }
        if (player_wins) ImGui::TableSetupColumn("Wins", ImGuiTableColumnFlags_WidthStretch, 1.f);
        ImGui::TableHeadersRow();
        int last = -1;
        for (const auto& row : rows) {
            int team = Group(row);
            if (team != last && !Net()->IsFreeForAll()) {
                ImGui::TableNextColumn();
                if (Net()->IsCompetitive()) {
                    ImGui::Text("Team %d   %d/%d", team, state.round_points[team], Net()->IsCTF() ? CaptureLimit() : KillLimit());
                    if (RoundCount() > 1) { ImGui::TableNextColumn(); ImGui::Text("Wins %d", state.round_wins[team]); }
                    if (Net()->IsCTF()) {
                        ImGui::TableSetColumnIndex(7);
                        ImGui::Text("%d", state.team_captures[team]);
                    }
                } else
                    ImGui::Text("Team %d", team);
                ImGui::TableNextRow();
            } else
                ImGui::TableNextRow();
            last = team;
            ImGui::TableSetColumnIndex(0);
            auto color = Net()->LobbyTeamColor(team);
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(ImVec4(color.x(), color.y(), color.z(), .35f)));
            const auto& s = state.scores[row.player_id];
            ImGui::TextUnformatted(row.playername.c_str());
            for (int value : {s.kills, s.deaths, s.assists, s.kills - s.deaths}) {
                ImGui::TableNextColumn();
                ImGui::Text("%d", value);
            }
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", double(s.kills) / std::max(1, s.deaths));
            ImGui::TableNextColumn();
            if (row.is_bot || !Net()->IsActive())
                ImGui::TextUnformatted("-");
            else
                ImGui::Text("%d ms", state.ping[row.player_id]);
            if (Net()->IsCTF()) {
                ImGui::TableNextColumn(); ImGui::Text("%d", s.captures);
                ImGui::TableNextColumn(); ImGui::Text("%d", s.returns);
            }
            if (player_wins) {
                ImGui::TableNextColumn();
                ImGui::Text("%d", state.round_wins[row.player_id]);
            }
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
    ImGui::End();
}
}  // namespace MatchScore
