"""Live Survival race progression, a remote partial heal and timed shop deployment."""
import json
import math
import time
from pathlib import Path

from .campaign_scaling_suite import RENDER_KEYS
from .mode_settings_suite import SANDBOX_MAP, _code, _probe
from .newcampaign_local_suite import _ready, _rows
from .scenarios import script_errors


def survival_shop(ctx):
    host = ctx.instance("survival_shop_host", keys={**RENDER_KEYS, "mp_port": "29861"})
    guest = ctx.instance("survival_shop_guest", keys={**RENDER_KEYS, "mp_port": "29862"})
    peers = (host, guest)

    def wait(fn, what):
        return host.bridge.wait(fn, 45, step=.12, what=what)

    def director(code):
        _code(host, code, "level", "level_specific")

    def state(expr):
        return _probe(host, expr, "level", "level_specific")

    def fighter(peer, seat):
        avatar = next(p["avatar_id"] for p in _rows(peer) if p["id"] == seat)
        return next((c for c in peer.bridge.state() if c["id"] == avatar), {})

    def races(peer):
        characters = {row["id"]: row["char_path"] for row in peer.bridge.state()}
        return {p["id"]: characters.get(p["avatar_id"], "") for p in _rows(peer)}

    def expect_races(expected):
        def matched():
            return all(all(row.get(seat, "").endswith(filename) for seat, filename in expected.items())
                       for row in map(races, peers))
        try:
            wait(matched, "roster races on host and guest")
        except Exception as exc:
            raise AssertionError({"expected": expected, "host": races(host), "guest": races(guest)}) from exc

    def view(target=None):
        return host.bridge.call("progression", actor=owner, target=owner if target is None else target)["view"]

    def card(key, target=None):
        return next(c for c in view(target)["cards"] if c["id"] == key)

    def buy(key, target, price):
        before = view()["held"]
        assert card(key, target)["cost"] == price, card(key, target)
        assert host.bridge.call("progression", actor=owner, target=target, action="buy", key=key)["submitted"]
        wait(lambda: math.isclose(view()["held"], before - price, abs_tol=.0001), "purchase settled")

    def save(slot):
        path = Path(host.writedir, f"Data/SessionSaves/slot{slot}.json")
        director(f"SessionSave({slot});")
        wait(path.exists, "save written")
        return path

    def load(slot):
        director(f"SessionLoad({slot});")
        wait(lambda: host.bridge.status()["online"]["lobby_waiting"] and not host.bridge.status()["level_loaded"], "save lobby")
        _code(host, "LobbyStart();")
        for peer in peers:
            _ready(peer, SANDBOX_MAP)
        wait(lambda: view().get("shop_open"), "restored open shop")
        wait(lambda: state("SessionCanSave()") == "true", "saved party restored")

    _code(host, "LobbyBeginHost();")
    guest.bridge.call("connect", ip="127.0.0.1:29861")
    wait(lambda: len(_rows(host)) == 2, "guest joins")
    _code(host, 'SetConfigValueBool("auto_ledge_grab",false);SaveConfig();')
    _code(guest, 'SetConfigValueBool("auto_ledge_grab",true);SaveConfig();')
    _code(host, f'LobbySetSelection("survival","","{SANDBOX_MAP}",false);LobbyAddBot();')
    seats = _rows(host)
    owner = next(p["id"] for p in seats if p["host"])
    visitor = next(p["id"] for p in seats if not p["host"] and not p["bot"])
    bot = next(p["id"] for p in seats if p["bot"])
    for seat in seats:
        _code(host, f'LobbySetPlayerTeam({seat["id"]},1);')
    for key, value in {"survival_starting_race": 0, "progression": 1, "progression_shared": 1,
                       "progression_shop_heal": 1, "progression_shop": 1, "progression_free_buffs": 0, "progression_timer": 1}.items():
        assert _probe(host, f'LobbySetModeSetting("{key}",{value})') == "true"
    _code(host, "LobbyStart();")
    for peer in peers:
        _ready(peer, SANDBOX_MAP)
    starting = {owner: "/rat.xml", visitor: "/rat.xml"}
    expect_races(starting)
    wait(lambda: fighter(host, bot) and _probe(host, "species", fighter(host, bot)["id"]) == "0",
         "companion starts as a rabbit")

    # Run the actual movement predicate on each owner's own avatar with Grab released.
    for peer, seat, expected in ((host, owner, "false"), (guest, visitor, "true")):
        actor = fighter(peer, seat)["id"]
        assert _probe(peer, "this_mo.controlled", actor) == "true"
        assert _probe(peer, "WantsToGrabLedge()", actor) == expected
    def opponents():
        return [c for c in host.bridge.state() if "survival_enemies" in c["teams"] and c["knocked_out"] == 0]
    wait(opponents, "first wave spawns")
    before_kill = float(state("the_time"))
    for actor in opponents():
        _code(host, "SetKnockedOut(_dead);Ragdoll(_RGDL_LIMP);", actor["id"])
    wait(lambda: state("int(phase)") == "4", "battery victory countdown starts")
    assert not view().get("shop_open")
    assert 9 <= float(state("due - the_time")) <= 10
    for peer in peers:
        wait(lambda: "Shop opens in " in _probe(peer, "status_text", "level", "level_specific"),
             "post-kill shop countdown on each screen")
    wait(lambda: view().get("shop_open"), "battery shop opens")
    assert float(state("the_time")) - before_kill >= 10
    def panel():
        return next(v for v in host.bridge.status()["progression_ui"] if v["actor"] == owner)
    remaining = float(state("due - the_time"))
    assert 14 < remaining <= 16.01, remaining  # six seconds now, four for deployment, ten for shopping
    path = save(1)
    wait(lambda: "force_finish" in panel().get("action_rects", {}), "host force finish button")
    assert not guest.bridge.call("progression", actor=visitor, action="force_finish")["submitted"]
    assert not guest.bridge.call("progression", actor=visitor)["view"]["can_force_finish"]
    button = panel()["action_rects"]["force_finish"]
    pos = {"x": round((button[0]+button[2])/2), "y": round((button[1]+button[3])/2)}
    for buttons in (0, 1, 0):
        host.bridge.call("pointer", **pos, buttons=buttons)
        host.bridge.status()
    wait(lambda: all(not peer.bridge.call("progression", actor=seat)["view"].get("shop_open")
                     for peer, seat in ((host, owner), (guest, visitor))), "host closes shop for unready peer")
    record = json.loads(path.read_text())
    ledger = record["session_mods"]["og-online-progression"]["runtime"]
    team = next(t for t in ledger["teams"] if t["team"] == 1)
    team["w"]["held"] = 153623.5
    path.write_text(json.dumps(record))
    load(1)
    director("due = the_time + 120;")
    companion = fighter(host,bot)["id"]
    loot = int(state('CreateObject("Data/Items/flint_knife.xml",true)'))
    director(f'ReadObjectFromID({loot}).SetTranslation(ReadCharacterID({companion}).position+vec3(0,.15f,.3f));')
    bot_time = _probe(host, "time", companion)
    time.sleep(1.2)
    assert _probe(host, "time", companion) == bot_time
    assert int(state(f'ReadItemID({loot}).HeldByWhom()')) < 0, "companion took loot during shopping"
    expect_races(starting)
    def visible_shop():
        layout = panel()
        return layout if layout.get("sections") and layout.get("action_rects") else None
    layout = wait(visible_shop, "leader can see grouped upgrades and shop hit targets")
    assert layout["sections"] == ["Stats", "Limb guards", "Head armor", "Torso armor", "Daggers", "Main-hand weapons", "Characters"]
    # Three half-health teammates cost seven XP apiece. A second request
    # must see either the recovered body or its outstanding remote receipt.
    assert "heal_all" in layout["action_rects"]
    assert {"bone_health", "flesh_health", "damage", "speed", "fall_resistance",
            "stealth_passive", "stealth_active"} <= {c["id"] for c in view(bot)["cards"]}
    for peer, seat in ((host, owner), (host, bot), (guest, visitor)):
        _code(peer, "RecoverHealth();permanent_health=temp_health=blood_health=.5f;", fighter(peer, seat)["id"])
    wait(lambda: view().get("heal_all_price") == 21, "host sees all three injuries")
    assert host.bridge.call("progression", actor=owner, target=owner, action="buy", key="heal_all")["submitted"]
    assert not host.bridge.call("progression", actor=owner, target=owner, action="buy", key="heal_all")["submitted"]
    wait(lambda: view()["held"] == 153602.5 and view()["heal_all_price"] == 0, "one debit per healed player")
    assert fighter(guest, visitor)["permanent_health"] == 1
    armor = [c for c in view()["cards"] if c["id"].startswith("armor_")]
    assert [c["id"] for c in armor] == [f"armor_{slot}" for slot in (3, 4, 7, 8, 5, 6, 2, 1, 0)]
    assert [c["cost"] for c in armor] == [80, 80, 100, 100, 125, 125, 430, 490, 600]
    for box in layout["action_rects"].values():
        assert box[3] - box[1] >= 30
    hero = fighter(host, owner)["id"]
    director('int blade=CreateObject("Data/Items/rat_weapons/rat_throwing_blade.xml",true);'
             f'ReadObjectFromID({hero}).AttachItem(ReadObjectFromID(blade),_at_grip,false);')
    def carried_blade():
        return next((row["item"] for row in view()["inventory"] if row.get("label") == "Rat throwing blade"), None)
    blade = wait(carried_blade, "mouse holds an unpurchased throwing blade")
    def owned_races(peer, who, target):
        v = peer.bridge.call("progression", actor=who, target=target)["view"]
        return [r["id"] for r in v["races"]], v["equipped_race"]

    def wear(peer, who, target, species):
        return peer.bridge.call("progression", actor=who, target=target, action="equip_race", key=species)["submitted"]

    assert owned_races(host, owner, owner) == (["rat"], "rat")
    assert owned_races(host, owner, bot) == (["rabbit"], "rabbit")
    assert not wear(host, owner, owner, "cat") and not wear(host, owner, bot, "rat")
    for owned in (1, 2):
        assert (card("race_upgrade")["tier_owned"], card("race_upgrade")["tier_total"]) == (owned, 3)
        buy("race_upgrade", owner, 1200)
    wait(lambda: any(p.get("spectating") and p.get("highlight_purchase") == "race_upgrade"
                     for p in guest.bridge.status()["progression_ui"]), "remote shared purchase highlight")
    expect_races({owner: "/turner.xml", visitor: "/turner.xml"})
    assert wear(host, owner, owner, "rat")
    assert not wear(guest, visitor, visitor, "rat")
    expect_races({owner: "/rat.xml", visitor: "/turner.xml"})
    # The Mouse-wearing owner already bought Rabbit. The group's next two
    # purchases therefore rotate Cat at 2,400 XP each.
    for owned in range(2):
        assert (card("race_upgrade")["tier_owned"], card("race_upgrade")["tier_total"]) == (owned, 3)
        buy("race_upgrade", owner, 2400)
    assert owned_races(host, owner, owner) == (["rat", "rabbit", "cat"], "cat")
    buy("race_upgrade",owner,2400)
    assert carried_blade() == blade, "changing species lost the carried weapon"
    for _ in range(3):
        buy("race_upgrade",owner,9600)
    assert wear(host, owner, bot, "rabbit")
    for _ in range(3):
        buy("race_upgrade",owner,38400)
    assert wear(host,owner,owner,"cat") and wear(host,owner,visitor,"cat")
    expect_races({owner: "/male_cat.xml", visitor: "/male_cat.xml", bot: "/male_wolf.xml"})
    assert owned_races(host, owner, bot) == (["rabbit", "cat", "dog", "wolf"], "wolf")
    assert not any(c["id"] == "race_upgrade" for c in view(bot)["cards"])
    for seat in (owner, bot):
        _code(host, "RecoverHealth();", fighter(host, seat)["id"])
    _code(guest, "permanent_health=.2f;temp_health=.2f;blood_health=.6f;block_health=1.0f;", fighter(guest, visitor)["id"])
    wait(lambda: card("restore_health")["heal_quote"] == 10, "host sees the guest's bone injury")
    heal = card("restore_health")
    assert heal["cost"] == 2.5 and heal["full_cost"] == 13 and heal["heal_fraction"] == 2.5 / 10
    def chat_open():
        return any(w["name"] == "Online Chat Write" for w in host.bridge.call("ui_state")["windows"])

    host.bridge.call("key", key="Return", down=True)
    wait(chat_open, "text chat opens over the shop")
    host.bridge.call("key", key="Return", down=False)
    host.bridge.call("key", key="H")
    host.bridge.call("key", key="Space")
    assert not view()["ready"] and card("restore_health")["available"]
    host.bridge.call("key", key="Return", down=True)
    wait(lambda: not chat_open(), "text chat closes")
    host.bridge.call("key", key="Return", down=False)
    wait(lambda: not host.bridge.call("ui_state")["want_text_input"], "shop regains keyboard shortcuts")
    host.bridge.call("key", key="H")
    wait(lambda: all(math.isclose(fighter(p, visitor)["permanent_health"], .4, abs_tol=.005)
                     for p in peers), "only the purchased fraction heals on both peers")
    assert not card("restore_health")["available"]
    assert wear(host, owner, visitor, "rat") and wear(host, owner, bot, "cat")
    chosen = {owner: "/male_cat.xml", visitor: "/rat.xml", bot: "/male_cat.xml"}
    expect_races(chosen)
    save(2)
    load(2)
    expect_races(chosen)
    assert owned_races(host, owner, bot) == (["rabbit", "cat", "dog", "wolf"], "cat")
    assert owned_races(guest, visitor, visitor) == (["rat", "rabbit", "cat", "dog", "wolf"], "rat")
    assert not any(c["id"] == "race_upgrade" for c in view(bot)["cards"])
    assert view()["held"] == 0
    # The nominal shopping time elapsed; the store is still usable during the base break.
    director("due=the_time+1;")
    assert view()["shop_open"]
    wait(lambda: state("int(phase)") == "0", "next battery deploys")
    wait(lambda: state("int(phase)") == "1" and not view()["shop_open"], "unready shop closes when fighting resumes")
    # Expire a body during a drag. Normal expiry keeps it, while a forced removal
    # must immediately release the surviving actor's interaction state.
    hero = fighter(host, owner)["id"]
    body = int(state("CreateObject(actors[0],true)"))
    director(f'ReadCharacterID({body}).Execute("SetKnockedOut(_dead);Ragdoll(_RGDL_LIMP);");'
             f'ReadObjectFromID({body}).GetScriptParams().SetInt("Survival Corpse Battery",battery-1);'
             fr'ReadCharacterID({hero}).Execute("StartBodyDrag(\"head\",0,{body});");'
             f'level.SendMessage("cleanup_drag "+ReadCharacterID({body}).GetIntVar("tether_id"));CleanupCorpses();')
    assert host.bridge.call("level_messages", prefix="cleanup_drag")["messages"][-1] == f"cleanup_drag {hero}"
    assert state(f'MovementObjectExists({body}) && ReadObjectFromID({body}).GetScriptParams().HasParam("Survival Corpse Battery")') == "true"
    director(f'DeleteObjectID({body});')
    assert _probe(host, "tethered == _TETHERED_FREE && tether_id == -1", hero) == "true"
    discarded = int(state('CreateObject("Data/Items/rat_weapons/rat_throwing_blade.xml",true)'))
    director(f'ScriptParams@ p=ReadObjectFromID({discarded}).GetScriptParams();p.SetInt("Survival Weapon",battery);p.SetInt("Cleanup Test",1);'
             'CleanupGear();p.SetInt("Survival Ground Battery",battery);CleanupGear();')
    assert state(f"ObjectExists({discarded})") == "true"
    director(f'ReadObjectFromID({discarded}).GetScriptParams().SetInt("Survival Ground Battery",battery-1);CleanupGear();')
    removed = f'!ObjectExists({discarded}) || !ReadObjectFromID({discarded}).GetScriptParams().HasParam("Cleanup Test")'
    try:
        wait(lambda: state(removed) == "true", "expired ground weapon removed")
    except Exception as exc:
        info = f'ReadObjectFromID({discarded}).GetScriptParams()'
        raise AssertionError((discarded, state("battery"), state(f'{info}.GetInt("Survival Ground Battery")'),
                              state(f'{info}.HasParam("Survival Recall Slot")'), state(f'ReadItemID({discarded}).HeldByWhom()'),
                              state(f'ReadItemID({discarded}).StuckInWhom()'))) from exc
    # Two dead teammates split a three-XP budget. The healthy payer receives none.
    team["w"]["held"] = 3
    path.write_text(json.dumps(record))
    load(1)
    director("due=the_time+120;")
    for peer, seat in ((host,bot),(guest,visitor)):
        _code(peer, "SetKnockedOut(_dead);Ragdoll(_RGDL_LIMP);", fighter(peer,seat)["id"])
    wait(lambda: sum(m.get("heal_quote",0) for m in view()["equipment"]) == 26, "two full revival quotes")
    assert host.bridge.call("progression",actor=owner,target=owner,action="buy",key="heal_all")["submitted"]
    try:
        wait(lambda: view()["held"] == 0 and all(fighter(peer,seat)["knocked_out"] == 0 and
             math.isclose(fighter(peer,seat)["permanent_health"],1.5 / 13,abs_tol=.005)
             for peer,seat in ((host,bot),(guest,visitor))), "lowest health teammates revive evenly")
    except Exception as exc:
        raise AssertionError((view()["held"], [(fighter(peer,seat)["knocked_out"],fighter(peer,seat)["permanent_health"]) for peer,seat in ((host,bot),(guest,visitor))])) from exc
    def close_with_guest_down():
        _code(guest,"SetKnockedOut(_dead);Ragdoll(_RGDL_LIMP);",fighter(guest,visitor)["id"])
        wait(lambda: fighter(host,visitor)["knocked_out"] != 0, "host sees downed guest")
        assert host.bridge.call("progression",actor=owner,action="force_finish")["submitted"]
        wait(lambda: state("revival_due") == "false", "post-shop revival processed")
    close_with_guest_down()
    assert fighter(guest,visitor)["knocked_out"] != 0
    record["rules"]["mode_settings"]["survival"]["progression_shop_heal"] = 0
    path.write_text(json.dumps(record))
    load(1)
    assert "heal_all_price" not in view()
    close_with_guest_down()
    wait(lambda: fighter(guest,visitor)["knocked_out"] == 0, "free revival after host closes shop")
    # Leave a live game with issued equipment, then start the same map again.
    team["w"]["held"] = 4000
    path.write_text(json.dumps(record))
    load(1)
    director("due=the_time+120;")
    buy("spear", owner, 1500)
    buy("armor_3", owner, 80)
    save(3)
    load(3)
    director("due=the_time+120;")
    host.bridge.call("key", key="Space", down=True)
    wait(lambda: not view()["shop_open"], "Space readies the shared shop")
    hero = fighter(host,owner)["id"]
    jump = 'GetInputDown(this_mo.controller_id,"jump")'
    time.sleep(.3)
    assert _probe(host, jump, hero) == "false", "holding Ready jumped after the shop closed"
    host.bridge.call("key", key="Space", down=False)
    host.bridge.call("key", key="Space", down=True)
    wait(lambda: _probe(host, jump, hero) == "true", "a fresh Space press can jump")
    host.bridge.call("key", key="Space", down=False)
    def equipped():
        bodies = [fighter(host,id) for id in (owner,visitor,bot)]
        return (any(any(a["region"] and a["enabled"] for a in c["armor_attachments"]) for c in bodies) and
                any(item["file"].lower().endswith("dogspear.xml") and
                    any(item["id"] in c["weapon_slots"][:4] for c in bodies)
                    for item in host.bridge.call("state")["items"]))
    wait(equipped, "party holds the bought spear and wears the armor")
    director("LobbyEndGame();")
    for peer in peers:
        wait(lambda: peer.bridge.status()["online"]["lobby_waiting"] and not peer.bridge.status()["level_loaded"],
             "unfinished run returns to lobby")
    _code(host, "LobbyStart();")
    _ready(host, SANDBOX_MAP)
    wait(lambda: state("host_ready") == "true", "fresh director deploys")
    assert state("int(phase)") == "0"
    director("due=the_time+45;")
    assert view()["held"] == 0 and state("battery") == "1"
    ledger = host.bridge.call("progression",actor=owner)["ledger"]
    assert all(row["weapons"] == 0 and not row.get("extra_weapons") and not any(row["armor"]) for row in ledger["players"])
    for seat in (owner, visitor, bot):
        body = fighter(host, seat)
        assert not any(a["enabled"] and a["region"] for a in body["armor_attachments"])
        assert all(item < 0 for item in body["weapon_slots"][:4])
    companion = fighter(host,bot)["id"]
    loot = int(state('CreateObject("Data/Items/flint_knife.xml",true)'))
    director(f'ReadObjectFromID({loot}).SetTranslation(ReadCharacterID({companion}).position+vec3(0,.15f,.3f));')
    wait(lambda: int(state(f'ReadItemID({loot}).HeldByWhom()')) == companion, "bot arms during opening deployment")
    assert state("launched") == "0"
    assert not script_errors(host) and not script_errors(guest), (script_errors(host), script_errors(guest))
    return {"passed": True, "metrics": {"partial_heal_xp": 2.5, "companion_highest": "wolf", "companion_equipped": "cat", "shop_seconds": 10}, "notes": []}


def campaign_race_equipment(ctx):
    """A legacy race upgrade and a new equipment choice on an authored cat protagonist."""
    import time

    campaign = "com-wolfire-drika"
    level = "drika/foltisearch.xml"
    host = ctx.instance("race_campaign_host", width=1280, height=720, keys={
        **RENDER_KEYS, "mp_port": "29901", "player_invincible": "true"})
    bridge = host.bridge

    def wait(predicate, label):
        return bridge.wait(predicate, 50, step=.1, what=label)

    def account():
        return bridge.call("progression", actor=seat)["view"]

    def form():
        return next((row for row in bridge.status()["progression_ui"] if row["actor"] == seat), {})

    def avatar():
        body = _rows(host)[0]["avatar_id"]
        return next((actor for actor in bridge.state() if actor["id"] == body), {})

    def save(slot):
        _code(host, f"SessionSave({slot});", "level")
        path = Path(host.writedir, f"Data/SessionSaves/slot{slot}.json")
        wait(path.is_file, "open shop saved")
        return path

    def load(slot):
        _code(host, f"SessionLoad({slot});", "level")
        wait(lambda: bridge.status()["online"]["lobby_waiting"] and not bridge.status()["level_loaded"],
             "card opens lobby")
        _code(host, "LobbyStart();")
        _ready(host, level)
        wait(lambda: account().get("shop_open"), "saved shop restored")

    def click_race(species):
        def rect():
            return form().get("race_rects", {}).get("race_"+species+"@"+str(seat))
        xy = wait(rect, "owned race button visible in Equipment")
        pos = dict(x=round((xy[0]+xy[2])/2), y=round((xy[1]+xy[3])/2))
        for buttons in (0, 1, 0):
            bridge.call("pointer", **pos, buttons=buttons)
            time.sleep(.09)

    _code(host, "LobbyBeginHost();")
    seat = _rows(host)[0]["id"]
    _code(host, f'LobbySetSelection("{campaign}","{campaign}","Data/Levels/{level}",false);'
          'LobbySetModeSetting("progression",1);LobbyStart();')
    _ready(host, level)
    wait(lambda: avatar().get("char_path","").endswith("fancy_striped_cat.xml"), "preserved campaign protagonist")
    _code(host, "ProgressionBeginShop(false);", "level")
    wait(lambda: form().get("columns"), "both shop columns drawn")
    assert account()["races"] == [{"id":"cat", "name":"Cat"}] and account()["equipped_race"] == "cat"
    assert not bridge.call("progression", actor=seat, action="equip_race", key="rabbit")["submitted"]
    # Old savecards stored only the most recently purchased race and included
    # the host's ledge assist among the saved match rules.
    _code(host, 'SetConfigValueBool("auto_ledge_grab",true);SaveConfig();', "level")
    path = save(1)
    record = json.loads(path.read_text())
    assert "auto_ledge_grab" not in record["rules"]["match"]
    record["rules"]["match"]["auto_ledge_grab"] = "false"
    record["rules"]["preset"] = "Expert"
    runtime = record["session_mods"]["og-online-progression"]["runtime"]
    row = next(p for p in runtime["players"] if p["id"] == seat)
    row["race"] = 3
    assert "first_race" not in row and "equipped_race" not in row
    path.write_text(json.dumps(record))
    load(1)
    assert _probe(host, 'GetConfigValueBool("auto_ledge_grab")', "level") == "true"
    wait(lambda: avatar().get("char_path","").endswith("dog_soldier.xml"), "legacy purchased dog deployed")
    wait(lambda: [r["id"] for r in account()["races"]] == ["cat","dog"], "campaign actor recovers starting race")
    before = (account()["held"], account()["pooled"])
    click_race("cat")
    wait(lambda: avatar().get("char_path","").endswith("fancy_striped_cat.xml"), "original striped cat re-equipped")
    assert account()["equipped_race"] == "cat"
    # Start on a clicked equipment row; navigation must cross its scroller
    # and exit through Ready after traversing the upgrade cards.
    bridge.call("key", key="Left", down=True)
    wait(lambda: form().get("focus") in form().get("visible_cards", []), "Left enters the upgrade column")
    bridge.call("key", key="Left", down=False)
    bridge.call("key", key="Down", down=True)
    try:
        wait(lambda: form().get("focus") == "ready", "Down beyond the last upgrade reaches Ready")
    except Exception as exc:
        raise AssertionError({k: form().get(k) for k in ("focus","columns","scroll","visible_cards")}) from exc
    bridge.call("key", key="Down", down=False)
    assert (account()["held"], account()["pooled"]) == before
    card = next(c for c in account()["cards"] if c["id"]=="race_upgrade")
    assert card["label"] == "Dog to Wolf" and card["cost"] == 38400
    saved = json.loads(save(2).read_text())["session_mods"]["og-online-progression"]["runtime"]
    row = next(p for p in saved["players"] if p["id"]==seat)
    assert (row["first_race"], row["race"], row["equipped_race"]) == (2, 3, 2)
    load(2)
    wait(lambda: avatar().get("char_path","").endswith("fancy_striped_cat.xml"), "selected starting cat survives reload")
    assert not script_errors(host), script_errors(host)
    return {"passed": True, "metrics": {"starting_race":"cat","legacy_owned":"dog","selected":"cat",
                                        "next_upgrade_xp":card["cost"]}, "notes":[]}


def survival_downed_host(ctx):
    """A surviving guest alone can ready the independent shop and redeploy the host."""
    host = ctx.instance("downed_host", keys={**RENDER_KEYS, "mp_port":"29891"})
    guest = ctx.instance("surviving_guest", keys={**RENDER_KEYS, "mp_port":"29892"})
    wait = host.bridge.wait
    _code(host, "LobbyBeginHost();")
    guest.bridge.call("connect", ip="127.0.0.1:29891")
    wait(lambda: len(_rows(host)) == 2, 40, what="two seats")
    owner = next(p["id"] for p in _rows(host) if p["host"])
    visitor = next(p["id"] for p in _rows(host) if not p["host"])
    _code(host, f'LobbySetSelection("survival","","{SANDBOX_MAP}",false);'
          f'LobbySetPlayerTeam({owner},1);LobbySetPlayerTeam({visitor},1);'
          'LobbySetModeSetting("progression",1);LobbySetModeSetting("progression_shared",0);'
          'LobbySetModeSetting("progression_timer",0);LobbyStart();')
    for peer in (host, guest):
        _ready(peer, SANDBOX_MAP)
    def enemies():
        return [p for p in host.bridge.state() if "survival_enemies" in p["teams"] and p["knocked_out"] == 0]
    wait(enemies, 40, what="wave starts")
    hero = next(p["avatar_id"] for p in _rows(host) if p["host"])
    ally = next(p["avatar_id"] for p in _rows(guest) if p["id"] == visitor)
    _code(host, "SetKnockedOut(_dead);Ragdoll(_RGDL_LIMP);", hero)
    _code(guest, "permanent_health=temp_health=blood_health=.7f;", ally)
    _code(host, "ScoreFor(1).last_contact=the_time-46; Publish();", "level", "level_specific")
    wait(lambda: _probe(guest, 'hud_state["searching"].size()', "level", "level_specific") == "1",
         10, what="guest receives idle team locator")
    host.bridge.call("input", controller=0, hold={"quit": 1}, steps=1)
    wait(lambda: 0 in host.bridge.status()["open_menu_players"], 12, what="host opens pause menu")
    host.bridge.call("exec", target="player_menu", local_player=0, code='imGUI.receiveMessage(IMMessage("debug_kill_bots"));')
    host.bridge.call("exec", target="player_menu", local_player=0, code='this_ui.SendCallback("close");')
    def shop():
        return guest.bridge.call("progression",actor=visitor)["view"]
    wait(lambda: shop().get("shop_open"), 45, what="guest reaches intermission")
    assert all(card["id"] != "restore_health" for card in shop()["cards"])
    wait(lambda: float(_probe(guest, "permanent_health", ally)) > .99, 15, what="free recovery")
    assert guest.bridge.call("progression", actor=visitor, action="ready")["submitted"]
    wait(lambda: not shop().get("shop_open"), 15, what="dead host does not block shop")
    wait(lambda: _probe(host, "battery", "level", "level_specific") == "2" and enemies(), 60, what="second battery fighting")
    wait(lambda: _probe(host, "knocked_out", hero) == "0", 15, what="host redeployed")
    assert not any(script_errors(p) for p in (host, guest))
    return {"passed":True, "metrics":{"battery":2}, "notes":[]}
