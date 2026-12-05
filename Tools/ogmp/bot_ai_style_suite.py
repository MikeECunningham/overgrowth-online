"""Lobby AI inheritance, firsthand team sightings and floor scavenging on a real Survival host."""
import json
import math
from pathlib import Path

from .mode_settings_suite import CAMPAIGN, CAMPAIGN_LEVEL, RENDER_KEYS, SANDBOX_MAP, _code, _probe
from .newcampaign_local_suite import _ready, _rows
from .scenarios import script_errors


def lobby_bot_ai_styles(ctx):
    host = ctx.instance("ai_style_host", keys={**RENDER_KEYS, "mp_port": "31237"})
    guest = ctx.instance("ai_style_guest", keys={**RENDER_KEYS, "mp_port": "31238"})

    def wait(check, what, timeout=35):
        return host.bridge.wait(check, timeout, step=.15, what=what)

    _code(host, "LobbyBeginHost();LobbyAddBot();LobbyAddBot();LobbyAddBot();")
    guest.bridge.call("connect", ip="127.0.0.1:31237")
    wait(lambda: len(_rows(host)) == len(_rows(guest)) == 5, "guest receives bot seats")
    bots = [p["id"] for p in _rows(host) if p["bot"]]
    observer, receiver, guard = bots
    assert _probe(host, "LobbyGetAIStyle()") == "1"
    for mode, campaign, level, competitive in (("sandbox", "", SANDBOX_MAP, False),
            (CAMPAIGN, CAMPAIGN, CAMPAIGN_LEVEL, True), ("deathmatch", "", SANDBOX_MAP, True),
            ("ctf", "", SANDBOX_MAP, True), ("survival", "", SANDBOX_MAP, True)):
        _code(host, f'LobbySetSelection("{mode}","{campaign}","{level}",false);')
        assert _probe(host, f"LobbyBotUsesPvP({observer})") == str(competitive).lower(), mode
    _code(host, f"LobbySetAIStyle(2);LobbySetBotAIStyle({observer},1);LobbySetBotAIStyle({receiver},3);")
    assert _probe(guest, f"LobbySetBotAIStyle({guard},3)") == "false"
    def styles(peer, target="menu"):
        return _probe(peer, f'""+LobbyGetAIStyle()+"|"+LobbyBotUsesPvP({observer})+"|"+'
                            f'LobbyBotUsesPvP({receiver})+"|"+LobbyBotUsesPvP({guard})', target)
    wait(lambda: styles(guest) == "2|true|true|false", "host override and individual exceptions on guest")
    _code(host, 'LobbySetModeSetting("progression",0);LobbyStart();')
    for peer in (host, guest):
        _ready(peer, SANDBOX_MAP)
    avatars = {s["id"]:s["avatar_id"] for s in _rows(host)}
    scout, wing, guard_actor = (avatars[x] for x in bots)
    wait(lambda: _probe(host, "lobby_pvp_ai", scout) == "true", "mode-inheriting scout deployed")
    assert _probe(host, "lobby_pvp_ai", wing) == "true"
    assert _probe(host, "lobby_pvp_ai", guard_actor) == "false"
    # This is the gap after wave one within a two-wave battery, before wave two.
    _code(host, "phase=fighting;launched=1;wave_count=2;due=the_time+240;", "level", "level_specific")
    wait(lambda: _probe(host, "survival_intermission", scout) == "true", "active battery allows idle pickup")
    for other in (wing, guard_actor):
        _code(host, "this_mo.static_char=true;", other)
    for c in host.bridge.state():
        if c["id"] not in avatars.values() and c.get("enabled"):
            _code(host, f'ReadObjectFromID({c["id"]}).SetEnabled(false);',"level")
    pos = next(c["pos"] for c in host.bridge.state() if c["id"] == scout)
    point = None
    for i in range(12):
        offset = 2 * math.pi * i / 12
        raw = _probe(host, f'""+GetNavPoint(this_mo.position+vec3({12.5*math.cos(offset)},0,{12.5*math.sin(offset)})).GetPoint()', scout)
        values = raw.strip("vec3() ").replace(","," ").split()
        at = [float(v) for v in values]
        if math.dist(at,pos)>10 and math.dist(at,pos)<16 and _probe(host,
                f"ReachableFloorWeapon(vec3({at[0]},{at[1]},{at[2]}),true)",scout) == "true":
            point = at
            break
    assert point, ("available walkable floor", pos)
    item = host.bridge.call("spawn", path="Data/Items/flint_knife.xml",
                            pos=[point[0],point[1]+.12,point[2]])["object_id"]
    wait(lambda: _probe(host, f"weapon_slots[primary_weapon_slot]=={item}", scout) == "true",
         "bot independently equips the floor weapon from beyond the old 10 m search", 32)
    assert _probe(host,"phase==fighting && launched==1","level","level_specific") == "true"
    # The next fixture separates a received observation from the wing's own vision.
    for other in (scout,wing):
        _code(host, "this_mo.static_char=false;invincible=true;next_vision_check_time=time+120;"
                    "pvp_assignment=12;", other)
    pos = next(c["pos"] for c in host.bridge.state() if c["id"] == scout)
    hidden = host.bridge.call("spawn", path="Data/Objects/IGF_Characters/IGF_GuardActor.xml",
                              pos=[pos[0],pos[1]-6,pos[2]], teams="buried_guard_fixture")["object_id"]
    # Exercise the actual message used by authored make_all_aware. The floor
    # hides a living guard comfortably inside the normal engagement radius.
    _code(host, "ResetPvPSight();next_vision_check_time=0;this_mo.ReceiveScriptMessage(\"set_omniscient true\");", scout)
    _code(host, 'this_mo.ReceiveScriptMessage("set_omniscient true");', guard_actor)
    wait(lambda: _probe(host,"pvp_sight_time > 0",scout) == "true", "scout performs normal vision scan")
    assert _probe(host, f'distance(this_mo.position,ReadCharacterID({hidden}).position) < 28 && '
                        f'!situation.KnowsAbout({hidden}) && pvp_seen_ids.find({hidden})<0 && pvp_focus!={hidden}', scout) == "true"
    assert _probe(host, f'omniscient && situation.KnowsAbout({hidden})', guard_actor) == "true"
    _code(host, 'array<int> empty;SelectPvPFocus(empty);',wing)
    assert _probe(host,f'pvp_focus!={hidden}',wing) == "true"
    _code(host, f'ReadObjectFromID({hidden}).SetEnabled(false);', "level")
    _code(host,"next_vision_check_time=time+120;",scout)
    enemy = host.bridge.call("spawn", path="Data/Objects/IGF_Characters/IGF_GuardActor.xml",
                             pos=[pos[0]+3,pos[1],pos[2]], teams="unaffiliated_regression_enemy")["object_id"]
    _code(host,"always_unaware=true;listening=false;combat_allowed=false;invincible=true;",enemy)
    assert _probe(host, "lobby_pvp_ai", enemy) == "false"
    def seen(who, ids):
        _code(host, 'array<int> visible={'+','.join(str(x) for x in ids)+'}; SelectPvPFocus(visible);', who)
    # The wing has no firsthand sight or bot report. A silent human looking
    # down an open sightline should be enough to give the wing a target.
    humans = [row["avatar_id"] for row in _rows(host) if not row["bot"]]
    for human in humans:
        other = next(body for body in humans if body != human)
        _code(host, f'MovementObject@ player=ReadCharacterID({human});'
                    f'MovementObject@ other=ReadCharacterID({other});'
                    f'MovementObject@ target=ReadCharacterID({enemy});'
                    'vec3 old_player=player.position, old_other=other.position, old_target=target.position;'
                    'other.position.y-=100;player.position=this_mo.position+vec3(0,2,0);'
                    'target.position=player.position+player.GetViewFacing()*6;'
                    'pvp_focus=-1;array<int> empty;SelectPvPFocus(empty);'
                    'player.position=old_player;other.position=old_other;target.position=old_target;', wing)
        assert _probe(host,"pvp_focus",wing) == str(enemy), human
        assert _probe(host,"pvp_seen_count",wing) == "0"
    seen(scout,[enemy])
    seen(wing,[])
    assert _probe(host, "pvp_seen_count",wing) == "0"
    assert _probe(host, "chase_target_id",wing) == str(enemy)
    # A nearby enemy can pull a bot off a distant unrelated fight, but the
    # same two enemies are ranked differently when the ally is in its squad.
    alt = host.bridge.call("spawn", path="Data/Objects/IGF_Characters/IGF_GuardActor.xml",
                           pos=pos, teams="unaffiliated_regression_enemy")["object_id"]
    _code(host,"always_unaware=true;listening=false;combat_allowed=false;invincible=true;",alt)
    for order, expected in ((12,enemy),(99,alt)):
        _code(host, f'ReadCharacterID({scout}).SetIntVar("pvp_assignment",{order});'
              f'ReadCharacterID({enemy}).position=this_mo.position+vec3(8,0,0);'
              f'ReadCharacterID({alt}).position=this_mo.position+vec3(2,0,0);'
              f'ReadCharacterID({scout}).Execute("array<int> seen={{{enemy}}};SelectPvPFocus(seen);");'
              f'pvp_focus=-1;array<int> visible={{{alt}}};SelectPvPFocus(visible);', wing)
        assert _probe(host,"pvp_focus",wing) == str(expected), (order, expected)
    seen(scout,[])
    _code(host,"pvp_focus_time=time-4;",wing)
    # Remove independent human observations for this expiry check.
    _code(host, "".join(f'vec3 pos{i}=ReadCharacterID({body}).position;'
                        f'ReadCharacterID({body}).position.y-=100;' for i,body in enumerate(humans))
          + 'array<int> empty;SelectPvPFocus(empty);'
          + "".join(f'ReadCharacterID({body}).position=pos{i};' for i,body in enumerate(humans)), wing)
    assert _probe(host,"pvp_focus",wing) == "-1", "relayed reports cannot keep themselves alive"
    _code(host,"pvp_leash_radius=2;pvp_leash_x=this_mo.position.x+60;",wing)
    seen(wing,[enemy])
    assert _probe(host,"pvp_focus",wing) == "-1"
    _code(host,"pvp_leash_radius=0;pvp_engage_radius=2;",wing)
    seen(wing,[enemy])
    assert _probe(host, f'pvp_focus!={enemy} && (pvp_focus<0 || PvPEnemy(pvp_focus))',wing) == "true"
    assert _probe(host,"LobbyAddBot()","level") == "true"
    newcomer = wait(lambda: next((s for s in _rows(host) if s["bot"] and s["id"] not in bots and
                                  s["avatar_id"] >= 0), None), "midgame bot assigned")
    assert _probe(host,"lobby_pvp_ai",newcomer["avatar_id"]) == "false"
    assert _probe(host,"SessionSave(2)","level") == "true"
    card = Path(host.writedir,"Data/SessionSaves/slot2.json")
    wait(card.exists,"saved AI choices")
    slots = json.loads(card.read_text())["slots"]
    assert slots["ai_style"] == 2
    assert {r["id"]: r.get("bot_ai",0) for r in slots["slots"] if r["kind"]=="bot"} == {observer:1, receiver:3, guard:0, newcomer["id"]:0}
    assert _probe(host,"SessionLoad(2)","level") == "true"
    wait(lambda: all(p.bridge.status()["online"]["lobby_waiting"] and not p.bridge.status()["level_loaded"]
                     for p in (host,guest)), "reopen saved lobby")
    wait(lambda: all(styles(p)=="2|true|true|false" for p in (host,guest)), "restore independent AI choices")
    for peer in (host,guest):
        assert not script_errors(peer), script_errors(peer)
    return {"passed":True, "metrics":{"peers":2,"styles_saved":3,"floor_weapon":item}}
