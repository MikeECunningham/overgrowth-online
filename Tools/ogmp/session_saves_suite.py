"""Host disk saves, card thumbnails, Continue and an editable restored lobby."""

import json
import shutil
import time
from pathlib import Path

from .campaign_scaling_suite import RENDER_KEYS
from .mode_settings_suite import _probe as menu_probe
from .newcampaign_local_suite import CAMPAIGN, FIRST, _code, _join_pad, _probe, _ready, _skip
from .scenarios import script_errors


def versus_inventory(ctx):
    from .mode_settings_suite import _code as execute, _probe as probe
    mode = "com-wolfire-versus"
    level = "Data/Levels/wolfire_versus/22_grass_beach.xml"
    host = ctx.instance("versus_save_host", width=960, height=640, keys={**RENDER_KEYS, "mp_port":"29898"})
    guest = ctx.instance("versus_save_guest", keys={**RENDER_KEYS, "mp_port":"29899"})
    peers = (host, guest)
    def wait(fn, message):
        return host.bridge.wait(fn, 35, what=message)
    def roster(peer):
        return peer.bridge.status()["online"]["players"]
    def gear(peer):
        world = peer.bridge.call("state")
        paths = {i["id"]:i["file"] for i in world["items"]}
        chars = {c["id"]:c for c in world["characters"]}
        return {p["id"]:[paths.get(i) for i in chars[p["avatar_id"]]["weapon_slots"][:4]]
                for p in roster(peer) if p["avatar_id"] in chars}

    execute(host, "LobbyBeginHost();LobbyAddBot();")
    guest.bridge.call("connect", ip="127.0.0.1:29898")
    wait(lambda: len(roster(host)) == 3, "host, guest and bot seats")
    select = f'LobbySetSelection("{mode}","{mode}","{level}",false);'
    execute(host, select)
    assert all(probe(peer,"LobbyGetSaveSlot()") == "-1" for peer in peers)
    execute(host, "LobbyStart();")
    for peer in peers:
        _ready(peer, level.split("Data/Levels/")[1])
    wait(lambda: len(gear(host)) == 3, "all saved seats have bodies")
    people = roster(host)
    owner = next(p for p in people if p["host"])
    bot = next(p for p in people if p["bot"])
    visitor = next(p for p in people if not p["host"] and not p["bot"])
    for peer in peers:
        execute(peer, 'for(int i=0;i<GetNumCharacters();++i)ReadCharacter(i).static_char=true;', "level")
    map_blade = "Data/Items/DogWeapons/DogBroadSword.xml"
    items = [(owner, map_blade, "_at_grip", "false"),
             (owner, "Data/Items/rabbit_weapons/rabbit_knife.xml", "_at_sheathe", "true"),
             (bot, "Data/Items/staffbasic.xml", "_at_grip", "false"),
             (visitor, "Data/Items/flint_knife.xml", "_at_grip", "false")]
    for player, path, slot, mirror in items:
        who = player["avatar_id"]
        item = "15" if path == map_blade else f'CreateObject("{path}",true)'
        execute(host, f'int w={item};ReadObjectFromID({who}).AttachItem(ReadObjectFromID(w),{slot},{mirror});', "level")
    try:
        wait(lambda: all(path in gear(peer).get(p["id"],[]) for p,path,_,_ in items for peer in peers),
             "all physical weapons on their owners")
    except Exception as exc:
        raise AssertionError([gear(peer) for peer in peers]) from exc
    saved = gear(host)
    card = Path(host.writedir, "Data/SessionSaves/slot2.json")
    assert probe(host, "SessionSave(2)", "level") == "true"
    wait(card.exists, "Versus inventory card written")
    actors = json.loads(card.read_text())["world"]["actors"]
    for seat, slots in saved.items():
        assert [w["path"] if w else None for w in actors[f"seat{seat}"]["inventory"]] == slots
    assert next(w for w in actors[f'seat{owner["id"]}']["inventory"] if w and w["path"] == map_blade)["map_item"] == 15
    assert probe(host, "SessionLoad(2)", "level") == "true"
    wait(lambda: all(p.bridge.status()["online"]["lobby_waiting"] and not p.bridge.status()["level_loaded"] for p in peers), "loaded lobby")
    wait(lambda: all(probe(p, "LobbyGetSaveSlot()") == "2" for p in peers), "manual slot visible on both peers")
    try:
        wait(lambda: probe(host, "LobbySelectedMode() >= 0 && !show_mode_cards") == "true", "saved Versus mode selected")
    except Exception as exc:
        raise AssertionError(probe(host, 'LobbyGetMode()+" selected="+LobbySelectedMode()+" mode cards="+show_mode_cards')) from exc
    ctx.shot(host, "continue_slot_two")
    execute(host, 'LobbySetSelection("freeplay","","@random:",false);')
    wait(lambda: all(probe(p, "LobbyGetSaveSlot()") == "-1" for p in peers), "new selection is a new game")
    execute(host, select)
    wait(lambda: all(probe(p, "LobbyGetSaveSlot()") == "2" for p in peers), "original map resumes the card")
    execute(host, "LobbyStart();")
    for peer in peers:
        _ready(peer, level.split("Data/Levels/")[1])
    try:
        wait(lambda: all(gear(p) == saved for p in peers), "hands and belts restored by seat on host and guest")
    except Exception as exc:
        raise AssertionError({"saved":saved, "host":gear(host), "guest":gear(guest)}) from exc
    # Exercise the delayed campaign arming pass even on a paused Versus deployment.
    assert probe(host, "int(coop_saved_inventory.length())", "level") == "3"
    execute(host, "coop_level_start=the_time-kCoopStartRead-1;CoopStoryUpdate();"
            "for(uint i=0;i<coop_seen_times.length();++i)coop_seen_times[i]=the_time-kCoopArmDelay-1;"
            "CoopStoryUpdate();", "level")
    time.sleep(.5)
    assert all(gear(p) == saved for p in peers)
    assert all(sum(i["file"] == map_blade for i in p.bridge.call("state")["items"]) == 2 for p in peers)
    assert all(not script_errors(p) for p in peers)
    return {"passed": True, "metrics":{"seats":len(saved),"weapons":len(items)}, "notes":[]}


def session_saves(ctx):
    host = ctx.instance("save_cards_host", keys={**RENDER_KEYS, "mp_port": "28684"})
    guest = ctx.instance("save_cards_guest", keys={**RENDER_KEYS, "mp_port": "28685"})

    def menu(inst, code):
        _code(inst, code, "menu")

    def wait(inst, fn, message):
        return inst.bridge.wait(fn, 45, what=message)

    def players(inst):
        return inst.bridge.status()["online"]["players"]

    def source(inst, slot):
        return Path(inst.writedir, "Data", "SessionSaves", f"slot{slot}.json")

    def button(inst, key):
        inst.bridge.call("key", key=key, down=True)
        time.sleep(0.12)
        inst.bridge.call("key", key=key, down=False)

    menu(host, "LobbyBeginHost();LobbyAddBot();")
    guest.bridge.call("connect", ip="127.0.0.1:28684")
    wait(host, lambda: len(players(host)) == 3, "two humans and a bot")
    menu(
        host,
        f'LobbySetSelection("{CAMPAIGN}","{CAMPAIGN}","Data/Levels/{FIRST}",false);'
        'LobbySetModeSetting("progression",1);LobbySetModeSetting("progression_gain_checkpoint",1);'
        'LobbySetModeSetting("challenge_round",4);'
        "LobbySetAllowAllPause(true);LobbyStart();",
    )
    _ready(host, FIRST)
    _ready(guest, FIRST)
    _skip(host)
    wait(host, lambda: source(host, 0).exists(), "first camera autosave")
    initial = json.loads(source(host, 0).read_text())
    assert initial["lobby"] and initial["rules"]["allow_pause"]
    assert initial["rules"]["mode_settings"][CAMPAIGN]["progression_gain_checkpoint"] == 1
    assert not source(guest, 0).exists()
    hero = host.bridge.me()["id"]
    _code(host, f"ProgressionReportHit(363,{hero},0,true);ProgressionCheckpoint();")
    _code(host, f'ReadObjectFromID(14).ReceiveScriptMessage("player_entered_checkpoint 0 {hero} 477");')
    wait(
        host,
        lambda: json.loads(source(host, 0).read_text())["world"]
        .get("goals", {})
        .get("14", "")
        .split()[:1]
        == ["1"],
        "story checkpoint autosaves its objective",
    )
    # Only the manual card will contain this purchase. Continue and Load must
    # select distinct records even though they point at the same checkpoint.
    host_slot = next(p["id"] for p in players(host) if p["host"])
    guest_slot = next(p["id"] for p in players(host) if not p["bot"] and not p["host"])
    _code(host, "ProgressionBeginShop(false);")
    wait(
        host,
        lambda: host.bridge.call("progression", actor=host_slot)["view"].get("shop_open"),
        "campaign shop open",
    )
    assert host.bridge.call("progression", actor=host_slot, action="buy", key="bone_health")["submitted"]
    wait(
        host,
        lambda: host.bridge.call("progression", actor=host_slot)["view"]["stats"]["bone_health_rank"] == 1,
        "host slot buys durability",
    )
    for peer, slot in [(host, host_slot), (guest, guest_slot)]:
        assert peer.bridge.call("progression", actor=slot, action="ready", key="")["submitted"]
    wait(
        host,
        lambda: not host.bridge.call("progression", actor=host_slot)["view"].get("shop_open"),
        "purchased upgrade committed",
    )
    _code(host, f'ReadCharacterID({hero}).SetFloatVar("permanent_health",0.625f);')
    button(host, "Escape")
    wait(host, lambda: bool(host.bridge.status()["open_menu_players"]), "host pause menu")
    _code(host, 'imGUI.receiveMessage(IMMessage("open_save_cards"));', "player_menu")
    _code(host, 'imGUI.receiveMessage(IMMessage("choose_save_card",1));', "player_menu")
    wait(host, lambda: source(host, 1).exists(), "manual card saved from the pause menu")
    record = json.loads(source(host, 1).read_text())
    thumb = Path(host.writedir, "Data/Textures/SessionSaves", f'slot1-{record["image_id"]}.jpg')
    from PIL import Image

    with Image.open(thumb) as picture:
        assert picture.size == (256, 144) and max(hi - lo for lo, hi in picture.getextrema()) > 20
    ctx.shot(host, "pause_save_cards")
    assert not script_errors(host), script_errors(host)
    # A fresh process gets only the host's disk saves. It has no old roster,
    # config, network connections, or in-memory progression to fall back on.
    cold = ctx.instance("save_cards_cold", keys={**RENDER_KEYS, "mp_port": "28686"})
    for folder in ("SessionSaves", "Textures/SessionSaves"):
        shutil.copytree(
            Path(host.writedir, "Data", folder), Path(cold.writedir, "Data", folder), dirs_exist_ok=True
        )
    menu(cold, 'imGUI.receiveMessage(IMMessage("Continue"));')
    wait(
        cold,
        lambda: cold.bridge.status()["online"].get("lobby_waiting") and len(players(cold)) >= 2,
        "Continue opens the saved lobby",
    )
    wait(cold, lambda: any(w["name"] == "##lobby_sections" for w in cold.bridge.call("ui_state")["windows"]),
         "restored narrow lobby has loaded")
    assert menu_probe(cold, "LobbyGetSaveSlot()") == "0"
    menu(cold, "small_panel=2;focus_lobby_form=true;")
    wait(cold, lambda: any(w["name"] == "Mode settings" for w in cold.bridge.call("ui_state")["windows"]),
         "restored campaign immediately exposes its mode settings")
    menu(cold, 'this_ui.SendCallback("session_load_menu.as");')
    time.sleep(0.6)
    ctx.shot(cold, "load_cards")
    menu(cold, 'imGUI.receiveMessage(IMMessage("choose_save_card",1));')
    wait(
        cold,
        lambda: cold.bridge.status()["online"].get("lobby_waiting"),
        "manual card opens saved lobby",
    )
    time.sleep(0.8)
    menu(cold, "LobbyStart();")
    _ready(cold, FIRST)
    wait(
        cold,
        lambda: _probe(cold, 'cast<Hotspot@>(ReadObjectFromID(14)).GetIntVar("progress")') == "1",
        "saved objective restored",
    )
    assert _probe(cold, 'LobbyGetModeSetting("progression")') == "1"
    assert _probe(cold, 'LobbyGetModeSetting("progression_gain_checkpoint")') == "1"
    assert _probe(cold, 'LobbyGetModeSetting("challenge_round")') == "4"
    assert _probe(cold, "LobbyGetAllowAllPause()") == "true"
    owner = next(p["id"] for p in players(cold) if p["host"])
    saved_player = next(p for p in record["session_mods"]["og-online-progression"]["runtime"]["players"] if p["id"] == owner)
    view = cold.bridge.call("progression", actor=owner)["view"]
    assert view["held"] == saved_player["w"]["held"] and view["held"] > 0, (view, saved_player)
    assert view["stats"]["bone_health_rank"] == 1 and saved_player["bone_health"] == 1
    time.sleep(1.4)
    assert not cold.bridge.status()["dialogue_camera_control"]
    assert (
        abs(
            float(
                _probe(
                    cold,
                    "ReadCharacterID("
                    + str(cold.bridge.me()["id"])
                    + ').GetFloatVar("permanent_health")',
                )
            )
            - 0.625
        )
        < 0.005
    )
    # A long-running campaign can exceed both the former 100M ceiling and the
    # old 32-bit HUD conversion. Start with a large saved balance, then earn
    # and spend through the normal campaign and shop paths.
    large_held = 2**32 + 15
    large_card = json.loads(source(cold, 1).read_text())
    next(p for p in large_card["session_mods"]["og-online-progression"]["runtime"]["players"] if p["id"] == owner)["w"]["held"] = large_held
    source(cold, 2).write_text(json.dumps(large_card))
    _code(cold, "SessionLoad(2);")
    wait(cold, lambda: cold.bridge.status()["online"]["lobby_waiting"], "high-balance card opens lobby")
    wait(cold, lambda: any(p["id"] == owner and p["w"]["held"] == large_held
                           for p in cold.bridge.call("progression", actor=owner)["ledger"]["players"]),
         "saved unit assigned in restored lobby")
    menu(cold, "LobbyStart();")
    _ready(cold, FIRST)
    wait(cold, lambda: cold.bridge.call("progression", actor=owner)["view"].get("held") == large_held,
         "large balance restored")
    _code(cold, f'ProgressionReportHit(363,{cold.bridge.me()["id"]},0,true);ProgressionCheckpoint();'
                'ProgressionBeginShop(false);')
    wait(cold, lambda: cold.bridge.call("progression", actor=owner)["view"]["held"] > large_held,
         "earn XP above the old ceiling")
    shop = cold.bridge.call("progression", actor=owner)["view"]
    cost = next(card["cost"] for card in shop["cards"] if card["id"] == "damage")
    assert cold.bridge.call("progression", actor=owner, action="buy", key="damage")["submitted"]
    remaining = shop["held"] - cost
    wait(cold, lambda: any(row["display_held"] == remaining for row in cold.bridge.status()["progression_ui"]),
         "HUD shows full balance after purchase")
    ledger = cold.bridge.call("progression", actor=owner)["ledger"]
    assert next(p for p in ledger["players"] if p["id"] == owner)["w"]["held"] == remaining
    assert not script_errors(cold), script_errors(cold)
    return {
        "passed": True,
        "metrics": {
            "mode": record["mode_name"],
            "map": record["map_name"],
            "thumbnail": [256, 144],
            "saved_slots": len(record["slots"]["slots"]),
            "restored_xp": view["held"],
            "restored_durability_rank": view["stats"]["bone_health_rank"],
            "restored_large_balance": large_held,
            "large_balance_after_purchase": remaining,
        },
        "notes": [],
    }


def session_saves_solo(ctx):
    """Offline campaign saves use the pause gallery, including replacing a card."""

    def key(inst, name):
        for down in (True, False):
            inst.bridge.call("key", key=name, down=down)
            time.sleep(0.12)

    def choose(inst, name):
        _code(inst, 'imGUI.receiveMessage(IMMessage("' + name + '"));', "player_menu")
        time.sleep(0.15)

    def card(inst, slot):
        return Path(inst.writedir, "Data", "SessionSaves", f"slot{slot}.json")

    fixture = Path(__file__).resolve().parents[2] / "test/mods/session-rules"
    solo = ctx.instance("save_cards_solo", mods=[str(fixture)], keys={**RENDER_KEYS, "difficulty_scaling": "false"})
    solo.bridge.call("load_level", path="set_campaign " + CAMPAIGN)
    solo.bridge.call("load_level", path="load_campaign_level river_village_intro")
    _ready(solo, FIRST)
    _skip(solo)
    assert not solo.bridge.status()["online"]["active"]
    solo.bridge.wait(lambda: card(solo, 0).exists(), 15, what="offline autosave")
    assert _probe(solo, r'SessionSetModData("session-rules","{\"stage\":2}")') == "true"
    key(solo, "Escape")
    solo.bridge.wait(lambda: bool(solo.bridge.status()["open_menu_players"]), 10, what="offline pause")
    choose(solo, "open_save_cards")
    select = 'imGUI.receiveMessage(IMMessage("choose_save_card",2));'
    _code(solo, select, "player_menu")
    solo.bridge.wait(lambda: card(solo, 2).exists(), 10, what="offline manual save")
    first = json.loads(card(solo, 2).read_text())
    assert not first["lobby"]
    _code(solo, select, "player_menu")
    choose(solo, "cancel_save")
    assert json.loads(card(solo, 2).read_text()) == first
    _code(solo, select, "player_menu")
    choose(solo, "confirm_save")
    solo.bridge.wait(
        lambda: json.loads(card(solo, 2).read_text())["image_id"] != first["image_id"],
        10,
        what="replacement card",
    )
    record = json.loads(card(solo, 2).read_text())
    assert not Path(
        solo.writedir, "Data/Textures/SessionSaves", f'slot2-{first["image_id"]}.jpg'
    ).exists()
    # A structurally damaged card leaves the current scene and valid cards intact.
    damaged = {**record, "world": {**record["world"], "round": "broken"}}
    card(solo, 3).write_text(json.dumps(damaged))
    _code(solo, 'SetConfigValueBool("test_bad_save_accepted", SessionLoad(3));', "player_menu")
    assert _probe(solo, 'GetConfigValueBool("test_bad_save_accepted")') == "false"
    assert card(solo, 2).exists() and solo.bridge.status()["level_loaded"]
    # Change the current unit and mod state, then load the manual card through the pause menu.
    assert _probe(solo, 'SessionSetModData("session-rules","{}")') == "true"
    actor = solo.bridge.me()["id"]
    _code(solo, f'ReadCharacterID({actor}).SetFloatVar("permanent_health",0.25f);')
    choose(solo, "save_back")
    choose(solo, "open_load_cards")
    _code(solo, select, "player_menu")
    solo.bridge.wait(
        lambda: not solo.bridge.status()["open_menu_players"], 25, what="pause load replaces scene"
    )
    _ready(solo, FIRST)
    saved = next(v for k, v in record["world"]["actors"].items() if k.startswith("solo"))

    def health_restored():
        actor = solo.bridge.me()["id"]
        return (
            abs(
                float(_probe(solo, f'ReadCharacterID({actor}).GetFloatVar("permanent_health")'))
                - saved["permanent_health"]
            )
            < 0.001
        )

    solo.bridge.wait(health_restored, 20, what="offline unit restored")
    assert not solo.bridge.status()["online"]["active"]
    assert json.loads(_probe(solo, 'SessionGetModData("session-rules")')) == {"stage": 2}
    _join_pad(solo, 0, 2)
    assert solo.bridge.status()["online"]["hosting"]
    assert json.loads(_probe(solo, 'SessionGetModData("session-rules")')) == {"stage": 2}
    solo.bridge.call("load_level", path="back_to_main_menu")
    solo.bridge.wait(lambda: not solo.bridge.status()["level_loaded"], 25, what="leave the run")
    assert menu_probe(solo, 'SessionGetModData("session-rules")') == "{}"
    solo.bridge.call("menu", script="session_load_menu.as")
    for slot in (2, 0):
        thumb = Path(solo.writedir, "Data", menu_probe(solo, f'SessionSaveCard({slot},"image")'))
        assert thumb.is_file()
        request = f'SaveCardMessage(IMMessage("request_delete",{slot}));'
        _code(solo, request + 'SaveCardMessage(IMMessage("cancel_save"));', "menu")
        assert card(solo, slot).is_file() and thumb.is_file()
        _code(solo, request + 'SaveCardMessage(IMMessage("confirm_delete"));', "menu")
        assert not card(solo, slot).exists() and not thumb.exists()
        assert menu_probe(solo, f"!SessionSaveExists({slot}) && !SessionLoad({slot})") == "true"
    assert card(solo, 3).is_file(), "deletion affected a neighboring card"

    assert not script_errors(solo), script_errors(solo)
    return {
        "passed": True,
        "metrics": {
            "mode": record["mode_name"],
            "map": record["map_name"],
            "replaced_card": 2,
            "hosted": False,
        },
        "notes": [],
    }


def deathmatch_save(ctx):
    """Restore a live second round with different kill, death, point and win totals."""
    from .mode_settings_suite import SANDBOX_MAP, _code as execute, _probe as probe

    host = ctx.instance("dm_save_host", keys={**RENDER_KEYS, "mp_port": "29784"})
    guest = ctx.instance("dm_save_guest", keys={**RENDER_KEYS, "mp_port": "29785"})
    peers = (host, guest)

    def wait(check, label):
        return host.bridge.wait(check, 40, step=.15, what=label)

    def score(peer):
        return peer.bridge.status()["match_score"]

    def seats(peer):
        return sorted(peer.bridge.status()["online"]["players"], key=lambda p: not p["host"])

    def defeat(victim, kills):
        fighters = seats(victim)
        index = int(victim == guest)
        attacker, victim_id = fighters[1 - index], fighters[index]["avatar_id"]
        wait(lambda: probe(victim, "knocked_out", victim_id) == "0", "local owner respawned")
        execute(victim, f'invincible=false;ko_shield=0;TakeBloodDamage(10,{attacker["avatar_id"]});', victim_id)
        def credited(peer):
            return any(r[0] == attacker["id"] and r[1] == kills for r in score(peer).get("rows", []))
        wait(lambda: all(credited(peer) for peer in peers), "both scoreboards recorded the kill")

    execute(host, "LobbyBeginHost();")
    guest.bridge.call("connect", ip="127.0.0.1:29784")
    wait(lambda: len(seats(host)) == 2, "second player connected")
    execute(host, f'LobbySetSelection("deathmatch","","{SANDBOX_MAP}",false);'
            'LobbySetModeSetting("og-online-deathmatch.rounds",1);'
            'LobbySetModeSetting("og-online-deathmatch.lives",2);'
            'LobbySetModeSetting("progression",0); LobbyStart();')
    for peer in peers:
        _ready(peer, SANDBOX_MAP)
    wait(lambda: all(score(p).get("live") for p in peers), "first round lives deployed")
    defeat(host, 1)
    defeat(host, 2)
    wait(lambda: all(score(p).get("round") == 2 and score(p).get("live") for p in peers), "second round deployed")
    defeat(guest, 1)
    hero, rival = [r["id"] for r in seats(host)]

    def second_round_restored(peer):
        data = score(peer)
        rows = {r[0]: r[1:4] for r in data.get("rows", [])}
        return (data.get("round") == 2 and data.get("live") and not data.get("winner")
                and rows == {hero: [1, 2, 0], rival: [2, 1, 0]}
                and dict(data.get("teams", [])).get(1) == 1 and dict(data.get("wins", [])).get(2) == 1)
    wait(lambda: all(second_round_restored(p) for p in peers), "different scores before save")
    card = Path(host.writedir, "Data/SessionSaves/slot1.json")
    assert probe(host, "SessionSave(1)", "level") == "true"
    wait(card.is_file, "Deathmatch save committed")
    game = json.loads(card.read_text())
    assert game["world"]["match_score"]["round"] == 2 and game["mode_name"] == "Team deathmatch"
    assert game["world"]["actors"][f"seat{rival}"]["ko"] != 0, "remote owner already reported defeat"
    snapshot = game["world"]["match_score"]
    assert {tuple(v[:3]) for v in snapshot["players"].values()} == {(2, 1, 0), (1, 2, 0)}
    # Invalid data must be rejected before disturbing the active match or its valid card.
    bad_slot = card.with_name("slot2.json")
    for corrupt in (None, {**snapshot, "round": 8}, {**snapshot, "teams": [[1, -4, 0, 0]]},
                    {**snapshot, "teams": [[4097, 0, 0, 0]]}, {**snapshot, "teams": [[1, 0, 0, 0]] * 2},
                    {**snapshot, "players": {"unknown-seat": [0] * 8}},
                    {**snapshot, "players": {next(iter(snapshot["players"])): [1]}},
                    {**snapshot, "winner": "", "final": True}):
        bad_slot.write_text(json.dumps({**game, "world": {**game["world"], "match_score": corrupt}}))
        assert probe(host, "SessionLoad(2)", "level") == "false" and second_round_restored(host)
    defeat(guest, 2)
    wait(lambda: all(score(p).get("winner") == "Team 1" for p in peers), "original timeline advanced")
    assert probe(host, "SessionLoad(1)", "level") == "true"
    wait(lambda: all(not p.bridge.status()["level_loaded"] and p.bridge.status()["online"]["lobby_waiting"] for p in peers), "restored lobby")
    wait(lambda: all(probe(p, "LobbyGetSaveSlot()") == "1" for p in peers), "save selected on both peers")
    assert probe(host, "StartSelectedLobbyMap()") == "true"
    for peer in peers:
        _ready(peer, SANDBOX_MAP)
    wait(lambda: all(second_round_restored(p) for p in peers), "saved team and seat scores on both peers")
    defeat(guest, 2)
    wait(lambda: all(score(p).get("winner") == "Team 1" for p in peers), "remaining death budget enforced")
    assert all(dict(score(p)["wins"]) == {1: 1, 2: 1} for p in peers)
    # Older cards can still open even though they never stored a scoreboard.
    old_world = {key: value for key, value in game["world"].items() if key != "match_score"}
    bad_slot.write_text(json.dumps({**game, "world": old_world}))
    assert probe(host, "SessionLoad(2)", "level") == "true"
    wait(lambda: not host.bridge.status()["level_loaded"] and host.bridge.status()["online"]["lobby_waiting"],
         "older card reopened lobby")
    wait(lambda: probe(host, "LobbyGetSaveSlot()") == "2", "older card selected")
    assert probe(host, "LobbyStart()") == "true"
    for peer in peers:
        _ready(peer, SANDBOX_MAP)
    def fresh_score(peer):
        snapshot = score(peer)
        return (snapshot.get("live") and snapshot.get("round") == 1 and not snapshot.get("wins")
                and all(r[1:4] == [0, 0, 0] for r in snapshot.get("rows", [])))
    wait(lambda: all(fresh_score(p) for p in peers), "legacy scoreless card starts round one with fresh scores")
    assert all(not script_errors(p) for p in peers)
    return {"passed": True, "metrics": {"restored_round": 2, "restored_kills": [2, 1]}}
