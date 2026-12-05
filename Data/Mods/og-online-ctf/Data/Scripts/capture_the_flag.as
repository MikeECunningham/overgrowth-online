// Capture the Flag. Only the host can change ownership or score.
#include "freeplay_roster.as"
#include "ctf_pillar.as"
const string mod_id = "og-online-ctf";
const array<int> reach_options = {1, 2, 3, 5}, zone_options = {2, 3, 5, 8};
const array<int> field_options = {8, 14, 20, 30}, pillar_options = {0, 3, 6, 10};
const array<int> time_options = {90, 180, 300};

enum FlagState { at_base, carried, airborne, on_ground }
class Site {
    int team, kind;
    vec3 pos;
    float reach, zone, field, pillar;
}
class Standard {
    int base, seat = -1, last_team = -1, losses = 0;
    float return_progress = 0;
    int returners = 0;
    FlagState state = at_base;
    vec3 pos, velocity;
    // Indices refer to stable team IDs in teams, values to lobby seats.
    array<int> last_bearers;
}
array<Site@> sites;
array<Standard@> flags;
array<int> teams, roles;
vec3 home;
int current_round = 0;
float remaining, next_publish, next_bots, next_roster;
string snapshot;
bool authority = false;
bool autosave_new_round = false;
bool objectives_advancing = false;

int Setting(string key) { return LobbyGetModeSetting(mod_id + "." + key); }
int Option(string key, const array<int> &in options) {
    return options[min(int(options.length()) - 1, max(0, Setting(key)))];
}
int Team(const PlayerState &in seat) {
    int team = LobbyGetAssignedTeam(seat.avatar_id);
    return team > 0 ? team : seat.team;
}
bool Up(const PlayerState &in seat) {
    return (!Online_IsHosting() || CompetitiveSeatAlive(seat.id)) && MovementObjectExists(seat.avatar_id) && ReadObjectFromID(seat.avatar_id).GetEnabled() &&
           ReadCharacterID(seat.avatar_id).GetIntVar("knocked_out") == 0;
}
int SeatIndex(const array<PlayerState> &in seats, int id) {
    for (uint i = 0; i < seats.length(); ++i) if (int(seats[i].id) == id) return i;
    return -1;
}
void Init(string level_name) {
    PrepareFreeplayRoster(home, "");
    timer_id = level.CreateTextElement();
    level.GetTextElement(timer_id).Create(170, 40);
}
void ReceiveMessage(string msg) {
    if (msg == "dispose_level") ClearSiteLines();
    else if (msg.findFirst("ohl ctf_flag ") == 0) QueueFlagAlerts(msg);
}

#include "ctf_alerts.as"
#include "ctf_sites.as"
#include "ctf_snapshot.as"
#include "ctf_render.as"

// First fraction of the segment inside the finite, vertical capture cylinder.
// Testing the travelled segment also catches flags thrown across small zones.
float ZoneEntry(vec3 start, vec3 end, Site@ site) {
    vec3 p = start - site.pos, d = end - start;
    float low = 0, high = 1;
    if (abs(d.y) < 0.00001f) {
        if (p.y < -0.35f || p.y > 2.0f) return 2;
    } else {
        float a = (-0.35f - p.y) / d.y, b = (2.0f - p.y) / d.y;
        low = max(low, min(a, b)); high = min(high, max(a, b));
    }
    float a = d.x * d.x + d.z * d.z;
    float b = p.x * d.x + p.z * d.z;
    float c = p.x*p.x + p.z*p.z - site.zone*site.zone;
    if (a < 0.000001f) {
        if (c > 0) return 2;
    } else {
        float disc = b*b - a*c;
        if (disc < 0) return 2;
        float root = sqrt(disc);
        low = max(low, (-b-root)/a); high = min(high, (-b+root)/a);
    }
    return low <= high ? low : 2.0f;
}
void ResetFlag(Standard@ flag) {
    flag.state = at_base; flag.seat = -1; flag.last_team = -1;
    flag.pos = sites[flag.base].pos; flag.velocity = vec3(0);
    flag.return_progress = 0; flag.returners = 0;
    flag.last_bearers.resize(teams.length());
    for (uint i = 0; i < teams.length(); ++i) flag.last_bearers[i] = -1;
}
bool TryCapture(Standard@ flag, vec3 before) {
    bool held = flag.state == carried;
    if (!held && (flag.state == at_base || Setting("carried_only") != 0)) return false;
    int owner = sites[flag.base].team, winner = -1;
    float best = 2;
    for (uint i = 0; i < sites.length(); ++i) {
        Site@ site = sites[i];
        if ((site.kind & 2) == 0 || site.team == owner || (held && site.team != flag.last_team)) continue;
        float entry = ZoneEntry(before, flag.pos, site);
        if (entry > 1) continue;
        if (entry < best - 0.0001f || (abs(entry - best) <= 0.0001f && site.team == flag.last_team)) {
            winner = site.team; best = entry;
        }
    }
    if (winner < 0) return false;
    int scorer = flag.last_bearers[teams.find(winner)];
    ++flag.losses;
    ResetFlag(flag);
    FlagEvent("score", owner, winner);
    CreditCTFCapture(winner, scorer);
    return true;
}
bool HasFlag(int seat) {
    for (uint i = 0; i < flags.length(); ++i) if (flags[i].state == carried && flags[i].seat == seat) return true;
    return false;
}
bool Fly(Standard@ flag, float dt) {
    vec3 before = flag.pos;
    vec3 next = before + flag.velocity*dt + physics.gravity_vector*(0.5f*dt*dt);
    flag.velocity += physics.gravity_vector * dt;
    col.GetSweptSphereCollision(before, next, 0.07f);
    float first = 2; int hit = -1;
    for (int i = 0; i < sphere_col.NumContacts(); ++i) {
        float dist = distance_squared(before, sphere_col.GetContact(i).position);
        if (hit == -1 || dist < first) { first = dist; hit = i; }
    }
    if (hit == -1) { flag.pos = next; return false; }
    vec3 normal = sphere_col.GetContact(hit).normal;
    flag.pos = sphere_col.GetContact(hit).position + normal * 0.075f;
    if (normal.y > 0.35f) { flag.velocity = vec3(0); flag.state = on_ground; return true; }
    // Slide off vertical walls. The first contact with a floor arrests the flag.
    flag.velocity -= normal * min(0.0f, dot(flag.velocity, normal));
    return false;
}
void DropFlag(Standard@ flag, int avatar) {
    // A newly respawned avatar or a missing seat must not teleport a flag.
    if (MovementObjectExists(avatar)) {
        MovementObject@ body = ReadCharacterID(avatar);
        if (distance_squared(body.position, flag.pos) < 9.0f) {
            flag.pos = body.position;
            if (length_squared(body.velocity) > 0.01f) flag.velocity = body.velocity;
        }
    }
    flag.seat = -1;
    flag.state = airborne;
    FlagEvent("drop",sites[flag.base].team);
}
bool DropDefeatedCarriers(const array<PlayerState> &in seats) {
    bool changed = false;
    for (uint i = 0; i < flags.length(); ++i) {
        Standard@ f = flags[i];
        if (f.state != carried) continue;
        int index = SeatIndex(seats, f.seat);
        if (index < 0 || !CompetitiveAvatarDefeated(seats[index].avatar_id)) continue;
        DropFlag(f, seats[index].avatar_id);
        changed = true;
    }
    return changed;
}
float ReturnRate(int defenders) { return sqrt(float(defenders)) / 3.0f; }
bool StepFlag(Standard@ flag, const array<PlayerState> &in seats, float dt) {
    Site@ base = sites[flag.base];
    vec3 before = flag.pos;
    bool changed = false;
    if (flag.state == carried) {
        int i = SeatIndex(seats, flag.seat);
        if (i >= 0 && Up(seats[i]) && Team(seats[i]) == flag.last_team) {
            MovementObject@ carrier = ReadCharacterID(seats[i].avatar_id);
            flag.pos = carrier.position;
            flag.velocity = carrier.velocity;
            return TryCapture(flag, before);
        }
        DropFlag(flag, i >= 0 ? seats[i].avatar_id : -1); changed = true;
    }
    if (flag.state == airborne) {
        if (Fly(flag, dt)) changed = true;
        if (flag.pos.y < base.pos.y - 100) { ResetFlag(flag); FlagEvent("return",base.team); return true; }
    }
    if (TryCapture(flag, before)) return true;
    int nearest = -1;
    float best = 1e20f;
    array<int> defenders;
    for (uint i = 0; i < seats.length(); ++i) {
        if (!Up(seats[i])) continue;
        vec3 delta = ReadCharacterID(seats[i].avatar_id).position - flag.pos;
        // Home and settled flags are anchored at their feet, avatars at the pelvis.
        if (flag.state != airborne) delta.y -= 0.8f;
        float ds = length_squared(delta);
        if (ds > base.reach * base.reach) continue;
        int team = Team(seats[i]), index = teams.find(team);
        if (team == base.team) {
            if (flag.state != at_base) defenders.insertLast(int(seats[i].id));
        } else if (flag.state != airborne && index >= 0 && roles[index] != 0 && !HasFlag(seats[i].id) && ds < best) {
            best = ds; nearest = i;
        }
    }
    if (flag.returners != int(defenders.length())) changed = true;
    flag.returners = int(defenders.length());
    if (flag.returners > 0) {
        flag.return_progress += dt * ReturnRate(flag.returners);
        if (flag.return_progress < 1.0f) return changed;
        ResetFlag(flag);
        for (uint i = 0; i < defenders.length(); ++i) CreditCTFReturn(defenders[i]);
        FlagEvent("return",base.team);
        return true;
    }
    flag.return_progress = 0;
    if (nearest < 0) return changed;
    if (flag.state == at_base) DirectorFlagTaken(base, seats);
    flag.state = carried; flag.seat = seats[nearest].id; flag.last_team = Team(seats[nearest]);
    FlagEvent("take",base.team,flag.last_team);
    flag.last_bearers[teams.find(flag.last_team)] = flag.seat;
    flag.pos = ReadCharacterID(seats[nearest].avatar_id).position;
    flag.velocity = ReadCharacterID(seats[nearest].avatar_id).velocity;
    return true;
}
void DefenseTimeout() {
    int winner = 0, fewest = 2147483647;
    for (uint i = 0; i < flags.length(); ++i) {
        if (flags[i].losses == fewest) winner = 0;
        if (flags[i].losses < fewest) { fewest = flags[i].losses; winner = sites[flags[i].base].team; }
    }
    EndCTFDefenseRound(winner);
}
#include "ctf_director.as"

void Update(int is_paused) {
    PlayFlagAlerts();
    array<PlayerState>@ seats = GetPlayerStates();
    if (Online_IsHosting() && !SessionResumingGameplay() && !seats.isEmpty()) {
        if (!authority || current_round != CompetitiveRound()) {
            // Saved objectives are also visible throughout the round recap and
            // shop, before the next round's deployment or team assignment.
            bool restored = !authority && Restore(SessionGetModData(mod_id), true, CompetitiveRound());
            if (!restored && !CompetitiveTeamsReady()) return;
            authority = true;
            autosave_new_round = !restored;
            if (!restored) StartRound(seats);
            for (uint i = 0; i < sites.length(); ++i) RegisterSite(sites[i]);
            CTFBasesReady();
            Publish();
        }
        bool advancing = CompetitiveRoundLive() && is_paused == 0;
        bool phase_changed = objectives_advancing != advancing;
        objectives_advancing = advancing;
        if (advancing) {
            bool changed = false;
            if (the_time >= next_roster) { changed = AddLateTeams(seats); next_roster = the_time + 1; }
            for (uint i = 0; i < flags.length() && CompetitiveRoundLive(); ++i)
                if (StepFlag(flags[i], seats, time_step)) changed = true;
            if (Setting("asymmetric") != 0 && CompetitiveRoundLive()) {
                remaining -= time_step;
                if (remaining <= 0) { DefenseTimeout(); changed = true; }
            }
            if (the_time >= next_bots) { BotObjectives(seats); next_bots = the_time + 0.4f; }
            if (changed || phase_changed || (the_time >= next_publish && Setting("asymmetric") != 0)) Publish();
            if (autosave_new_round) {
                autosave_new_round = false;
                SessionAutosave();
            }
        } else if (DropDefeatedCarriers(seats) || phase_changed) {
            // Freeze peers at the host's clock and position. A carrier's defeat
            // releases ownership immediately, physics resumes with the round.
            Publish();
        }
    } else if (!Online_IsHosting()) {
        authority = false;
        string state = SessionGetModData(mod_id);
        if (state != snapshot && Restore(state)) snapshot = state;
        if (is_paused == 0 && objectives_advancing && current_round == CompetitiveRound() && CompetitiveRoundLive()) {
            remaining = max(0.0f, remaining - time_step);
            for (uint i = 0; i < flags.length(); ++i) {
                if (flags[i].state == airborne) Fly(flags[i], time_step);
                if (flags[i].returners > 0) flags[i].return_progress = min(1.0f,flags[i].return_progress +
                    time_step * ReturnRate(flags[i].returners));
            }
        }
    }
    RenderObjectives(seats);
}

void BeforeSessionSave() {
    if (authority && current_round > 0) {
        DropDefeatedCarriers(GetPlayerStates());
        Publish(true);
    }
}
