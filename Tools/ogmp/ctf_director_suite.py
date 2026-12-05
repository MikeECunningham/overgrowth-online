"""CTF team and squad orders on a live roster, including changing battlefield information."""
import json
import math
from pathlib import Path

from .mode_settings_suite import RENDER_KEYS, SANDBOX_MAP, _code, _probe
from .newcampaign_local_suite import _ready, _rows
from .scenarios import script_errors


def ctf_director(ctx):
    host = ctx.instance("ctf_director", keys={**RENDER_KEYS, "mp_port": "28926"})

    def exec_level(code):
        _code(host, code, "level", "level_specific")

    def probe(expr):
        return _probe(host, expr, "level", "level_specific")

    def wait(check, label):
        return host.bridge.wait(check, 60, step=.25, what=label)

    _code(host, 'LobbyBeginHost();for(int i=0;i<10;++i) LobbyAddBot();'
          f'LobbySetSelection("ctf","","{SANDBOX_MAP}",false);LobbySetForceTeams(true);'
          'LobbySetModeSetting("progression",0);LobbySetModeSetting("og-online-ctf.enemy_marker",0);'
          'array<LobbyPlayer>@ r=LobbyPlayers(); int n=0;'
          'for(uint i=0;i<r.length();++i){int team=(r[i].bot && n++<8)?1:2; LobbySetPlayerTeam(r[i].id,team);}'
          'LobbyStart();')
    _ready(host, SANDBOX_MAP)
    rows = _rows(host)
    assert len(rows) == 11, rows
    wait(lambda: probe("CompetitiveRoundLive()") == "true", "CTF deployment")
    for seat in rows:
        wait(lambda: probe(f'CompetitiveSeatAlive({seat["id"]})') == "true", "all seats deployed")
    intel = ('JSON j;JSONValue a(JSONarrayValue);CTFTeamPlan@ plan=PlanFor(1);array<PlayerState>@ roster=GetPlayerStates();'
             'for(uint i=0;i<roster.length();++i){PlayerState r=roster[i];if(Team(r)!=1 || !Up(r))continue;'
             'CTFPost@ post=plan.Post(r.id);MovementObject@ b=ReadCharacterID(r.avatar_id); JSONValue v;'
             'v["seat"]=JSONValue(int(r.id));v["duty"]=JSONValue(post.duty);v["squad"]=JSONValue(post.squad);'
             'v["assignment"]=JSONValue(b.GetIntVar("pvp_assignment"));v["priority"]=JSONValue(b.GetIntVar("pvp_priority_target"));'
             'v["engage"]=JSONValue(b.GetFloatVar("pvp_engage_radius"));v["leash"]=JSONValue(b.GetFloatVar("pvp_leash_radius"));'
             'v["urgent"]=JSONValue(b.GetBoolVar("pvp_prioritize_goal"));v["pos"]=PackVec(b.position);'
             'v["goal"]=PackVec(vec3(b.GetFloatVar("ctf_goal_x"),b.GetFloatVar("ctf_goal_y"),b.GetFloatVar("ctf_goal_z")));'
             'if(post.duty==attack_squad){v["leader"]=JSONValue(plan.squads[post.squad].leader);'
             'v["rusher"]=JSONValue(plan.squads[post.squad].rusher);}a.append(v);}'
             'j.getRoot()=a;level.SendMessage("ctf_orders "+j.writeString());')

    def orders(code=""):
        host.bridge.call("level_messages", prefix="ctf_orders")
        exec_level(code + intel)
        messages = host.bridge.call("level_messages", prefix="ctf_orders")["messages"]
        assert messages, code
        return json.loads(messages[-1].split(" ", 1)[1])

    def step(code=""):
        return orders(code + 'BotObjectives(GetPlayerStates());')

    # Hold the actors while inspecting tactical orders. The normal authority
    # and AI deployment paths have already run on each real lobby bot.
    controls = ('next_bots=the_time+500; array<PlayerState>@ active=GetPlayerStates();'
                'for(uint k=0;k<active.length();++k){MovementObject@ b=ReadCharacterID(active[k].avatar_id);'
                'b.SetBoolVar("dialogue_control",true);b.SetFloatVar("last_damaged_time",0);'
                'b.position=sites[Team(active[k])==1?0:1].pos+vec3(2+int(k%4),1,2+int(k/4));b.Execute("dialogue_position=this_mo.position;");}'
                'ctf_plans.resize(0);')
    baseline = step(controls)
    defenses = [x for x in baseline if x["duty"] in (1, 2)]
    attacks = [x for x in baseline if x["duty"] == 3]
    assert len(defenses) == 3 and len(attacks) == 5, baseline
    assert sum(x["duty"] == 2 for x in defenses) == 1, defenses
    assert len({x["leader"] for x in attacks}) == 2, attacks
    for x in attacks:
        assert x["leader"] in {y["seat"] for y in attacks if y["squad"] == x["squad"]}
        assert x["engage"] < max(d["engage"] for d in defenses)
    avatars = {x["id"]: x["avatar_id"] for x in rows}
    # Promote the surviving wing when the leader really dies; three seconds
    # later the original seat can return without stealing command back.
    leader = next(x for x in attacks if x["seat"] == x["leader"])
    wings = {x["seat"] for x in attacks if x["squad"] == leader["squad"] and x["seat"] != leader["seat"]}
    _code(host, 'invincible=false;ko_shield=0;TakeBloodDamage(10);', avatars[leader["seat"]])
    after = step()
    assert any(x.get("leader") in wings for x in after), (wings, after)
    wait(lambda: probe(f'CompetitiveSeatAlive({leader["seat"]})') == "true", "dead squad leader respawned")

    host_seat = next(s for s in rows if s["host"])
    thief = host_seat["id"]
    thief_actor = host_seat["avatar_id"]
    # Fix the carrier between the two objectives and clear source sightings in
    # this tick. The defending plan must use the public turn-in, never that
    # hidden carrier position. The die-hard keeps a short leash at home.
    steal = (controls + 'Standard@ f=TeamFlag(1);f.state=carried;'
             f'f.seat={thief};f.last_team=2;'
             'vec3 hidden=mix(sites[f.base].pos,CapturePoint(2,sites[f.base].pos),.4f);'
             f'ReadCharacterID({thief_actor}).position=hidden;ReadCharacterID({thief_actor}).Execute("dialogue_position=this_mo.position;");f.pos=hidden;'
             'for(uint k=0;k<active.length();++k){if(!active[k].is_bot)continue;'
             'ReadCharacterID(active[k].avatar_id).SetIntVar("pvp_seen_count",0);}')
    hidden = step(steal)
    # Convert through the bridge's own scalar formatter (no tolerance needed for
    # the director storing the public capture point in the character script).
    for guard in hidden:
        if guard["duty"] != 1:
            continue
        obj = avatars[guard["seat"]]
        assert guard["priority"] == -1
        assert probe(f'distance(vec3(ReadCharacterID({obj}).GetFloatVar("ctf_goal_x"),'
                     f'ReadCharacterID({obj}).GetFloatVar("ctf_goal_y"),ReadCharacterID({obj}).GetFloatVar("ctf_goal_z")),'
                     'CapturePoint(2,sites[TeamFlag(1).base].pos))<.01f') == "true"
    assert any(g["leash"] == 6 and g["duty"] == 2 for g in hidden)

    # Issue direct reports through an actual friendly observer. A runner with
    # two visible escorts draws support away from the attacking squads.
    observer = avatars[next(x["seat"] for x in hidden if x["duty"] == 1)]
    enemies = [r for r in rows if r["bot"] and r["id"] not in {x["seat"] for x in baseline}]
    assert len(enemies) == 2
    for e in enemies:
        exec_level(f'MovementObject@ wing=ReadCharacterID({e["avatar_id"]});wing.position=ReadCharacterID({thief_actor}).position+vec3(1,0,0);wing.Execute("dialogue_position=this_mo.position;");')
    seen = [thief_actor] + [e["avatar_id"] for e in enemies]
    _code(host, 'pvp_seen_ids={' + ','.join(map(str, seen)) + '};pvp_seen_count=3;pvp_sight_time=time;', observer)
    visible = step()
    assert sum(x["duty"] == 1 for x in visible) > sum(x["duty"] == 1 for x in hidden), (hidden, visible)
    assert all(x["priority"] == thief_actor for x in visible if x["duty"] == 1), visible
    assert all(x["priority"] < 0 for x in visible if x["duty"] == 2), visible

    # An assault repeatedly bypassing occupied defence and sustained contact
    # near the base produce distinct changes in garrison size and composition.
    heat = ('ResetFlag(TeamFlag(1));PlanFor(1).base_pressure=0;PlanFor(1).guarded_steals=0;'
            'DirectorFlagTaken(sites[TeamFlag(1).base], GetPlayerStates());'
            'DirectorFlagTaken(sites[TeamFlag(1).base], GetPlayerStates());'
            'array<PlayerState>@ r=GetPlayerStates();for(uint k=0;k<r.length();++k)if(Team(r[k])==1){'
            'MovementObject@ b=ReadCharacterID(r[k].avatar_id);b.SetFloatVar("last_damaged_time",b.GetFloatVar("time"));}'
            'for(int i=0;i<10;++i)BotObjectives(r);')
    alert = step(heat)
    assert sum(x["duty"] in (1, 2) for x in alert) > len(defenses), alert
    assert sum(x["duty"] == 2 for x in alert) > 1, alert

    # Stage one complete squad in the opposing base. Only its rusher should
    # bypass fights. A supported carrier can regroup, an isolated one runs home.
    baseline = step(controls + 'ResetFlag(TeamFlag(1));ResetFlag(TeamFlag(2));')
    squad = [x["seat"] for x in baseline if x["duty"] == 3 and x["squad"] == 0]
    assert len(squad) >= 2

    def place(seat, pos):
        obj = avatars[seat]
        return (f'{{MovementObject@ fighter=ReadCharacterID({obj});fighter.position={pos};'
                'fighter.Execute("dialogue_position=this_mo.position;");}')

    base = 'sites[TeamFlag(2).base].pos'
    assault = step(''.join(place(seat, base + f'+vec3({4+j*1.5},1,0)') for j, seat in enumerate(squad)))
    rushers = [x["seat"] for x in assault if x["seat"] in squad and x["urgent"]]
    assert len(rushers) == 1 and all(x["rusher"] == rushers[0] for x in assault if x["seat"] in squad), assault
    carrier = rushers[0]
    # Advance the runner toward home, leaving their partners 9 m behind.
    flight = ('vec3 origin=sites[TeamFlag(2).base].pos;vec3 turn=CapturePoint(1,origin);'
              'vec3 route=normalize(turn-origin);vec3 runner_pos=origin+route*19+vec3(0,1,0);'
              + place(carrier, 'runner_pos')
              + ''.join(place(s, 'runner_pos-route*9') for s in squad if s != carrier)
              + f'Standard@ stolen=TeamFlag(2);stolen.state=carried;stolen.seat={carrier};stolen.last_team=1;'
                'stolen.pos=runner_pos;')
    protected = next(x for x in step(flight) if x["seat"] == carrier)
    assert not protected["urgent"] and math.dist(protected["goal"], protected["pos"]) < .1, protected
    alone = next(x for x in step(''.join(place(s, 'CapturePoint(1,sites[0].pos)+vec3(9,1,3)') for s in squad if s != carrier))
                 if x["seat"] == carrier)
    assert alone["urgent"] and math.dist(alone["goal"], alone["pos"]) > 10, alone
    # Save the aggregate observations. Squad and post assignments are made
    # anew from the live roster, allowing the host to rearrange the saved seats.
    exec_level('ResetFlag(TeamFlag(1));ResetFlag(TeamFlag(2));PlanFor(1).base_pressure=3.5f;PlanFor(1).guarded_steals=2.2f;')
    assert probe('SessionSave(4)') == 'true'
    card = Path(host.writedir, 'Data/SessionSaves/slot4.json')
    wait(card.is_file, 'director observations saved')
    saved = json.loads(card.read_text())['session_mods']['og-online-ctf']['data']
    memory = saved['director'][saved['teams'].index(1)]
    assert math.isclose(memory[0], 3.5, abs_tol=.01) and math.isclose(memory[1], 2.2, abs_tol=.01), memory
    assert probe('SessionLoad(4)') == 'true'
    wait(lambda: host.bridge.status()['online']['lobby_waiting'] and not host.bridge.status()['level_loaded'],
         'saved CTF match returns to the lobby')
    assert _probe(host, 'StartSelectedLobbyMap()') == 'true'
    _ready(host, SANDBOX_MAP)
    wait(lambda: probe('CompetitiveRoundLive() && PlanFor(1).guarded_steals>2.1f && PlanFor(1).base_pressure>3.0f') == 'true',
         'host restores tactical observations')
    assert not script_errors(host), script_errors(host)
    return {"passed": True, "metrics": {"seats": len(rows), "attack_squads": 2, "baseline_guards": len(defenses)}}
