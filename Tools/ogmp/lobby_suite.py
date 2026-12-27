"""Lobbies, "the camp" (docs_lobby_plan.md): the whole loop of phase 1.

lobby_flow: host opens a camp (Abandoned Grove), a guest joins: both in the camp
(camp/camp_level.as runs), the level's NPCs gone, both by the fire; both ready,
the host starts: a countdown, then everyone in the arena (online_arena.as);
the host takes everyone back to the camp (ready cleared); a story chapter next,
a second guest joins during it (late join: it knows the lobby), back to the camp
again. Screenshots of the board. No script errors on any machine.
"""

import json
import math
import os
import time

from .instance import log_errors
from .scenarios import wait_loaded, join

CAMP = "Data/Levels/OvergrowthOnline/camp_lake.xml"
ARENA_CARD = {"mode": "arena", "campaign": "com-wolfire-arena", "level": "Data/Levels/arenas/waterfall_arena.xml",
              "level_id": "", "title": "Arena: Waterfall Cave", "thumb": "UI/mainmenu/images/waterfall_arena.png",
              "bots": 0, "random": False}
STORY_CARD = ('{"mode":"story","campaign":"com-wolfire-lugaru-campaign","level":"Data/Levels/LugaruStory/Village.xml",'
              '"level_id":"village","title":"Lugaru Story: Village","thumb":"Textures/LugaruMenu/smallest_Village.jpg",'
              '"bots":0,"random":false}')


def _lobby(inst, **kw):
    return inst.bridge.call("lobby", **kw)


def _level(inst):
    return inst.bridge.status().get("level", "")


def _wait(pred, timeout, step=0.3):
    end = time.time() + timeout
    while time.time() < end:
        try:
            if pred():
                return True
        except Exception:
            pass
        time.sleep(step)
    return False


def _fire(snapshot):
    parts = snapshot.get("site", {}).get("fire", "").split()
    return [float(p) for p in parts] if len(parts) == 3 else None


def _chars(inst):
    return inst.bridge.state()


def lobby_flow(ctx):
    m, fails = {}, []
    host = ctx.instance("host", width=1280, height=720)
    _lobby(host, op="open", camp=CAMP, card=ARENA_CARD)
    wait_loaded(host)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what="host's session")
    client = ctx.instance("client1", width=1280, height=720)
    join(ctx, host, client)

    # Both in the camp, the camp script running
    if not _wait(lambda: _lobby(host)["in_camp"] and _lobby(client)["in_camp"], 20):
        fails.append(f"not both in the camp: host {_lobby(host)['in_camp']}, client {_lobby(client)['in_camp']}")
    for inst in (host, client):
        if "-> camp/camp_level.as" not in inst.log():
            fails.append(f"{inst.name}: the camp script didn't run")

    # NPCs gone, the fire laid, both near it
    time.sleep(7.0)
    snap = _lobby(host)["snapshot"]
    fire = _fire(snap)
    m["fire"] = fire
    m["roster"] = [(r["name"], r["ready"]) for r in snap.get("roster", [])]
    if len(snap.get("roster", [])) != 2:
        fails.append(f"roster has {len(snap.get('roster', []))}, wanted 2")
    for inst in (host, client):
        chars = _chars(inst)
        m[f"{inst.name}_characters"] = len(chars)
        if len(chars) != 2:
            fails.append(f"{inst.name}: {len(chars)} characters in the camp, wanted 2 (NPCs left?)")
        if fire:
            far = [round(math.dist([c["pos"][0], c["pos"][2]], [fire[0], fire[2]]), 1) for c in chars]
            m[f"{inst.name}_from_fire_m"] = far
            if any(d > 4.5 for d in far):
                fails.append(f"{inst.name}: someone {max(far)} m from the fire")
        else:
            fails.append("no fire in the lobby's site")
    ctx.shot(host, "camp_board_host")
    ctx.shot(client, "camp_board_client")

    # Ready, start: the countdown, then the arena for both
    _lobby(client, op="request", kind="ready", value="1")
    _lobby(host, op="request", kind="ready", value="1")
    if not _wait(lambda: all(r["ready"] for r in _lobby(client)["snapshot"]["roster"]), 5):
        fails.append("ready didn't reach the guest's snapshot")
    started = _lobby(host, op="start")
    m["start"] = started.get("started"), started.get("why")
    if not _wait(lambda: _lobby(client)["state"] == "countdown", 4):
        fails.append("no countdown on the guest")
    else:
        time.sleep(2.2)
        left = client.bridge.call("exec", target="level", code="")  # (a frame)
        m["guest_countdown_after_2s"] = _lobby(client).get("snapshot", {}).get("countdown_ms")
        ctx.shot(client, "countdown_client")
    arena_in = _wait(lambda: "waterfall" in _level(host).lower() and "waterfall" in _level(client).lower(), 60)
    if not arena_in:
        fails.append(f"not both in the arena: host {_level(host)!r}, client {_level(client)!r}")
    else:
        _wait(lambda: host.bridge.call("start_session")["started"], 30)
        time.sleep(3.0)
        if _lobby(client)["state"] != "playing":
            fails.append(f"guest's lobby state {_lobby(client)['state']!r} on the expedition")
        if "online_arena.as" not in host.log():
            fails.append("the arena's online script didn't run")

    # Back to the camp: ready cleared
    _lobby(host, op="back")
    if not _wait(lambda: _lobby(host)["in_camp"] and _lobby(client)["in_camp"] and
                 os.path.basename(CAMP).lower() in _level(client).lower(), 60):
        fails.append("not both back in the camp")
    _wait(lambda: host.bridge.call("start_session")["started"], 30)
    time.sleep(2.0)
    snap = _lobby(client)["snapshot"]
    if any(r["ready"] for r in snap.get("roster", [])):
        fails.append("ready not cleared on the way back")

    # A story chapter; a second guest joins during it
    escaped = STORY_CARD.replace('"', '\\"')
    host.bridge.call("exec", target="level", code=f'Online_LobbySetCard("{escaped}");')
    # Delivery follows the first simulation tick in the new camp. Shader
    # compilation on a fresh profile can take longer than a second.
    if not _wait(lambda: "Lugaru" in _lobby(client)["snapshot"].get("card", {}).get("title", ""), 20):
        fails.append(f"the story card didn't reach the guest: {_lobby(client)['snapshot'].get('card')}")
    refused = _lobby(host, op="start", force=True)  # (nobody else ready: refused)
    m["force_alone_refused"] = (not refused.get("started"), refused.get("why"))
    _lobby(client, op="request", kind="ready", value="1")
    _wait(lambda: any(r["ready"] for r in _lobby(host)["snapshot"]["roster"]), 5)
    forced = _lobby(host, op="start", force=True)  # (the guest ready, the host not: forced)
    m["force_start"] = (forced.get("started"), forced.get("why"))
    if not forced.get("started"):
        fails.append(f"force start refused: {forced.get('why')}")
    if not _wait(lambda: "village" in _level(host).lower() and "village" in _level(client).lower(), 90):
        fails.append(f"not both in the story chapter: host {_level(host)!r}, client {_level(client)!r}")
    _wait(lambda: host.bridge.call("start_session")["started"], 30)
    late = ctx.instance("client2", width=1280, height=720)
    join(ctx, host, late)
    if not _wait(lambda: _lobby(late)["state"] == "playing" and not _lobby(late)["in_camp"], 10):
        fails.append(f"late joiner: state {_lobby(late)['state']!r}, in camp {_lobby(late)['in_camp']}")
    _lobby(host, op="back")
    if not _wait(lambda: all(_lobby(i)["in_camp"] for i in (host, client, late)), 90):
        fails.append("not all three back in the camp")
    _wait(lambda: host.bridge.call("start_session")["started"], 30)
    time.sleep(6.0)
    m["roster_end"] = [r["name"] for r in _lobby(late)["snapshot"].get("roster", [])]
    if len(m["roster_end"]) != 3:
        fails.append(f"roster after the second return: {m['roster_end']}")
    ctx.shot(late, "camp_board_late")

    for inst in (host, client, late):
        errs = [k for k, _ in log_errors(inst.log()) if "ERR:" in k or "[e][as]" in k]
        errs = [e for e in errs if "campaign_common" not in e]
        if errs:
            fails.append(f"{inst.name} script errors: {errs[:3]}")
    return {"passed": not fails, "metrics": m, "notes": fails}


def _camp(ctx, card, width=1280):
    host = ctx.instance("host", width=width, height=width * 9 // 16)
    _lobby(host, op="open", camp=CAMP, card=card)
    wait_loaded(host)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what="camp")
    return host


def _snap(inst):
    return _lobby(inst)["snapshot"]


def _request(inst, kind, value="1"):
    _lobby(inst, op="request", kind=kind, value=str(value))


def _launch(host, *guests):
    for inst in (host, *guests):
        _request(inst, "ready")
    assert _wait(lambda: all(r["ready"] for r in _snap(host)["roster"] if not r.get("spectator")), 8)
    assert _lobby(host, op="start")["started"]
    level = os.path.basename(_snap(host)["card"]["level"]).lower()
    for inst in (host, *guests):
        inst.bridge.wait(lambda: level in _level(inst).lower(), 90, what=level)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what="expedition")


def lobby_latejoin(ctx):
    host = _camp(ctx, ARENA_CARD)
    first = ctx.instance("client1")
    join(ctx, host, first)
    assert _wait(lambda: _lobby(first)["in_camp"] and len(_snap(first)["roster"]) == 2, 15)
    _launch(host, first)
    late = ctx.instance("client2")
    join(ctx, host, late)
    assert _wait(lambda: _snap(late)["state"] == "playing" and len(_snap(late)["roster"]) == 3, 20)
    assert _snap(late)["card"]["level"] == ARENA_CARD["level"] and "waterfall" in _level(late).lower()
    _lobby(host, op="back")
    assert _wait(lambda: all(_lobby(i)["in_camp"] and _snap(i)["state"] == "results"
                             for i in (host, first, late)), 90)
    return {"passed": True, "metrics": {"players": 3}, "notes": []}


def _exec(inst, code):
    return inst.bridge.call("exec", target="level_specific", code=code)


def _card(inst, card):
    _exec(inst, f'Online_LobbySetCard({json.dumps(json.dumps(card))});')
    assert _wait(lambda: all(_snap(inst)["card"][k] == v for k, v in card.items()), 6), _snap(inst)


def _panel(ctx, inst, name, tag):
    _exec(inst, f'picker = "{name}"; ui_dirty = true;')
    time.sleep(0.7)
    ctx.shot(inst, tag)


def lobby_arena_teams(ctx):
    card = dict(ARENA_CARD, teams=2, bots=4, skill=2, weapons="none", shields=0, match="rounds", limit=3)
    host = _camp(ctx, card)
    guest = ctx.instance("client1")
    join(ctx, host, guest)
    assert _wait(lambda: len(_snap(guest)["roster"]) == 2, 10)
    _request(guest, "team", 1)
    assert _wait(lambda: all(m["team"] == 1 for m in _snap(host)["roster"]), 5)
    _request(guest, "team", 4)
    _card(host, dict(card, locked=True))
    _request(guest, "team", 2)
    time.sleep(1)
    assert all(m["team"] == 1 for m in _snap(host)["roster"])
    _request(host, "shuffle")
    assert _wait(lambda: {m["team"] for m in _snap(guest)["roster"]} == {1, 2}, 6)
    _launch(host, guest)
    assert _wait(lambda: len(_chars(host)) == 4, 20)
    _exec(host, 'Log(info, "TEST sides " + Side(roster[0]) + Side(roster[1]) + Side(roster[2]) + Side(roster[3]));')
    assert _wait(lambda: any("TEST sides " + s in host.log() for s in ("1212", "2112")), 6)
    _exec(host, 'round_number = 3; points[0] = 1; match_done = true; match_text = MatchResult(); SendScore(); SetPhase(kRoundOver);')
    assert _wait(lambda: _lobby(guest)["state"] == "results", 45)
    assert _snap(guest)["results"]["rows"][0]["points"] == 1
    return {"passed": True, "metrics": {"fighters": 4}, "notes": []}


def lobby_results(ctx):
    for width in (1280, 1920):
        host = _camp(ctx, dict(ARENA_CARD, teams=3, bots=4), width)
        time.sleep(2)
        for name, tag in (("", "board"), ("rules", "arena"), ("presets", "presets"),
                          ("com-wolfire-arena", "picker"), ("build", "levels")):
            if name == "build":
                _exec(host, "BuildFiles();")
            _panel(ctx, host, name, f"{tag}_{width}")
        _exec(host, 'Online_LobbyPreset("save", "Arena Test");')
        _card(host, dict(mode="build", level="Data/Levels/nothing.xml", chosen=True, frozen=True))
        _panel(ctx, host, "rules", f"build_{width}")
        _panel(ctx, host, "builders", f"builders_{width}")
        _exec(host, 'Online_LobbyPreset("load", "Arena Test");')
        assert _wait(lambda: _snap(host)["card"]["teams"] == 3, 5)
        _card(host, dict(json.loads(STORY_CARD), difficulty=2))
        _panel(ctx, host, "rules", f"story_{width}")
        _exec(host, 'picker = ""; ui_dirty = true;')
        _launch(host)
        time.sleep(2)
        host.bridge.call("exec", target="level", code='SendGlobalMessage("levelwin");')
        assert _wait(lambda: _lobby(host)["in_camp"] and _snap(host)["state"] == "results", 60)
        host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60)
        time.sleep(2)
        ctx.shot(host, f"results_{width}")
        result = _snap(host)["results"]
        assert result["chapters"] == 1 and result["next"]["level"] != result["card"]["level"]
        if width == 1280:
            _request(host, "again")
            assert _wait(lambda: _snap(host)["state"] == "countdown" and _snap(host)["card"] == result["card"], 4)
            _request(host, "ready", 0)
            assert _wait(lambda: _snap(host)["state"] == "camp", 4)
            host.stop()
            continue
        _request(host, "next")
        assert _wait(lambda: _snap(host)["state"] == "countdown" and _snap(host)["card"] == result["next"], 4)
        _lobby(host, op="cancel")
        host.stop()
    return {"passed": True, "metrics": {"resolutions": 2}, "notes": []}


def _action(inst, kind, player=0, value=""):
    return _lobby(inst, op="action", kind=kind, player=player, value=value)["result"]


def _waiting(host):
    return json.loads(_action(host, "queue"))


def _disconnected(inst, message, timeout=20):
    assert _wait(lambda: not inst.bridge.status()["online"]["active"], timeout), message
    inst.expected_reasons = getattr(inst, "expected_reasons", []) + [message]


def lobby_access(ctx):
    host = _camp(ctx, ARENA_CARD)
    assert _action(host, "password", value="campfire") == "ok"
    assert _action(host, "ask", value="1") == "ok"
    assert _action(host, "access", value="invite") == "ok"
    assert _wait(lambda: _snap(host)["ask"] and _snap(host)["visibility"] == "invite", 5)
    assert "campfire" not in json.dumps(_snap(host))
    _panel(ctx, host, "access", "access")
    guest = ctx.instance("client1", width=1280, height=720)
    guest.bridge.call("connect", ip="127.0.0.1", password="wrong")
    _disconnected(guest, "Wrong camp password")
    assert not _waiting(host)
    guest.bridge.call("connect", ip="127.0.0.1")
    assert _wait(lambda: _action(guest, "prompt") == "password", 15)
    guest.bridge.call("menu", script="multiplayer_menu_connecting.as")
    time.sleep(2)
    ctx.shot(guest, "prompt")
    _action(guest, "answer", value="campfire")
    assert _wait(lambda: len(_waiting(host)) == 1, 15)
    _panel(ctx, host, "queue", "queue")
    ctx.shot(guest, "waiting")
    assert len(_snap(host)["roster"]) == 1 and not _lobby(guest)["in_camp"]
    _action(host, "decline", _waiting(host)[0]["id"])
    _disconnected(guest, "declined your request")
    guest.bridge.call("connect", ip="127.0.0.1", password="campfire")
    assert _wait(lambda: len(_waiting(host)) == 1, 12)
    started = time.monotonic()
    _disconnected(guest, "respond within 60 seconds", 75)
    assert 58 <= time.monotonic() - started <= 75
    for action in ("kick", "ban"):
        guest.bridge.call("connect", ip="127.0.0.1", password="campfire")
        assert _wait(lambda: len(_waiting(host)) == 1, 12)
        player = _waiting(host)[0]["id"]
        _action(host, "accept", player)
        wait_loaded(guest)
        assert _wait(lambda: len(_snap(host)["roster"]) == 2, 20)
        assert _action(guest, "ban", 0) == ""
        _action(host, "mute", player)
        assert _action(host, "muted", player) == "yes" and not _action(guest, "muted", player)
        _panel(ctx, host, "people", action)
        _action(host, action, player, "Test removal")
        _disconnected(guest, "Test removal" if action == "kick" else "banned from this lobby")
        assert _wait(lambda: len(_snap(host)["roster"]) == 1, 8)
    guest.bridge.call("connect", ip="127.0.0.1", password="campfire")
    _disconnected(guest, "banned from this lobby")
    assert not _waiting(host)
    guest.stop()  # the log is buffered until shutdown
    reasons = [line for line in guest.log().splitlines() if "Connection closed by the host:" in line]
    assert len(reasons) == len(guest.expected_reasons) and all(
        msg in line for msg, line in zip(guest.expected_reasons, reasons)), reasons
    return {"passed": True, "metrics": {"timeout_seconds": 60, "ban_rejoin": "refused"}, "notes": []}


def lobby_spectators(ctx):
    host = _camp(ctx, dict(ARENA_CARD, late="spectator", bots=2), 1920)
    guest = ctx.instance("client1", width=1280, height=720)
    join(ctx, host, guest)
    assert _wait(lambda: len(_snap(guest)["roster"]) == 2 and _lobby(guest)["own"] > 0, 15)
    pid = _lobby(guest)["own"]
    time.sleep(2)
    _lobby(host, op="idle", player=pid)
    assert _wait(lambda: any(m["away"] for m in _snap(guest)["roster"]), 5)
    ctx.shot(host, "away")
    _request(host, "ready")
    assert _lobby(host, op="start")["started"]
    _lobby(host, op="cancel")
    _request(guest, "input")
    assert _wait(lambda: not any(m["away"] for m in _snap(host)["roster"]), 5)
    _action(host, "spectators", 0)
    _request(guest, "role", "spectator")
    time.sleep(1)
    assert _snap(host)["spectators"] == 0
    _action(host, "spectators", 1)
    _request(guest, "role", "spectator")
    assert _wait(lambda: _snap(guest)["spectators"] == 1, 5)
    _request(guest, "role", "player")
    assert _wait(lambda: _snap(host)["spectators"] == 0, 5)
    _request(guest, "role", "spectator")
    assert _wait(lambda: _snap(guest)["spectators"] == 1, 5)
    for inst in (guest, host):
        ctx.shot(inst, "role")
    for name in ("people", "access", "queue"):
        _panel(ctx, host, name, name)
    _exec(host, 'picker = ""; ui_dirty = true;')
    _launch(host, guest)
    assert _wait(lambda: _lobby(guest)["actor"] == -1 and _lobby(guest)["watching"] != "", 25)
    late = ctx.instance("client2")
    late.bridge.call("connect", ip="127.0.0.1")
    _disconnected(late, "full")
    _action(host, "spectators", 2)
    join(ctx, host, late)
    assert _wait(lambda: _lobby(late)["actor"] == -1 and _lobby(late)["watching"] != "", 20)
    assert _snap(host)["spectators"] == 2
    _lobby(host, op="back")
    assert _wait(lambda: _lobby(guest)["in_camp"] and _lobby(late)["in_camp"], 60)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60)
    assert _wait(lambda: _lobby(guest)["actor"] >= 0 and _lobby(late)["actor"] >= 0, 20)
    assert len(_snap(host)["results"]["rows"]) == 1
    return {"passed": True, "metrics": {"spectators": 2, "away": "ignored for start"}, "notes": []}


def lobby_build(ctx):
    host = _camp(ctx, dict(mode="build", level="Data/Levels/nothing.xml", title="Build: Empty", chosen=True, frozen=True))
    guest = ctx.instance("client1")
    join(ctx, host, guest)
    assert _wait(lambda: _lobby(guest)["own"] > 0 and len(_snap(host)["roster"]) == 2, 12)
    _request(host, "builder", _lobby(guest)["own"])
    assert _wait(lambda: all(m["builder"] for m in _snap(host)["roster"]), 5)
    _request(host, "ready")
    _request(guest, "ready")
    assert _wait(lambda: all(m["ready"] for m in _snap(host)["roster"]), 5)
    assert _lobby(host, op="start")["started"]
    assert _wait(lambda: host.bridge.call("build")["build_session"] and guest.bridge.call("build")["time_frozen"], 60)
    assert host.bridge.call("build")["editor_open"]
    assert host.bridge.call("build", save_to=host.writedir + "Data/Levels/lobby_build_test.xml")["save_to_ok"]
    assert host.bridge.call("build", editor=False)["editor_ok"]
    _lobby(host, op="back")
    assert _wait(lambda: _lobby(guest)["in_camp"] and not host.bridge.call("build")["build_session"], 60)
    return {"passed": True, "metrics": {"frozen": True}, "notes": []}


def lobby_transfer(ctx):
    """Phase 5: the host hands the camp to a guest. The guest opens a new camp with the same
    card and private settings (password, ask to join, invite only); the old host and the other
    guest come back to it on their own, past the password and the queue, with the one-time
    token; a stranger still needs the password."""
    host = _camp(ctx, ARENA_CARD, 1920)
    first = ctx.instance("client1", width=1920, height=1080)
    second = ctx.instance("client2")
    for guest in (first, second):
        join(ctx, host, guest)
    assert _wait(lambda: len(_snap(host)["roster"]) == 3, 15)
    heir = _lobby(first)["own"]
    assert _action(host, "password", value="campfire") == "ok"
    assert _action(host, "ask", value="1") == "ok"
    assert _action(host, "access", value="invite") == "ok"
    _panel(ctx, host, "people", "people")
    assert _action(host, "make_host", heir) == "ok"
    assert _wait(lambda: first.bridge.status()["online"]["hosting"] and _lobby(first)["in_camp"], 45), "no new host"
    for inst in (host, second):
        assert _wait(lambda: inst.bridge.status()["online"]["active"] and not inst.bridge.status()["online"]["hosting"]
                     and _lobby(inst)["in_camp"], 75), f"{inst.name} did not come back"
    first.bridge.wait(lambda: first.bridge.call("start_session")["started"], 60, what="new camp")
    assert _wait(lambda: len(_snap(first)["roster"]) == 3, 20), _snap(first)["roster"]
    snap = _snap(first)
    assert snap["password"] and snap["ask"] and snap["visibility"] == "invite", snap
    assert snap["card"]["level"] == ARENA_CARD["level"], snap["card"]
    assert not _waiting(first), "the token should skip the queue"
    time.sleep(3)
    for inst in (first, host):
        ctx.shot(inst, "after")
    stranger = ctx.instance("client3")
    stranger.bridge.call("connect", ip="127.0.0.1", password="wrong")
    _disconnected(stranger, "Wrong camp password")
    errors = {}
    for inst in (host, first, second):
        errs = [k for k, _ in log_errors(inst.log()) if ("ERR:" in k or "[e][as]" in k) and "campaign_common" not in k]
        if errs:
            errors[inst.name] = errs[:3]
    assert not errors, errors
    return {"passed": True, "metrics": {"new_host": heir, "roster": len(snap["roster"])}, "notes": []}


def _menu_errors(inst):
    return [k for k, _ in log_errors(inst.log()) if ("ERR:" in k or "[e][as]" in k) and "campaign_common" not in k]


def menu_hub(ctx):
    """The Multiplayer menu as the door to a camp (docs_multiplayer_menu_plan.md, M1). The first
    Host a camp opens the Story night card; the camp remembers the card and access the host sets
    (Online::RememberCamp); the hub shows that card next time and Host a camp reopens it with that
    access. The camp's new Invite friends button and the build list; the hub at 1280x720 too."""
    host = ctx.instance("host", width=1920, height=1080)
    time.sleep(6)
    host.bridge.call("menu", script="multiplayer_menu.as")
    time.sleep(4)
    ctx.shot(host, "hub_first")
    host.bridge.call("exec", target="menu", code="HostCamp();")
    wait_loaded(host)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what="camp")
    assert _wait(lambda: _lobby(host)["in_camp"], 20)
    assert _snap(host)["card"]["campaign"] == "com-wolfire-lugaru-campaign", _snap(host)["card"]
    _card(host, dict(ARENA_CARD, bots=4))
    for kind, value, player in (("access", "friends", 0), ("ask", "1", 0), ("limit", "", 5)):
        assert _action(host, kind, player, value) == "ok", kind
    assert _wait(lambda: _snap(host)["visibility"] == "friends" and _snap(host)["limit"] == 5, 5)
    time.sleep(2)
    ctx.shot(host, "board")
    _exec(host, 'BuildFiles(); Log(info, "probe: build list " + build_files.length());')
    _panel(ctx, host, "build", "build_list")
    _exec(host, 'picker = ""; ui_dirty = true;')
    host.bridge.call("disconnect")
    assert _wait(lambda: not host.bridge.status()["online"]["active"], 20)
    time.sleep(4)
    host.bridge.call("menu", script="multiplayer_menu.as")
    time.sleep(4)
    ctx.shot(host, "hub_last")
    host.bridge.call("exec", target="menu", code="HostCamp();")
    wait_loaded(host)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what="camp again")
    assert _wait(lambda: _lobby(host)["in_camp"], 20)
    snap = _snap(host)
    assert snap["card"]["level"] == ARENA_CARD["level"] and snap["card"]["bots"] == 4, snap["card"]
    assert snap["visibility"] == "friends" and snap["ask"] and snap["limit"] == 5, snap
    assert not snap["password"]
    small = ctx.instance("small", width=1280, height=720)
    time.sleep(6)
    small.bridge.call("menu", script="multiplayer_menu.as")
    time.sleep(4)
    ctx.shot(small, "hub_720")
    errors = {i.name: _menu_errors(i)[:3] for i in (host, small) if _menu_errors(i)}
    assert not errors, errors
    return {"passed": True, "metrics": {"card": snap["card"]["title"], "access": snap["visibility"]}, "notes": []}


def join_tabs(ctx):
    """M2 (docs_multiplayer_menu_plan.md): the hub's Friends playing list, and Join a game's
    three tabs (Public, Friends, Direct IP) with the sample rows (oo_browser_sample), at 1920x1080
    and 1280x720; then a real direct-IP join from the Direct IP tab into a camp, the address kept
    first among the recent ones."""
    sample = {"oo_browser_sample": "true", "oo_recent_ips": "192.168.1.20|myfriend.example.net"}
    shots = {}
    for name, w, h in (("big", 1920, 1080), ("small", 1280, 720)):
        inst = ctx.instance(name, width=w, height=h, keys=sample)
        time.sleep(6)
        inst.bridge.call("menu", script="multiplayer_menu.as")
        time.sleep(4)
        ctx.shot(inst, "hub")
        inst.bridge.call("menu", script="multiplayer_browser.as")
        time.sleep(3)
        for tab in ("public", "friends", "direct"):
            inst.bridge.call("exec", target="menu", code=f'tab = "{tab}"; shown = ""; Read(); BuildUI();')
            time.sleep(2)
            ctx.shot(inst, tab)
        shots[name] = inst
    big = shots["big"]
    big.stop()
    host = _camp(ctx, ARENA_CARD)
    guest = ctx.instance("client1", width=1280, height=720)
    time.sleep(6)
    guest.bridge.call("menu", script="multiplayer_browser.as")
    time.sleep(3)
    guest.bridge.call("exec", target="menu", code='tab = "direct"; shown = ""; Read(); ConnectTo("127.0.0.1");')
    wait_loaded(guest)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what="guest in")
    assert _wait(lambda: _lobby(guest)["in_camp"] and len(_snap(host)["roster"]) == 2, 20)
    guest.stop()
    cfg = open(guest.writedir + "Data/config.txt", encoding="utf-8").read()
    assert "oo_recent_ips: 127.0.0.1" in cfg, [l for l in cfg.splitlines() if "recent" in l]
    errors = {i.name: _menu_errors(i)[:3] for i in (big, shots["small"], guest) if _menu_errors(i)}
    assert not errors, errors
    return {"passed": True, "metrics": {"tabs": 3, "direct_join": "ok"}, "notes": []}


def menu_old_hosting(ctx):
    """M4: a player who had set the old menu's "Hosting: friends" (oo_public_game: false) gets a
    friends-only camp, and the old key is gone from the config (taken over as oo_camp_access)."""
    host = ctx.instance("host", width=1280, height=720, keys={"oo_public_game": "false"})
    _lobby(host, op="open", camp=CAMP, card=ARENA_CARD)
    wait_loaded(host)
    assert _wait(lambda: _snap(host)["visibility"] == "friends", 20), _snap(host)
    host.stop()
    cfg = open(host.writedir + "Data/config.txt", encoding="utf-8").read()
    assert "oo_public_game" not in cfg and "oo_camp_access: friends" in cfg, \
        [l for l in cfg.splitlines() if "oo_" in l]
    return {"passed": True, "metrics": {"access": "friends"}, "notes": []}


def lobby_character(ctx):
    """Edit a guest's look in camp, including clearing a dye and restoring the level avatar."""
    host = ctx.instance("host", width=1280, height=720)
    guest = ctx.instance("client1", width=1920, height=1080, keys={"mp_character": "", "mp_fur": "", "mp_cloth": ""})
    time.sleep(5)
    for inst in (host, guest):
        inst.bridge.call("menu", script="multiplayer_character_menu.as")
    time.sleep(3)
    for inst in (host, guest):
        ctx.shot(inst, "character_menu")
    host.bridge.call("exec", target="menu", code='imGUI.receiveMessage(IMMessage("Back"));')
    time.sleep(1)
    _lobby(host, op="open", camp=CAMP, card=ARENA_CARD)
    wait_loaded(host)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what="camp")

    def menu(code):
        guest.bridge.call("exec", target="menu", code=code)

    menu('player_name.input_text = "X"; imGUI.receiveMessage(IMMessage("Save"));')
    time.sleep(0.6)
    menu('if(name_rejected) Log(info, "Rejected short name");')
    assert _wait(lambda: "Rejected short name" in guest.log(), 5), _menu_errors(guest)
    ctx.shot(guest, "invalid_name")
    menu('player_name.input_text = "Camp Guest"; imGUI.receiveMessage(IMMessage("Save"));')
    time.sleep(2)
    join(ctx, host, guest)
    assert _wait(lambda: any(r["name"] == "Camp Guest" for r in _snap(host)["roster"]), 12), _snap(host)
    time.sleep(3)
    before = guest.bridge.me()
    avatar = before["common_id"]

    def remote():
        return next(c for c in _chars(host) if c["common_id"] == avatar)

    def press(inst, msg):
        _exec(inst, f'HandleMessage(IMMessage("{msg}"));')

    for inst in (host, guest):
        ctx.shot(inst, "character_board")
        press(inst, "character")
    time.sleep(0.7)
    ctx.shot(host, "character_panel")
    press(host, "pick_close")
    press(guest, "look species 1")
    assert _wait(lambda: remote()["char_path"].endswith("/cat.xml"), 10), remote()
    press(guest, "look model 3")
    path = "Data/Characters/striped_cat.xml"
    assert _wait(lambda: remote()["char_path"] == path, 10), remote()
    colors = guest.bridge.me()["palette"]
    press(guest, "look fur 5")
    assert _wait(lambda: any(math.dist(row[1:], [0.65, 0.12, 0.08]) < 0.01 for row in remote()["palette"]), 8), remote()
    press(guest, "look cloth 9")
    assert _wait(lambda: any(math.dist(row[1:], [0.15, 0.27, 0.60]) < 0.01 for row in remote()["palette"]), 8), remote()
    time.sleep(1)
    ctx.shot(guest, "character_panel")
    press(guest, "pick_close")
    time.sleep(1)
    ctx.shot(host, "seated")
    guest.bridge.call("exec", target=before["id"], code='if(dialogue_control) Log(info, "Seated in " + dialogue_anim);')
    assert _wait(lambda: "Seated in Data/Animations/" in guest.log(), 5)
    assert math.dist(before["pos"], guest.bridge.me()["pos"]) < 0.3
    press(guest, "character")
    press(guest, "look fur -1")
    press(guest, "look cloth -1")
    assert _wait(lambda: guest.bridge.me()["palette"] == colors, 5), guest.bridge.me()
    press(guest, "look species -1")
    assert _wait(lambda: remote()["char_path"] == before["char_path"], 10), remote()
    errors = {i.name: _menu_errors(i)[:3] for i in (host, guest) if _menu_errors(i)}
    assert not errors, errors
    return {"passed": True, "metrics": {"guest": avatar, "character": path, "restored": before["char_path"]}, "notes": []}


def lobby_transfer_screen(ctx):
    """Move together once, then cancel an in-flight attempt on the way back."""
    host = _camp(ctx, ARENA_CARD, 1920)
    heir = ctx.instance("client1", width=1280, height=720, keys={"playername": "Mountain Hare"})
    guest = ctx.instance("client2", width=1920, height=1080)
    for inst in (heir, guest):
        join(ctx, host, inst)
    assert _wait(lambda: len(_snap(host)["roster"]) == 3, 15)

    def on_menu(inst, script):
        return inst.bridge.status()["menu"].endswith(script)

    def screen(inst, tag, attempt):
        assert _wait(lambda: on_menu(inst, "multiplayer_menu_connecting.as"), 10, 0.1), inst.name
        assert _action(inst, "transfer_try") == attempt
        ctx.shot(inst, tag)

    assert _action(host, "make_host", _lobby(heir)["own"]) == "ok"
    screen(heir, "opening", "host")
    screen(guest, "moving", "1")
    assert _action(guest, "transfer") == "Mountain Hare"
    assert _wait(lambda: heir.bridge.status()["online"]["hosting"] and _lobby(heir)["in_camp"], 45)
    heir.bridge.wait(lambda: heir.bridge.call("start_session")["started"], 60, what="new camp")
    assert _wait(lambda: len(_snap(heir)["roster"]) == 3 and
                 all(_lobby(i)["in_camp"] and not _action(i, "transfer") for i in (host, guest)), 75)

    assert _action(heir, "make_host", _lobby(host)["own"]) == "ok"
    screen(host, "opening", "host")
    screen(heir, "moving", "1")
    # Hold outgoing handshake messages long enough to exercise a live Cancel.
    screen(guest, "before_cancel", "1")
    guest.bridge.call("net_sim", latency_ms=2000)
    assert _wait(lambda: guest.bridge.status()["online"]["client"], 12, 0.1)
    guest.bridge.call("exec", target="menu", code='imGUI.receiveMessage(IMMessage("Cancel"));')
    assert _wait(lambda: on_menu(guest, "multiplayer_menu.as"), 10)
    assert _wait(lambda: host.bridge.status()["online"]["hosting"] and _lobby(host)["in_camp"], 45)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what="return camp")
    assert _wait(lambda: len(_snap(host)["roster"]) == 2 and _lobby(heir)["in_camp"], 60)
    assert not _action(guest, "transfer_try") and not guest.bridge.status()["online"]["active"]
    assert on_menu(guest, "multiplayer_menu.as")
    guest.bridge.call("exec", target="menu", code='if(!HasPopup()) Log(info, "Cancelled without a popup");')
    assert _wait(lambda: "Cancelled without a popup" in guest.log(), 5)
    ctx.shot(guest, "cancelled")
    guest.bridge.call("menu", script="back")
    assert _wait(lambda: on_menu(guest, "mainmenu.as"), 5), "Back should skip the transfer"
    lines = [line.split("Host transfer: ")[1] for line in guest.log().splitlines() if "Host transfer: " in line]
    assert any(line.startswith("joined ") for line in lines) and lines[-1] == "cancelled", lines
    errors = {i.name: _menu_errors(i)[:3] for i in (host, heir, guest) if _menu_errors(i)}
    assert not errors, errors
    return {"passed": True, "metrics": {"guest_transfers": lines}, "notes": []}


def dressing_room(ctx):
    """Your character from the Multiplayer menu: the camp's level offline as a dressing room
    (camp/dressing_room.as): your character standing by the fire, the picker beside it; a choice
    shows on it at once; Save keeps it in the config and returns to the Multiplayer menu."""
    shots = {}
    for name, w, h in (("big", 1920, 1080), ("small", 1280, 720)):
        inst = ctx.instance(name, width=w, height=h)
        time.sleep(6)
        inst.bridge.call("menu", script="multiplayer_menu.as")
        time.sleep(3)
        inst.bridge.call("exec", target="menu", code='Online_DressingRoom(CampLevel()); this_ui.SendCallback(CampLevel());')
        wait_loaded(inst)
        time.sleep(6)
        ctx.shot(inst, "room")
        _exec(inst, 'character_picker.Choose("species", 0); character_picker.Choose("model", 2); character_picker.Choose("fur", 5); ShowLook(); ui_dirty = true;')
        time.sleep(3)
        ctx.shot(inst, "rabbit_red")
        _exec(inst, 'Object@ o = ReadObjectFromID(own); string t = "probe: palette"; for(int i = 0; i < o.GetNumPaletteColors(); ++i) t += " " + o.GetPaletteColor(i).x + "," + o.GetPaletteColor(i).y; Log(info, t);')
        _exec(inst, 'character_picker.Choose("species", 1); ShowLook(); ui_dirty = true;')
        time.sleep(3)
        ctx.shot(inst, "cat_fixed")
        shots[name] = inst
    big = shots["big"]
    assert any("dressing_room.as" in l for l in big.log().splitlines()), "the dressing room script didn't run"
    model = big.bridge.call("exec", target="level", code='Log(info, "probe: model " + ReadCharacter(0).char_path);')
    _exec(big, 'character_picker.Save(); LoadLevel("back_to_menu");')
    assert _wait(lambda: "multiplayer_menu.as" in big.bridge.status().get("menu", ""), 20), big.bridge.status().get("menu")
    big.stop()
    log = big.log()
    assert "probe: model Data/Characters/cat.xml" in log, [l for l in log.splitlines() if "probe:" in l]
    palette = [l for l in log.splitlines() if "probe: palette" in l]
    assert palette and " 0.65,0.12" in palette[0], palette  # (the rabbit's fur dyed red)
    cfg = open(big.writedir + "Data/config.txt", encoding="utf-8").read()
    assert "mp_character: Data/Characters/cat.xml" in cfg and "mp_fur: 0.65 0.12 0.08" in cfg, \
        [l for l in cfg.splitlines() if l.startswith("mp_")]
    errors = {i.name: _menu_errors(i)[:3] for i in (big, shots["small"]) if _menu_errors(i)}
    assert not errors, errors
    return {"passed": True, "metrics": {"saved": "cat, red fur"}, "notes": []}


def lobby_hero(ctx):
    """The card's Hero (the host's character in the expedition): Game default = the level's own
    character whatever the host wears; Your character = the host's look (mp_character). An arena,
    twice; the Rules panel for an arena and a story card (screenshots)."""
    host = _camp(ctx, dict(ARENA_CARD, hero="game", bots=2), 1920)  # (a bot to face: alone it wouldn't start)
    host.bridge.call("exec", target="level", code='SetConfigValueString("mp_character", "Data/Characters/cat.xml");')
    _panel(ctx, host, "rules", "rules_arena")

    def hero_path():
        return (host.bridge.me() or {}).get("char_path")

    _exec(host, 'picker = ""; ui_dirty = true;')
    _launch(host)
    time.sleep(3)
    game_path = hero_path()
    assert game_path != "Data/Characters/cat.xml", game_path
    _lobby(host, op="back")
    assert _wait(lambda: _lobby(host)["in_camp"], 90)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what="camp")
    _card(host, dict(ARENA_CARD, hero="own", bots=2))
    _launch(host)
    time.sleep(3)
    own_path = hero_path()
    assert own_path == "Data/Characters/cat.xml", own_path
    _lobby(host, op="back")
    assert _wait(lambda: _lobby(host)["in_camp"], 90)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what="camp")
    _card(host, json.loads(STORY_CARD))
    _panel(ctx, host, "rules", "rules_story")
    errs = _menu_errors(host)
    assert not errs, errs[:3]
    return {"passed": True, "metrics": {"game_default": game_path, "your_character": own_path}, "notes": []}



# ---- arena phase A (docs_arena_plan.md): opposition, forfeit, a decided result ------------------

class _ArenaText:
    def __init__(self, inst):
        from .arena_suite import Log
        self.all = Log(inst).texts

    def seen(self, text):
        return any(text in m for m in self.all())


def _ko_own(inst):
    me = inst.bridge.me()["id"]
    inst.bridge.call("exec", target="level",
                     code=f'ReadCharacterID({me}).Execute("SetKnockedOut(_unconscious); Ragdoll(_RGDL_LIMP);");')


def _looks(inst, tag):
    """{character: (side, clothes, glow)} as this machine draws them, from its arena script."""
    _exec(inst, 'for(int i = 0; i < GetNumCharacters(); ++i) { MovementObject@ c = ReadCharacter(i); int k = arena_ids.find(c.GetID()); '
                f'Log(warning, "LOOK {tag} " + c.GetID() + " " + (k < 0 ? -1 : arena_state["fighters"][k]["side"].asInt()) + " " + c.team_cloth + " " + c.team_glow); }} Log(warning, "LOOK {tag} end");')
    assert _wait(lambda: f"LOOK {tag} end" in inst.log(), 5)
    found = {}
    for line in inst.log().splitlines():
        if f"LOOK {tag} " in line and f"LOOK {tag} end" not in line:
            who, side, cloth, glow = line.split(f"LOOK {tag} ")[1].split()[:4]
            found[int(who)] = (int(side), float(cloth), float(glow))
    return found


def lobby_team_look(ctx):
    """A team match's fighters wear their side: dyed clothes and a light on their edges, the same on
    the host and a guest, by the card's Team look (clothes and glow, clothes, off)."""
    host = _camp(ctx, dict(ARENA_CARD, teams=3, bots=8, random=True, shields=5), 1920)
    guest = ctx.instance("client1", width=1280, height=720)
    join(ctx, host, guest)
    assert _wait(lambda: len(_snap(guest)["roster"]) == 2, 10)
    assert _snap(host)["card"]["look"] == "both", _snap(host)["card"]
    _request(guest, "team", 2)
    _panel(ctx, host, "rules", "rules")
    _exec(host, 'HandleMessage(IMMessage("rule look"));')
    assert _wait(lambda: _snap(guest)["card"]["look"] == "clothes", 5)
    for want in ("off", "both"):
        _exec(host, 'HandleMessage(IMMessage("rule look"));')
        assert _wait(lambda: _snap(guest)["card"]["look"] == want, 5)
    _exec(host, 'picker = ""; ui_dirty = true;')
    texts = _ArenaText(host)
    _launch(host, guest)
    assert _wait(lambda: texts.seen("Fight!"), 40), texts.all()[-5:]
    time.sleep(1)
    here, there = _looks(host, "both"), _looks(guest, "both")
    fighters = {c: v for c, v in here.items() if v[0] >= 0}
    assert len(fighters) == 8 and {v[0] for v in fighters.values()} == {1, 2, 3}, here
    assert all(v[1] == 1.0 and v[2] > 0.0 for v in fighters.values()), here
    assert {c: v[:2] for c, v in there.items()} == {c: v[:2] for c, v in here.items()}, (here, there)
    ctx.shot(host, "match")
    ctx.shot(guest, "match_guest")
    for n, c in enumerate(sorted(host.bridge.state(), key=lambda c: c["id"])):
        if c["id"] in fighters:
            x, y, z = c["pos"]
            host.bridge.call("view", pos=[x + 1.6, y + 0.6, z + 1.6], target=[x, y - 0.1, z], fov=60)
            time.sleep(0.5)
            ctx.shot(host, f"close_{n}_side{fighters[c['id']][0]}")
    host.bridge.call("view", clear=True)
    for look, cloth, glow in (("clothes", 1.0, False), ("off", 0.0, False)):
        _exec(host, f'arena_card["look"] = JSONValue("{look}"); snapshot_dirty = true;')
        time.sleep(1.5)
        for inst in (host, guest):
            seen = {c: v for c, v in _looks(inst, look).items() if v[0] > 0}
            assert seen and all(v[1] == cloth and v[2] == 0.0 for v in seen.values()), (look, seen)
    return {"passed": True, "metrics": {"fighters": len(fighters)}, "notes": []}


def lobby_arena_opposition(ctx):
    """An arena nobody would face anybody in doesn't start: two players on one side with too few bots
    to fill the other; enough bots and it starts; alone with no bots it doesn't."""
    card = dict(ARENA_CARD, teams=2, bots=2)
    host = _camp(ctx, card)
    guest = ctx.instance("client1")
    join(ctx, host, guest)
    assert _wait(lambda: len(_snap(host)["roster"]) == 2, 10)
    for inst in (host, guest):
        _request(inst, "team", 1)
    assert _wait(lambda: all(m["team"] == 1 for m in _snap(host)["roster"]), 6), _snap(host)["roster"]
    for inst in (host, guest):
        _request(inst, "ready")
    assert _wait(lambda: all(r["ready"] for r in _snap(host)["roster"]), 8)
    r = _lobby(host, op="start", force=True)
    assert not r["started"] and "one side" in r["why"], r
    _card(host, dict(card, bots=4))  # (two bots: the other side)
    for inst in (host, guest):
        _request(inst, "ready")
    assert _wait(lambda: all(r["ready"] for r in _snap(host)["roster"]), 8)
    r = _lobby(host, op="start", force=True)
    assert r["started"], r
    _lobby(host, op="cancel")
    _card(host, dict(card, teams=0, bots=0))
    guest.bridge.call("disconnect")
    assert _wait(lambda: len(_snap(host)["roster"]) == 1, 15)
    _request(host, "ready")
    r = _lobby(host, op="start", force=True)
    assert not r["started"] and "two fighters" in r["why"], r
    return {"passed": True, "metrics": {"refused": "one side, alone"}, "notes": []}


def lobby_arena_forfeit(ctx):
    """The opponent leaves mid-fight: the round goes to who's left ("nobody left to face"); the
    match waits with its points instead of starting over."""
    card = dict(ARENA_CARD, teams=0, bots=0, weapons="none")
    host = _camp(ctx, card)
    guest = ctx.instance("client1")
    join(ctx, host, guest)
    texts = _ArenaText(host)
    _launch(host, guest)
    assert _wait(lambda: texts.seen("Fight!"), 30), texts.all()[-5:]
    guest.bridge.call("disconnect")
    assert _wait(lambda: texts.seen("nobody left to face"), 20), texts.all()[-5:]
    time.sleep(5)
    assert _wait(lambda: texts.seen("Waiting for"), 10), texts.all()[-5:]
    _exec(host, 'Log(info, "TEST points " + (points.length() > 0 ? points[0] : -1) + " live " + match_live);')
    assert _wait(lambda: "TEST points 1 live true" in host.log(), 6), [l for l in host.log().splitlines() if "TEST" in l]
    return {"passed": True, "metrics": {"forfeit": True}, "notes": []}


def lobby_arena_leaver(ctx):
    """The match is decided when its last round ends: the winner leaving during the round banner
    can't undo it; the match ends and everyone goes back to the camp."""
    card = dict(ARENA_CARD, teams=0, bots=0, weapons="none", match="points", limit=3)
    host = _camp(ctx, card)
    winner = ctx.instance("client1")
    other = ctx.instance("client2")
    for inst in (winner, other):
        join(ctx, host, inst)
    assert _wait(lambda: len(_snap(host)["roster"]) == 3, 15)
    texts = _ArenaText(host)
    _launch(host, winner, other)
    assert _wait(lambda: texts.seen("Fight!"), 30), texts.all()[-5:]
    wid = _lobby(winner)["own"]
    _exec(host, f'points[roster.find(Online_GetPlayerCharacter({wid}))] = 2; SendScore();')
    time.sleep(1)
    for inst in (host, other):
        _ko_own(inst)
    assert _wait(lambda: texts.seen("wins the round"), 15), texts.all()[-5:]
    winner.bridge.call("disconnect")  # (during the 3 s banner)
    assert _wait(lambda: texts.seen("wins the match"), 15), texts.all()[-6:]
    assert _wait(lambda: _lobby(host)["in_camp"] and _snap(host)["state"] == "results", 60), _snap(host).get("state")
    return {"passed": True, "metrics": {"decided": True}, "notes": []}


def lobby_rules(ctx):
    """Inspect Rules on both peers, then change maps through the host's actual picker."""
    host = _camp(ctx, dict(ARENA_CARD, bots=1, auto=1, ladder="true"), 1920)
    old = _snap(host)["card"]
    assert old["bots"] == old["auto"] == 0 and old["ladder"] is False, old
    guest = ctx.instance("client1", width=1280, height=720)
    join(ctx, host, guest)
    assert _wait(lambda: len(_snap(guest)["roster"]) == 2, 10)

    def message(name):
        _exec(host, f'HandleMessage(IMMessage("{name}"));')

    def cycle(key, value):
        message("rule " + key)
        assert _wait(lambda: _snap(host)["card"][key] == value, 5), _snap(host)["card"]

    def panels(tag):
        assert _wait(lambda: _snap(guest)["card"] == _snap(host)["card"], 6)
        for inst in (host, guest):
            _panel(ctx, inst, "rules", tag)

    checks = []

    def check(tag, limit, weapons, preview, enabled=(), inst=host):
        # Exercise the same strings and enabled flags that feed the native widgets.
        conditions = [f'RuleValue(c, "limit") == "{limit}"', f'RuleValue(c, "weapons") == "{weapons}"',
                      f'p.length() == {len(preview)}']
        conditions.extend(f'p[{i}] == "{line}"' for i, line in enumerate(preview))
        for key in ("skill", "locked", "shuffle"):
            conditions.append(f'RuleEnabled(c, "{key}") == {str(key in enabled).lower()}')
        marker = f"Rules checked {tag}"
        _exec(inst, 'JSONValue snap = Lobby(); JSONValue c = snap["card"]; '
                    'array<string> p = SidePreview(c, snap["roster"]); '
                    f'if ({" && ".join(conditions)}) Log(info, "{marker}");')
        checks.append((inst, marker))

    panels("ffa")
    check("ffa", "First to 3", "From the map", ["2 players + 0 bots"])
    message("rule teams")
    assert _wait(lambda: _snap(host)["card"]["ladder"], 5)
    panels("ladder")
    check("ladder", "First to 3", "From the map", ["2 players + 0 bots"])
    assert _snap(host)["card"]["teams"] == 0
    _exec(host, 'Online_LobbyPreset("save", "Duels");')
    for count in (2, 3, 4, 0):
        cycle("teams", count)
        assert not _snap(host)["card"]["ladder"]
    message("presets")
    message("preset_load 3")
    assert _wait(lambda: _snap(host)["card"]["ladder"], 5)
    message("pick_open")
    message("pick_source " + ARENA_CARD["campaign"])
    message("pick_level 1")
    assert _wait(lambda: _snap(guest)["card"]["level_id"] and _snap(guest)["card"]["ladder"], 6)
    _card(host, old)
    message("rule skill")
    message("rule locked")
    cycle("match", "rounds")
    cycle("limit", 5)
    message("rule weapons")
    assert _level_say(host, "picker", "level_specific") == "weapons"
    message("weapon none")
    assert _wait(lambda: _snap(host)["card"]["weapons"] == "none", 5)
    message("rules")
    assert _snap(host)["card"]["skill"] == old["skill"] and not _snap(host)["card"]["locked"]
    check("rounds", "5 rounds", "None", ["2 players + 0 bots"])
    _panel(ctx, host, "rules", "rounds")

    rules = dict(teams=2, locked=True, match="minutes", limit=10, bots=5, skill=2, weapons="fixed",
                 shields=0, random=True, late="closed", auto=4, hero="game")
    rules["continue"] = True
    _card(host, dict(ARENA_CARD, teams=2))
    _request(guest, "team", 1)
    assert _wait(lambda: all(m["team"] == 1 for m in _snap(host)["roster"]), 5)
    _card(host, dict(ARENA_CARD, **rules))
    panels("teams")
    preview = ["2 players + 1 bot", "0 players + 2 bots"]
    active = ("skill", "locked", "shuffle")
    # The legacy "fixed" rule selects the dog sword on both peers.
    check("teams", "10 min", "Dog sword", preview, active)
    check("guest", "10 min", "Dog sword", preview, inst=guest)

    def pick(campaign, index):
        message("pick_open")
        message("pick_source " + campaign)
        message(f"pick_level {index}")

    # Use two campaign entries so the second pick must change the actual level.
    pick(ARENA_CARD["campaign"], 0)
    assert _wait(lambda: _snap(host)["card"]["level_id"], 5)
    first = _snap(host)["card"]
    pick(ARENA_CARD["campaign"], 1)
    assert _wait(lambda: _snap(host)["card"]["level"] != first["level"], 5)
    second = _snap(host)["card"]
    assert second["level_id"] != first["level_id"] and second["title"] != first["title"]
    for card in (first, second):
        assert {k: card[k] for k in rules} == rules, card
    assert _wait(lambda: _snap(guest)["card"] == second, 6)

    _request(guest, "role", "spectator")
    assert _wait(lambda: _snap(host)["spectators"] == 1, 5)
    _card(host, dict(second, teams=4, bots=8, weapons="map"))
    panels("four_sides")
    check("watching", "10 min", "From the map",
          ["1 player + 1 bot"] + ["0 players + 2 bots"] * 3, active)

    pick(json.loads(STORY_CARD)["campaign"], 0)
    assert _wait(lambda: _snap(host)["card"]["mode"] == "story", 5)
    panels("story")
    assert not _snap(host)["card"]["continue"]
    message("presets")
    message("preset_load 0")  # Story night has Fill off
    assert _wait(lambda: _snap(host)["card"]["bots"] == 0, 5)
    pick(ARENA_CARD["campaign"], 0)
    assert _wait(lambda: _snap(host)["card"]["mode"] == "arena", 5)
    fresh = _snap(host)["card"]
    assert fresh["bots"] == 2 and fresh["teams"] == 0 and not fresh["random"], fresh
    message("presets")
    message("preset_load 1")
    assert _wait(lambda: _snap(host)["card"]["bots"] == 6 and _snap(host)["card"]["random"], 5)
    _panel(ctx, host, "rules", "brawl")
    check("brawl", "First to 3", "From the map", ["1 player + 5 bots"], ("skill",))
    message("presets")
    message("preset_load 2")
    assert _wait(lambda: _snap(host)["card"]["mode"] == "build", 5)
    cycle("chosen", True)
    cycle("frozen", True)
    message("build_files")
    message("build_file 1")
    assert _wait(lambda: _snap(host)["card"]["level"] == CAMP, 5)
    assert _snap(host)["card"]["chosen"] and _snap(host)["card"]["frozen"]
    panels("build")
    # Quiet camps can keep the last Log() in the write buffer until shutdown.
    for inst in (guest, host):
        inst.stop()
        assert not _menu_errors(inst), _menu_errors(inst)[:3]
    missing = [marker for inst, marker in checks if marker not in inst.log()]
    assert not missing, missing
    return {"passed": True, "metrics": {"maps": [first["title"], second["title"]],
                                        "retained_rules": len(rules), "legacy_fill_auto": [old["bots"], old["auto"]]},
            "notes": []}


def _say(inst, tag, expr, timeout=6):
    """The value of an arena script expression on `inst`, through a log line."""
    key = f"TEST {tag} "
    n = inst.log().count(key)
    _exec(inst, f'Log(info, "{key}" + {expr});')
    assert _wait(lambda: inst.log().count(key) > n, timeout), f"no {tag}"
    return [l for l in inst.log().splitlines() if key in l][-1].split(key, 1)[1].strip()


def _arena_phase(inst, phase, timeout=40):
    """Wait for the arena phase (0 waiting, 1 intro, 2 fighting, ...) of a live match."""
    return _wait(lambda: _say(inst, "phase", '"" + int(phase) + " " + match_live') == f"{phase} true", timeout, step=1)


_WIN_SIDE = ('side_points[{side}] = 3; for(uint k = 0; k < roster.length(); ++k) points[k] = side_points[Side(roster[k])]; '
             'FinishMatch();')


def lobby_arena_result(ctx):
    """Phase E: the camp board tells the arena's story. Two team matches with Continue: the last one's
    places (a side's place for its members), bots and a leaver marked, side totals, the series tally;
    KOs only from the fight."""
    card = dict(ARENA_CARD, teams=2, bots=4, weapons="none", match="points", limit=3, shields=0)
    card["continue"] = True
    host = _camp(ctx, card)
    stay, leave = ctx.instance("client1"), ctx.instance("client2")
    for inst in (stay, leave):
        join(ctx, host, inst)
    assert _wait(lambda: len(_snap(host)["roster"]) == 3, 15)
    _launch(host, stay, leave)
    assert _arena_phase(host, 2), "no fight"
    first = int(_say(host, "side", "Side(roster[0])"))
    _exec(host, _WIN_SIDE.format(side=first))
    assert _wait(lambda: _say(host, "round", '"" + round_number + " " + match_done') == "1 false", 30, step=1), "no next match"
    assert _arena_phase(host, 2), "no second fight"
    # (KOs outside the fight don't count; in it they do)
    _exec(host, 'SetPhase(kIntro); Online_LobbyStat(0, "kos", 5); SetPhase(kFighting); Online_LobbyStat(0, "kos", 1);')
    leaver = _lobby(leave)["own"]
    leave.bridge.call("disconnect")
    assert _wait(lambda: len(_snap(host)["roster"]) == 2, 15)
    time.sleep(1)
    _exec(host, _WIN_SIDE.format(side=3 - first))
    assert _wait(lambda: _say(host, "done", '"" + match_done') == "true", 10)
    time.sleep(1)
    _lobby(host, op="back")
    assert _wait(lambda: _lobby(host)["in_camp"] and _snap(host)["state"] == "results", 60)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60)
    time.sleep(2)
    ctx.shot(host, "arena_results")
    res = _snap(host)["results"]
    arena, rows = res["arena"], res["rows"]
    assert res["matches"] == 2 and sum(res["series"].values()) == 2, res
    assert arena["outcome"] == "win" and len(arena["sides"]) == 2, arena
    me = next(r for r in rows if r.get("id") == 0)
    assert me["kos"] == 1 and me["place"] == 2, me
    gone = [r for r in rows if r.get("left")]
    assert len(gone) == 1 and gone[0]["id"] == leaver and "place" not in gone[0], rows
    assert any(r.get("bot") for r in rows), rows
    winners = [r for r in rows if r.get("place") == 1]
    assert winners and all(r["side"] == 3 - first for r in winners), rows
    assert rows[-1].get("left"), rows
    return {"passed": True, "metrics": {"rows": len(rows), "matches": res["matches"]}, "notes": []}


def _starts(inst):
    """Each fighter's side, x, z, species and held weapon (-1 none), after the round's start check."""
    key = "TEST starts "
    n = inst.log().count(key)
    _exec(inst, 'string s = ""; for(uint k = 0; k < roster.length(); ++k) { '
                'MovementObject@ mo = ReadCharacterID(roster[k]); s += Side(roster[k]) + "," + mo.position.x + "," + '
                'mo.position.z + "," + mo.GetIntVar("species") + "," + mo.GetArrayIntVar("weapon_slots", 1) + ";"; } '
                'Log(info, "' + key + '" + s);')
    assert _wait(lambda: inst.log().count(key) > n, 6), "no starts"
    out = [l for l in inst.log().splitlines() if key in l][-1].split(key, 1)[1].strip()
    return [tuple(float(v) for v in f.split(",")) for f in out.split(";") if f]


def lobby_arena_starts(ctx):
    """Phase F: sides start together, apart from the other side; everyone gets the same gear (Waterfall's
    setups arm some fighters only); 'One in the middle' puts one sword in the middle and nobody armed; 8
    fighters all get their own spot."""
    card = dict(ARENA_CARD, teams=2, bots=6, weapons="map", shields=0)
    host = _camp(ctx, card)
    guest = ctx.instance("client1")
    join(ctx, host, guest)
    assert _wait(lambda: len(_snap(host)["roster"]) == 2, 10)
    notes = []
    for attempt, (level, bots, weapons) in enumerate((("waterfall_arena", 6, "map"), ("waterfall_arena", 6, "map"),
                                                       ("Magma_Arena", 8, "center"))):
        if attempt:
            _lobby(host, op="back")
            assert _wait(lambda: _snap(host)["state"] == "results", 60)
            _request(host, "gather")
            assert _wait(lambda: _snap(host)["state"] == "camp", 10)
            _card(host, dict(card, level=f"Data/Levels/arenas/{level}.xml", bots=bots, weapons=weapons))
        _launch(host, guest)
        assert _wait(lambda: _say(host, "checked", '"" + int(phase) + " " + starts_checked') == "1 true", 40, step=0.5), "no start check"
        f = _starts(host)
        assert len(f) == bots, f
        d = lambda a, b: ((a[1] - b[1]) ** 2 + (a[2] - b[2]) ** 2) ** 0.5
        pairs = [(d(a, b), a[0] == b[0]) for i, a in enumerate(f) for b in f[i + 1:]]
        assert min(p[0] for p in pairs) > 0.5, pairs
        same = [p[0] for p in pairs if p[1]]
        other = [p[0] for p in pairs if not p[1]]
        assert sum(same) / len(same) < sum(other) / len(other), (same, other)
        held = [x[4] >= 0 for x in f if x[3] != 1]
        if weapons == "center":
            assert not any(held), f
            n = int(_say(host, "swords",
                         '"" + GetObjectIDsType(_item_object).length() + " " + round_items.length()').split()[1])
            assert n == 1, n
        else:
            assert all(held) or not any(held), f  # (equal gear)
        notes.append(f"{level}: {len(f)} fighters, held {sum(held)}/{len(held)}")
        ctx.shot(host, f"starts_{attempt}")
    return {"passed": True, "metrics": {"runs": 3}, "notes": notes}

def _arena_view(inst):
    """Inspect the applied local state, including local camera/input, not just incoming packets."""
    _exec(inst, 'JSON j; j.getRoot() = arena_state; j.getRoot()["seq"] = JSONValue(arena_seq); '
                'j.getRoot()["watch"] = JSONValue(arena_watch); j.getRoot()["me"] = JSONValue(ArenaSelf()); '
                'j.getRoot()["tab"] = JSONValue(arena_tab); level.SendMessage("test_view " + j.writeString());')
    messages = inst.bridge.wait(lambda: inst.bridge.call("level_messages", prefix="test_view ")["messages"],
                                2, 0.02, "local arena state")
    return json.loads(messages[-1].split(" ", 1)[1])


def _arena_until(inst, pred, timeout=30):
    last = {}

    def ready():
        nonlocal last
        last = _arena_view(inst)
        return last["seq"] > 0 and pred(last)

    assert _wait(ready, timeout, 0.08), (inst.name, last)
    return last


def _duel(ctx, **rules):
    host = _camp(ctx, dict(ARENA_CARD, weapons="none", **rules))
    guest = ctx.instance("client1", keys={"playername": "Guest Fighter"})
    join(ctx, host, guest)
    _launch(host, guest)
    return host, guest


def lobby_arena_cap(ctx):
    host, guest = _duel(ctx, match="rounds", limit=3)
    _arena_until(guest, lambda s: s["phase"] == 1 and s["banner"] == "3")
    start = guest.bridge.me()["pos"]
    guest.bridge.hold(up=1, attack=1, grab=1)
    _arena_until(guest, lambda s: s["banner"] == "2", 5)
    end = guest.bridge.me()["pos"]
    guest.bridge.release_all()
    drift = math.dist(start, end)
    assert drift < 0.15, (start, end)
    _arena_until(guest, lambda s: s["banner"] == "1", 5)
    fight = _arena_until(host, lambda s: s["phase"] == 2, 8)
    assert 88 <= fight["seconds"] <= 90
    _exec(host, "round_cap = 4.0f;")
    _arena_until(guest, lambda s: 0 < s["seconds"] <= 4, 5)
    draw = _arena_until(host, lambda s: s["phase"] == 3, 10)
    assert draw["seconds"] == 0 and "Nobody" in draw["banner"], draw
    assert [r["points"] for r in draw["fighters"]] == [0, 0]
    _arena_until(guest, lambda s: s["phase"] == 2 and s["round"] == 2, 9)
    return {"passed": True, "metrics": {"held_drift_m": drift, "draw": draw["banner"]}, "notes": []}


def lobby_arena_minutes(ctx):
    from .arena_suite import Log
    host, guest = _duel(ctx, match="minutes", limit=3, **{"continue": True})
    fight = _arena_until(host, lambda s: s["phase"] == 2)
    assert 160 < fight["clock"] <= 180, fight
    _exec(host, "match_start = the_time - 179.5f;")
    _arena_until(guest, lambda s: s["phase"] == 2 and s["clock"] == 0, 8)
    time.sleep(0.6)
    assert _arena_view(host)["phase"] == 2
    attacker = guest.bridge.me()["common_id"]
    _exec(host, f'ReadCharacterID(ArenaSelf()).Execute("attacked_by_id = {attacker};");')
    _ko_own(host)
    result = _arena_until(guest, lambda s: s["phase"] == 4, 8)
    assert "Guest Fighter wins the match" in result["outcome"], result
    assert sorted(r["points"] for r in result["fighters"]) == [0, 1]
    assert [(r["name"], r["kos"]) for r in result["fighters"] if r["kos"]] == [("Guest Fighter", 1)], result

    # Continue must clear the old score and keep increasing the revision.
    # This time the match clock expires during the half-second round recap.
    again = _arena_until(guest, lambda s: s["phase"] == 2 and s["seq"] > result["seq"], 20)
    assert not again["outcome"] and all(not (r["points"] or r["kos"]) for r in again["fighters"]), again
    _exec(host, "round_cap = 0.0f; match_start = the_time - 179.7f;")
    final = _arena_until(guest, lambda s: s["phase"] == 4, 5)
    assert any(s["phase"] == 3 and s["clock"] == 1 for _, s in Log(host).snapshots())
    assert final["clock"] == 0 and final["round"] == 1 and final["outcome"] == "Draw!", final
    return {"passed": True, "metrics": {"result": result["outcome"], "recap_expiry": final["outcome"]}, "notes": []}


def _agree(peers, n, round_no):
    def key(s):
        return [s[k] for k in ("phase", "round", "sides", "rule", "limit", "shields", "fighters", "outcome")]

    states = [_arena_until(i, lambda s: s["phase"] == 2 and len(s["fighters"]) == n
                           and s["round"] == round_no) for i in peers]
    assert all(key(s) == key(states[0]) for s in states), states
    return states


def _duel_bodies(inst):
    """Local objects and input state, independent of what the host claims is up."""
    _exec(inst, 'JSON j; JSONValue rows(JSONarrayValue); '
                'for(int i=0;i<GetNumCharacters();++i){ MovementObject@ m=ReadCharacter(i); '
                'JSONValue r; r["id"]=JSONValue(m.GetID()); '
                'r["enabled"]=JSONValue(ReadObjectFromID(m.GetID()).GetEnabled()); '
                'r["held"]=JSONValue(m.static_char); r["shield"]=JSONValue(m.GetIntVar("ko_shield")); '
                'r["armed"]=JSONValue(m.GetArrayIntVar("weapon_slots", 0)>=0 || m.GetArrayIntVar("weapon_slots", 1)>=0); '
                'rows.append(r); } j.getRoot()=rows; level.SendMessage("test_bodies " + j.writeString());')
    data = inst.bridge.wait(lambda: inst.bridge.call("level_messages", prefix="test_bodies ")["messages"],
                            2, 0.02, "local duel bodies")
    return json.loads(data[-1].split(" ", 1)[1])


def _check_duel(peers, number, order, points, streak=0, swords=False):
    states = _agree(peers, len(order), number)
    for inst, state in zip(peers, states):
        rows = state["fighters"]
        assert state["ladder"] and not state["sides"], state
        assert {r["name"] for r in rows if r["up"]} == set(order[:2]), rows
        for r in rows:
            assert r["queue"] == max(0, order.index(r["name"]) - 1), rows
            assert r["points"] == points.get(r["name"], 0), rows
            assert r["streak"] == (streak if r["name"] == order[0] else 0), rows
        ids = {c["common_id"]: c["id"] for c in _chars(inst)}
        active = {ids[r["id"]] for r in rows if r["up"]}
        bodies = _duel_bodies(inst)
        assert {b["id"] for b in bodies if b["enabled"]} == active, (inst.name, bodies, active)
        if swords:
            assert {b["id"] for b in bodies if b["armed"]} == active, (inst.name, bodies)
        if state["me"] in active:
            assert next(b for b in bodies if b["id"] == state["me"])["shield"] == state["shields"], bodies
        else:
            _arena_until(inst, lambda s: s["watch"] in active, 5)
            assert _wait(lambda: _lobby(inst)["watching"], 5)
    return states[0]


def lobby_arena_ladder(ctx):
    """Full rotation, real points, HUD at three sizes, then ranked camp results."""
    from .online_mod_suite import OVERHAUL
    h, a, b = names = ["Mountain Mountain Rabbit", "Wandering Winter Warrior", "Wild Waterfall Wanderer"]
    peers = [ctx.instance("host" if not i else f"client{i}", width=w, height=w*9//16,
                          keys={"playername": names[i]}, mods=[OVERHAUL])
             for i, w in enumerate((800, 1280, 1920))]
    host, first, second = peers
    bot = "Bot 1"
    card = dict(ARENA_CARD, ladder=True, bots=4, shields=3, weapons="fixed", limit=3)
    _lobby(host, op="open", camp=CAMP, card=card)
    wait_loaded(host)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60)
    for guest in peers[1:]:
        join(ctx, host, guest)
    assert _wait(lambda: [m["name"] for m in _snap(host)["roster"]] == names, 8)
    _launch(*peers)

    def shots(inst, tag):
        _arena_until(inst, lambda s: s["phase"] == 2 and not s["banner"])
        ctx.shot(inst, tag)
        if tag == "queued":
            inst.bridge.hold(tab=1)
            _arena_until(inst, lambda s: s["tab"], 5)
            ctx.shot(inst, "queue_tab")
            inst.bridge.release_all()

    _check_duel(peers, 1, [h, a, b, bot], {}, swords=True)
    for i in (host, first):
        shots(i, "duel")
    shots(second, "queued")
    pos = second.bridge.me()["pos"]
    second.bridge.hold(up=1, grab=1, attack=1)
    time.sleep(0.7)
    second.bridge.release_all()
    assert math.dist(pos, second.bridge.me()["pos"]) < 0.1
    assert not any(r["armed"] for r in _duel_bodies(second) if not r["enabled"])
    _exec(host, 'ReadCharacterID(ArenaSelf()).Execute("ko_shield = 0;");')
    _ko_own(first)
    _check_duel(peers, 2, [h, b, bot, a], {h: 1}, 1, True)
    shots(second, "duel")
    shots(first, "queued")
    _ko_own(second)
    _arena_until(host, lambda s: s["round"] == 3 and s["phase"] == 2)
    _exec(host, 'ReadCharacterID(bots[0]).ReceiveScriptMessage("set_combat_allowed false");')
    _check_duel(peers, 3, [h, bot, a, b], {h: 2}, 2, True)
    shots(host, "streak")
    _exec(host, "phase_time = the_time - round_cap;")
    _check_duel(peers, 4, [a, b, h, bot], {h: 2}, swords=True)
    shots(host, "queued")
    _ko_own(second)
    _check_duel(peers, 5, [a, h, bot, b], {h: 2, a: 1}, 1, True)
    _ko_own(first)
    for inst in peers:
        result = _arena_until(inst, lambda s: s["phase"] == 4)
        assert result["outcome"] == h + " wins the match!", result
    assert _wait(lambda: _lobby(host)["in_camp"] and _snap(host)["state"] == "results", 75)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60)
    res = _snap(host)["results"]
    assert res["series"] == {h: 1} and res["arena"]["winner"] == h, res
    assert {r["name"]: r["place"] for r in res["rows"]} == {h: 1, a: 2, b: 3, bot: 3}, res
    ctx.shot(host, "places")
    _request(host, "again")
    assert _wait(lambda: _snap(host)["state"] == "countdown" and _snap(host)["card"]["ladder"], 4)
    return {"passed": True, "metrics": {"rounds": 5, "resolutions": [800, 1280, 1920]}, "notes": []}


def lobby_ladder_leavers(ctx):
    """A spectator stays out, a reconnect queues last and a bot wins by forfeit."""
    card = dict(ARENA_CARD, ladder=True, match="rounds", limit=3, bots=4, weapons="none")
    card["continue"] = True
    host = _camp(ctx, card)
    a, b, w = "Champion", "Challenger", "Watcher"
    first, second, watch = [ctx.instance(f"client{i}", keys={"playername": name})
                            for i, name in enumerate((a, b, w), 1)]
    peers = host, first, second, watch
    for guest in peers[1:]:
        join(ctx, host, guest)
    _request(watch, "role", "spectator")
    assert _wait(lambda: _snap(host)["spectators"] == 1, 6)
    h = _snap(host)["roster"][0]["name"]
    bot = "Bot 1"
    _launch(*peers)
    _check_duel(peers, 1, [h, a, b, bot], {})
    assert _arena_view(watch)["me"] == -1
    second.bridge.call("disconnect")
    assert _wait(lambda: not second.bridge.status()["online"]["active"], 20)
    _check_duel((host, first, watch), 1, [h, a, bot], {})
    join(ctx, host, second)
    _check_duel(peers, 1, [h, a, bot, b], {})
    assert _snap(second)["card"]["ladder"]

    _ko_own(host)
    _arena_until(host, lambda s: s["phase"] == 3 and a in s["banner"])
    # Allow the disconnect handshake to finish within this recap.
    _exec(host, "phase_time = the_time + 3.0f;")
    first.bridge.call("disconnect")
    _arena_until(host, lambda s: s["phase"] == 3 and len(s["fighters"]) == 3, 4)
    _check_duel((host, second, watch), 2, [bot, b, h, "Bot 2"], {})
    second.bridge.call("disconnect")
    _arena_until(host, lambda s: s["phase"] == 3 and "nobody left" in s["banner"])
    order = [bot, h, "Bot 2", "Bot 3"]
    _check_duel((host, watch), 3, order, {bot: 1}, 1)
    _exec(host, "phase_time = the_time - round_cap;")
    result = _arena_until(watch, lambda s: s["phase"] == 4)
    assert result["outcome"] == bot + " wins the match!", result
    _check_duel((host, watch), 1, [h, bot, "Bot 2", "Bot 3"], {})
    assert _arena_view(watch)["me"] == -1
    _lobby(host, op="back")
    assert _wait(lambda: _lobby(host)["in_camp"] and _snap(host)["state"] == "results", 75)
    res = _snap(host)["results"]
    assert res["series"] == {bot: 1}, res
    assert any(r["name"] == "Bot 3" and r["place"] == 2 for r in res["rows"]), res
    assert {r["name"] for r in res["rows"] if r.get("left")} == {a, b}, res
    assert not any(r["name"] == w for r in res["rows"]), res
    return {"passed": True, "metrics": {"winner": bot, "continued": True}, "notes": []}


def lobby_ladder_pair(ctx):
    """Two contenders, simultaneous KO, rematch and the final minute bell."""
    card = dict(ARENA_CARD, ladder=True, teams=4, bots=2, weapons="fixed", random=True,
                match="minutes", shields=5, limit=3)
    host = _camp(ctx, card)
    assert _snap(host)["card"]["teams"] == 0
    h = _snap(host)["roster"][0]["name"]
    _launch(host)
    _arena_until(host, lambda s: s["phase"] == 1 and s["banner"] == "1")
    # GetFacing is bound in the character context only.
    a, b = _chars(host)
    def facing(actor):
        host.bridge.call("exec", target=actor["id"],
                         code='vec3 f=this_mo.GetFacing(); level.SendMessage("test_facing " + f.x + " " + f.z);')
        data = host.bridge.wait(lambda: host.bridge.call("level_messages", prefix="test_facing ")["messages"],
                                2, 0.02, "character facing")
        return map(float, data[-1].split()[1:])

    dx, dz = (b["pos"][k] - a["pos"][k] for k in (0, 2))
    x, y = ((fx * dx + fz * dz) / math.hypot(dx, dz) for fx, fz in (facing(a), facing(b)))
    assert x > 0.9 and y < -0.9, (x, y, dx, dz)
    _check_duel((host,), 1, [h, "Bot 1"], {}, swords=True)
    _exec(host, 'for(uint i=0;i<2;++i) ReadCharacterID(round_fighters[i]).Execute('
                '"SetKnockedOut(_unconscious); Ragdoll(_RGDL_LIMP);");')
    _check_duel((host,), 2, [h, "Bot 1"], {}, swords=True)
    assert all(b["shield"] == 5 for b in _duel_bodies(host))
    _exec(host, 'match_start = the_time - 181.0f;')
    _arena_until(host, lambda s: s["clock"] == 0 and s["phase"] == 2, 5)
    _ko_own(host)
    end = _arena_until(host, lambda s: s["phase"] == 4)
    assert end["outcome"] == "Bot 1 wins the match!", end
    return {"passed": True, "metrics": {"facing": [x, y], "winner": end["outcome"]}, "notes": []}


def lobby_ladder_full(ctx):
    """Late entry behind a full field must remain visible on the board."""
    card = dict(ARENA_CARD, ladder=True, bots=8, match="minutes", limit=3, weapons="none")
    host = _camp(ctx, card, 1920)
    name = "Ninth Contender"
    guest = ctx.instance("client1", width=1280, height=720, keys={"playername": name})
    order = [_snap(host)["roster"][0]["name"]] + [f"Bot {i}" for i in range(1, 8)]
    _launch(host)
    _arena_until(host, lambda s: s["phase"] == 2)
    _exec(host, 'ReadCharacterID(bots[0]).ReceiveScriptMessage("set_combat_allowed false");')
    join(ctx, host, guest)
    _check_duel((host, guest), 1, order + [name], {})
    guest.bridge.hold(tab=1)
    _arena_until(guest, lambda s: s["tab"])
    ctx.shot(guest, "full_tab")
    guest.bridge.release_all()
    _exec(host, "match_start = the_time - 181.0f; phase_time = the_time - round_cap;")
    assert _wait(lambda: _lobby(host)["in_camp"] and _snap(host)["state"] == "results", 75)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60)
    rows = _snap(host)["results"]["rows"]
    assert len(rows) == 9 and rows[-1]["name"] == name and rows[-1]["place"] == 1, rows
    for inst in (host, guest):
        ctx.shot(inst, "first_page")
        _exec(inst, 'HandleMessage(IMMessage("more_places"));')
        time.sleep(0.5)
        ctx.shot(inst, "last_page")
    return {"passed": True, "metrics": {"ranked": len(rows)}, "notes": []}


def lobby_arena_watch(ctx):
    # A single card admits every late connection in the same role. Exercise
    # both actual late admissions in succession with the same four peers.
    card = dict(ARENA_CARD, teams=2, weapons="none", shields=2, late="player")
    host = _camp(ctx, card)
    first, late, watch = [ctx.instance(f"client{k}", keys={"playername": f"Fighter Number {k}"})
                          for k in (1, 2, 3)]
    peers = host, first, late, watch
    join(ctx, host, first)
    join(ctx, host, watch)
    _request(watch, "role", "spectator")
    assert _wait(lambda: _snap(host)["spectators"] == 1, 6)
    _launch(host, first, watch)
    _arena_until(host, lambda s: s["phase"] == 2)
    join(ctx, host, late)
    states = _agree(peers, 2, 1)
    # A snapshot can arrive between UpdateArenaHUD and the bridge's frame.
    # Wait for the local camera update before checking the target.
    states[3] = _arena_until(watch, lambda s: s["me"] == -1 and s["watch"] >= 0, 8)
    states[2] = _arena_until(late, lambda s: s["me"] >= 0 and s["watch"] >= 0, 8)
    assert all(r["name"] != "Fighter Number 2" for r in states[2]["fighters"]), states
    assert _wait(lambda: _lobby(late)["watching"] and _lobby(watch)["watching"], 6)
    before = states[3]["watch"]
    watch.bridge.hold(steps=8, attack=1)
    _arena_until(watch, lambda s: s["watch"] >= 0 and s["watch"] != before, 6)
    # An older and an equal revision must not replace the displayed banner.
    _exec(late, 'JSON j; j.getRoot() = arena_state; j.getRoot()["banner"] = JSONValue("STALE"); '
                'string ids; for(uint i=0;i<arena_ids.length();++i) ids += " #" + arena_ids[i]; '
                'for(int n=0;n<2;++n) ReceiveState("ohl arena state 1 " + (arena_seq-n) + ids + " " + j.writeString());')
    assert _arena_view(late)["banner"] != "STALE"
    _ko_own(first)
    second = _agree(peers, 3, 2)
    _arena_until(late, lambda s: s["watch"] == -1 and s["phase"] == 2, 8)
    assert any(r["points"] == 1 for r in second[0]["fighters"]), second
    assert any(r["name"] == "Fighter Number 2" for r in second[2]["fighters"])
    _lobby(host, op="back")
    assert _wait(lambda: all(_lobby(i)["in_camp"] for i in peers), 90)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60)
    watch.bridge.call("disconnect")
    assert _wait(lambda: len(_snap(host)["roster"]) == 3 and not watch.bridge.status()["online"]["active"], 25)
    _card(host, dict(card, late="spectator"))
    _launch(host, first, late)
    _arena_until(host, lambda s: s["phase"] == 2)
    join(ctx, host, watch)
    _agree(peers, 3, 1)
    _arena_until(watch, lambda s: s["me"] == -1 and s["watch"] >= 0, 8)
    return {"passed": True, "metrics": {"peers": 4, "late": ["player", "spectator"]}, "notes": []}


def lobby_arena_revive(ctx):
    card = dict(ARENA_CARD, teams=2, weapons="none")
    host = _camp(ctx, card)
    ally, enemy = ctx.instance("client1"), ctx.instance("client2")
    for guest in ally, enemy:
        join(ctx, host, guest)
    for inst, side in ((host, 1), (ally, 1), (enemy, 2)):
        _request(inst, "team", side)
    assert _wait(lambda: sorted(m["team"] for m in _snap(host)["roster"]) == [1, 1, 2], 8)
    _launch(host, ally, enemy)
    _arena_until(host, lambda s: s["phase"] == 2)
    me, other = host.bridge.me()["id"], ally.bridge.me()["common_id"]
    # Put a genuine downed ally in reach, then exercise the timer and host completion path.
    _exec(host, f'Online_PlaceAvatar({other}, ReadCharacterID({me}).position + vec3(0.7f,0,0), vec3(0));')
    time.sleep(1)
    _ko_own(ally)
    _arena_until(host, lambda s: sum(r["up"] for r in s["fighters"]) == 2)
    host.bridge.hold(crouch=1, grab=1)
    time.sleep(3.5)
    host.bridge.release_all()
    host.bridge.call("exec", target="level", code=f'ReviveDo({me}, {other});')
    time.sleep(1)
    assert ally.bridge.me()["knocked_out"] != 0 and _arena_view(host)["phase"] == 2
    _exec(host, "round_cap = 3.0f;")
    _arena_until(host, lambda s: s["round"] == 2 and s["phase"] == 2)
    # Everyone is standing in round two, so two against one at the horn.
    result = _arena_until(host, lambda s: s["round"] == 2 and s["phase"] == 3)
    assert all(r["points"] == (1 if r["side"] == 1 else 0) for r in result["fighters"]), result
    return {"passed": True, "metrics": {"revived": False, "cap_winner": result["banner"]}, "notes": []}


def lobby_arena_hud(ctx):
    from .online_mod_suite import OVERHAUL
    names = ["Mountain Mountain Rabbit", "Wandering Winter Warrior", "Wild Waterfall Wanderer"]
    peers = [ctx.instance("host" if not i else f"client{i}", width=w, height=w*9//16,
                          keys={"playername": names[i]}, mods=[OVERHAUL])
             for i, w in enumerate((800, 1280, 1920))]
    host = peers[0]
    _lobby(host, op="open", camp=CAMP, card=dict(ARENA_CARD, teams=4, bots=8, match="minutes",
                                                  limit=5, weapons="none"))
    wait_loaded(host)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60)
    for guest in peers[1:]:
        join(ctx, host, guest)
    _launch(*peers)
    _arena_until(host, lambda s: s["phase"] == 2)
    _exec(host, 'for(uint i=0;i<bots.length();++i) ReadCharacterID(bots[i]).ReceiveScriptMessage("set_combat_allowed false");')
    for i in peers:
        _ko_own(i)
    for i in peers:
        view = _arena_until(i, lambda s: s["watch"] >= 0 and sum(r["up"] for r in s["fighters"]) == 5)
        assert len(view["fighters"]) == 8 and all(r["bot"] or r["name"] in names for r in view["fighters"]), view
        assert any(r["bot"] and r["name"].startswith("Bot ") for r in view["fighters"]), view
        assert _wait(lambda: any(c["id"] == view["watch"] and math.dist(c["pos"], i.bridge.status()["camera_pos"]) < 7
                                 for c in _chars(i)), 5), view
        ctx.shot(i, "watch")
        i.bridge.hold(tab=1)
        _arena_until(i, lambda s: s["tab"], 5)
        ctx.shot(i, "scores")
        i.bridge.release_all()
    _exec(host, 'Show("Team 2 wins the round!");')
    for i in peers:
        _arena_until(i, lambda s: not s["tab"] and s["banner"].startswith("Team 2"))
        ctx.shot(i, "banner")
    return {"passed": True, "metrics": {"resolutions": [800, 1280, 1920], "fighters": 8}, "notes": []}


def lobby_arena_bots_wake(ctx):
    """First round of the first match: the bots go for the host at "Fight!" without being hit first
    (they were told to notice fighters still held static, which the AI ignores), and they stand on
    the ground during the intro (not sunk into it)."""
    stucco = dict(level="Data/Levels/arenas/stucco_courtyard_arena.xml", title="Arena: Stucco Courtyard")
    host = _camp(ctx, dict(ARENA_CARD, bots=4, weapons="none", shields=0, **stucco))
    _launch(host)
    pos = ('string s = ""; for(uint k = 0; k < bots.length(); ++k) { MovementObject@ b = ReadCharacterID(bots[k]); '
           's += b.position.x + "," + b.position.y + "," + b.position.z + ";"; } Log(info, "TEST bots " + s);')

    def bots():
        n = host.log().count("TEST bots ")
        _exec(host, pos)
        assert _wait(lambda: host.log().count("TEST bots ") > n, 6)
        line = [l for l in host.log().splitlines() if "TEST bots " in l][-1].split("TEST bots ", 1)[1]
        return [tuple(float(v) for v in p.split(",")) for p in line.split(";") if p]

    assert _arena_phase(host, 1), "no intro"
    time.sleep(2.5)
    intro = bots()
    ctx.shot(host, "bots_intro")
    assert _arena_phase(host, 2), "no fight"
    time.sleep(4)
    fight = bots()
    moved = [((a[0] - b[0]) ** 2 + (a[2] - b[2]) ** 2) ** 0.5 for a, b in zip(intro, fight)]
    ctx.shot(host, "bots_fight")
    sunk = [b[1] - a[1] for a, b in zip(intro, fight)]
    assert len(moved) == 3 and all(m > 1.0 for m in moved), (moved, sunk, intro, fight)
    assert sum(abs(r) < 0.2 for r in sunk) >= 2, ("sunk during the intro", sunk)  # (one may have climbed steps)
    return {"passed": True, "metrics": {"moved": [round(m, 1) for m in moved], "rise": [round(v, 2) for v in sunk]},
            "notes": []}


def lobby_missing_picture(ctx):
    """A camp card whose picture this machine doesn't have: the camp draws without it, however often
    it's drawn again (the second request got a texture that had failed, and crashed)."""
    host = _camp(ctx, dict(ARENA_CARD, thumb="UI/mainmenu/images/no_such_picture.png"))
    for _ in range(3):
        _exec(host, "ui_dirty = true;")
        time.sleep(0.7)
    ctx.shot(host, "camp")
    assert _snap(host)["state"] == "camp"
    return {"passed": True, "metrics": {"redraws": 3}, "notes": []}


def _level_say(inst, expr, target="level"):
    key = "TEST say "
    n = inst.log().count(key)
    inst.bridge.call("exec", target=target, code=f'Log(warning, "{key}" + {expr});')
    assert _wait(lambda: inst.log().count(key) > n, 8), expr
    return [line for line in inst.log().splitlines() if key in line][-1].split(key, 1)[1].strip()


def _pause(inst, press=""):
    """Opens the pause menu as Esc does (or presses one of its buttons), then what it offers."""
    code = f'imGUI.receiveMessage(IMMessage("{press}"));' if press else 'level.SendMessage("open_menu");'
    inst.bridge.call("exec", target="level", code=code)
    time.sleep(0.8)
    return _level_say(inst, 'PauseKind() + " | " + pause_page + " | " + has_gui + " | " + pause_offered')


def pause_menu(ctx):
    """The main menu's one Singleplayer screen (Continue in it once something was played), and the
    pause menu in each place it opens in: its buttons, its questions, and that they do what they say."""
    shots = {}

    def expect(inst, got, kind, buttons, page="", shown=True):
        shots[f"{inst.name}_{kind}_{page}"] = got
        assert got == f"{kind} | {page} | {str(shown).lower()} | {buttons}", (inst.name, got, kind, buttons)
        ctx.shot(inst, f"{kind}{'_' + page if page else ''}")

    # Single player: nothing played yet, then Continue
    solo = ctx.instance("solo", width=1920, height=1080, keys={"difficulty_preset": "Casual"})
    time.sleep(6)
    ctx.shot(solo, "main")
    solo.bridge.call("menu", script="play_menu.as")
    time.sleep(3)
    ctx.shot(solo, "singleplayer_new")
    solo.bridge.call("exec", target="menu", code=(
        'array<ModLevel>@ l = GetCampaign("com-wolfire-lugaru-campaign").GetLevels(); '
        'GetGlobalSave().SetValue("last_campaign_played", "com-wolfire-lugaru-campaign"); '
        'GetGlobalSave().SetValue("last_level_played", l[0].GetID()); play_menu.resize(0); SetPlayMenuList(); BuildUI();'))
    time.sleep(2)
    ctx.shot(solo, "singleplayer")
    solo.bridge.call("exec", target="menu", code='imGUI.receiveMessage(IMMessage("continue_last"));')
    wait_loaded(solo)
    time.sleep(3)
    expect(solo, _pause(solo), "single", "Resume, Restart level, Cheats, Weather, Settings, Singleplayer, Main menu")
    assert _level_say(solo, "GetMenuPaused()") == "true"
    got = _pause(solo, "pause_resume")
    assert "| false |" in got and _level_say(solo, "GetMenuPaused()") == "false", got
    _pause(solo)
    solo.bridge.call("exec", target="level", code='imGUI.receiveMessage(IMMessage("pause_menu_before"));')
    assert _wait(lambda: solo.bridge.status().get("menu", "").endswith("play_menu.as"), 40), solo.bridge.status().get("menu")
    time.sleep(2)

    # The dressing room (offline, from the Multiplayer menu): it isn't stuck paused after Resume
    solo.bridge.call("menu", script="multiplayer_menu.as")
    time.sleep(3)
    solo.bridge.call("exec", target="menu", code='Online_DressingRoom(CampLevel()); this_ui.SendCallback(CampLevel());')
    wait_loaded(solo)
    time.sleep(3)
    expect(solo, _pause(solo), "dressing", "Resume, Settings, Multiplayer")
    _pause(solo, "pause_resume")
    assert _level_say(solo, "GetMenuPaused()") == "false"
    solo.stop()

    # Online: the camp, a game, the questions
    host = _camp(ctx, dict(ARENA_CARD, bots=4))
    guest = ctx.instance("client1", width=1280, height=720, keys={"playername": "Guest Fighter"})
    join(ctx, host, guest)
    assert _wait(lambda: len(_snap(guest)["roster"]) == 2, 15)
    invite = "Invite friends, " if _level_say(host, "Online_HasFriendInviteOverlay()") == "true" else ""
    expect(host, _pause(host), "camp_host", f"Resume, {invite}Settings, Close camp")
    expect(host, _pause(host, "pause_end"), "camp_host", "Close camp, Cancel", page="end")
    assert "camp_host |  | true" in _pause(host)  # (Esc on a question: the buttons again)
    assert "| false |" in _pause(host, "pause_resume")
    expect(guest, _pause(guest), "camp_guest", f"Resume, {invite}Settings, Leave camp")
    _pause(guest, "pause_resume")
    _launch(host, guest)
    assert _arena_phase(host, 2), "no fight"
    expect(guest, _pause(guest), "game_guest", f"Resume, {invite}Settings, Leave game")
    _pause(guest, "pause_resume")
    expect(host, _pause(host), "game_host", f"Resume, Restart level, Back to camp, Cheats, Weather, {invite}Settings, End session")
    expect(host, _pause(host, "pause_restart"), "game_host", "Restart, Cancel", page="restart")
    assert "game_host |  | true" in _pause(host, "pause_cancel")
    expect(host, _pause(host, "pause_camp"), "game_host", "Back to camp, Cancel", page="camp")
    host.bridge.call("exec", target="level", code='imGUI.receiveMessage(IMMessage("pause_camp_yes"));')
    assert _wait(lambda: all(_lobby(i)["in_camp"] for i in (host, guest)), 60)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what="camp again")
    assert _wait(lambda: _lobby(guest)["in_camp"], 30)
    time.sleep(3)
    # The guest leaves with the host's menu open: its list and its questions follow
    _pause(host)
    _pause(host, "pause_end")
    _pause(guest)
    guest.bridge.call("exec", target="level", code='imGUI.receiveMessage(IMMessage("pause_leave"));')
    assert _wait(lambda: len(_snap(host)["roster"]) == 1, 30)
    time.sleep(1.5)
    got = _level_say(host, 'PauseKind() + " | " + pause_page + " | " + pause_offered')
    assert got == f"camp_host |  | Resume, {invite}Settings, Close camp", got
    assert _wait(lambda: guest.bridge.status().get("menu", "").endswith("mainmenu.as"), 40), guest.bridge.status().get("menu")
    host.bridge.call("exec", target="level", code='imGUI.receiveMessage(IMMessage("pause_end"));')  # (alone: no question)
    assert _wait(lambda: not host.bridge.status()["online"]["active"], 30)
    errors = {i.name: _menu_errors(i)[:3] for i in (host, guest) if _menu_errors(i)}
    assert not errors, errors
    return {"passed": True, "metrics": {"menus": len(shots)}, "notes": list(shots.values())}


def gameplay_native(ctx):
    """What was the Overhaul mod, in the game: an old copy of the mod is left out; the Insane difficulty
    has its AI and the others don't; its settings, the HUD's and the camera's are pages in Settings and
    Reset puts them back; Cheats and Weather are screens of the pause menu (and of their key), every kind of
    button does its work; online the host decides who may cheat and with what."""
    old_mod = ctx.out_dir + "/overhaul"
    os.makedirs(old_mod + "/Data/Scripts", exist_ok=True)
    open(old_mod + "/mod.xml", "w").write('<?xml version="1.0" ?><Mod><Id>crxhvrd-overhaul</Id><Name>Overhaul</Name><Category>Gameplay</Category>'
        '<Thumbnail>Data/a.png</Thumbnail><Description>old</Description><Version>0.1.0</Version><Author>a</Author>'
        '<SupportedVersion>*</SupportedVersion></Mod>')
    open(old_mod + "/Data/Scripts/aschar.as", "w").write("this would break every character")
    solo = ctx.instance("solo", width=1920, height=1080, mods=[old_mod])
    time.sleep(6)
    assert "The Overhaul mod is part of the game" in solo.log(), "the old mod wasn't left out"
    solo.bridge.call("menu", script="difficulty_menu.as")
    time.sleep(2.5)
    solo.bridge.call("exec", target="menu", code='IMMessage m("run_file"); m.addString(""); m.addInt(3); imGUI.receiveMessage(m);')
    time.sleep(1)
    ctx.shot(solo, "difficulty")
    solo.bridge.call("exec", target="menu", code='imGUI.receiveMessage(IMMessage("Continue"));')
    time.sleep(2.5)
    say = lambda e: _level_say(solo, e, target="menu")
    solo.bridge.call("menu", script="main_menu_settings.as")
    time.sleep(2.5)
    assert say('GetConfigValueString("difficulty_preset") + " " + GetConfigValueBool("insane_ai")') == "Insane true"
    for screen, pages in (("Game", [""]), ("Insane AI", ["Fighting", "Thinking"]), ("HUD", [""]),
                          ("Camera", ["View", "Feel", "Dynamic", "Finishers"])):
        for page in pages:
            solo.bridge.call("exec", target="menu", code=f'settings_page = "{page}"; SwitchSettingsScreen("{screen}");')
            time.sleep(0.8)
            ctx.shot(solo, f"settings_{screen.replace(' ', '_')}_{page}")
    press = lambda m, t="": solo.bridge.call("exec", target="menu", code=f'IMMessage m("{m}"); m.addString("{t}"); imGUI.receiveMessage(m);')
    press("settings_page", "View")
    time.sleep(0.5)
    press("camera_preset", "Tactical")
    time.sleep(0.5)
    assert say('GetConfigValueFloat("ocam_distance")') == "4.5"
    press("reset_page")
    time.sleep(0.5)
    assert say('GetConfigValueFloat("ocam_distance") + " " + GetConfigValueFloat("chase_camera_fov")') == "2 90"
    press("switch_category", "Insane AI")
    time.sleep(0.5)

    # In a level: the AI follows the difficulty
    solo.bridge.call("menu", script="play_menu.as")
    time.sleep(2)
    solo.bridge.call("exec", target="menu", code=(
        'SetCampaignID("com-wolfire-lugaru-campaign"); array<ModLevel>@ l = GetCampaign("com-wolfire-lugaru-campaign").GetLevels(); '
        'for(uint i = 0; i < l.length(); ++i) if(l[i].GetID() == "raider_camp") LoadLevelID(l[i].GetID());'))
    wait_loaded(solo)
    time.sleep(4)
    count = ('string s; int on = 0, all = 0; for(int i = 0; i < GetNumCharacters(); ++i) { MovementObject@ c = ReadCharacter(i); '
             'if(c.controlled || !c.HasVar("aio_on")) continue; ++all; if(c.GetBoolVar("aio_on")) ++on; } '
             'Log(warning, "TEST ai " + on + " " + all);')

    def ai():
        solo.bridge.call("exec", target="level", code=count)
        assert _wait(lambda: "TEST ai" in solo.log(), 6)
        return [int(v) for v in [l for l in solo.log().splitlines() if "TEST ai " in l][-1].split("TEST ai ")[1].split()]

    on, everyone = ai()
    assert everyone > 1 and on == everyone, ("Insane", on, everyone)
    ctx.shot(solo, "level")
    solo.bridge.call("exec", target="level", code='SetConfigValueString("difficulty_preset", "Expert");')
    time.sleep(1.5)
    assert ai() == [0, everyone], ("Expert", ai())
    _pause(solo)
    ctx.shot(solo, "pause")
    shown = lambda: _level_say(solo, 'cheat_menu + " | " + current_screen + " | " + has_gui + " | " + GetMenuPaused()')
    press = lambda m, n=0, t="": (solo.bridge.call("exec", target="level",
        code=f'IMMessage m("{m}"); m.addInt({n}); m.addString("{t}"); imGUI.receiveMessage(m);'), time.sleep(0.6))
    esc = lambda: (solo.bridge.call("exec", target="level", code='level.SendMessage("open_menu");'), time.sleep(0.8))
    me = solo.bridge.me()["id"]
    of_me = lambda e: _level_say(solo, f"ReadCharacterID({me}).{e}")
    _pause(solo, "pause_cheats")
    assert shown() == "Cheats | Protection | true | true", shown()
    pages = _level_say(solo, 'join(other_pages, ",")').split(",")
    assert pages == ["Protection", "Strength", "Movement", "Character", "Colours", "Weapons", "Enemies", "World", "Options"], pages
    for page in pages:
        press("switch_category", t=page)
        ctx.shot(solo, "cheats_" + page.lower())
        assert shown().split(" | ")[1] == page, shown()
    # Each kind of button, and its answer at the bottom of the page
    status = lambda: _level_say(solo, "cheat_status_shown")
    press("switch_category", t="Protection")
    press("option_changed", t="God mode")
    assert _level_say(solo, 'GetConfigValueBool("otr_god")') == "true"  # (the character reads it once the game goes on)
    press("cheat_heal")
    assert status() == "Healed.", status()
    press("cheat_reset")
    assert _level_say(solo, 'GetConfigValueBool("otr_god")') == "false"
    press("switch_category", t="Strength")  # (let go near normal, a slider takes it)
    solo.bridge.call("exec", target="level", code='SetConfigValueFloat("otr_attack_damage", 1.1f);')
    time.sleep(0.5)
    assert _level_say(solo, 'GetConfigValueFloat("otr_attack_damage")') == "1"
    press("switch_category", t="Character")
    press("cheat_species", t="Cat")
    press("cheat_skin", 1)
    assert _wait(lambda: "male_cat" in of_me("char_path"), 5), of_me("char_path")
    assert status() == "You are now: Male cat.", status()
    assert _wait(lambda: _level_say(solo, "GetMenuPaused()") == "true", 5), "still running"  # (it ran on for a moment, to show it)
    ctx.shot(solo, "became_cat")
    press("switch_category", t="Colours")
    solo.bridge.call("exec", target="level", code='SetConfigValueFloat("otr_edit_red", 0.9f); SetConfigValueFloat("otr_edit_green", 0.1f);')
    time.sleep(0.6)
    colour = _level_say(solo, f"ReadObjectFromID({me}).GetPaletteColor(cheat_colour_slot).x")
    assert abs(float(colour) - 0.9) < 0.02, colour
    ctx.shot(solo, "coloured")
    press("cheat_random")
    press("switch_category", t="Weapons")
    press("cheat_weapon", 0)
    assert status().startswith("Knife"), status()
    press("switch_category", t="Enemies")
    solo.bridge.call("exec", target="level", code='IMMessage m("option_changed"); m.addString("How many"); m.addString("3"); imGUI.receiveMessage(m);')
    time.sleep(0.6)
    ctx.shot(solo, "how_many")
    press("ui_element_clicked", t="Side")
    ctx.shot(solo, "list_open")
    press("close_all_open_menus")
    chars = int(_level_say(solo, "GetNumCharacters()"))
    press("cheat_spawn", 0)
    assert _wait(lambda: int(_level_say(solo, "GetNumCharacters()")) == chars + 3, 15), "spawned"
    ctx.shot(solo, "spawned")
    press("cheat_spawn", 1)
    assert status() == "Removed 3 spawned characters.", status()
    press("cheat_everyone", 0)
    assert status().startswith("Knocked out"), status()
    esc()  # (back to the pause menu it came from)
    assert shown().startswith("| ") and _level_say(solo, "pause_offered").startswith("Resume"), shown()
    _pause(solo, "pause_weather")
    assert shown() == "Weather | Weather | true | true", shown()
    press("weather_kind", 3)
    time.sleep(0.5)
    ctx.shot(solo, "weather")
    press("switch_category", t="Time of day")
    press("option_changed", t="Set the time of day")
    press("weather_time", 4)
    time.sleep(1)
    ctx.shot(solo, "weather_dusk")
    assert _level_say(solo, 'GetConfigValueInt("ow_kind") + " " + GetConfigValueFloat("ow_hour")').startswith("3 17.6")
    esc()
    _pause(solo, "pause_resume")
    assert _level_say(solo, "has_gui + \" \" + GetMenuPaused()") == "false false"
    # Its key: straight from the game, and back to it
    solo.bridge.call("exec", target="level", code="CheatMenuKeyPressed();")
    time.sleep(0.8)
    assert shown() == "Weather | Time of day | true | true", shown()
    esc()
    assert shown().endswith("false | false"), shown()
    _pause(solo)
    _pause(solo, "pause_settings")  # (the settings are themselves again)
    assert _level_say(solo, 'other_title + category_elements[0].name') == "Screen"
    ctx.shot(solo, "settings_after")
    esc()
    _pause(solo, "pause_resume")
    errors = _menu_errors(solo)[:3]
    assert not errors, errors
    solo.stop()

    # Online: nobody's cheats but the host's, then chosen groups for everyone
    card = dict(ARENA_CARD, bots=4, skill=3, weapons="none")
    host = _camp(ctx, card)
    guest = ctx.instance("client1", keys={"playername": "Guest Fighter", "otr_god": "true", "otr_speed": "2.0", "otr_attack_damage": "5.0"})
    join(ctx, host, guest)
    assert _wait(lambda: len(_snap(guest)["roster"]) == 2 and _snap(guest)["card"]["skill"] == 3, 15)
    _launch(host, guest)
    assert _arena_phase(host, 2), "no fight"
    assert _level_say(host, 'GetConfigValueBool("insane_ai")') == "true"  # (the card's bot skill)

    def mine():
        me = guest.bridge.me()["id"]
        return _level_say(guest, f'ReadCharacterID({me}).GetIntVar("otr_net_groups") + " " + ReadCharacterID({me}).GetBoolVar("otr_god") + " " + '
                                 f'ReadCharacterID({me}).GetFloatVar("otr_speed") + " " + ReadCharacterID({me}).GetFloatVar("otr_attack_damage")')

    assert _wait(lambda: mine() == "0 false 1 1", 10), mine()
    assert "Cheats" not in _pause(guest)
    host.bridge.call("exec", target="level", code='SetConfigValueInt("otr_mp_who", 1); SetConfigValueInt("otr_mp_groups", 4);')
    assert _wait(lambda: mine() == "4 false 2 1", 10), mine()
    assert _wait(lambda: "Cheats" in _level_say(guest, "pause_offered"), 6), _level_say(guest, "pause_offered")
    _pause(guest, "pause_cheats")
    pages = lambda i: _level_say(i, 'cheat_menu + ": " + join(other_pages, ",")')
    assert pages(guest) == "Cheats: Movement,Online,Options", pages(guest)
    ctx.shot(guest, "cheats_guest")
    host.bridge.call("exec", target="level", code='SetConfigValueInt("otr_mp_who", 2);')  # (chosen players: none chosen)
    assert _wait(lambda: mine() == "0 false 1 1", 10), mine()
    assert _wait(lambda: pages(guest) == "Cheats: Online,Options", 6), pages(guest)  # (taken back while it is open)
    # The host's page: that one player, then one more kind
    _pause(host)
    _pause(host, "pause_cheats")
    host.bridge.call("exec", target="level", code='IMMessage m("switch_category"); m.addString("Online"); imGUI.receiveMessage(m);')
    time.sleep(0.8)
    listed = _level_say(host, 'StorageGetString("cheat_players")')
    assert "Guest Fighter" in listed, listed
    for message, number in (("cheat_player", listed.split()[0]), ("cheat_group", 1)):
        host.bridge.call("exec", target="level", code=f'IMMessage m("{message}"); m.addInt({number}); imGUI.receiveMessage(m);')
        time.sleep(0.6)
    assert _wait(lambda: mine() == "5 true 2 1", 10), mine()
    assert _wait(lambda: pages(guest) == "Cheats: Protection,Movement,Online,Options", 6), pages(guest)
    ctx.shot(host, "cheats_host")
    errors = {i.name: _menu_errors(i)[:3] for i in (host, guest) if _menu_errors(i)}
    assert not errors, errors
    return {"passed": True, "metrics": {"enemies": everyone}, "notes": []}


def menu_drag(ctx):
    """A pad followed by a click at rest, then dragging outside both tracks."""
    ui = ctx.instance("solo", width=1024, height=576)
    call = ui.bridge.call
    call("menu", script="main_menu_settings.as")
    time.sleep(1.2)
    call("exec", target="menu", code='SwitchSettingsScreen("Controls");')
    time.sleep(0.5)
    # Read the visible geometry, including the menu's current UI scale.
    call("exec", target="menu", code="""
        for(uint i = 0; i < gui_elements.size(); ++i) {
            if(cast<Slider@>(gui_elements[i]) is null && cast<ScrollBar@>(gui_elements[i]) is null) continue;
            IMContainer@ p = gui_elements[i].parent;
            Log(warning, "Drag track " + p.getScreenPosition().x + " " + p.getScreenPosition().y
                + " " + p.getSizeX() * screenMetrics.GUItoScreenXScale
                + " " + p.getSizeY() * screenMetrics.GUItoScreenYScale);
        }""")
    assert _wait(lambda: ui.log().count("Drag track ") >= 2, 10)
    tracks = [list(map(float, row.split("Drag track ")[1].split()))
              for row in ui.log().splitlines() if "Drag track " in row]

    def mouse(x, y, **kwargs):
        call("mouse", pos=[round(x), round(y)], **kwargs)

    def say(expr):
        return _level_say(ui, expr, target="menu")

    def sensitivity():
        return float(say('GetConfigValueFloat("mouse_sensitivity")'))

    x, y, width, height = tracks[0]
    cx, cy = x + width / 2, y + height / 2
    call("pad", plug=True)
    mouse(cx, cy)
    call("pad", button=12, frames=3)
    assert say("controller_active") == "true"
    mouse(cx, cy, down=1)
    assert say("controller_active") == "false" and int(say("active_slider")) >= 0
    initial = sensitivity()
    mouse(x + width + 30, cy - 35)
    assert abs(sensitivity() - 2.5) < 0.001
    mouse(x - 25, cy + 100)
    assert abs(sensitivity() - 0.01) < 0.001
    mouse(cx, cy, up=1)
    mouse(x + width, cy)
    assert int(say("active_slider")) == -1 and abs(initial - sensitivity()) < 0.005

    x, y, width, height = tracks[-1]
    mouse(x + width / 2, y + 5, down=1)
    mouse(x - 50, y + height + 15)
    last = int(say("show_keybinds_offset"))
    assert last > 0 and last == int(say("(int(keyboard_keybinds.size()) - kMaxShownKeybinds)"))
    mouse(x - 50, y - 10, up=1)
    assert int(say("show_keybinds_offset")) == 0
    ctx.shot(ui, "controls")
    assert "Caught an exception" not in ui.log()
    return {"passed": True, "metrics": {"last_row": last}, "notes": []}


def lobby_variants(ctx):
    """Edit a map twice, choose the first build, and play it on a guest without a copy."""
    from pathlib import Path
    host = _camp(ctx, dict(ARENA_CARD, bots=2, skill=3, limit=5), 1024)

    def message(name):
        _exec(host, f'HandleMessage(IMMessage("{name}"));')

    def say(expr):
        return _level_say(host, expr, "level_specific")

    def save(name):
        _exec(host, f'preset_name.input_text = "{name}"; HandleMessage(IMMessage("preset_save"));')

    original = ARENA_CARD["level"]
    rules = Path(host.writedir) / "Data/OvergrowthOnline/lobby_rules/arena/Duels.json"
    message("presets")
    message("rule_sets")
    ctx.shot(host, "rules_empty")
    save("Duels")
    saved = json.loads(rules.read_text())
    assert saved["skill"] == 3 and saved["limit"] == 5 and "level" not in saved, saved
    _card(host, dict(ARENA_CARD, bots=4, skill=1, limit=3))
    message("rule_sets")
    save("Duels")
    assert say("confirm_op") == "replace" and json.loads(rules.read_text()) == saved
    message("pick_close")
    assert say("picker") == "presets" and json.loads(rules.read_text()) == saved
    message("preset_delete 0")
    ctx.shot(host, "confirm_delete")
    message("preset_cancel")
    assert rules.exists()
    message("pick_close")

    message("map_builds")
    assert say("map_original") == original
    message("edit_build")
    assert _snap(host)["card"]["mode"] == "build"
    _launch(host)
    assert _wait(lambda: host.bridge.call("build")["editor_open"], 30)
    for title in ("First", "Second"):
        path = Path(host.writedir) / f"Data/Levels/{title}.xml"
        assert host.bridge.call("build", save_to=str(path))["save_to_ok"]
        assert f"<VariantOf>{original}</VariantOf>" in path.read_text(errors="replace")[:8192]
    assert host.bridge.call("build", editor=False)["editor_ok"]
    _lobby(host, op="back")
    assert _wait(lambda: _lobby(host)["in_camp"] and "camp_lake" in _level(host).lower(), 90)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what="return to camp")
    if _snap(host)["state"] == "results":
        _request(host, "gather", "")
    assert _wait(lambda: _snap(host)["state"] == "camp", 20)

    _card(host, dict(ARENA_CARD, bots=4, skill=1, limit=3))
    message("map_builds")
    ctx.shot(host, "builds")
    assert say("map_builds.length()") == "3"
    message("use_build 1")
    selected = _snap(host)["card"]
    assert selected["level"] == "Data/Levels/First.xml" and selected["variant_of"] == original, selected
    message("rule_sets")
    message("preset_load 0")
    card = _snap(host)["card"]
    assert card["level"] == selected["level"] and card["variant_name"] == "First", card
    assert card["skill"] == 3 and card["limit"] == 5 and card["bots"] == 2, card
    message("rule_sets")
    message("preset_delete 0")
    message("preset_confirm")
    assert not rules.exists()
    message("presets")
    save("Custom")
    message("map_builds")
    message("use_build 0")
    assert _snap(host)["card"]["level"] == original and not _snap(host)["card"]["variant_of"]
    message("presets")
    message("preset_load 3")
    assert _snap(host)["card"] == card
    ctx.shot(host, "selected")
    guest = ctx.instance("client1", width=800, height=450)
    join(ctx, host, guest)
    assert _wait(lambda: _snap(guest)["card"] == card and len(_snap(host)["roster"]) == 2, 20)
    _launch(host, guest)
    assert "_online/first.xml" in _level(guest).lower(), _level(guest)
    assert _wait(lambda: all("online_arena.as" in i.log() for i in (host, guest)), 20)
    return {"passed": True, "metrics": {"builds": 3, "guest": _level(guest)}, "notes": []}
