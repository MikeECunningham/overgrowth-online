#include "lobby_player_sight.as"
// Host-side strategy. Orders are recalculated from live seats, so reassigned
// slots, fresh lives and mid-round joins take part without a separate roster.
enum CTFDuty { reserve, patrol_base, hold_flag, attack_squad }
class CTFUnit {
    int seat, team;
    MovementObject@ actor;
    bool bot, directed, fighting;
    vec3 pos;
}
class CTFPost {
    int seat, duty = reserve, squad = -1;
    vec3 patrol_goal;
    float next_patrol = -1;
    float regroup_until = 0, next_regroup = 0;
}
class CTFSquad {
    int leader = -1, rusher = -1, objective = -1;
    array<CTFUnit@> members;
}
class CTFTeamPlan {
    int team;
    float base_pressure = 0, guarded_steals = 0;
    array<CTFPost@> posts;
    array<CTFSquad@> squads;
    CTFPost@ Post(int seat) {
        for (uint i = 0; i < posts.length(); ++i)
            if (posts[i].seat == seat) return posts[i];
        CTFPost@ p = CTFPost(); p.seat = seat; posts.insertLast(p); return p;
    }
}
array<CTFTeamPlan@> ctf_plans;
int planned_round = -1;
CTFTeamPlan@ PlanFor(int team) {
    if (current_round != planned_round) {
        if (planned_round > 0 && current_round == planned_round + 1) {
            for (uint i = 0; i < ctf_plans.length(); ++i) {
                CTFTeamPlan@ p = ctf_plans[i]; p.posts.resize(0); p.squads.resize(0);
                p.base_pressure *= 0.45f; p.guarded_steals *= 0.8f;
            }
        } else ctf_plans.resize(0);
        planned_round = current_round;
    }
    for (uint i = 0; i < ctf_plans.length(); ++i) if (ctf_plans[i].team == team) return ctf_plans[i];
    CTFTeamPlan@ p = CTFTeamPlan(); p.team = team; ctf_plans.insertLast(p); return p;
}
JSONValue DirectorMemory() {
    JSONValue memory(JSONarrayValue);
    for (uint i = 0; i < teams.length(); ++i) {
        CTFTeamPlan@ p = PlanFor(teams[i]); JSONValue row(JSONarrayValue);
        row.append(JSONValue(p.base_pressure)); row.append(JSONValue(p.guarded_steals)); memory.append(row);
    }
    return memory;
}
bool ValidDirectorMemory(JSONValue data, uint count) {
    if (data.isNull()) return true;
    if (!data.isArray() || data.size() != count) return false;
    for (uint i = 0; i < count; ++i) {
        JSONValue row = data[int(i)];
        if (!row.isArray() || row.size() != 2 || !InRange(row[0],0,8) || !InRange(row[1],0,5)) return false;
    }
    return true;
}
void RestoreDirectorMemory(JSONValue data) {
    ctf_plans.resize(0); planned_round = current_round;
    if (data.isNull()) return;
    for (uint i = 0; i < teams.length(); ++i) {
        CTFTeamPlan@ p = PlanFor(teams[i]);
        p.base_pressure = data[int(i)][0].asFloat(); p.guarded_steals = data[int(i)][1].asFloat();
    }
}
void DirectorFlagTaken(Site@ base, const array<PlayerState> &in seats) {
    for (uint i = 0; i < seats.length(); ++i) {
        if (Team(seats[i]) != base.team || !Up(seats[i])) continue;
        if (distance_squared(ReadCharacterID(seats[i].avatar_id).position, base.pos) > 12*12) continue;
        CTFTeamPlan@ p = PlanFor(base.team);
        p.guarded_steals = min(5.0f, p.guarded_steals + 1.0f);
        break;
    }
}

CTFUnit@ UnitBySeat(const array<CTFUnit@> &in units, int seat) {
    for (uint i = 0; i < units.length(); ++i) if (units[i].seat == seat) return units[i];
    return null;
}
Standard@ TeamFlag(int team) {
    for (uint i = 0; i < flags.length(); ++i) if (sites[flags[i].base].team == team) return flags[i];
    return null;
}
vec3 CapturePoint(int team, vec3 from) {
    vec3 point = from; float best = 1e20f;
    for (uint i = 0; i < sites.length(); ++i) {
        Site@ s = sites[i];
        if (s.team != team || (s.kind & 2) == 0) continue;
        float d = distance_squared(s.pos, from);
        if (d < best) { best = d; point = s.pos; }
    }
    return point;
}
bool SeesUnit(CTFUnit@ viewer, CTFUnit@ enemy) {
    if (viewer.directed) {
        float age = viewer.actor.GetFloatVar("time") - viewer.actor.GetFloatVar("pvp_sight_time");
        if (age < 0.0f || age > 1.0f) return false;
        for (int j = 0; j < viewer.actor.GetIntVar("pvp_seen_count"); ++j)
            if (viewer.actor.GetArrayIntVar("pvp_seen_ids",j) == enemy.actor.GetID()) return true;
        return false;
    }
    return PlayerSeesOpponent(viewer.actor, enemy.actor);
}
bool TeamSees(const array<CTFUnit@> &in allies, CTFUnit@ enemy) {
    for (uint i = 0; i < allies.length(); ++i)
        if ((!allies[i].bot || allies[i].directed) && SeesUnit(allies[i], enemy)) return true;
    return false;
}
void Order(CTFUnit@ u, vec3 goal, bool carrying, int assignment, float engage, vec3 anchor, float leash,
           bool run_through, int priority_target = -1) {
    MovementObject@ bot = u.actor;
    bot.SetBoolVar("ctf_has_goal", true);
    bot.SetBoolVar("ctf_carrying", carrying);
    bot.SetFloatVar("ctf_goal_x", goal.x); bot.SetFloatVar("ctf_goal_y", goal.y); bot.SetFloatVar("ctf_goal_z", goal.z);
    if (!u.directed) return;
    bot.SetIntVar("pvp_assignment", assignment);
    bot.SetFloatVar("pvp_engage_radius", engage); bot.SetFloatVar("pvp_leash_radius", leash);
    bot.SetFloatVar("pvp_leash_x", anchor.x); bot.SetFloatVar("pvp_leash_y", anchor.y); bot.SetFloatVar("pvp_leash_z", anchor.z);
    bot.SetBoolVar("pvp_prioritize_goal", run_through);
    bot.SetIntVar("pvp_priority_target", priority_target);
}
vec3 WalkableOffset(vec3 anchor, vec3 offset) {
    vec3 dest = anchor + offset;
    NavPoint point = GetNavPoint(dest);
    if (point.IsSuccess() && distance_squared(point.GetPoint(), dest) < 8) return point.GetPoint();
    // Maps without a navmesh can still have a solid floor near the objective.
    vec3 end = dest - vec3(0,2.5f,0);
    vec3 floor = col.GetRayCollision(dest + vec3(0,2,0), end);
    return floor == end ? anchor : floor;
}
vec3 GuardRoute(CTFPost@ post, vec3 anchor, bool close) {
    if (the_time >= post.next_patrol) {
        NavPoint start = GetNavPoint(anchor);
        post.patrol_goal = anchor;
        for (int i = 0; i < 4; ++i) {
            float angle = RangedRandomFloat(0, 6.283185f);
            float radius = close ? RangedRandomFloat(1.8f, 3.3f) : RangedRandomFloat(5.0f, 11.0f);
            vec3 point = WalkableOffset(anchor, vec3(cos(angle)*radius, 0, sin(angle)*radius));
            if (distance_squared(anchor, point) < 1) continue;
            if (start.IsSuccess()) {
                NavPath path = GetPath(start.GetPoint(), point);
                if (!path.success || path.NumPoints() == 0 || distance_squared(path.GetPoint(path.NumPoints()-1), point) > 2.25f) continue;
            }
            post.patrol_goal = point;
            break;
        }
        post.next_patrol = the_time + RangedRandomFloat(4, 8);
    }
    return post.patrol_goal;
}
// PvE bots know the public objectives. They do not receive a squad's sightings.
void IndependentObjective(CTFUnit@ unit, const array<CTFUnit@> &in all, int role) {
    if (HasFlag(unit.seat)) { Order(unit, CapturePoint(unit.team, unit.pos), true, 0, 0, unit.pos, 0, false); return; }
    vec3 goal = unit.pos; float best = 1e20f;
    for (uint i = 0; i < flags.length(); ++i) {
        Standard@ f = flags[i]; Site@ site = sites[f.base];
        bool own = site.team == unit.team;
        if (!own && role == 0) continue;
        vec3 p = f.pos;
        if (f.state == carried && f.last_team != unit.team && Setting("enemy_marker") == 0) {
            CTFUnit@ runner = UnitBySeat(all, f.seat);
            if (runner is null || !SeesUnit(unit, runner)) p = CapturePoint(f.last_team, site.pos);
        }
        float cost = distance(unit.pos, p);
        if (own && f.state == at_base && role != 0) cost += 100000;
        if (own && f.state != at_base) cost -= 100000;
        if (cost < best) { best = cost; goal = p; }
    }
    Order(unit, goal, false, 0, 0, unit.pos, 0, false);
}
int TakeGuard(array<CTFUnit@> &inout available, CTFTeamPlan@ plan, vec3 home_base, int duty) {
    float best = 1e20f; int index = -1;
    for (uint i = 0; i < available.length(); ++i) {
        CTFUnit@ u = available[i];
        if (HasFlag(u.seat)) continue;
        CTFPost@ post = plan.Post(u.seat);
        float cost = distance(home_base, u.pos);
        if (post.duty == duty) cost -= 28;  // Keep an established patrol through short-lived changes in position.
        else if (post.duty == hold_flag || post.duty == patrol_base) cost -= 13;
        if (cost < best) { best = cost; index = i; }
    }
    return index;
}
int ChooseObjective(CTFTeamPlan@ plan, int squad_index, vec3 from) {
    CTFSquad@ squad = plan.squads[squad_index];
    int chosen = -1; float best = 1e20f;
    for (uint i = 0; i < flags.length(); ++i) {
        Standard@ f = flags[i]; Site@ site = sites[f.base];
        if (site.team == plan.team) continue;
        float cost = distance(from, site.pos);
        if (squad.objective == int(i)) cost -= 10;
        if (f.state == carried) cost += 35;  // Prefer a standard still available to steal.
        for (int j = 0; j < squad_index; ++j) if (plan.squads[j].objective == int(i)) cost += 13;
        if (cost < best) { best = cost; chosen = i; }
    }
    return chosen;
}
void AttackOrders(CTFTeamPlan@ plan, const array<CTFUnit@> &in attackers,
                  const array<CTFUnit@> &in allies, const array<CTFUnit@> &in all) {
    int count = (int(attackers.length()) + 3) / 4;
    if (count == 0) { plan.squads.resize(0); return; }
    // A casualty should promote a surviving wing, even if the total force
    // has temporarily fallen below the threshold for forming two squads.
    for (uint j = 0; j < attackers.length(); ++j) {
        CTFPost@ p = plan.Post(attackers[j].seat);
        if (p.duty == attack_squad && p.squad < int(plan.squads.length())) count = max(count, p.squad + 1);
    }
    // Keep squad identities and their living leaders as bodies respawn. Leave
    // room for a newly formed squad rather than packing four into the first one.
    while (int(plan.squads.length()) < count) plan.squads.insertLast(CTFSquad());
    plan.squads.resize(count);
    array<CTFUnit@> unassigned;
    int capacity = (int(attackers.length()) + count-1) / count;
    for (int i = 0; i < count; ++i) plan.squads[i].members.resize(0);
    for (uint j = 0; j < attackers.length(); ++j) {
        CTFUnit@ u = attackers[j]; CTFPost@ previous = plan.Post(u.seat);
        int squad = previous.squad;
        if (previous.duty == attack_squad && squad >= 0 && squad < count &&
            int(plan.squads[squad].members.length()) < capacity) plan.squads[squad].members.insertLast(u);
        else unassigned.insertLast(u);
    }
    for (uint j = 0; j < unassigned.length(); ++j) {
        int smallest = 0;
        for (int i = 1; i < count; ++i)
            if (plan.squads[i].members.length() < plan.squads[smallest].members.length()) smallest = i;
        plan.squads[smallest].members.insertLast(unassigned[j]);
    }
    for (int n = 0; n < count; ++n) {
        CTFSquad@ s = plan.squads[n]; if (s.members.isEmpty()) continue;
        CTFUnit@ leader = UnitBySeat(s.members, s.leader);
        if (leader is null) @leader = s.members[0];
        s.leader = leader.seat;
        s.objective = ChooseObjective(plan, n, leader.pos);
        CTFUnit@ runner; CTFUnit@ escort;
        for (uint j = 0; j < s.members.length(); ++j) {
            CTFUnit@ u = s.members[j]; CTFPost@ post = plan.Post(u.seat);
            post.duty = attack_squad; post.squad = n;
            if (HasFlag(u.seat)) @runner = u;
        }
        vec3 goal = leader.pos; bool can_rush = false;
        if (s.objective >= 0) {
            Standard@ flag = flags[s.objective]; Site@ base = sites[flag.base];
            // Enemy bases are public. Only use a moving position when it is
            // a friendly runner, a visible runner, or a public carrier marker.
            goal = flag.state == carried ? CapturePoint(flag.last_team,base.pos) : flag.pos;
            if (flag.state == carried) {
                CTFUnit@ bearer = UnitBySeat(all, flag.seat);
                if (bearer !is null && (bearer.team == plan.team || Setting("enemy_marker") != 0 || TeamSees(allies, bearer)))
                    goal = bearer.pos;
                if (bearer !is null && bearer.team == plan.team && runner is null) @escort = bearer;
            }
            can_rush = flag.state == at_base || flag.state == on_ground;
        }
        // The first fighter in acquisition range takes the run. Keep that
        // designation until they go down, leave the base, or the flag is stolen.
        int rusher = -1; float best = 13.0f;
        if (runner is null && can_rush) for (uint j = 0; j < s.members.length(); ++j) {
            CTFUnit@ u = s.members[j]; float d = distance(u.pos, goal);
            if (d > 13) continue;
            float cost = d + (u.fighting ? 2.0f : 0) - (s.rusher == u.seat ? 3.5f : 0);
            if (cost < best) { best = cost; rusher = u.seat; }
        }
        s.rusher = rusher;
        vec3 route = goal;
        if (runner !is null) @escort = runner;
        if (escort !is null) route = CapturePoint(plan.team, escort.pos);
        for (uint j = 0; j < s.members.length(); ++j) {
            CTFUnit@ u = s.members[j]; vec3 dest = goal; bool urgent = false, carrying = HasFlag(u.seat);
            if (carrying) {
                dest = CapturePoint(plan.team, u.pos);
                // Take the direct run when unsupported or near the turn-in. On
                // a long run with support, let the nearest escort close the gap.
                CTFUnit@ wing; float gap = 17.0f;
                for (uint k = 0; k < s.members.length(); ++k) {
                    CTFUnit@ mate = s.members[k]; float d = distance(u.pos, mate.pos);
                    if (mate.seat != u.seat && !HasFlag(mate.seat) && d < gap) { gap = d; @wing = mate; }
                }
                bool cautious = wing !is null && distance(u.pos, dest) > 10.0f;
                if (cautious && gap > 6.0f && distance_squared(wing.pos, dest) > distance_squared(u.pos, dest)) {
                    // Briefly let a trailing wing catch up. A stuck escort
                    // must not prevent the carrier from advancing.
                    CTFPost@ post = plan.Post(u.seat);
                    if (the_time >= post.next_regroup) { post.regroup_until = the_time + 1.8f; post.next_regroup = the_time + 7; }
                    if (the_time < post.regroup_until) dest = u.pos;
                }
                urgent = !cautious;
            } else if (escort !is null || (u.seat != s.leader && u.seat != rusher)) {
                CTFUnit@ follow = escort is null ? leader : escort;
                vec3 line = route - follow.pos; line.y = 0;
                if (length_squared(line) < .01f) line = vec3(0,0,1);
                line = normalize(line); vec3 side(line.z,0,-line.x);
                int lane = int(j % 2) == 0 ? 1 : -1;
                dest = WalkableOffset(follow.pos, side*(2.0f*lane) - line*(1.6f + 0.8f*j));
            } else if (u.seat == rusher) urgent = true;
            Order(u, dest, carrying, 3+n, carrying ? 8.0f : 22.0f, goal, 0, urgent);
        }
    }
}
void PlanTeam(CTFTeamPlan@ plan, int role, const array<CTFUnit@> &in all) {
    array<CTFUnit@> allies, available;
    Standard@ own = TeamFlag(plan.team);
    vec3 base = own is null ? home : sites[own.base].pos;
    int external_guards = 0, fighting = 0;
    for (uint j = 0; j < all.length(); ++j) {
        CTFUnit@ u = all[j]; if (u.team != plan.team) continue;
        allies.insertLast(u);
        if (distance_squared(base,u.pos) < 14.0f*14.0f) {
            if (!u.directed) ++external_guards;
            if (u.fighting) ++fighting;
        }
        if (u.directed) available.insertLast(u);
        else if (u.bot && u.actor.HasVar("ctf_has_goal")) IndependentObjective(u, all, role);
    }
    if (available.isEmpty()) return;
    plan.base_pressure = min(8.0f, max(0.0f, plan.base_pressure + (fighting == 0 ? -0.035f : min(3,fighting)*0.19f)));
    plan.guarded_steals = max(0.0f, plan.guarded_steals - 0.003f);
    int thief = own !is null && own.state == carried ? own.seat : -1;
    CTFUnit@ runner = UnitBySeat(all, thief);
    vec3 pursuit = base; int escorts = 0, seen_runner = -1;
    if (own !is null && own.state != at_base) {
        pursuit = own.pos;
        if (thief >= 0) {
            bool seen = runner !is null && (Setting("enemy_marker") != 0 || TeamSees(allies, runner));
            pursuit = seen ? runner.pos : CapturePoint(own.last_team, base);
            if (seen) seen_runner = runner.actor.GetID();
            if (seen) for (uint j = 0; j < all.length(); ++j) {
                CTFUnit@ other = all[j];
                if (other.team == runner.team && other.seat != thief && distance_squared(other.pos,runner.pos) < 9.0f*9.0f &&
                    TeamSees(allies, other)) ++escorts;
            }
        }
    }
    int n = int(available.length());
    int defenders = role == 0 ? n : 0;
    if (role == 2 && own !is null) {
        defenders = int(floor(allies.length()*0.38f + .5f)) - external_guards;
        if (plan.base_pressure >= 2.0f) ++defenders;
        // A running raiding party draws extra pursuit. A lone runner still
        // leaves the garrison watching the flag's home for the next steal.
        bool displaced = own.state != at_base;
        if (displaced) defenders = max(1, defenders + min(2, escorts));
        defenders = max(0, min(defenders, max(n-1, displaced ? 1 : 0)));
    }
    int diehards = defenders >= 2 ? max(1, defenders / 4) : 0;
    if (defenders >= 3 && plan.guarded_steals >= 1.65f) ++diehards;
    if (escorts >= 2 && diehards > 1) --diehards;
    for (int j = 0; j < defenders; ++j) {
        bool close = j < diehards;
        int duty = close ? hold_flag : patrol_base;
        int index = TakeGuard(available, plan, base, duty);
        if (index < 0) break;
        CTFUnit@ u = available[index]; available.removeAt(index);
        CTFPost@ post = plan.Post(u.seat);
        if (post.duty != duty) post.next_patrol = -1;
        post.duty = duty; post.squad = -1;
        bool pursuing = !close && own !is null && own.state != at_base;
        vec3 goal = pursuing ? pursuit : GuardRoute(post, base, close);
        if (close && own.state == on_ground && distance_squared(base, own.pos) < 36) goal = own.pos;
        Order(u, goal, false, close ? 1 : 2, close ? 11.0f : 32.0f, base, close ? 6.0f : 0, false,
              pursuing ? seen_runner : -1);
    }
    AttackOrders(plan, available, allies, all);
}
void BotObjectives(const array<PlayerState> &in seats) {
    array<CTFUnit@> active;
    for (uint j = 0; j < seats.length(); ++j) {
        if (!Up(seats[j])) continue;
        CTFUnit@ u = CTFUnit(); u.seat = seats[j].id; u.team = Team(seats[j]); u.bot = seats[j].is_bot;
        @u.actor = ReadCharacterID(seats[j].avatar_id); u.pos = u.actor.position;
        u.directed = u.bot && u.actor.HasVar("lobby_pvp_ai") && u.actor.GetBoolVar("lobby_pvp_ai");
        u.fighting = u.actor.GetIntVar("state") == 2;  // aschar _attack_state
        float damage_time = u.actor.GetFloatVar("last_damaged_time");
        float age = u.actor.GetFloatVar("time") - damage_time;
        if (damage_time > 0 && age >= 0 && age < 1.0f) u.fighting = true;
        active.insertLast(u);
    }
    for (uint i = 0; i < teams.length(); ++i) {
        PlanTeam(PlanFor(teams[i]), roles[i], active);
    }
}
