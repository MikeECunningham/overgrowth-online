"""Stock staff/broadsword, player stats, reward-scaled bars and Arena shop timing."""
import json
import math
import shutil
import time
from pathlib import Path

from .campaign_scaling_suite import RENDER_KEYS
from .mode_settings_suite import ARENA, ARENA_MAP, _probe
from .newcampaign_local_suite import CAMPAIGN, FIRST, _code, _ready, _rows, _skip
from .scenarios import script_errors


def progression_weapons_xp(ctx):
    host = ctx.instance("progression_weapons_host", width=1280, height=720, keys={
        **RENDER_KEYS, "show_stats_readout":"true", "mp_port": "28581", "difficulty_scaling": "true", "game_difficulty": "0.5",
        "campaign_mp_scaling": "false", "campaign_armor_scaling": "false",
        "campaign_weapon_scaling": "false", "campaign_ai_scaling": "false",
        "player_invincible": "true", "armor_localized": "2", "tutorials": "false",
        "oo_arena_bots": "0", "oo_arena_random": "false",
    })
    guest = ctx.instance("progression_weapons_guest", width=800, height=600,
                         keys={**RENDER_KEYS, "show_stats_readout":"true", "mp_port": "28582"})
    peers = host, guest

    def wait(predicate, label, seconds=40):
        try:
            return host.bridge.wait(predicate, seconds, step=.1, what=label)
        except Exception:
            diagnostic = {"waiting_for": label}
            for peer in peers:
                try:
                    diagnostic[peer.name] = {"status": peer.bridge.status(),
                        "players": [data(peer, row["id"]) for row in _rows(peer) if not row["bot"]]}
                    if "broadsword" in label:
                        diagnostic[peer.name]["world"] = peer.bridge.call("state")
                except Exception as error:
                    diagnostic[peer.name] = str(error)
            (Path(ctx.out_dir) / "progression_failure.json").write_text(json.dumps(diagnostic, indent=2), encoding="utf-8")
            raise

    def data(peer, player, **arguments):
        return peer.bridge.call("progression", actor=player, **arguments)

    def view(peer, player):
        return data(peer, player)["view"]

    def action(peer, player, command, key=""):
        result = data(peer, player, action=command, key=key)
        assert result["submitted"], (player, command, key, result)

    def avatar(player, peer=host):
        return next(row["avatar_id"] for row in _rows(peer) if row["id"] == player)

    def character(player, peer=host):
        return next(row for row in peer.bridge.state() if row["id"] == avatar(player, peer))

    def readout(peer):
        rows = peer.bridge.status()["progression_ui"]
        return rows[0] if rows else {}

    def arena_code(code):
        return host.bridge.call("exec", target="level", context="level_specific", code=code)

    def arena_probe(expression):
        host.bridge.call("level_messages", prefix="weapon_arena_probe ")
        arena_code('level.SendMessage("weapon_arena_probe " + (' + expression + '));')
        lines = host.bridge.call("level_messages", prefix="weapon_arena_probe ")["messages"]
        return lines[-1].split(" ", 1)[1]

    def phase():
        return int(arena_probe("int(phase)"))

    def ready():
        action(host, host_player, "ready")
        action(guest, guest_player, "ready")
        wait(lambda: not view(host, host_player).get("shop_open"), "both players close shop")

    def files(player, peer=host):
        world = peer.bridge.call("state")
        person = next(row for row in world["characters"] if row["id"] == avatar(player, peer))
        attached = {entry["common_id"] for entry in person["attachments"]}
        return {item["file"].split("/")[-1].lower() for item in world["items"]
                if item["common_id"] in attached}

    _code(host, 'LobbyBeginHost();'
          f'LobbySetSelection("{CAMPAIGN}","{CAMPAIGN}","Data/Levels/{FIRST}",false);'
          'LobbySetModeSetting("progression",1);LobbySetModeSetting("progression_shared",0);', "menu")
    guest.bridge.call("connect", ip="127.0.0.1:28581")
    wait(lambda: all(len(_rows(peer)) == 2 for peer in peers), "two progression players")
    host_player = next(row["id"] for row in _rows(host) if row["peer_id"] == 255)
    guest_player = next(row["id"] for row in _rows(host) if row["peer_id"] != 255)
    assert _probe(host, f'LobbyProfileEdit({host_player},"create","","Armorer")') == "true"
    assert _probe(host, f'LobbyProfileEdit({host_player},"set","weapon.dog_knife","cinder_knife")') == "true"
    _code(host, 'LobbyStart();', "menu")
    for peer in peers:
        _ready(peer, FIRST)
    _skip(host)
    for peer in peers:
        _code(peer, 'for(int i=0;i<GetNumCharacters();++i){MovementObject@ c=ReadCharacter(i);'
              'if(Online_IsPlayerCharacter(c.GetID())){if(!c.network_proxy)c.static_char=true;}'
              'else c.Execute("this_mo.static_char=true;combat_allowed=false;chase_allowed=false;always_unaware=true;listening=false;");}')
    hero = character(host_player)
    enemies = []
    for offset in (4, 7):
        enemy_id = host.bridge.call("spawn", path="Data/Objects/IGF_Characters/IGF_GuardActor.xml",
                                    pos=[hero["pos"][0] + offset, hero["pos"][1] + .2, hero["pos"][2]],
                                    teams="xp_scale_enemy")["object_id"]
        _code(host, 'this_mo.static_char=true;combat_allowed=false;always_unaware=true;', enemy_id)
        enemies.append(enemy_id)
    _code(host, 'ScriptParams@ goals=ReadObjectFromID(14).GetScriptParams();'
          f'goals.SetString("goal_4","defeat {enemies[0]} {enemies[1]} no_delay");'
          'goals.SetString("goal_4_pre","");goals.SetString("goal_4_post","");'
          'for(int i=0;i<GetNumHotspots();++i){Hotspot@ h=ReadHotspot(i);if(h.GetID()==14){'
          'h.SetIntVar("progress",4);h.SetFloatVar("win_time",-1);}}')
    wait(lambda: view(host, host_player).get("xp_scale", {}).get("encounter_expected") == 32,
         "purple scale uses the exact two-rabbit objective")
    wait(lambda: view(guest, guest_player).get("xp_scale") == view(host, host_player)["xp_scale"],
         "host XP denominators reach guest")
    time.sleep(1)  # settle ordinary first-load observation and authored activation
    initial_world = view(host, host_player)["xp_scale"]["world_remaining"]
    assert initial_world >= 32
    (Path(ctx.out_dir) / "xp_world_before.json").write_text(json.dumps({
        "initial_world": initial_world, "view": view(host, host_player), "characters": host.bridge.state(),
    }, indent=2), encoding="utf-8")
    _code(host, f'attacked_by_id={avatar(host_player)};SetKnockedOut(_unconscious);', enemies[0])
    wait(lambda: view(host, host_player)["xp_scale"]["world_remaining"] == initial_world - 16,
         "green scale loses exactly the defeated enemy bounty")
    wait(lambda: all(view(peer, player)["pooled"] == 16 for peer, player in
                     ((host, host_player), (guest, guest_player))), "real knockout awards pending XP")
    wait(lambda: math.isclose(readout(host).get("purple_fraction", 0), .5, abs_tol=.001),
         "pending purple XP is half the encounter reward")
    _code(host, 'ProgressionCheckpoint();')
    wait(lambda: math.isclose(readout(host).get("green_fraction", 0), 16 / initial_world, abs_tol=.001),
         "green fill includes the banked 16 XP in the projected final balance")

    # Award incidental as well as objective bounties in the same checkpoint.
    _code(host, 'for(int i=0;i<GetNumCharacters();++i){'
          f'ProgressionReportHit(ReadCharacter(i).GetID(),{avatar(host_player)},0,true);}}')
    def full_bars(peer, player):
        account = view(peer, player)
        ui = readout(peer)
        return (account["pooled"] > account["xp_scale"]["encounter_expected"] == 32 and
                account["xp_scale"]["world_remaining"] == 0 and
                ui["green_fraction"] == ui["purple_fraction"] == 1 and
                ui["display_pooled"] == account["pooled"])

    wait(lambda: full_bars(host, host_player) and full_bars(guest, guest_player),
         "no enemies remain and actual pooled XP exceeds the full purple bar")

    # Build a bounded purse through the normal host reward/bank eligibility.
    _code(host, f'for(int n=0;n<180;++n){{ProgressionReportHit({enemies[1]},{avatar(host_player)},0,true);'
          'ProgressionCheckpoint();ProgressionResetAttempt();}ProgressionBeginShop(false);')
    wait(lambda: all(view(peer, player).get("shop_open") for peer, player in
                     ((host, host_player), (guest, guest_player))), "two player shops")
    wait(lambda: readout(host).get("stats_drawn") and readout(guest).get("stats_drawn"),
         "both shop stat columns draw")
    def accumulated_rewards(peer, player):
        account = view(peer, player)
        balance = account["held"]
        remaining = account["xp_scale"]["world_remaining"]
        return (balance > initial_world and remaining > 0 and
                math.isclose(readout(peer)["green_fraction"], balance / (balance + remaining), abs_tol=.001))

    wait(lambda: accumulated_rewards(host, host_player) and accumulated_rewards(guest, guest_player),
         "both wallets can earn beyond the forecast while green fill still allows for remaining enemies")
    cards = {card["id"]: card for card in view(host, host_player)["cards"]}
    assert cards["staff"]["label"] == "Staff" and cards["staff"]["cost"] == 750
    assert cards["broadsword"]["label"] == "Broadsword" and cards["broadsword"]["cost"] == 1500
    assert readout(host)["columns"] and not readout(guest)["columns"]
    assert list(cards).index("dagger") < list(cards).index("rat_blade") < list(cards).index("staff") < list(cards).index("spear")
    equipment_view = view(host,host_player)
    categories = {key for key in cards if "owned_" + key in equipment_view}
    assert len(categories - {"arrow", "kendo", "kendo_2h", "reaper_axe"}) == 33, categories
    assert {"stone_knife", "handhammer", "hatchet", "khoen_sword", "khoen_bloody"} <= categories
    assert {"flint_knife", "dog_knife", "spear", "sword", "broadsword", "dog_scabbard"} <= categories
    assert categories.isdisjoint({"flint_knife_c2", "cinder_knife", "cinder_spear", "cinder_sword",
                                  "cinder_broadsword", "cinder_scabbard"})
    assert {"glaive", "cinder_glaive", "metal_macuahuitl", "glass_macuahuitl", "dog_hammer", "pole_hammer"} <= categories
    assert all(cards[k]["cost"] == max(cards[w]["cost"] for w in categories) == 1500
               for k in ("spear", "glaive", "sword", "rapier", "bastard_sword", "broadsword"))
    daggers = {"dagger", "throwing_knife", "flint_knife", "dog_knife", "main_gauche", "gabenife", "rat_blade", "stone_knife"}
    assert {key for key in categories if cards[key]["cost"] == 250} == daggers
    assert all(cards[key]["cost"] >= 600 for key in categories - daggers)
    assert [cards[key]["cost"] for key in ("dog_scabbard", "tool_awl", "torch", "rat_machete", "dog_hammer")] == [600, 650, 650, 850, 1320]
    for peer, player in ((host, host_player), (guest, guest_player)):
        assert [item["slot"] for item in view(peer, player)["inventory"]] == ["Left hand","Right hand","Left belt","Right belt"]
    host.bridge.call("input", controller=0, hold={"menu_scroll_down": 1}, steps=-1)
    wait(lambda: "staff" in readout(host).get("visible_cards", []),
         "new stock weapon cards are visible in the actual shop")
    time.sleep(.8)
    host.bridge.call("input", controller=0, release=["menu_scroll_down"])
    ctx.shot(host, "expanded_weapon_shop_and_stats")
    # Sell an ordinary map weapon from a remote player's belt; both machines
    # resolve the same physical item and the host can charge it only once.
    _code(host, f'int id=CreateObject("Data/Items/rat_weapons/rat_machete.xml",false);'
          f'ReadObjectFromID({avatar(guest_player)}).AttachItem(ReadObjectFromID(id),_at_sheathe,false);')
    def machete(peer):
        return next((r for r in view(peer,guest_player)["inventory"] if r.get("label")=="Rat machete"), None)
    wait(lambda: machete(host) and machete(guest), "both peers list a supplied belt weapon")
    item = machete(guest)
    assert item["slot"] == "Left belt" and item["price"] == cards["rat_machete"]["cost"] / 2
    before = view(guest,guest_player)["held"]
    action(guest,guest_player,"sell",item["sell_key"])
    wait(lambda: not machete(guest) and view(guest,guest_player)["held"] == before + item["price"], "remote half-price sale")
    action(guest,guest_player,"sell",item["sell_key"])
    assert not view(host,guest_player)["owned_rat_machete"]
    for key in ("staff", "broadsword", "dog_knife", "bone_health", "armor_3"):
        action(host, host_player, "buy", key)
    # The issued broadsword is the resale/physics fixture below. Purchases now
    # keep earlier socket assignments until the player chooses a replacement.
    action(host, host_player, "equip", "broadsword")
    action(guest, guest_player, "buy", "flesh_health")
    wait(lambda: view(host, host_player)["stats"]["bone_health_rank"] == 1 and
         view(guest, guest_player)["stats"]["flesh_health_rank"] == 1, "each readout shows its own upgrades")
    wait(lambda: view(host, host_player)["stats"]["armor"][3] == 1,
         "shop column previews the selected wooden forearm guard")
    assert view(host, host_player)["stats"]["player"] == host_player
    assert view(guest, guest_player)["stats"]["player"] == guest_player
    assert view(host, host_player)["stats"]["flesh_health_rank"] == 0
    assert view(guest, guest_player)["stats"]["bone_health_rank"] == 0
    assert view(host, host_player)["owned_staff"] and view(host, host_player)["owned_broadsword"]
    ctx.shot(host, "purchased_stats_and_armor")
    ready()
    wait(lambda: all({"dogbroadsword.xml", "cinderbreatheknife.xml"} <= files(host_player, peer) for peer in peers),
         "selected skin and mundane broadsword appear as physical items on both peers")
    wait(lambda: character(host_player)["combat_stats"]["progression_health"] == 1 and
         readout(host).get("stats_drawn"), "upgraded gameplay stats column stays visible")
    wait(lambda: math.isclose(view(host, host_player)["stats"]["armor_rating"], .0325, abs_tol=.0001),
         "gameplay armor readout follows the actual worn wood plate")
    armor_stats = view(host,host_player)["stats"]
    assert armor_stats["armor_mode"] == 2 and math.isclose(armor_stats["armor_reduction"], 1 - 1/1.0325, abs_tol=.0001)
    ctx.shot(host, "gameplay_stats_and_reward_bars")
    _code(host, 'ProgressionBeginShop(false);')
    belt = view(host,host_player)["inventory"]
    issued = next(i for i in belt if i.get("label") == "Broadsword")
    assert issued["purchased"] and "sell_key" not in issued
    assert any(i.get("label") == "Cinderbreathe knife" and i.get("purchased") for i in belt)
    wait(lambda: view(guest,guest_player).get("shop_open"), "guest sees reopened shop")
    assert view(host,host_player)["can_sell_floor"] and not view(guest,guest_player)["can_sell_floor"]
    assert not data(guest,guest_player,action="sell_floor")["submitted"]
    hero = avatar(host_player)
    physical = issued["item"]
    _code(host, f'this_mo.DetachItem({physical});NotifyItemDetach({physical});', hero)
    # Sweep existing world loot first, then isolate the payout for one copy
    # of the same model as the dropped purchase.
    data(host,host_player,action="sell_floor")
    empty = view(host,host_player)
    assert empty["floor_sale_count"] == 0 and empty["floor_sale_price"] == 0
    before = empty["held"]
    peer_before = view(host,guest_player)["held"]
    drop = host.bridge.call("spawn",path="Data/Items/DogWeapons/DogBroadSword.xml",pos=character(host_player)["pos"])["object_id"]
    quote = view(host,host_player)
    assert quote["floor_sale_count"] == 1 and quote["floor_sale_price"] == cards["broadsword"]["cost"] / 10
    host.bridge.call("key", key="F")
    wait(lambda: view(host,host_player)["floor_sale_count"] == 0, "F sells loose weapons in the individual shop")
    assert view(host,host_player)["held"] == before + cards["broadsword"]["cost"] / 10
    assert view(host,guest_player)["held"] == peer_before
    assert not data(host,host_player,action="sell_floor")["submitted"]
    for peer in peers:
        wait(lambda: physical in {i["common_id"] for i in peer.bridge.call("state")["items"]}
             and drop not in {i["common_id"] for i in peer.bridge.call("state")["items"]},
             "only the loose non-purchased copy was removed")
    _code(host,f'ReadObjectFromID({hero}).AttachItem(ReadObjectFromID({physical}),_at_grip,false);')
    def picked_up():
        return next((i for i in view(host,host_player)["inventory"] if i["item"] == physical), None)
    pickup = wait(picked_up,"recover purchased broadsword")
    assert pickup["purchased"] and "sell_key" not in pickup
    slot = next(n for n,i in enumerate(view(host,host_player)["inventory"]) if i["item"] == physical)
    assert not data(host,host_player,action="sell",key=f"sell_{slot}_{physical}_broadsword")["submitted"]
    assert view(host,host_player)["owned_broadsword"]
    action(host, host_player, "equip", "staff")
    ready()
    _code(host, 'level.SendMessage("reset");')
    _skip(host)
    wait(lambda: all("staffbasic.xml" in files(host_player, peer) and
                     "dogbroadsword.xml" not in files(host_player, peer) for peer in peers),
         "staff replaces selected broadsword correctly on campaign retry")

    # Arena uses real timers and KO callbacks. Ordinary rounds/draws continue
    # automatically; only a completed match opens a shop and waits for Ready.
    _code(host, 'LobbyEndGame();')
    wait(lambda: all(peer.bridge.status()["online"]["lobby_waiting"] for peer in peers), "return to lobby")
    _code(host, f'LobbySetSelection("{ARENA}","{ARENA}","{ARENA_MAP}",false);'
          f'LobbySetForceTeams(true);LobbySetPlayerTeam({host_player},1);LobbySetPlayerTeam({guest_player},2);'
          'LobbySetModeSetting("progression",1);LobbySetModeSetting("progression_shared",0);'
          'LobbySetModeSetting("progression_gain_round",1);LobbySetModeSetting("progression_timer",0);'
          'LobbyStart();', "menu")
    for peer in peers:
        _ready(peer)
    wait(lambda: phase() == 2, "Arena reaches actual first fight", 90)
    assert arena_probe("roster.length()") == "2", "manual teams avoid temporary template fighters"
    wait(lambda: all(view(peer, player).get("xp_scale", {}).get("encounter_label") == "Current match"
                     for peer, player in ((host, host_player), (guest, guest_player))),
         "Arena purple denominator follows its actual match roster")
    arena_code('max_points=2;')
    assert view(host,host_player)["stats"]["bone_health_rank"] == 0
    assert view(host,host_player)["held"] == 0
    _code(host, f'array<int> winners={{{avatar(host_player)}}};'
          'for(int k=0;k<100;++k){ProgressionArenaWin(winners,false);ProgressionResetAttempt();}'
          'ProgressionBeginShop(false);')
    # This synthetic mid-round shop can open while the Arena starter still
    # occupies a hand. Release it before equipping the two-handed staff.
    for row in view(host, host_player)["inventory"]:
        if row.get("sell_key"):
            action(host, host_player, "sell", row["sell_key"])
    action(host,host_player,"buy","broadsword")
    action(host,host_player,"buy","staff")
    action(host,host_player,"equip","staff")
    ready()
    wait(lambda: all("staffbasic.xml" in files(host_player, peer) for peer in peers),
         "new Arena purchases equip on both peers")

    def knock_guest():
        _code(guest, 'this_mo.static_char=false;invincible=false;ko_shield=0;TakeDamage(10);',
              avatar(guest_player, guest))
        wait(lambda: phase() == 3, "real Arena knockout enters winner camera")
        assert all(not view(peer, player).get("shop_open") for peer, player in
                   ((host, host_player), (guest, guest_player)))
        time.sleep(1)
        assert phase() == 3 and not view(host, host_player).get("shop_open"), \
            "shop interrupted round winner camera"

    def shop_waits_for_ready(expected_phase, selection):
        wait(lambda: phase() == expected_phase and view(host, host_player).get("shop_open"),
             "shop opens after winner camera")
        current_round = arena_probe("round_number")
        time.sleep(.5)
        assert phase() == expected_phase and arena_probe("round_number") == current_round
        action(host, host_player, "equip", selection)
        ready()
        wait(lambda: phase() == 2, "Ready releases next Arena fight")

    def next_round_without_shop():
        previous_round = arena_probe("round_number")

        def continued():
            assert all(not view(peer, player).get("shop_open") for peer, player in
                       ((host, host_player), (guest, guest_player))), "shop opened between rounds"
            return phase() == 1 and arena_probe("round_number") != previous_round

        wait(continued, "round camera leads directly to the next intro")
        wait(lambda: phase() == 2, "next round starts without Ready")

    arena_code('spot_weapons={"Data/Items/DogWeapons/DogKnife.xml"};')
    knock_guest()
    next_round_without_shop()
    wait(lambda: all({"staffbasic.xml", "dogknife.xml"} <= files(host_player, peer) for peer in peers),
         "ordinary round equips the staff and keeps the supplied dagger on a belt")
    arena_code('max_points=1;')
    knock_guest()
    wait(lambda: phase() == 4, "winning round enters match winner camera")
    assert not view(host, host_player).get("shop_open")
    time.sleep(1)
    assert phase() == 4 and not view(host, host_player).get("shop_open"), "shop interrupted match camera"
    shop_waits_for_ready(6, "broadsword")
    wait(lambda: all("dogbroadsword.xml" in files(host_player, peer) for peer in peers),
         "next match applies selected broadsword on both peers")
    _code(host, 'LobbyEndGame();')
    wait(lambda: all(peer.bridge.status()["online"]["lobby_waiting"] for peer in peers), "lobby before shop-disabled case")
    _code(host, 'LobbySetModeSetting("progression",0);LobbyStart();', "menu")
    for peer in peers:
        _ready(peer)
    wait(lambda: phase() == 2, "shop-disabled Arena fight")
    arena_code('max_points=2;')
    knock_guest()
    wait(lambda: phase() == 1, "shop-disabled winner timer leads directly to next intro")
    assert not data(host, host_player)["view"]["enabled"]
    wait(lambda: phase() == 2, "shop-disabled next fight starts automatically")
    assert all(not script_errors(peer) for peer in peers), [script_errors(peer) for peer in peers]
    return {
        "passed": True,
        "metrics": {"world_xp_before": initial_world, "encounter_xp": 32,
                    "weapons": ["staffbasic.xml", "DogBroadSword.xml"],
                    "player_specific_stats": True, "armor_rating": .0325,
                    "arena_match_only_shop_round_and_disabled": True},
        "notes": [],
    }


def progression_inventory_save(ctx):
    """A sold authored weapon stays sold after a cold load of the same map."""
    # An actual optional mod registers its own category and extends it with
    # a skin. Every incompatible appearance is excluded from its choices.
    mod = Path(ctx.out_dir) / "session-rules"
    fixture = Path(__file__).resolve().parents[2] / "test/mods/session-rules"
    shutil.copytree(fixture, mod)
    items = mod / "Data/Items/TestArmory"
    items.mkdir(parents=True)
    model = "Data/Objects/Weapons/flint_knife.xml"
    def make_item(name, model, reach):
        grip = "Data/Animations/r_dogweapongrip.anm" if name != "incomplete" else "Data/Animations/TestArmory/missing.anm"
        hands, mass, tip = ("01", "1.0 kg", "0.30") if name == "painted" else ("1", "1 kg", ".3")
        if name == "painted":
            reach = f"{reach:.1f}"
        ranges = (reach, 0) if name == "reversed" else (0, reach)
        (items / (name + ".xml")).write_text(
            f'<item><type>weapon</type><appearance obj_path="{model}"/><label>knife</label>'
            f'<grip ik_attach="rightarm" anim="{grip}" hands="{hands}"/>'
            f'<points><tip x="0" y="{tip}" z="0"/></points>'
            f'<range extend="{ranges[0]}"/><range extend="{ranges[1]}"/><physics mass="{mass}"/></item>')
    for name, appearance, reach in (("plain", model, 1), ("painted", "Data/Objects/Weapons/flint_knife_c2.xml", 1),
                                    ("long", model, 2), ("wide", "Data/Objects/Weapons/Rapier.xml", 1),
                                    ("reversed", model, 1), ("incomplete", model, 1)):
        make_item(name, appearance, reach)
    def skin(name, tier):
        return f'<Skin id="{name}" label="{name}" rarity="{tier}" path="Data/Items/TestArmory/{name}.xml"/>'
    category = "session-rules.test_blade"
    (mod / "weapon_categories.xml").write_text(
        f'<WeaponCategories><Category id="{category}" label="Test blade" hand="off" price="stick" rarity="1">'
        + skin("plain", 0) + f'</Category><Extend id="{category}">'
        + ''.join(skin(name, 2) for name in ("painted", "long", "wide", "reversed", "incomplete"))
        + '</Extend></WeaponCategories>')

    def instance(name, port):
        return ctx.instance(name, width=1280, height=720, mods=[str(mod)], keys={
            **RENDER_KEYS, "mp_port": str(port), "player_invincible": "true", "tutorials": "false",
        })

    def shop(peer):
        return peer.bridge.call("progression", actor=_rows(peer)[0]["id"])["view"]

    def wait(peer, predicate, label):
        return peer.bridge.wait(predicate, 30, step=.15, what=label)

    def ui(peer):
        return peer.bridge.status()["progression_ui"][0]

    source = instance("item_source", 28583)
    settings = json.loads(_probe(source, "ProfileSettingsView()"))
    options = next(c["options"] for c in settings["categories"] if c["id"] == "weapon." + category)
    assert [o["id"] for o in options] == ["plain", "painted"], options
    _code(source, 'LobbyBeginHost();'
          f'LobbySetSelection("{CAMPAIGN}","{CAMPAIGN}","Data/Levels/{FIRST}",false);'
          'LobbySetModeSetting("progression",1);LobbySetModeSetting("progression_shared",0);'
          'LobbySetModeSetting("progression_gain_checkpoint",1);'
          'LobbySetModeSetting("progression_timer",0);LobbyStart();', "menu")
    _ready(source, FIRST)
    started = source.bridge.status()["game_time"]
    wait(source, lambda: source.bridge.status()["game_time"] >= started + 1, "opening dialogue accepts input")
    _skip(source)
    staff = next(item for item in source.bridge.call("state")["items"]
                 if item["file"].lower().endswith("/staffbasic.xml"))
    hero = _rows(source)[0]["avatar_id"]
    if staff["held_by"] != -1:
        _code(source, f'this_mo.DetachItem({staff["id"]});NotifyItemDetach({staff["id"]});', staff["held_by"])
    _code(source, f'ReadObjectFromID({hero}).AttachItem(ReadObjectFromID({staff["id"]}),_at_grip,false);'
          'for(int n=1;n<=20;++n)ProgressionCheckpoint(n,483);'
          'ProgressionBeginShop(false);')
    wait(source, lambda: any(i.get("label") == "Staff" for i in shop(source)["inventory"]), "authored staff in hand")
    account = shop(source)
    item = next(i for i in account["inventory"] if i.get("label") == "Staff")
    refund = account["held"] + item["price"]
    assert source.bridge.call("progression", actor=_rows(source)[0]["id"],
                              action="sell", key=item["sell_key"])["submitted"]
    assert shop(source)["held"] == refund
    assert source.bridge.call("progression", actor=_rows(source)[0]["id"], action="buy", key=category)["submitted"]
    balance = refund - next(card["cost"] for card in account["cards"] if card["id"] == category)
    assert shop(source)["held"] == balance
    _code(source, 'SessionSave(2);')
    card_path = Path(source.writedir, "Data/SessionSaves/slot2.json")
    wait(source, card_path.is_file, "shop session saved")
    saved = json.loads(card_path.read_text())
    ledger = saved["session_mods"]["og-online-progression"]["runtime"]
    assert ledger["sold_map_weapons"] == [{"item": staff["common_id"], "weapon": "staff"}]
    # A complete collection also exercises the upper ownership bits and gives
    # the second scroll area enough rows to test dragging it independently.
    ledger["players"][0]["weapons"] = (1 << 36) - 1
    card_path.write_text(json.dumps(saved))
    source.stop()
    loaded = instance("item_resume", 28584)
    for folder in ("SessionSaves", "Textures/SessionSaves"):
        shutil.copytree(Path(source.writedir, "Data", folder), Path(loaded.writedir, "Data", folder), dirs_exist_ok=True)
    _code(loaded, 'SessionLoad(2);', "menu")
    wait(loaded, lambda: loaded.bridge.status()["online"]["lobby_waiting"], "save opens lobby")
    _code(loaded, 'LobbyStart();', "menu")
    _ready(loaded, FIRST)
    wait(loaded, lambda: shop(loaded)["shop_open"] and ui(loaded)["columns"], "saved shop renders both columns")
    assert shop(loaded)["held"] == balance and shop(loaded)["offhand_category"] == category
    collection = {key for key, value in shop(loaded).items() if key.startswith("owned_") and value is True}
    assert len(collection - {"owned_arrow", "owned_kendo", "owned_" + category}) == 28
    assert "owned_cinder_sword" not in collection and "owned_sword" in collection
    wait(loaded, lambda: not any(i["common_id"] == staff["common_id"] and i["file"] == staff["file"]
                                 for i in loaded.bridge.call("state")["items"]), "sold world staff stays gone")

    def drag_rail(x):
        for y, buttons in ((235, 0), (235, 1), (450, 1), (450, 0)):
            loaded.bridge.call("pointer", x=x, y=y, buttons=buttons)
            time.sleep(.15)

    assert ui(loaded)["equipment_scroll"] == ui(loaded)["scroll"] == 0
    drag_rail(1039)
    after = ui(loaded)
    assert after["equipment_scroll"] > 0 and after["scroll"] == 0, after
    drag_rail(649)
    after_both = ui(loaded)
    assert after_both["scroll"] > 0 and after_both["equipment_scroll"] == after["equipment_scroll"], after_both
    ctx.shot(loaded, "shop_scrolled_columns")
    return {"passed": True, "metrics": {"cold_saved_refund": refund, "restored_categories": len(collection),
            "independent_scroll": True}, "notes": []}
