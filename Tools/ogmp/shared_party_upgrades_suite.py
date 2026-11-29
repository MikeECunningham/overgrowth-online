"""Shared weapon assignment, a single host Luck choice, and per-slot bot training."""
import json
import math
import time
from pathlib import Path

from .campaign_scaling_suite import RENDER_KEYS
from .mode_settings_suite import SANDBOX_MAP, _code, _probe
from .newcampaign_local_suite import _ready, _rows
from .scenarios import script_errors


def shared_party_upgrades(ctx):
    host = ctx.instance("shared_party_host", width=800, height=450,
                        keys={**RENDER_KEYS, "mp_port": "29931", "player_invincible": "true"})
    guest = ctx.instance("shared_party_guest", width=640, height=360,
                         keys={**RENDER_KEYS, "mp_port": "29932"})
    bridge = host.bridge

    def wait(check, what):
        return bridge.wait(check, 35, step=.12, what=what)

    def avatar(slot):
        return next(p["avatar_id"] for p in _rows(host) if p["id"] == slot)

    def game(text):
        _code(host, text, "level")

    def shop(**kwargs):
        return bridge.call("progression", actor=owner, **kwargs)

    def equipment(slot):
        return next(row for row in shop()["view"]["equipment"] if row["equip_target"] == slot)

    def card(key):
        return next(row for row in shop()["view"]["cards"] if row["id"] == key)

    def give(slot, weapon):
        actor = avatar(slot)
        game(f'int w=CreateObject("Data/Items/DogWeapons/{weapon}.xml",true);'
             f'ReadCharacterID({actor}).Execute("this_mo.AttachItemToSlot("+w+",_at_grip,false);'
             'HandleEditorAttachment("+w+",_at_grip,false);");')

    def ai(slot, expected):
        return avatar(slot) >= 0 and float(_probe(host, "ActorBaseDifficulty()", avatar(slot))) == expected

    def hold_waves():
        _code(host, "due=the_time+3600;", "level", "level_specific")

    bridge.call("menu", script="multiplayer_menu.as")
    time.sleep(.25)
    bridge.call("virtual_pad", action="attach", slot=0)
    time.sleep(.15)
    bridge.call("virtual_pad", action="button", slot=0, button=0, down=True)
    time.sleep(.12)
    bridge.call("virtual_pad", action="button", slot=0, button=0, down=False)
    wait(lambda: bridge.status()["online"]["lobby_waiting"], "controller chooses Host")
    _code(host, f'LobbySetSelection("survival","","{SANDBOX_MAP}",false);'
          'SetConfigValueFloat("game_difficulty",1.0f);LobbyAddBot();'
          'LobbySetModeSetting("progression",1);LobbySetModeSetting("progression_shared",1);'
          'LobbySetModeSetting("progression_shop",1);LobbySetModeSetting("progression_free_buffs",1);'
          'LobbySetModeSetting("progression_gain_round",1);')
    owner = next(p["id"] for p in _rows(host) if p["host"])
    bot = next(p["id"] for p in _rows(host) if p["bot"])
    assert _probe(host, f"LobbySetBotDifficulty({bot},1)") == "true"  # Mode
    assert _probe(host, f"LobbySetBotDifficulty({owner},2)") == "false"
    assert _probe(host, f"LobbySetBotDifficulty({bot},5)") == "false"
    _code(host, "LobbyStart();")
    _ready(host, SANDBOX_MAP)
    hold_waves()
    wait(lambda: ai(bot, 0), "Survival mode preset starts at Casual in an Expert lobby")
    wait(lambda: math.isclose(shop()["view"]["stats"]["shared_reward_chance"], .36), "host and companion each contribute 20%")
    game(f'array<int> team={{{avatar(owner)},{avatar(bot)}}};'
         'for(int w=1;w<=600;++w) ProgressionSurvivalClear(1,w,team);ProgressionBeginShop(false);')
    wait(lambda: shop()["view"].get("shop_open"), "shared shop")
    wait(lambda: any(p.get("page") == "shop" and not p.get("columns") for p in bridge.status()["progression_ui"]),
         "host is on the compact upgrades tab")
    shop(action="sell_floor")
    before_sale = shop()["view"]["held"]
    game('CreateObject("Data/Items/flint_knife.xml",true);')
    wait(lambda: shop()["view"]["floor_sale_price"] == 25, "one loose dagger")
    bridge.call("virtual_pad", action="button", slot=0, button=2, down=True)
    wait(lambda: shop()["view"]["held"] == before_sale + 25, "Square sells from the upgrades tab")
    game('CreateObject("Data/Items/flint_knife.xml",true);')
    time.sleep(.25)
    assert shop()["view"]["floor_sale_count"] == 1, "a held button repeated the sale"
    bridge.call("virtual_pad", action="button", slot=0, button=2, down=False)
    give(owner, "DogSpear")
    give(bot, "DogSword")
    wait(lambda: any("supporting grip" in row.get("label","") for row in equipment(owner)["inventory"]), "two-handed support grip")
    held = equipment(owner)["inventory"][:2]
    assert sum("sell_key" in row for row in held) == 1 and all("label" in row for row in held), held
    sword = next(row["sell_key"] for row in equipment(bot)["inventory"] if "sell_key" in row)
    assert shop(action="sell", target=bot, key=sword)["submitted"]
    assert not shop(action="sell", target=bot, key=sword)["submitted"]
    assert shop(action="buy", key="spear")["submitted"]
    assert equipment(bot)["main_category"] == "spear" and not equipment(owner)["main_category"]
    assert "supporting grip" in str(equipment(owner)["inventory"])

    assert card("ai")["label"] == "Hardcore AI" and shop(action="buy", key="ai")["submitted"]
    wait(lambda: ai(bot, .5), "training raises a Mode bot from Casual to Hardcore")
    assert card("ai")["label"] == "Expert AI"
    created = bridge.call("session_slots", action="add", name="Expert ally")
    assert created["submitted"]
    new_bot = created["created"]
    wait(lambda: ai(new_bot, 1), "new Lobby bot inherits Expert during play")
    assert (card("ai")["tier_owned"], card("ai")["tier_total"]) == (1, 2)
    assert card("ai")["label"] == "Expert AI" and shop(action="buy", key="ai")["submitted"]
    wait(lambda: ai(bot, 1), "original bot reaches Expert")
    assert card("ai")["label"] == "Nightmare AI"
    assert shop(action="buy", key="recruit")["submitted"]
    recruit = next(p["id"] for p in _rows(host) if p["bot"] and p["id"] not in (bot, new_bot))
    wait(lambda: ai(recruit, 0) and card("ai")["label"] == "Hardcore AI", "new recruit reopens lowest training tier")
    assert (card("ai")["tier_owned"], card("ai")["tier_total"]) == (2, 3)
    wait(lambda: math.isclose(shop()["view"]["stats"]["shared_reward_chance"], 1 - .8**4), "four contributors to Luck")

    # Resume a deterministic high-Luck fixture from a real save. Only the
    # surviving away-team bot will be eligible to earn the next reward.
    path = Path(host.writedir, "Data/SessionSaves/slot1.json")
    assert _probe(host, "SessionSave(1)", "level") == "true"
    wait(path.exists, "save complete")
    record = json.loads(path.read_text())
    for slot in record["slots"]["slots"]:
        if slot["id"] == recruit:
            assert slot["bot_difficulty"] == 1
            slot["team"] = 2
    for account in record["session_mods"]["og-online-progression"]["runtime"]["players"]:
        if account["id"] in (recruit, owner):
            account["luck"] = 50
    path.write_text(json.dumps(record))
    game("SessionLoad(1);")
    wait(lambda: bridge.status()["online"]["lobby_waiting"] and not bridge.status()["level_loaded"], "save reopens lobby")
    assert next(s for s in bridge.call("session_slots")["saved"]["slots"] if s["id"] == bot)["bot_difficulty"] == 1
    _code(host, "LobbyStart();")
    _ready(host, SANDBOX_MAP)
    hold_waves()
    wait(lambda: ai(bot, 1) and ai(recruit, 0), "saved training and mode preset restored")
    if shop()["view"]["shop_open"]:
        assert shop(action="ready")["submitted"]
    wait(lambda: any("dogspear" in item["file"].lower() and item["id"] in
                     next(c for c in bridge.state() if c["id"] == avatar(bot))["weapon_slots"][:4]
                     for item in bridge.call("state")["items"]), "purchased spear issued to the companion")

    guest.bridge.call("connect", ip="127.0.0.1:29931")
    _ready(guest, SANDBOX_MAP)
    visitor = wait(lambda: next((p["id"] for p in _rows(host) if not p["host"] and not p["bot"] and p["avatar_id"] >= 0), None),
                   "human drops in")
    assert float(_probe(host, "lobby_bot_difficulty", avatar(visitor))) == -1
    assert math.isclose(shop()["view"]["stats"]["shared_reward_chance"], 1)
    game(f'array<int> survivors={{{avatar(recruit)}}};ProgressionSurvivalClear(2,0,survivors);ProgressionSurvivalClear(2,0,survivors);')
    view = wait(lambda: shop()["view"] if shop()["view"]["reward_pending"] else None, "only the host gets the bot's reward")
    assert len(view["reward_cards"]) == 4
    guest_view = guest.bridge.call("progression", actor=visitor)["view"]
    assert not guest_view["reward_pending"]
    generation = view["reward_generation"]
    hands = [h for p in shop()["ledger"]["players"] for h in p.get("reward_hands", []) if h["generation"] == generation]
    assert len(hands) == 1 and hands[0]["team"] == 2, hands
    reward = view["reward_cards"][0]["id"]
    assert not guest.bridge.call("progression", actor=visitor, action="reward", key=reward, generation=generation)["submitted"]
    assert shop(action="reward", key=reward, generation=generation)["submitted"]
    assert not shop(action="reward", key=reward, generation=generation)["submitted"]
    assert not shop()["view"]["reward_pending"]

    # Two certain successes still produce one hand. Preserve its original
    # team, card order and claim token through a save with a remote present.
    game(f'array<int> winners={{{avatar(owner)},{avatar(recruit)}}};ProgressionSurvivalClear(3,0,winners);')
    hand = wait(lambda: next((h for p in shop()["ledger"]["players"] for h in p.get("reward_hands", [])), None),
                "one pending shared hand")
    assert hand["generation"] == generation + 1
    owed = [h for p in shop()["ledger"]["players"] for h in p.get("reward_hands", [])]
    assert owed == [hand]
    assert _probe(host, "SessionSave(2)", "level") == "true"
    wait(path.with_name("slot2.json").exists, "pending hand written to disk")
    assert _probe(host, "SessionLoad(2)", "level") == "true", _probe(host, "SessionSaveStatus()", "level")
    wait(lambda: bridge.status()["online"]["lobby_waiting"] and not bridge.status()["level_loaded"], "saved lobby with remote player")
    _code(host, "LobbyStart();")
    for peer in (host, guest):
        _ready(peer, SANDBOX_MAP)
    hold_waves()
    wait(lambda: shop()["view"].get("reward_generation") == hand["generation"], "host resumes the saved choice")
    assert [h for p in shop()["ledger"]["players"] for h in p.get("reward_hands", [])] == [hand]
    assert shop(action="reward", key=shop()["view"]["reward_cards"][0]["id"], generation=hand["generation"])["submitted"]
    game("LobbyEndGame();")
    wait(lambda: bridge.status()["online"]["lobby_waiting"] and not bridge.status()["level_loaded"], "return to lobby")
    assert _probe(guest, f"LobbySetBotDifficulty({bot},2)") == "false"
    assert _probe(host, f"LobbySetBotDifficulty({bot},3)") == "true"  # explicit Hardcore
    wait(lambda: any(s["id"] == bot and s.get("bot_difficulty") == 3 for s in guest.bridge.call("session_slots")["saved"]["slots"]),
         "guest receives slot difficulty")
    assert _probe(host, f"LobbySwapSlots({visitor},{new_bot})") == "true"
    _code(host, 'LobbySetModeSetting("progression",0);LobbyStart();')
    for peer in (host, guest):
        _ready(peer, SANDBOX_MAP)
    wait(lambda: ai(bot, .5) and ai(visitor, 1), "explicit and inherited presets work with progression switched off")
    assert float(_probe(host, "lobby_bot_difficulty", avatar(new_bot))) == -1, "bot seat is now controlled by a human"
    for peer in (host, guest):
        assert not script_errors(peer), script_errors(peer)[:5]
    return {"passed": True, "metrics": {"two_member_chance": .36, "four_member_chance": 1-.8**4,
                                       "shared_hands": len(hands)}, "notes": []}
