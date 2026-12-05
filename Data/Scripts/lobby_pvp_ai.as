#include "lobby_player_sight.as"

// Lobby bot tactics. Sight lists contain only each observer's latest direct
// observations. Repeating a teammate's report never extends its lifetime.
int pvp_assignment = 0, pvp_priority_target = -1;
float pvp_engage_radius = 28.0f, pvp_leash_radius = 0.0f;
float pvp_leash_x, pvp_leash_y, pvp_leash_z;
bool pvp_prioritize_goal = false;
array<int> pvp_seen_ids;
int pvp_seen_count = 0;
float pvp_sight_time = -100.0f;
int pvp_focus = -1, pvp_dm_leader = -1;
float pvp_focus_time = -100.0f, pvp_next_squad = 0.0f;

void ResetPvPSight() {
    pvp_seen_ids.resize(0);
    pvp_seen_count = 0;
    pvp_sight_time = pvp_focus_time = -100.0f;
    pvp_focus = pvp_dm_leader = -1;
    pvp_next_squad = 0.0f;
}

bool LivePvPOpponent(int id) {
    if(!MovementObjectExists(id)) return false;
    MovementObject@ enemy = ReadCharacterID(id);
    if(enemy.static_char || !ReadObjectFromID(id).GetEnabled() ||
       enemy.GetIntVar("knocked_out") != _awake || this_mo.OnSameTeam(enemy)) return false;
    return true;
}

bool PvPEnemy(int id) {
    if(!LivePvPOpponent(id)) return false;
    MovementObject@ enemy = ReadCharacterID(id);
    float radius = min(40.0f, max(2.0f, pvp_engage_radius));
    if(distance_squared(this_mo.position, enemy.position) > radius * radius) return false;
    return pvp_leash_radius <= 0.0f || distance_squared(vec3(pvp_leash_x, pvp_leash_y, pvp_leash_z),
                                                         enemy.position) <= pvp_leash_radius * pvp_leash_radius;
}

// Small patrols keep deathmatch teammates together between contacts. Rebuild
// from the live roster after a death, team change or drop-in.
void UpdateDeathmatchSquad() {
    if(!deathmatch_roamer || time < pvp_next_squad) return;
    pvp_next_squad = time + 1.0f;
    array<int> humans, bots;
    for(int i = 0, n = GetNumCharacters(); i < n; ++i) {
        MovementObject@ actor = ReadCharacter(i);
        int id = actor.GetID();
        if(!ReadObjectFromID(id).GetEnabled() || actor.GetIntVar("knocked_out") != _awake ||
           !this_mo.OnSameTeam(actor)) continue;
        if(actor.HasVar("lobby_pvp_ai") && actor.GetBoolVar("lobby_pvp_ai")) bots.insertLast(id);
        else if(actor.is_player || actor.controlled) humans.insertLast(id);
    }
    bots.sortAsc(); humans.sortAsc();
    int index = bots.find(this_mo.GetID());
    if(index < 0) { pvp_assignment = 0; pvp_dm_leader = -1; return; }
    // Give human teammates escorts first, then form independent pairs.
    int leader = index < int(humans.length()) ? humans[index] :
                 bots[index - (index-int(humans.length()))%2];
    pvp_dm_leader = leader == this_mo.GetID() ? -1 : leader;
    pvp_assignment = leader + 1;
}

void AddPvPCandidate(int id, array<int> &inout candidates) {
    if(candidates.find(id) < 0 && PvPEnemy(id)) candidates.insertLast(id);
}

void SelectPvPFocus(const array<int> &in visible) {
    UpdateDeathmatchSquad();
    pvp_seen_ids.resize(0);
    pvp_sight_time = time;
    for(uint i = 0; i < visible.length(); ++i) {
        MovementObject@ actor = ReadCharacterID(visible[i]);
        if(!this_mo.OnSameTeam(actor) && actor.GetIntVar("knocked_out") == _awake)
            pvp_seen_ids.insertLast(visible[i]);
    }
    pvp_seen_count = int(pvp_seen_ids.length());
    array<int> observed = pvp_seen_ids;
    array<int> candidates, nearby, supporting, weight;
    // A human can see 34 m beyond either edge of the bot engagement area.
    GetCharactersInSphere(this_mo.position, max(60.0f, pvp_engage_radius + 34.0f), nearby);
    for(uint i = 0; i < nearby.length(); ++i) {
        int id = nearby[i];
        if(id == this_mo.GetID()) continue;
        MovementObject@ ally = ReadCharacterID(id);
        if(!this_mo.OnSameTeam(ally) || ally.static_char ||
           !ReadObjectFromID(id).GetEnabled() || ally.GetIntVar("knocked_out") != _awake) continue;
        int target = -1;
        bool same_order = false;
        if(ally.HasVar("lobby_pvp_ai") && ally.GetBoolVar("lobby_pvp_ai")) {
            same_order = pvp_assignment == ally.GetIntVar("pvp_assignment") &&
                         (pvp_assignment != 0 || lobby_escort_player_id == ally.GetIntVar("lobby_escort_player_id"));
            float age = ally.GetFloatVar("time") - ally.GetFloatVar("pvp_sight_time");
            if(age >= 0.0f && age < 0.75f) {
                int count = ally.GetIntVar("pvp_seen_count");
                for(int j = 0; j < count; ++j) {
                    int opponent = ally.GetArrayIntVar("pvp_seen_ids", j);
                    if(observed.find(opponent) < 0) observed.insertLast(opponent);
                }
            }
            target = ally.GetIntVar("pvp_focus");
        } else if(ally.controlled || ally.is_player) {
            for(uint j = 0; j < nearby.length(); ++j) {
                int opponent = nearby[j];
                if(observed.find(opponent) < 0 && LivePvPOpponent(opponent) &&
                   PlayerSeesOpponent(ally, ReadCharacterID(opponent))) observed.insertLast(opponent);
            }
            same_order = id == lobby_escort_player_id || id == pvp_dm_leader;
            if(ally.GetIntVar("state") == _attack_state) {
                target = ally.GetIntVar("target_id");
                if(MovementObjectExists(target) && distance_squared(ally.position, ReadCharacterID(target).position) <= 36.0f)
                    AddPvPCandidate(target, candidates);
            }
        }
        if(target >= 0) { supporting.insertLast(target); weight.insertLast(same_order ? 11 : 4); }
    }
    // Record what the team knows independently of permission to break formation.
    // Shared reports never enter pvp_seen_ids (our own outgoing sight report).
    for(uint i = 0; i < observed.length(); ++i) {
        if(LivePvPOpponent(observed[i])) situation.Notice(observed[i]);
    }
    if(!hostile || !combat_allowed || pvp_prioritize_goal || LobbyEscortHoldFire()) {
        pvp_focus = -1;
        return;
    }
    for(uint i = 0; i < observed.length(); ++i) AddPvPCandidate(observed[i], candidates);
    if(LobbyEscortRecentDamage(this_mo)) AddPvPCandidate(attacked_by_id, candidates);
    AddPvPCandidate(pvp_priority_target, candidates);
    if(DefensiveEscortOrder() && time < lobby_escort_combat_until)
        AddPvPCandidate(lobby_escort_aggressor, candidates);
    float best = 1e20f;
    int next = -1;
    for(uint i = 0; i < candidates.length(); ++i) {
        int id = candidates[i];
        int support = 0;
        for(uint j = 0; j < supporting.length(); ++j) if(supporting[j] == id) support += weight[j];
        float score = distance(this_mo.position, ReadCharacterID(id).position) - min(18, support);
        if(id == pvp_focus) score -= 2.5f;
        if(id == pvp_priority_target) score -= 45.0f;
        if(score < best || (score == best && id < next)) { next = id; best = score; }
    }
    if(next >= 0) {
        pvp_focus = next; pvp_focus_time = time;
        MovementObject@ target = ReadCharacterID(next);
        if(goal != _get_weapon && goal != _struggle) {
            SetGoal(_attack); SetChaseTarget(next);
            target_history.Update(target.position, target.velocity, time);
        }
    } else if(time - pvp_focus_time > 1.5f || !PvPEnemy(pvp_focus)) pvp_focus = -1;
}
