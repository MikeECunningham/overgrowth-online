"""Exercise flag ownership, authored objectives, role rotation and dropping on two peers."""
import json
import math
import time
from pathlib import Path

from .mode_settings_suite import RENDER_KEYS, SANDBOX_MAP, _code, _probe
from .newcampaign_local_suite import _ready, _rows
from .scenarios import script_errors


def ctf(ctx):
    host = ctx.instance("ctf_host", keys={**RENDER_KEYS, "mp_port": "28241"})
    guest = ctx.instance("ctf_guest", width=1024, height=640, keys={**RENDER_KEYS, "mp_port": "28242"})
    peers = (host, guest)
    assert _probe(host, 'ModSessionFeature("ctf")') == "true"
    _code(host, 'LobbyBeginHost();')
    guest.bridge.call("connect", ip="127.0.0.1:28241")
    host.bridge.wait(lambda: len(_rows(host)) == 2, 30, what="guest at lobby")
    visitor = next(s["id"] for s in _rows(host) if not s["host"])
    _code(host, f'LobbyAddLocalPlayer();LobbySetAllowLatecomers(true);LobbySetSelection("ctf","","{SANDBOX_MAP}",false);'
                'LobbySetModeSetting("og-online-ctf.limit",1);LobbySetModeSetting("progression",0);LobbyStart();')
    for p in peers:
        _ready(p, SANDBOX_MAP)

    def probe(expr, p=host):
        return _probe(p, expr, "level", "level_specific")

    def execute(code):
        _code(host, code, "level", "level_specific")

    def state(p):
        raw = probe('SessionGetModData("og-online-ctf")', p)
        return json.loads(raw) if raw.strip() else {}

    def wait(check, what):
        return host.bridge.wait(check, 40, step=.2, what=what)

    def flag(p, team):
        snap = state(p)
        return next((row for row in snap.get("flags", []) if snap["sites"][row["base"]]["team"] == team),
                    {"seat": -1, "state": -1, "losses": -1})

    def move(actor, where, p=host):
        if p is not host:
            seat = next(s["id"] for s in _rows(p) if s["avatar_id"] == actor)
            actor = next(s["avatar_id"] for s in _rows(host) if s["id"] == seat)
        execute(f'Online_PlaceAvatar({actor},vec3({where[0]},{where[1]+0.9},{where[2]}),vec3(0,0,1));')

    def score(peer, player):
        return next(row for row in peer.bridge.status()["match_score"]["rows"] if row[0] == player)

    wait(lambda: all(len(state(p).get("flags", [])) == 2 for p in peers), "two flags on both peers")
    original = state(host)
    assert original["roles"] == [2, 2] and len(original["sites"]) == 2
    assert all(s["kind"] == 3 for s in original["sites"])
    home, target = [s["pos"] for s in original["sites"]]
    base_distance = math.dist(home,target)
    assert base_distance > 45, ("Red Hills bases should be farther apart than the old 22 m ring", home, target)
    seats = _rows(host)
    leader = next(s for s in seats if s["host"])
    helper = next(s for s in seats if not s["host"] and s["id"] != visitor)
    wait(lambda: all(probe(f'CompetitiveSeatAlive({s["id"]})') == "true" for s in seats), "all initial deployments acknowledged")
    host_actor = leader["avatar_id"]
    guest_actor = guest.bridge.me()["id"]
    # Hold pending cues long enough to check routing on both sound devices.
    for p in peers:
        _code(p, "next_alert=the_time+600;", "level", "level_specific")
    for p, base in zip(peers, (original["sites"][1], original["sites"][0])):
        at = p.bridge.me()["pos"]
        assert math.hypot(at[0]-base["pos"][0], at[2]-base["pos"][2]) >= base["field"], (at, base)

    # The two defenders must share the return even when only the guest owns the dying avatar.
    guest_row = next(s for s in seats if s["id"] == visitor)
    execute(f'ReadCharacterID({host_actor}).position=sites[1].pos+vec3(6,1,0);'
            f'ReadCharacterID({helper["avatar_id"]}).position=sites[1].pos+vec3(-6,1,0);')
    move(guest_actor, home, guest)
    try:
        wait(lambda: flag(host, 1)["seat"] == visitor, "remote carrier takes the flag")
    except Exception as exc:
        raise AssertionError((flag(host, 1), flag(host, 2), _rows(host), guest.bridge.me()["pos"], home)) from exc
    wait(lambda: probe("flag_alerts.find(lost_flag)>=0") == "true" and
         probe("flag_alerts.find(took_flag)>=0",guest) == "true", "opposing theft sounds")
    place = [float(probe("home."+axis)) for axis in "xyz"]
    place[1] += 3
    move(guest_actor, place, guest)
    wait(lambda: probe(f'distance(ReadCharacterID({guest_row["avatar_id"]}).position, sites[0].pos)>5') == "true",
         "host sees guest position away from base")
    _code(guest, 'this_mo.velocity=vec3(2,-1,0);invincible=false;ko_shield=0;TakeBloodDamage(10);', guest_actor)
    try:
        wait(lambda: all(flag(p, 1)["state"] == 3 for p in peers), "dropped flag settles on terrain on both peers")
    except Exception as exc:
        raise AssertionError(([flag(p, 1) for p in peers], host.bridge.status()["match_score"])) from exc
    loose = flag(host, 1)
    assert loose["velocity"] == [0, 0, 0] and math.dist(loose["pos"], home) > 2
    wait(lambda: probe("flag_alerts.find(dropped_flag)>=0") == "true", "owner hears the drop")
    execute(f'ReadCharacterID({host_actor}).position=flags[0].pos+vec3(-.65,.8,0);')
    wait(lambda: all(flag(p,1).get("returners") == 1 for p in peers), "solo return starts on both peers")
    wait(lambda: float(probe("flags[0].return_progress")) > .02, "return makes progress")
    assert math.isclose(float(probe("1.0f/ReturnRate(1)")),3,abs_tol=.001)
    assert math.isclose(float(probe("1.0f/ReturnRate(4)")),1.5,abs_tol=.001)
    assert probe("SessionSave(5)") == "true"
    partial = Path(host.writedir,"Data/SessionSaves/slot5.json")
    wait(partial.exists,"solo return progress saved")
    saved_flag = json.loads(partial.read_text())["session_mods"]["og-online-ctf"]["data"]["flags"][0]
    assert saved_flag["returners"] == 1 and 0 < saved_flag["return_progress"] < 1
    execute(f'ReadCharacterID({host_actor}).position=flags[0].pos+vec3(4,.8,0);')
    wait(lambda: all(probe("flags[0].returners==0 && flags[0].return_progress==0",p)=="true" for p in peers),
         "walking away interrupts the return")
    execute(f'ReadCharacterID({host_actor}).position=flags[0].pos+vec3(-0.65,0.8,0);'
            f'ReadCharacterID({helper["avatar_id"]}).position=flags[0].pos+vec3(0.65,0.8,0);')
    wait(lambda: all(flag(p, 1)["state"] == 0 and score(p, helper["id"])[6] == 1 and score(p, leader["id"])[6] == 1
                     for p in peers), "both teammates credited with the same return")
    assert probe("flag_alerts.find(returned_flag)>=0") == "true"
    move(guest_actor, [target[0]+6, target[1], target[2]], guest)
    move(host_actor, target)
    wait(lambda: all(flag(p, 2)["seat"] == leader["id"] for p in peers), "host flag pickup replicated")
    # Snapshot arrives independently of the steal event for a genuine late join.
    late = ctx.instance("ctf_late", keys={**RENDER_KEYS, "mp_port": "28243"})
    late.bridge.call("connect", ip="127.0.0.1:28241")
    _ready(late, SANDBOX_MAP)
    wait(lambda: flag(late, 2)["seat"] == leader["id"], "late joiner sees existing carrier")
    new_seat = next(s["id"] for s in _rows(host) if s["id"] not in {p["id"] for p in seats})
    wait(lambda: probe(f"CompetitiveSeatAlive({new_seat})") == "true", "late joiner's deployment acknowledged")

    # Use the engine's normal dialogue camera for a fixed screenshot showing
    # the actual meshes and world-space marker under gameplay graphics settings.
    move(host_actor, [target[0] + 2.4, target[1], target[2]])
    wait(lambda: probe('distance(ReadCharacterID(GetPlayerStates()[SeatIndex(GetPlayerStates(),flags[1].seat)].avatar_id).position,sites[1].pos)>2', late)
         == "true", "viewer receives the carrier moving off the pedestal")
    viewer = late.bridge.me()["id"]
    _code(late, 'dialogue_control=true;', viewer)
    _code(late, 'int c=SeatIndex(GetPlayerStates(),flags[1].seat);'
          'vec3 center=ReadCharacterID(GetPlayerStates()[c].avatar_id).position+vec3(0,.35f,0);'
          'vec3 eye=center+vec3(3,1.2f,3);'
          'for(int j=0;j<16;++j){float a=0.785f+j*0.3927f;vec3 p=center+vec3(cos(a)*4,1.3f,sin(a)*4);'
          'if(col.GetRayCollision(center,p)==p){eye=p;break;}}'
          'camera.SetDistance(0);camera.SetPos(eye);camera.LookAt(center);camera.SetFOV(47);camera.FixDiscontinuity();',
          "level", "level_specific")
    time.sleep(.4)
    ctx.shot(late, "flag_runner")
    _code(late, 'dialogue_control=false;', viewer)
    move(host_actor, home)
    wait(lambda: all(flag(p, 2)["losses"] == 1 and score(p, leader["id"])[5] == 1 for p in peers),
         "capturing seat and team both credited")
    wait(lambda: probe("flag_alerts.find(scored_flag)>=0") == "true" and
         probe("flag_alerts.find(conceded_flag)>=0",guest) == "true", "opposing capture sounds")
    for p in peers:
        _code(p, "next_alert=0;", "level", "level_specific")
    wait(lambda: all(probe("flag_alerts.isEmpty()",p) == "true" for p in peers), "all queued sound cues played")
    # Start a new match, verify asymmetric defaults and score a loose standard.
    execute('LobbyEndGame();')
    wait(lambda: all(p.bridge.status()["online"]["lobby_waiting"] and not p.bridge.status()["level_loaded"] for p in peers),
         "teams back in the lobby")
    late.stop()
    _code(host, 'LobbySetModeSetting("og-online-ctf.rounds",1);LobbySetModeSetting("og-online-ctf.limit",0);'
                'LobbySetModeSetting("og-online-ctf.asymmetric",1);LobbySetModeSetting("og-online-ctf.carried_only",0);LobbyStart();')
    for p in peers:
        _ready(p, SANDBOX_MAP)
    wait(lambda: state(host).get("roles") == [0, 1] and probe("CompetitiveRoundLive()") == "true", "asymmetric match deployed")
    asym = state(host)
    assert [s["kind"] for s in asym["sites"]] == [1, 2]
    assert len(asym["flags"]) == 1
    guest_actor = guest.bridge.me()["id"]
    wait(lambda: probe(f"CompetitiveSeatAlive({visitor})") == "true", "attacker deployment acknowledged")
    move(guest_actor, asym["sites"][0]["pos"], guest)
    wait(lambda: flag(host, 1)["seat"] == visitor, "attacker steals defender's flag")
    # Save between objective broadcasts. The card must capture the current
    # clock and carrier, even if a previously published snapshot was stale.
    execute('remaining=121;Publish();remaining=77;next_publish=the_time+30;SessionSave(4);')
    card = Path(host.writedir, "Data/SessionSaves/slot4.json")
    wait(card.exists, "CTF save card written")
    saved = json.loads(card.read_text())["session_mods"]["og-online-ctf"]["data"]
    assert 76.0 < saved["remaining"] <= 77.0 and saved["flags"][0]["seat"] == visitor, saved
    assert probe("SessionLoad(4)") == "true"
    wait(lambda: all(p.bridge.status()["online"]["lobby_waiting"] and not p.bridge.status()["level_loaded"] for p in peers),
         "saved CTF lobby restored")
    _code(host, "LobbyStart();")
    for p in peers:
        _ready(p, SANDBOX_MAP)
    wait(lambda: flag(host, 1)["seat"] == visitor and probe("CompetitiveRoundLive()") == "true",
         "resumed flag remains on its slot's avatar")
    # Simulate a flag falling from above the zone, retaining the real last-bearer record.
    execute('flags[0].seat=-1;flags[0].state=airborne;flags[0].pos=sites[1].pos+vec3(0,4,0);'
            'flags[0].velocity=vec3(0,-6,0);')
    wait(lambda: all(score(p, visitor)[5] == 1 for p in peers), "loose flag credited to its last bearer")
    # Place authored goals before the next round, including distinct per-object settings.
    execute('for(int i=0;i<3;++i){array<string> types={"base","capture","combined"};'
            'int id=CreateObject("Data/Objects/ctf/"+types[i]+".xml",true);Object@ obj=ReadObjectFromID(id);'
            'obj.SetTranslation(sites[i==2?1:0].pos+vec3(i,0,0));obj.GetScriptParams().SetInt("Team",i==2?2:1);'
            'if(i>0)obj.GetScriptParams().SetFloat("Capture radius (-1 inherits)",4.5f);'
            'if(i!=1)obj.GetScriptParams().SetFloat("Flag radius (-1 inherits)",1.7f);}')
    wait(lambda: probe("current_round") == "2" and probe("CompetitiveRoundLive()") == "true", "second round deployed")
    second = state(host)
    assert second["roles"] == [1, 0] and [s["kind"] for s in second["sites"]] == [2, 1]
    assert second["sites"][0]["zone"] == 4.5 and abs(second["sites"][1]["reach"] - 1.7) < .001
    # When the flag falls in the other team's zone with no prior bearer, only the team scores.
    execute('flags[0].state=airborne;flags[0].pos=sites[0].pos+vec3(0,4,0);flags[0].velocity=vec3(0,-6,0);')
    wait(lambda: int(dict(host.bridge.status()["match_score"].get("wins", [])).get(1, 0)) == 1, "team-only capture wins round")
    assert sum(r[5] for r in host.bridge.status()["match_score"]["rows"]) == 1
    wait(lambda: probe("current_round") == "3" and probe("CompetitiveRoundLive()") == "true", "roles rotate again")
    execute('remaining=0.1f;')
    wait(lambda: all(p.bridge.status()["match_score"].get("final") and p.bridge.status()["match_score"].get("winner") == "Team 1"
                     for p in peers), "defender holds the flag and wins the match")
    for p in peers:
        assert not script_errors(p), script_errors(p)
    return {"passed": True, "metrics": {"peers_including_late_join": 3, "initial_players": 3,
                                        "asymmetric_rounds": 3, "shared_returns": 1, "alert_types": 6,
                                        "base_spacing_m": round(base_distance)}}


def ctf_perimeter(ctx):
    """Four directions on a map whose navmesh extends beyond the authored play area."""
    host = ctx.instance("ctf_layout", keys={**RENDER_KEYS, "mp_port": "28361"})
    _code(host, f'LobbyBeginHost();LobbyAddBot();LobbyAddBot();LobbyAddBot();'
                f'LobbySetSelection("ctf","","{SANDBOX_MAP}",false);LobbySetForceTeams(true);')
    seats = sorted(_rows(host),key=lambda row: row["id"])
    assert len(seats) == 4
    _code(host, "".join(f'LobbySetPlayerTeam({seat["id"]},{i+1});' for i,seat in enumerate(seats)) + "LobbyStart();")
    _ready(host,SANDBOX_MAP)
    def probe(expr):
        return _probe(host,expr,"level","level_specific")
    host.bridge.wait(lambda: probe("CompetitiveRoundLive() && sites.length()==4") == "true",40,what="four bases deployed")
    snap = json.loads(probe('SessionGetModData("og-online-ctf")'))
    angles = sorted(float(probe(f"MapAngle(sites[{i}].pos)")) % math.tau for i in range(4))
    gaps = [(angles[(i+1)%4]-angles[i]) % math.tau for i in range(4)]
    assert all(.7 < angle < 2.35 for angle in gaps), (angles,gaps)
    assert all(probe(f'CompleteRoute(GetNavPointPos(sites[{i}].pos),GetNavPointPos(home))') == "true" for i in range(4))
    for site in snap["sites"]:
        assert math.hypot(site["pos"][0],site["pos"][2]) < 280, ("base on empty terrain beyond the structures",site)
    if probe('GetConfigValueBool("no_decals")') == "true":
        assert int(probe("site_lines.length()")) > 8  # Four two-part pillars plus ground strips.
    else:
        assert probe('rings.length()==4 && ReadObjectFromID(rings[0]).GetType()==_decal_object') == "true"
    # Place the projection on sloping ground and frame it from above. Find a
    # slope from collision data so the fixture survives an art-only map edit.
    _code(host, "dialogue_control=true;",host.bridge.me()["id"])
    _code(host, '''
        float best = 0; vec3 center = FloorAt(home);
        for (int ix=-4; ix<=4; ++ix) for (int iz=-4; iz<=4; ++iz) {
            vec3 at = home + vec3(ix*3,0,iz*3);
            vec3 end = at-vec3(0,12,0);
            vec3 floor = col.GetRayCollision(at+vec3(0,5,0),end);
            if (floor == end) continue;
            float lo = 0, hi = 0; bool valid = true;
            for (int j=0; j<24; ++j) {
                float a = 6.2831853f*j/24;
                vec3 xy = floor+vec3(3*cos(a),0,3*sin(a));
                vec3 bottom = xy-vec3(0,1.5f,0);
                vec3 edge = col.GetRayCollision(xy+vec3(0,1.5f,0),bottom);
                if (edge == bottom) { valid=false; break; }
                lo=min(lo,edge.y-floor.y); hi=max(hi,edge.y-floor.y);
            }
            if (valid && hi-lo>best) { best=hi-lo; center=floor; }
        }
        SetConfigValueFloat("ctf_test_ring_relief",best);
        sites[0].pos=center; sites[0].zone=3; visuals_changed=true;
        camera.SetDistance(0);camera.SetPos(center+vec3(1,8,4));camera.LookAt(center);
        camera.SetFOV(47);camera.FixDiscontinuity();''',"level","level_specific")
    relief=float(probe('GetConfigValueFloat("ctf_test_ring_relief")'))
    assert relief>.5, ("expected uneven ground around the 3m boundary",relief)
    time.sleep(.35)
    ctx.shot(host,"sloped_zone")
    _code(host, "dialogue_control=false;",host.bridge.me()["id"])
    assert not script_errors(host), script_errors(host)
    return {"passed": True, "metrics": {"team_sectors_degrees": [round(math.degrees(v)) for v in gaps],
                                         "ring_ground_relief_m": round(relief,2)}}


def ctf_spires(ctx):
    host = ctx.instance("ctf_spires", keys={**RENDER_KEYS, "mp_port": "28362"})
    level = "Data/Levels/starters/scrubby_hills.xml"
    _code(host, f'LobbyBeginHost();LobbyAddBot();LobbySetSelection("ctf","","{level}",false);'
                'LobbySetForceTeams(true);')
    seats = sorted(_rows(host), key=lambda row: row["id"])
    _code(host, "".join(f'LobbySetPlayerTeam({row["id"]},{i+1});' for i, row in enumerate(seats)) + "LobbyStart();")
    _ready(host, level)

    def probe(expr):
        return _probe(host, expr, "level", "level_specific")

    host.bridge.wait(lambda: probe("CompetitiveRoundLive() && sites.length()==2") == "true", 40, what="spire bases")
    sites = json.loads(probe('SessionGetModData("og-online-ctf")'))["sites"]
    a, b = [site["pos"] for site in sites]
    separation = math.hypot(a[0]-b[0], a[2]-b[2])
    assert separation > 45, sites
    seats = sorted(_rows(host), key=lambda row: row["id"])
    def at_base(seat, site):
        if probe(f'CompetitiveSeatAlive({seat["id"]})') != "true":
            return False
        pos = next(c["pos"] for c in host.bridge.state() if c["id"] == seat["avatar_id"])
        base = site["pos"]
        return abs(pos[1] - base[1]) <= 4 and math.hypot(pos[0]-base[0],pos[2]-base[2]) < 18

    for seat, site in zip(seats, sites):
        host.bridge.wait(lambda: at_base(seat, site), 25, what="team deploys on its elevated base")
    seat, site = seats[0], sites[0]
    _code(host, "invincible=false;ko_shield=0;TakeBloodDamage(10);", seat["avatar_id"])
    host.bridge.wait(lambda: probe(f'CompetitiveSeatAlive({seat["id"]})') == "false", 12, what="death registered")
    host.bridge.wait(lambda: at_base(seat, site), 25, what="respawn at spire height")
    assert not script_errors(host), script_errors(host)
    return {"passed": True, "metrics": {"base_separation_m": round(separation, 1)}}


def ctf_build(ctx):
    """Place the three objective types through Build, play the saved overlapping bases."""
    host = ctx.instance("ctf_build", keys={**RENDER_KEYS, "mp_port": "28251"})
    _code(host, f'LobbyBeginHost();LobbyAddBot();LobbySetSelection("build","","{SANDBOX_MAP}",true);LobbyStart();')
    _ready(host, SANDBOX_MAP)
    host.bridge.call("build", on=True)
    assert host.bridge.call("build", editor=True)["editor_ok"]
    origin = host.bridge.me()["pos"]
    placements = [("base", 1, -.5), ("capture", 1, -4), ("combined", 2, .5)]
    for kind, team, offset in placements:
        path = f"Data/Objects/ctf/{kind}.xml"
        pos = [origin[0] + offset, origin[1] - .6, origin[2]]
        host.bridge.call("edit", op="spawn", path=path, pos=pos)
        found = host.bridge.call("edit", op="find", path=path)["objects"]
        assert len(found) == 1, (kind, found)
        obj = found[0]["id"]
        _code(host, f'ReadObjectFromID({obj}).GetScriptParams().SetInt("Team",{team});', "level")
    path = "Data/Levels/ctf_editor_overlap.xml"
    map_file = Path(host.writedir, path)
    assert host.bridge.call("build", save_to=str(map_file))["save_to_ok"]
    saved = map_file.read_text().replace("\\", "/")
    assert all(f"Data/Objects/ctf/{kind}.xml" in saved for kind, _, _ in placements)
    assert "Data/Objects/ctf/pedestal.xml" not in saved, "runtime preview leaked into saved map"
    _code(host, "LobbyEndGame();", "level")
    host.bridge.wait(lambda: host.bridge.status()["online"]["lobby_waiting"] and not host.bridge.status()["level_loaded"], 50,
                     what="editor closed")
    _code(host, f'LobbySetSelection("ctf","","{path}",false);LobbyStart();')
    _ready(host, path)
    host.bridge.wait(lambda: _probe(host, "CompetitiveRoundLive()", "level", "level_specific") == "true", 45,
                     what="contested bases deployed")
    state = json.loads(_probe(host, 'SessionGetModData("og-online-ctf")', "level", "level_specific"))
    assert [(s["kind"], s["team"]) for s in state["sites"]] == [(1, 1), (2, 1), (3, 2)], state
    enemy_bases = {s["team"]: s for s in state["sites"] if s["kind"] & 1}
    for player in _rows(host):
        obj = player["avatar_id"]
        host.bridge.wait(lambda: _probe(host, f'CompetitiveSeatAlive({player["id"]})', "level") == "true", 20,
                         what="seat spawned outside contested base")
        team = int(_probe(host, f'LobbyGetAssignedTeam({obj})', "level"))
        enemy = enemy_bases[3-team]
        at = next(c["pos"] for c in host.bridge.state() if c["id"] == obj)
        assert math.hypot(at[0]-enemy["pos"][0], at[2]-enemy["pos"][2]) >= enemy["field"], (team, at, enemy)
        if player["bot"]:
            host.bridge.wait(lambda: _probe(host, "ctf_has_goal", obj) == "true", 10, what="bot assigned its flag objective")
            goal = [float(_probe(host, "ctf_goal_"+axis, obj)) for axis in "xyz"]
            assert math.dist(goal, enemy["pos"]) < .01, (goal, enemy)
            host.bridge.wait(lambda: math.dist(at, next(c["pos"] for c in host.bridge.state() if c["id"] == obj)) > 1.5,
                             10, what="bot moves from its spawn")
    card = Path(host.writedir, "Data/SessionSaves/slot0.json")
    host.bridge.wait(lambda: card.exists() and len(json.loads(card.read_text()).get("session_mods", {})
                     .get("og-online-ctf", {}).get("data", {}).get("flags", [])) == 2, 10,
                     what="autosave contains both flags and bases")
    assert not script_errors(host), script_errors(host)
    return {"passed": True, "metrics": {"placed_types": 3, "overlapping_bases": 2}}


def ctf_intermissions(ctx):
    """A death shop freezes the dropped flag, a round shop preserves a living carrier."""
    host = ctx.instance("ctf_shop_host", keys={**RENDER_KEYS, "mp_port": "28261"})
    guest = ctx.instance("ctf_shop_guest", keys={**RENDER_KEYS, "mp_port": "28262"})
    peers = (host, guest)
    _code(host, 'LobbyBeginHost();')
    guest.bridge.call("connect", ip="127.0.0.1:28261")

    def wait(check, what):
        return host.bridge.wait(check, 45, step=.15, what=what)

    def probe(expr, p=host):
        return _probe(p, expr, "level", "level_specific")

    def execute(code):
        _code(host, code, "level", "level_specific")

    wait(lambda: len(_rows(host)) == 2, "guest joins host")
    _code(host, f'LobbySetSelection("ctf","","{SANDBOX_MAP}",false);'
          'LobbySetModeSetting("og-online-ctf.asymmetric",1);LobbySetModeSetting("og-online-ctf.rounds",1);'
          'LobbySetTeamSetting("og-online-ctf.role",1,2);LobbySetTeamSetting("og-online-ctf.role",2,2);'
          'LobbySetModeSetting("progression",1);LobbySetModeSetting("progression_shop",1);'
          'LobbySetModeSetting("progression_shop_round",1);LobbySetModeSetting("progression_shop_death",1);LobbyStart();')
    for p in peers:
        _ready(p, SANDBOX_MAP)
    wait(lambda: all(probe("CompetitiveRoundLive() && flags.length()==2", p) == "true" for p in peers), "round on both peers")
    leader, visitor = sorted(_rows(host), key=lambda s: not s["host"])
    wait(lambda: all(probe(f'CompetitiveSeatAlive({s["id"]})') == "true" for s in (leader, visitor)), "both deployments acknowledged")
    victim = visitor["avatar_id"]
    execute(f'Online_PlaceAvatar({victim},sites[0].pos+vec3(0,.9f,0),vec3(0,0,1));')
    wait(lambda: all(probe(f'flags[0].seat=={visitor["id"]}', p) == "true" for p in peers), "guest takes flag")
    execute(f'Online_PlaceAvatar({victim},(sites[0].pos+sites[1].pos)*.5f+vec3(0,8,0),vec3(0,0,1));')
    wait(lambda: probe("distance(flags[0].pos,sites[0].pos)>8") == "true", "carrier leaves their victim's base")
    _code(guest, 'this_mo.velocity=vec3(0,-1,0);invincible=false;ko_shield=0;TakeBloodDamage(10);', guest.bridge.me()["id"])
    wait(lambda: all(probe("ProgressionShopOpen() && !CompetitiveRoundLive() && flags[0].state==airborne && flags[0].seat<0", p) == "true"
                     for p in peers), "carrier drops during the death shop")
    def frozen(p):
        return probe('""+remaining+"|"+flags[0].pos.x+"|"+flags[0].pos.y+"|"+flags[0].pos.z', p)
    # Ensure the reliable objective update has arrived, then both the clock and
    # locally extrapolated loose flag must remain stationary throughout the shop.
    wait(lambda: frozen(host) == frozen(guest), "guest aligned with host's intermission snapshot")
    clock_and_flag = [frozen(p) for p in peers]
    time.sleep(1.1)
    assert clock_and_flag == [frozen(p) for p in peers], clock_and_flag

    def finish_shop():
        assert host.bridge.call("progression", actor=leader["id"], action="force_finish")["submitted"]
    finish_shop()
    wait(lambda: all(probe("CompetitiveRoundLive() && flags[0].state==on_ground", p) == "true" for p in peers),
         "loose flag settles after shop closes")
    wait(lambda: probe(f'CompetitiveSeatAlive({visitor["id"]})') == "true", "guest respawns separately")
    assert probe(f'distance(flags[0].pos,ReadCharacterID({victim}).position)>2 && flags[0].seat<0') == "true"

    execute(f'Online_PlaceAvatar({leader["avatar_id"]},sites[1].pos+vec3(0,.9f,0),vec3(0,0,1));')
    wait(lambda: all(probe(f'flags[1].seat=={leader["id"]}', p) == "true" for p in peers), "living carrier before recap")
    execute("EndCTFDefenseRound(1);")
    wait(lambda: all(probe("!CompetitiveRoundLive()", p) == "true" for p in peers), "round recap replicated")
    clock = [probe("remaining", p) for p in peers]
    time.sleep(.65)
    assert clock == [probe("remaining", p) for p in peers]
    wait(lambda: all(probe("ProgressionShopOpen()", p) == "true" for p in peers), "round shop follows recap")
    assert probe("SessionSave(3)") == "true"
    card = Path(host.writedir, "Data/SessionSaves/slot3.json")
    wait(card.exists, "round shop card written")
    saved = json.loads(card.read_text())["session_mods"]["og-online-ctf"]["data"]
    time_saved = saved["remaining"]
    assert saved["flags"][1]["seat"] == leader["id"]
    assert probe("SessionLoad(3)") == "true"
    wait(lambda: all(p.bridge.status()["online"]["lobby_waiting"] and not p.bridge.status()["level_loaded"] for p in peers),
         "saved round shop returns to lobby")
    _code(host, "LobbyStart();")
    for p in peers:
        _ready(p, SANDBOX_MAP)
    wait(lambda: all(probe(f'ProgressionShopOpen() && !CompetitiveRoundLive() && flags.length()==2 && flags[1].seat=={leader["id"]}', p)
                     == "true" for p in peers), "round shop restores its flag carrier before redeploying")
    assert all(abs(float(probe("remaining", p))-time_saved) < .05 for p in peers)
    finish_shop()
    wait(lambda: all(probe("CompetitiveRound()==2 && CompetitiveRoundLive() && flags[0].state==at_base && flags[1].state==at_base", p)
                     == "true" for p in peers), "new round resets both flags")
    for p in peers:
        assert not script_errors(p), script_errors(p)
    return {"passed": True, "metrics": {"peers": 2, "death_shops": 1, "round_shops_restored": 1}}
