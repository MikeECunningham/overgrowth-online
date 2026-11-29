"""Exercise deathmatch attribution, respawns and the end-of-match sequence on two peers."""
from .mode_settings_suite import ARENA_MAP, RENDER_KEYS, SANDBOX_MAP, _code, _probe
from .newcampaign_local_suite import _ready, _rows
from .scenarios import script_errors


def deathmatch(ctx):
    host = ctx.instance("dm_host", keys={**RENDER_KEYS, "mp_port": "28191"})
    guest = ctx.instance("dm_guest", keys={**RENDER_KEYS, "mp_port": "28192"})
    peers = (host, guest)

    def wait(predicate, what):
        return host.bridge.wait(predicate, 40, step=.12, what=what)

    def score(peer):
        return peer.bridge.status()["match_score"]

    def row(peer, seat):
        return next((r for r in score(peer).get("rows", []) if r[0] == seat), [seat, 0, 0, 0])

    assert _probe(host, 'ModSessionFeature("deathmatch")') == "true"
    _code(host, 'ProfileEdit("create","Captain","","");LobbyBeginHost();')
    guest.bridge.call("connect", ip="127.0.0.1:28191")
    wait(lambda: len(_rows(host)) == 2, "guest joins")
    leader = next(p for p in _rows(host) if p["host"])
    visitor = next(p for p in _rows(host) if not p["host"])
    assert leader["name"] == "Captain", leader

    for mode in ("deathmatch", "team_deathmatch"):
        level = ARENA_MAP if mode == "deathmatch" else SANDBOX_MAP
        _code(host, f'LobbySetSelection("deathmatch","","{level}",false);')
        if mode == "deathmatch":
            assert _probe(host, 'LobbyGetModeSetting("og-online-deathmatch.limit")') == "2"
        _code(host, f'LobbySetModeSetting("og-online-deathmatch.ffa",{int(mode == "deathmatch")});')
        if mode == "team_deathmatch":
            _code(host, 'LobbyAddLocalPlayer();LobbySetModeSetting("og-online-deathmatch.lives",0);')
            helper = next(p for p in _rows(host) if p["id"] not in (visitor["id"], leader["id"]))
        _code(host, 'LobbySetModeSetting("og-online-deathmatch.limit",0);')
        if mode == "deathmatch":
            _code(host, 'LobbySetModeSetting("og-online-deathmatch.lives",2);')
        _code(host, "LobbyStart();")
        for peer in peers:
            _ready(peer, level)
        attacker = next(p["avatar_id"] for p in _rows(guest) if p["host"])
        victim = next(p["avatar_id"] for p in _rows(guest) if p["id"] == visitor["id"])
        wait(lambda: _probe(guest, f'!this_mo.OnSameTeam(ReadCharacterID({attacker}))', victim) == "true",
             "teams separate opposing fighters")
        if mode == "team_deathmatch":
            def actual_teams(peer):
                chars = {p["id"]: p["teams"] for p in peer.bridge.state()}
                return [chars.get(next(p["avatar_id"] for p in _rows(peer) if p["id"] == seat["id"]))
                        for seat in (leader, visitor, helper)]
            for peer in peers:
                wait(lambda: actual_teams(peer) == ["lobby_team_1", "lobby_team_2", "lobby_team_1"],
                     f"automatic teams for {peer.name}, currently {actual_teams(peer)}")
        host.bridge.call("key", key="Tab", down=True)
        wait(lambda: any(w["name"] == "Scoreboard" for w in host.bridge.call("ui_state")["windows"]), "Tab scoreboard")
        ctx.shot(host, mode + "_scores")
        host.bridge.call("key", key="Tab", down=False)

        rounds = 2 if mode == "deathmatch" else 5
        for n in range(1, rounds + 1):
            wait(lambda: _probe(guest, "knocked_out", victim) == "0", "guest respawns")
            if mode == "deathmatch" and n == 1:
                # Heal the prior attack completely, then die to the environment.
                damage = (f'TakeBloodDamage(.2f,{attacker});RecoverHealth();'
                          f'TakeBloodDamage(.1f,{attacker});score_wounds[0].when=the_time-11;TakeBloodDamage(10);')
            else:
                damage = f'TakeBloodDamage(10,{attacker});'
            if mode == "team_deathmatch":
                support = next(p["avatar_id"] for p in _rows(guest) if p["id"] == helper["id"])
                # Oldest flesh injury is fully removed on the first defeat.
                # A later bone injury survives the same flesh-only healing.
                prefix = f"TakeBloodDamage(.1f,{support});blood_health=1;" if n == 1 else f"TakeDamage(.1f,{support});"
                damage = prefix + damage
            _code(guest, 'invincible=false;ko_shield=0;' + damage, victim)
            try:
                wait(lambda: all(row(p, visitor["id"])[2] == n for p in peers), "replicated defeat")
            except Exception as exc:
                raise AssertionError((mode, n, [score(p) for p in peers],
                                      [p.bridge.status()["online"]["lobby_waiting"] for p in peers])) from exc
            expected = n - (1 if mode == "deathmatch" else 0)
            assert all(row(p, leader["id"])[1] == expected for p in peers)
            if mode == "deathmatch" and n == 1:
                assert all(row(p, leader["id"])[3] == 1 for p in peers)
                assert all("environment" in score(p)["feed"][-1][1] for p in peers)
            if mode == "team_deathmatch":
                assert all(row(p, helper["id"])[3] == n-1 for p in peers), (n, [score(p) for p in peers], [actual_teams(p) for p in peers])
        winner = "Captain" if mode == "deathmatch" else "Team 1"
        wait(lambda: all(score(p).get("winner") == winner for p in peers), "win announcement")
        wait(lambda: all(p.bridge.status()["open_menu_players"] for p in peers), "results lock inputs")
        wait(lambda: all(p.bridge.status()["online"]["lobby_waiting"] for p in peers), "both return to lobby")
    # Hold perception during the patrol probe so an immediate sighting doesn't
    # replace the search with combat. Drive movement through normal AI updates.
    _code(host, f'LobbySetSelection("deathmatch","","{ARENA_MAP}",false);LobbyAddBot();LobbyStart();')
    _ready(host, ARENA_MAP)
    def roaming_bot():
        return next((p["avatar_id"] for p in _rows(host) if p["bot"] and p["avatar_id"] >= 0), None)
    wait(roaming_bot, "bot assigned to an avatar")
    bot = roaming_bot()
    _code(host, 'always_unaware=true;SetGoal(_patrol);', bot)
    wait(lambda: _probe(host, "deathmatch_roamer && !lobby_escort_bot && has_roam_target", bot) == "true",
         "bot selects a reachable patrol destination")
    wait(lambda: _probe(host, "goal==_patrol && length(this_mo.velocity)>2.5f", bot) == "true",
         "bot runs while patrolling")
    for peer in peers:
        assert not script_errors(peer), script_errors(peer)
    return {"passed": True, "metrics": {"modes": 2, "peers": 2, "defeats": 7}}
