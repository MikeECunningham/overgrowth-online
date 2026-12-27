"""Run both controllers, a legacy AI and a legacy body in separate test profiles.

Use the usual OGMP_EXE and OGMP_EXTRA environment. On Linux start with
unshare -Urn sh -c 'ip link set lo up && python3 -B Tools/test_actor_events.py'.
"""
from pathlib import Path
import os
import base64
import socket
import tempfile

from ogmp import instance, scenarios

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "Data/Scripts"
HANDLER = "bool OnActorEvent(const string &in topic, const vec3 &in pos, float amount, int source, int kind) {"
INTERCEPT = """
    if(topic == "nearby_sound")
        Log(info, "BROADCAST ACTUAL " + this_mo.GetID() + ActorPayload(pos, amount, source, kind));
    if(topic == "test_typed") {
        if(pos != vec3(1.25f, -2.5f, 0.0625f) || amount != 6.125f || source != 145 || kind != -732)
            actor_test_count += 900000;
        actor_test_count += 1;
        this_mo.ReceiveActorEvent("test_nested", pos, amount, source, kind, "test_fallback");
        return true;
    }
    if(topic == "test_nested") { actor_test_count += 2; return true; }
    if(topic == "test_declined") { actor_test_count += 4; return false; }
"""


def change(text, needle, replacement):
    assert text.count(needle) == 1, needle
    return text.replace(needle, replacement)


def prepare(scripts, body, mind):
    text = (SOURCE / "aschar.as").read_text()
    if not body:
        text = change(text, "void AcceptActorEvents() {}", "")
    update = "void Update(int num_frames) {"
    flags = f"{body}, {mind}".lower()
    text = change(text, update, update + f"\n    RunActorTest({flags});")
    test = (ROOT / "test/script/actor_events.as").read_text()
    (scripts / "aschar.as").write_text(text + "\n" + test)
    for name in ("enemycontrol.as", "playercontrol.as"):
        src = (SOURCE / name).read_text()
        enemy = name == "enemycontrol.as"
        if enemy:
            notify = "void NotifySound(int created_by_id, vec3 pos, SoundType type) {"
            src = change(src, notify, notify + "\n    if(created_by_id == -202) { actor_test_heard++; return; }")
        recv = "void MindReceiveMessage(string msg) {"
        src = change(src, recv, recv + """
    Log(info, "BROADCAST ACTUAL " + this_mo.GetID() + " text " + msg);
    if(msg == "test_fallback") { actor_test_count += 8; return; }""")
        typed = change(src, HANDLER, HANDLER + INTERCEPT)
        legacy = change(src, HANDLER, HANDLER.replace("OnActorEvent", "UnusedHandler"))
        (scripts / name).write_text(legacy if enemy and not mind else typed)
        if enemy:
            alternate = legacy if mind else typed
            (scripts / "actor_test_switch.as").write_text(
                alternate + "\nvoid AfterTestSwap() { actor_test_count += 100; }\n"
            )


def run(folder, case, body, mind):
    mod = folder / case / "test-actor-events"
    scripts = mod / "Data/Scripts"
    scripts.mkdir(exist_ok=True, parents=True)
    (mod / "mod.xml").write_text(
        '<Mod><Id>test-actor-events</Id><Name>Actor event test</Name><Category>Gameplay</Category>'
        '<Thumbnail>Data/a.png</Thumbnail><Description>Test actors</Description><Version>0.1.0</Version>'
        '<Author>Test</Author><SupportedVersion>*</SupportedVersion></Mod>')
    (mod / "Data/a.png").write_bytes(base64.b64decode(
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jRZkAAAAASUVORK5CYII="))
    prepare(scripts, body, mind)
    client = instance.Instance(case, level="Data/Levels/stealth_test.xml", mods=[str(mod)],
                               keys={"player_invincible": "true", "tutorials": "false", "difficulty_set": "true"})
    try:
        client.start()
        # The engine buffers script logs until shutdown. Wait for the test
        # actor to get a turn, then flush through normal game teardown.
        client.bridge.wait(lambda: client.bridge.call("status", timeout=120).get("game_time", 0) > 1,
                           150, step=.2, what=case)
    except Exception:
        console = Path(client.dir, "console.log")
        if console.exists():
            print(console.read_text(errors="replace")[-1800:])
        raise
    finally:
        client.stop()
    log = client.log()
    console = Path(client.dir, "console.log")
    if console.exists():
        log += console.read_text(errors="replace")
    errors = scenarios.script_errors(client)
    if "ACTOR-PASS" not in log or "ACTOR-FAIL" in log or errors:
        messages = [line for line in log.splitlines() if "ACTOR-" in line]
        raise AssertionError((case, messages, errors, log[-600:]))
    start = log.index("BROADCAST BEGIN")
    lines = log[start:log.index("BROADCAST END", start)].splitlines()
    expected = [s.split("BROADCAST EXPECT ")[1].strip() for s in lines if "BROADCAST EXPECT " in s]
    actual = [s.split("BROADCAST ACTUAL ")[1].strip() for s in lines if "BROADCAST ACTUAL " in s]
    assert len(expected) >= 2 and expected == actual, (case, expected, actual)
    if body and not mind:
        assert {s.split()[1] for s in actual} == {"text", "typed"}, (case, actual)
    print(case, "passed with", len(actual), "ordered deliveries")


if __name__ == "__main__":
    if os.name != "nt" and {name for _, name in socket.if_nameindex()} != {"lo"}:
        raise SystemExit("Run in a private network namespace with loopback up")
    with tempfile.TemporaryDirectory(prefix="actor-events-") as scratch:
        instance.RUN_DIR = str(Path(scratch, "profiles"))
        for args in (("typed", True, True), ("legacy-mind", True, False), ("legacy-body", False, True)):
            run(Path(scratch), *args)
