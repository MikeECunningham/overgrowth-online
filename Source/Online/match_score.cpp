// Host-authoritative combat scores and deathmatch deployment. Apache-2.0.
#include <Online/match_score.h>
#include <Online/online.h>
#include <Main/engine.h>
#include <Main/scenegraph.h>
#include <Game/level.h>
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
struct Stats {
    int kills = 0, deaths = 0, assists = 0;
};
struct Life {
    int avatar = -1;
    float spawn_at = 0;
    bool down = false;
    vec3 spawn;
};
struct State {
    std::map<PlayerID, Stats> scores;
    std::map<int, int> team_kills;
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
    for (const auto& team : state.team_kills) {
        Json::Value row;
        row.append(team.first);
        row.append(team.second);
        m["teams"].append(row);
    }
    for (const auto& pair : state.scores) {
        Json::Value row;
        row.append(pair.first);
        row.append(pair.second.kills);
        row.append(pair.second.deaths);
        row.append(pair.second.assists);
        auto ping = state.ping.find(pair.first);
        row.append(ping == state.ping.end() ? 0 : ping->second);
        m["rows"].append(row);
    }
    return m;
}
void Publish() {
    if (Net()->IsHosting()) Net()->Send<OnlineMessages::LobbyControl>(Json::FastWriter().write(Snapshot()));
}
void Finish(const std::string& winner, bool human_win = false) {
    state.winner = winner;
    state.finished = game_timer.wall_time;
    if (Net()->IsHosting()) {
        if (human_win)
            Net()->ChallengeEncounterWin("deathmatch");
        else if (winner != "Draw")
            Net()->ChallengeEncounterWipe("deathmatch");
        Net()->ChallengeCompletion("deathmatch");
    }
}
int Lives() {
    const int budgets[] = {0, 1, 2, 3, 5, 10};
    return budgets[Net()->ModeSetting("og-online-deathmatch.lives")];
}
void Apply(int victim, int source, const std::vector<int>& contributors) {
    auto* body = Actor(victim);
    if (!body || !state.winner.empty() || !state.defeated.insert(victim).second) return;
    PlayerState v, k;
    bool player = FindSeat(victim, v);
    if (Net()->IsDeathmatch() && !player) return;
    bool credited = FindSeat(source, k);
    auto* attacker = Actor(source);
    bool enemy = attacker && attacker != body && !body->ASOnSameTeam(attacker);
    const std::string name = player ? v.playername : body->GetName().empty() ? "NPC"
                                                                             : body->GetName();
    if (player) ++state.scores[v.player_id].deaths;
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
        bool human_win = !k.is_bot;
        int points = state.scores[k.player_id].kills;
        if (Net()->IsDeathmatch() && !Net()->IsFreeForAll()) {
            points = ++state.team_kills[Group(k)];
            for (const auto& seat : Net()->GetPlayerStates())
                if (Group(seat) == Group(k) && !seat.is_bot && seat.connected) human_win = true;
        }
        if (points >= KillLimit())
            Finish(Net()->IsFreeForAll() ? k.playername : "Team " + std::to_string(Group(k)), human_win);
    }
    Publish();
}
// Probe terrain around live allies and the original spawn. Choose a grounded
// position with breathing room, favoring distance from the closest opponent.
vec3 Spawn(const PlayerState& p, const std::vector<PlayerState>& roster, const vec3& origin) {
    vec3 center = origin;
    std::vector<vec3> allies, enemies;
    for (const auto& other : roster) {
        if (other.player_id == p.player_id) continue;
        auto it = state.lives.find(other.player_id);
        auto* body = Actor(other.object_id);
        if (!body || it == state.lives.end() || it->second.avatar < 0 || it->second.down) continue;
        const vec3 pos = state.initialized ? body->position : it->second.spawn;
        (Group(p) == Group(other) ? allies : enemies).push_back(pos);
    }
    if (!allies.empty()) center = allies.front();
    vec3 best = origin;
    float highest = -1e9f;
    for (int i = 0; i < 25; ++i) {
        float radius = i == 0 ? 0.f : i <= 8 ? 4.f
                                  : i <= 16  ? 12.f
                                             : 24.f;
        float angle = (i % 8) * .785398f;
        vec3 spot;
        if (!Net()->FindSafeSpot(center + vec3(std::cos(angle) * radius, 0, std::sin(angle) * radius), vec3(0, 0, 1), 0, &spot, p.object_id)) continue;
        float enemy = 30, ally = 30;
        for (auto pos : enemies) enemy = std::min(enemy, distance(pos, spot));
        for (auto pos : allies) ally = std::min(ally, distance(pos, spot));
        float score = enemy - (allies.empty() ? 0.f : .8f * std::fabs(ally - 3.f));
        if (score > highest) {
            highest = score;
            best = spot;
        }
    }
    return best;
}
}  // namespace
Json::Value Inspect() { return Snapshot(); }
void SetObjective(const std::string& description) {
    if (!Net()->IsClient()) state.objective = description.substr(0, 256);
}
void Reset() { state = State{}; }
bool Results() { return !state.winner.empty() && Playing() && game_timer.wall_time - state.finished >= 3; }
void Defeat(int victim, int killer, const std::vector<int>& assists) {
    if (!Playing() || !Net()->IsLocalAvatar(victim)) return;
    if (!Net()->IsActive() || Net()->IsHosting()) {
        Apply(victim, killer, assists);
        return;
    }
    Json::Value m;
    m["action"] = "match_defeat";
    m["victim"] = Net()->GetOriginalID(victim);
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
    Net()->Send<OnlineMessages::LobbyControl>(Json::FastWriter().write(m));
}
void Receive(unsigned peer, const Json::Value& m) {
    if (!Playing()) return;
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
        if (state.winner.empty() && !m["winner"].asString().empty()) Finish(m["winner"].asString());
        state.objective = m["objective"].asString();
        for (const auto& row : m["teams"]) state.team_kills[row[0].asInt()] = row[1].asInt();
        state.feed.clear();
        for (const auto& line : m["feed"]) state.feed.emplace_back(game_timer.wall_time - line[0].asFloat(), line[1].asString());
        for (const auto& row : m["rows"]) {
            state.scores[row[0].asUInt()] = {row[1].asInt(), row[2].asInt(), row[3].asInt()};
            state.ping[row[0].asUInt()] = row[4].asInt();
        }
    }
}
void Update(SceneGraph* graph) {
    if (!Playing() || Net()->IsClient() || !graph || Engine::Instance()->waiting_for_input_ ||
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
    if (!Net()->IsDeathmatch()) return;
    if (!state.winner.empty()) {
        if (game_timer.wall_time - state.finished >= 9) Net()->EndLobbyGame(Net()->LobbyHostPlayerID());
        return;
    }
    auto roster = Net()->GetPlayerStates();
    if (roster.empty()) return;
    if (!state.initialized) {
        for (auto& seat : roster)
            if ((seat.connected || seat.is_bot) && !Actor(seat.object_id)) return;
        Net()->ChallengeEncounterBegin("deathmatch");
        for (Object* o : graph->movement_objects_)
            if (!Net()->IsPlayerCharacter(o->GetID()) && o->enabled_) {
                o->SetEnabled(false);
                Net()->Send<OnlineMessages::SetObjectEnabledMessage>(o->GetID(), false);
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
    std::set<int> groups, remaining;
    std::string survivor;
    bool human_survived = false;
    for (const auto& seat : roster) {
        auto* a = Actor(seat.object_id);
        if (!a || !a->ASHasVar("knocked_out")) continue;
        auto& life = state.lives[seat.player_id];
        groups.insert(Group(seat));
        if (Lives() && state.scores[seat.player_id].deaths >= Lives()) continue;
        remaining.insert(Group(seat));
        human_survived |= !seat.is_bot && seat.connected;
        survivor = Net()->IsFreeForAll() ? seat.playername : "Team " + std::to_string(Group(seat));
        bool initial = life.avatar != seat.object_id;
        bool down = a->ASGetIntVar("knocked_out") != 0;
        if (!initial && !down) {
            life.down = false;
            continue;
        }
        if (!initial && !life.down) {
            life.down = true;
            life.spawn_at = now + 3;
            continue;
        }
        if (!initial && now < life.spawn_at) continue;
        // Character mods can replace the stock damage script entirely.
        // A downed fighter still uses a life when its script has no damage ledger.
        if (!initial && !a->HasFunction("void RecordScoreDefeat()") && !state.defeated.count(seat.object_id)) {
            Apply(seat.object_id, -1, {});
            if (Lives() && state.scores[seat.player_id].deaths >= Lives()) continue;
        }
        Net()->CommitRespawnTeam(seat.player_id);
        vec3 spot = Spawn(seat, roster, initial ? a->position : life.spawn);
        state.defeated.erase(seat.object_id);
        life.avatar = seat.object_id;
        life.spawn = spot;
        life.spawn_at = now + 3;
        Net()->ApplyAssignedTeam(seat.object_id);
        Net()->PlaceAvatar(seat.object_id, spot, vec3(0, 0, 1));
    }
    state.initialized = true;
    if (groups.size() > 1 && remaining.size() <= 1) {
        Finish(remaining.empty() ? "Draw" : survivor, human_survived);
        Publish();
    }
}
void Draw() {
    if (!Playing() || !ImGui::GetCurrentContext()) return;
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
    if (!state.winner.empty() && !Results()) banner(state.winner == "Draw" ? "Draw" : state.winner + " wins", io.DisplaySize.y * .45f);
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
    if (ImGui::BeginTable("scores", 7, ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Player", ImGuiTableColumnFlags_WidthStretch, 2.8f);
        for (auto title : {"Kills", "Deaths", "Assists", "+/-", "K/D", "Ping"}) ImGui::TableSetupColumn(title, ImGuiTableColumnFlags_WidthStretch, 1.f);
        ImGui::TableHeadersRow();
        int last = -1;
        for (const auto& row : rows) {
            int team = Group(row);
            if (team != last && !Net()->IsFreeForAll()) {
                ImGui::TableNextColumn();
                if (Net()->IsDeathmatch() && !Net()->IsFreeForAll()) {
                    ImGui::Text("Team %d   %d/%d", team, state.team_kills[team], KillLimit());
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
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
    ImGui::End();
}
}  // namespace MatchScore
