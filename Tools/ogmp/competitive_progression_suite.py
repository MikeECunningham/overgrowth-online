"""Competitive shop timing, host team settings, and thrown stat purchases on real avatars."""
import math

from .mode_settings_suite import ARENA_MAP, RENDER_KEYS, _code, _probe
from .newcampaign_local_suite import _ready, _rows
from .scenarios import script_errors


def competitive_progression(ctx):
    host = ctx.instance("competitive_progression", keys={**RENDER_KEYS, "mp_port": "29465"})
    _code(host, 'LobbyBeginHost(true);LobbyAddLocalPlayer();')
    ctf = f'LobbySetSelection("ctf","","{ARENA_MAP}",false)'
    assert _probe(host, ctf) == "true"
    assert _probe(host, 'LobbySetModeSetting("og-online-ctf.asymmetric",1)') == "true"
    role = '"og-online-ctf.role"'
    assert _probe(host, f'LobbyGetTeamSetting({role},1)==0 && LobbyGetTeamSetting({role},2)==1') == "true"
    assert _probe(host, f'LobbySetTeamSetting({role},2,2) && LobbyGetTeamSetting({role},2)==2') == "true"
    assert _probe(host, f'LobbySetTeamSetting({role},0,0) || LobbySetTeamSetting({role},1,3)') == "false"
    _code(host, f'LobbySetSelection("deathmatch","","{ARENA_MAP}",false);'
          'LobbySetModeSetting("progression",1);LobbySetModeSetting("progression_gain_damage",1);'
          'LobbySetModeSetting("progression_shop_death",1);LobbyStart();')
    _ready(host, ARENA_MAP)
    def wait(check, label):
        return host.bridge.wait(check, 40, step=.12, what=label)

    wait(lambda: _probe(host, "CompetitiveRoundLive()", "level") == "true", "competitive fighters deployed")
    hero, target = sorted(_rows(host), key=lambda row: not row["host"])
    avatar, victim, player = hero["avatar_id"], target["avatar_id"], hero["id"]

    def view():
        return host.bridge.call("progression", actor=player)["view"]

    assert not view()["shop_open"]
    _code(host, f'invincible=false;ko_shield=0;TakeBloodDamage(10,{avatar});', victim)
    wait(lambda: view()["shop_open"], "death opens the configured shop")
    assert view()["held"] >= 32, view()
    def horizontal_speed():
        _code(host, 'float travel_time;vec3 v=CalcLaunchVel(vec3(0),vec3(10,0,0),1,vec3(0),vec3(0),travel_time);'
                    'ReadObjectFromID(this_mo.GetID()).GetScriptParams().SetFloat("test_launch_speed",v.x-this_mo.velocity.x);', avatar)
        return float(_probe(host, 'ReadObjectFromID(this_mo.GetID()).GetScriptParams().GetFloat("test_launch_speed")', avatar))

    base = horizontal_speed()
    assert math.isclose(base, 20.0, abs_tol=1e-4)
    for key in ("throw_distance", "throw_speed"):
        assert host.bridge.call("progression", actor=player, action="buy", key=key)["submitted"]
    wait(lambda: _probe(host, "progression_throw_distance==1 && progression_throw_speed==1", avatar) == "true",
         "throw upgrades reach the simulating avatar")
    assert math.isclose(float(_probe(host, "ThrowRangeFactor()", avatar)), 1.035, abs_tol=.00001)
    assert math.isclose(float(_probe(host, "ThrowLaunchFactor()", avatar)), 1.035 ** .5 * 1.025, abs_tol=.00001)
    assert math.isclose(horizontal_speed() / base, 1.035 ** .5 * 1.025, abs_tol=1e-5)
    assert math.isclose(view()["stats"]["throw_speed"], 1.025, abs_tol=1e-5)
    # Existing loadout nibbles remain compatible. A director can buy just the
    # two throwing skills, and the cost and caps hold on saved wave loadouts.
    plan = int(_probe(host, "Online_BuyEnemyUpgrades(20, (1<<5)|(1<<6), 17)", "level"))
    assert plan == (6 << 20) + (6 << 24)
    assert _probe(host, f"Online_EnemyUpgradeCost({plan})", "level") == "12"
    assert host.bridge.call("progression", actor=player, action="force_finish")["submitted"]
    wait(lambda: not view()["shop_open"], "shop closes")
    wait(lambda: _probe(host, "knocked_out", victim) == "0", "defeated player respawns after shopping")
    assert not script_errors(host), script_errors(host)
    return {"passed": True, "metrics": {"range": 1.035, "speed": 1.025}, "notes": []}


def competitive_scaling(ctx):
    import json
    from pathlib import Path
    from .mode_settings_suite import SANDBOX_MAP

    host = ctx.instance("competitive_scaling", keys={**RENDER_KEYS, "mp_port": "29466",
        "difficulty_scaling": "true", "campaign_mp_scaling": "true", "campaign_ai_scaling": "false",
        "campaign_armor_scaling": "false", "campaign_weapon_scaling": "false"})
    _code(host, 'LobbyBeginHost(true);LobbyAddBot();LobbyAddBot();LobbySetAllowLatecomers(true);')

    def wait(check, label):
        return host.bridge.wait(check, 40, step=.15, what=label)

    def probe(expression, actor="level"):
        return _probe(host, expression, actor)

    def budget(actor):
        # These four enabled options each cost one point per rank.
        modifiers = probe('""+campaign_vitality_mult+"|"+campaign_damage_mult+"|"+'
                          'scaling_throw_distance+"|"+scaling_throw_speed', actor)
        return sum(round((float(v)-1) / step) for v, step in zip(modifiers.split("|"), (.22, .025, .03, .02)))

    def stamped(actor):
        return probe('ReadObjectFromID(this_mo.GetID()).GetScriptParams().HasParam("Competitive Spawn Pressure")', actor) == "true"

    def pressure():
        return float(probe("Online_ChallengePressure()"))

    metrics = {}
    for mode in ("deathmatch", "ctf"):
        on_death = mode == "deathmatch"
        _code(host, f'LobbySetSelection("{mode}","","{SANDBOX_MAP}",false);'
              f'LobbySetModeSetting("og-online-{mode}.rounds",1);LobbySetModeSetting("og-online-{mode}.limit",0);'
              f'LobbySetModeSetting("og-online-scaling.competitive_death",{int(on_death)});'
              f'LobbySetModeSetting("og-online-scaling.competitive_round",{int(not on_death)});'
              'LobbySetModeSetting("challenge_time",0);LobbySetModeSetting("challenge_performance",0);'
              'LobbySetModeSetting("challenge_round",4);LobbySetModeSetting("progression",0);')
        if on_death:
            _code(host, 'LobbySetModeSetting("og-online-deathmatch.ffa",1);')
        _code(host, 'LobbyStart();')
        _ready(host, SANDBOX_MAP)
        wait(lambda: probe("CompetitiveRoundLive()") == "true", "round deployed")
        seats = _rows(host)
        attacker = next(s["avatar_id"] for s in seats if s["host"])
        target, other = [s for s in seats if s["bot"]]
        victim, witness = target["avatar_id"], other["avatar_id"]
        _code(host, 'for(int i=0;i<GetNumCharacters();++i){MovementObject@ c=ReadCharacter(i);'
                    'c.static_char=true;c.Execute("always_unaware=true;combat_allowed=false;");}', "level")
        wait(lambda: budget(victim) > 0 and budget(witness) > 0, "party budget assigned")
        original = (budget(victim), budget(witness))
        assert not stamped(victim) and not stamped(witness)
        # Add an actual local participant in play, then earn completion pressure
        # through the mod API without spending several minutes on the clock.
        assert probe("LobbyAddLocalPlayer()") == "true"
        wait(lambda: len(_rows(host)) == len(seats) + 1, "late local seat filled")
        _code(host, 'for(int i=0;i<5;++i)Online_ChallengeCompletion("scaling_fixture_"+i);', "level")
        live_pressure = pressure()
        assert live_pressure > .5 and (budget(victim), budget(witness)) == original, (mode, live_pressure, original)

        def defeat(number):
            _code(host, f'invincible=false;ko_shield=0;TakeBloodDamage(10,{attacker});', victim)
            wait(lambda: any(r[0] == target["id"] and r[2] == number
                             for r in host.bridge.status()["match_score"].get("rows", [])), "defeat recorded")

        defeat(1)
        wait(lambda: probe("knocked_out", victim) == "0", "victim respawns")
        if on_death:
            wait(lambda: stamped(victim) and budget(victim) > original[0], "only respawning bot adopts new budget")
            counts = probe('""+ReadObjectFromID(this_mo.GetID()).GetScriptParams().GetInt("Competitive Spawn Humans")+"|"+'
                           'ReadObjectFromID(this_mo.GetID()).GetScriptParams().GetInt("Competitive Spawn Bots")+"|"+'
                           'ReadObjectFromID(this_mo.GetID()).GetScriptParams().GetFloat("Competitive Spawn Pressure")', victim)
            humans, bots, captured = map(float, counts.split("|"))
            assert (humans, bots) == (len(seats)-1, 2) and math.isclose(captured, live_pressure, abs_tol=1e-5), counts
            assert probe("SessionSave(2)") == "true"
            card = Path(host.writedir, "Data/SessionSaves/slot2.json")
            wait(card.exists, "competitive scaling card saved")
            saved = json.loads(card.read_text())["world"]["actors"]
            scope = saved[f'seat{target["id"]}']["spawn_scaling"]
            assert (scope["humans"], scope["bots"]) == (humans, bots)
            assert math.isclose(scope["pressure"], captured, abs_tol=1e-5)
            assert "spawn_scaling" not in saved[f'seat{other["id"]}']
        else:
            assert not stamped(victim) and budget(victim) == original[0]
        assert not stamped(witness) and budget(witness) == original[1], "a surviving bot changed midround"
        after_death = (budget(victim), budget(witness))

        if on_death:
            for n in range(2, 6):
                defeat(n)
                if n < 5:
                    wait(lambda: probe("knocked_out", victim) == "0", "next life")
        else:
            _code(host, 'CreditCTFCapture(1,-1);', "level")
        wait(lambda: probe("CompetitiveRound()==2 && CompetitiveRoundLive()") == "true", "next round started")
        if on_death:
            assert stamped(victim) and not stamped(witness)
            assert (budget(victim), budget(witness)) == after_death
            assert math.isclose(pressure(), live_pressure, abs_tol=1e-5), "disabled round scaling added pressure"
        else:
            wait(lambda: budget(victim) > original[0] and budget(witness) > original[1], "round resamples both fighters")
            assert math.isclose(pressure(), live_pressure + .16, abs_tol=1e-5), (mode, live_pressure, pressure())
        metrics[mode] = {"initial": original, "after_respawn": after_death, "after_round": (budget(victim), budget(witness))}
        _code(host, 'LobbyEndGame();', "level")
        wait(lambda: host.bridge.status()["online"]["lobby_waiting"] and not host.bridge.status()["level_loaded"], "host back in lobby")
    assert not script_errors(host), script_errors(host)
    return {"passed": True, "metrics": metrics}


def competitive_throw_sync(ctx):
    from .mode_settings_suite import SANDBOX_MAP

    host = ctx.instance("throw_sync_host", keys={**RENDER_KEYS, "mp_port": "29467", "difficulty_scaling": "true",
        "campaign_mp_scaling": "false", "campaign_ai_scaling": "false", "campaign_armor_scaling": "false",
        "campaign_weapon_scaling": "false"})
    guest = ctx.instance("throw_sync_guest", keys={**RENDER_KEYS, "mp_port": "29468"})
    _code(host, 'LobbyBeginHost();for(int i=0;i<4;++i)LobbyAddBot();LobbySetAllowLatecomers(true);')
    guest.bridge.call("connect", ip="127.0.0.1:29467")
    def wait(check, label):
        return host.bridge.wait(check, 45, step=.15, what=label)
    wait(lambda: len(_rows(host)) == 6, "guest joins four bots and host")
    _code(host, f'LobbySetSelection("deathmatch","","{SANDBOX_MAP}",false);'
                'LobbySetModeSetting("challenge_time",0);LobbySetModeSetting("challenge_round",2);'
                'LobbySetModeSetting("challenge_performance",0);LobbySetModeSetting("og-online-scaling.competitive_death",1);'
                'LobbySetModeSetting("progression",0);LobbyStart();')
    for peer in (host, guest):
        _ready(peer, SANDBOX_MAP)
    wait(lambda: _probe(host, "CompetitiveRoundLive()", "level") == "true", "bots deployed")
    seats = _rows(host)
    attacker = next(s["avatar_id"] for s in seats if s["host"])
    targets = sorted((s for s in seats if s["bot"]), key=lambda s: s["id"])[-2:]
    _code(host, 'for(int i=0;i<GetNumCharacters();++i){MovementObject@ c=ReadCharacter(i);'
                'c.static_char=true;c.Execute("always_unaware=true;combat_allowed=false;");}', "level")

    def factors(peer, seat_id):
        actor = next(s["avatar_id"] for s in _rows(peer) if s["id"] == seat_id)
        result = _probe(peer, '""+scaling_throw_distance+"|"+scaling_throw_speed+"|"+'
                        'campaign_vitality_mult+"|"+campaign_damage_mult', actor)
        return tuple(map(float, result.split("|")))

    neutral = (1., 1., 1., 1.)
    assert all(factors(p, s["id"]) == neutral for p in (host, guest) for s in targets)
    # The first credit for slot orders four and five buys only range and speed
    # respectively. A cache keyed solely on the melee factors would miss both.
    _code(host, 'Online_ChallengeCompletion("competitive_throw_sync");', "level")
    for s in targets:
        _code(host, f'invincible=false;ko_shield=0;TakeBloodDamage(10,{attacker});', s["avatar_id"])
    expected = ((1.03, 1., 1., 1.), (1., 1.02, 1., 1.))
    for peer in (host, guest):
        wait(lambda: tuple(factors(peer, s["id"]) for s in targets) == expected, f"throw-only changes reach {peer.name}")
    late = ctx.instance("throw_sync_late", keys={**RENDER_KEYS, "mp_port": "29469"})
    late.bridge.call("connect", ip="127.0.0.1:29467")
    _ready(late, SANDBOX_MAP)
    wait(lambda: tuple(factors(late, s["id"]) for s in targets) == expected, "late guest receives persistent ranks")
    for p in (host, guest, late):
        assert not script_errors(p), script_errors(p)
    return {"passed": True, "metrics": {"peers": 3, "throw_only_updates": 2}}
