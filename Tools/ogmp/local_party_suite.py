"""Two connections, each with a keyboard and an extra local gamepad."""
import json
import math
import time

from .arena_suite import Log
from .lobby_suite import ARENA_CARD, CAMP, STORY_CARD, _lobby, _level, _wait, join, wait_loaded


def local_party(ctx, story=False):
    metrics = {}
    host = ctx.instance("host", width=960, height=540)
    card = json.loads(STORY_CARD) if story else ARENA_CARD
    _lobby(host, op="open", camp=CAMP, card=card)
    wait_loaded(host)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what="host session")

    def roster(p):
        return _lobby(p)["snapshot"]["roster"]

    def action(p, name):
        p.bridge.call("exec", target="level_specific", code='Online_CampAction("locals", 0, "' + name + '");')

    def pair(p, seats):
        p.bridge.call("pad", plug=True)
        time.sleep(0.6)
        assert len(roster(host)) == seats-1, "Hotplug added a player"
        action(p, "add")
        p.bridge.call("pad", button=0, frames=3)
        assert _wait(lambda: len(roster(p)) == seats, 15), ("Pairing", p.name, roster(p), roster(host))
        members = [r for r in roster(p) if r["id"] != r["leader"]]
        assert len(members) == seats // 2
        return members[-1]["id"]

    host_pad = pair(host, 2)
    client = ctx.instance("client1", width=960, height=540)
    join(ctx, host, client)
    peers = (host, client)
    assert _wait(lambda: len(roster(client)) == 3, 25), roster(client)
    client_pad = pair(client, 4)
    assert _wait(lambda: all(len(p.bridge.state()) == 4 for p in peers), 20)
    assert host_pad != client_pad
    leaders = [m["leader"] for m in roster(host)]
    assert len(set(leaders)) == 2 and leaders.count(0) == 2, leaders
    metrics["leaders"] = leaders
    # Party IDs are not transport addresses. A guest cannot change
    # someone else's local seats or skip the step-by-step admit check.
    _lobby(client, op="request", kind="seats", value="4")
    _lobby(client, op="request", kind="seats", value="2")
    def seated(peer):
        site = _lobby(peer)["snapshot"]["site"]
        if not site.get("fire"):
            return False
        fire = [float(x) for x in site["fire"].split()]
        positions = [c["pos"] for c in peer.bridge.state()]
        return (len(positions) == 4 and all(math.dist(p, fire) < 4.5 for p in positions)
                and all(math.dist(p, q) > 0.4 for i, p in enumerate(positions) for q in positions[:i]))

    assert _wait(lambda: all(seated(p) for p in peers), 45), [p.bridge.state() for p in peers]
    for p in peers:
        scan = p.bridge.call("nan_scan")
        assert not scan["characters"], scan["characters"]
    ctx.shot(host, "paired")
    host.bridge.call("exec", target="level_specific", code='HandleMessage(IMMessage("people"));')
    time.sleep(0.6)
    ctx.shot(host, "members")
    host.bridge.call("exec", target="level_specific", code='HandleMessage(IMMessage("pick_close"));')
    _lobby(client, op="request", kind="ready", value="1")
    assert _wait(lambda: sum(m["ready"] for m in roster(host)) == 2, 8), roster(host)
    _lobby(host, op="request", kind="ready", value="1")
    assert _wait(lambda: all(m["ready"] for m in roster(client)), 8)
    started = _lobby(host, op="start")
    assert started["started"], started
    assert _wait(lambda: all(card["level"].lower() in _level(p).lower() for p in peers), 90)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what=card["mode"])
    if story:
        from .coop_story_suite import _skip_dialogues
        _skip_dialogues(host)
    else:
        messages = Log(host)
        assert _wait(lambda: "ohl arena fight" in messages.drain(), 90), "Arena did not begin"

    def locals_by_pad(p):
        return {c["controller_id"]: c for c in p.bridge.state() if c["controlled"] and not c["remote"]}

    def players(p):
        return [c for c in p.bridge.state() if c["controlled"]]

    assert _wait(lambda: all(set(locals_by_pad(p)) == {0, 1} and len(players(p)) == 4 for p in peers), 30)
    baseline = []
    for p in peers:
        ctx.shot(p, "split")
        chars = players(p)
        own = locals_by_pad(p)
        scan = p.bridge.call("nan_scan")
        assert not scan["characters"], scan["characters"]
        assert len(chars) == 4 and own[1]["camera_id"] == 1, chars
        assert len(set(c["controller_id"] for c in chars)) == 4
        metrics[p.name] = [c["common_id"] for c in own.values()]
        baseline.append(own)
    shared = set(metrics[host.name] + metrics[client.name])
    assert len(shared) == 4 and all({c["common_id"] for c in players(p)} == shared for p in peers)
    # The story chapter can start in a cutscene. Test free movement in the arena.
    if not story:
        for p, before in zip(peers, baseline):
            p.bridge.call("pad", axis=1, value=-1)
            assert _wait(lambda: math.dist(locals_by_pad(p)[1]["pos"], before[1]["pos"]) > 1, 20), (p.name, before[1]["pos"], locals_by_pad(p)[1]["pos"])
            p.bridge.call("pad", axis=1, value=0)
            assert math.dist(locals_by_pad(p)[0]["pos"], before[0]["pos"]) < 0.8, "Pad moved leader"
            assert _wait(lambda: any(c["common_id"] == before[1]["common_id"] and math.dist(c["pos"], before[1]["pos"]) > .7 for c in (client if p == host else host).bridge.state()), 12), "Guest movement not replicated"

    _lobby(host, op="back")
    assert _wait(lambda: all(_lobby(p)["in_camp"] and "camp_lake" in _level(p).lower() for p in peers), 90)
    host.bridge.wait(lambda: host.bridge.call("start_session")["started"], 60, what="camp return")
    assert _wait(lambda: all(len(p.bridge.state()) == 4 and len(roster(p)) == 4 for p in peers), 20)
    if _lobby(host)["state"] == "results":
        _lobby(host, op="request", kind="gather", value="")
    assert _wait(lambda: all(_lobby(p)["state"] == "camp" for p in peers), 15)
    action(client, "remove")
    assert _wait(lambda: all(len(roster(p)) == 3 for p in peers), 12), roster(client)
    assert _wait(lambda: len(host.bridge.state()) == 3 and len(client.bridge.state()) == 3, 15), "Stale avatar after removal"
    assert set(r["id"] for r in roster(host)) == set(leaders + [host_pad])
    for p in peers:
        assert "Caught an exception" not in p.log()
        assert "[e][as]" not in p.log()
    client.stop()
    assert _wait(lambda: len(roster(host)) == 2, 25), roster(host)
    action(host, "remove")
    assert _wait(lambda: len(roster(host)) == 1 and len(host.bridge.state()) == 1, 12), roster(host)
    return {"passed": True, "metrics": metrics, "notes": []}


def local_four(ctx):
    """Three extra controllers, including a mid-game reconnect in a middle seat."""
    from .lobby_suite import _camp, _exec, _launch, _snap

    host = _camp(ctx, ARENA_CARD, 1024)
    for i in range(3):
        host.bridge.call("pad", index=i, plug=True)
        _exec(host, 'Online_CampAction("locals", 0, "add");')
        host.bridge.call("pad", index=i, button=0, frames=3)
        assert _wait(lambda: len(_snap(host)["roster"]) == i + 2, 20), _snap(host)["roster"]
    assert all(r["leader"] == 0 for r in _snap(host)["roster"])
    _launch(host)
    messages = Log(host)
    assert _wait(lambda: "ohl arena fight" in messages.drain(), 90), "Arena did not start"

    def players():
        return {c["controller_id"]: c for c in host.bridge.state() if c["controlled"] and not c["remote"]}

    before = players()
    assert sorted(before) == [0, 1, 2, 3], before
    assert all(i == c["camera_id"] for i, c in before.items())
    ctx.shot(host, "four")
    host.bridge.call("pad", index=1, unplug=True)
    time.sleep(0.8)
    host.bridge.call("pad", index=1, plug=True)
    host.bridge.call("pad", index=1, button=0, frames=3)
    host.bridge.call("pad", index=1, axis=1, value=-1)
    assert _wait(lambda: math.dist(players()[2]["pos"], before[2]["pos"]) > 1.0, 20), "No control after replug"
    host.bridge.call("pad", index=1, axis=1, value=0)
    after = players()
    assert all(after[i]["common_id"] == before[i]["common_id"] for i in range(4))
    assert all(math.dist(after[i]["pos"], before[i]["pos"]) < 0.8 for i in (0, 1, 3)), "Pad affected neighbor"
    assert "Caught an exception" not in host.log() and "[e][as]" not in host.log()
    return {"passed": True, "metrics": {"local_players": len(after)}, "notes": []}
