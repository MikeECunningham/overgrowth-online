"""Shared armor upgrades distribute each slot tier before advancing materials."""
from .campaign_scaling_suite import RENDER_KEYS
from .newcampaign_local_suite import CAMPAIGN, FIRST, _code, _probe, _ready, _rows, _skip
from .scenarios import script_errors


def progression_shared_armor(ctx):
    game = ctx.instance("shared_armor_tiers", width=960, height=540, keys={
        **RENDER_KEYS, "mp_port": "28595", "player_invincible": "true",
        "difficulty_scaling": "false", "armor_localized": "2", "tutorials": "false"})
    bridge = game.bridge
    guest = ctx.instance("shared_armor_guest", keys={**RENDER_KEYS, "mp_port": "28596"})
    _code(game, "LobbyBeginHost();", "menu")
    guest.bridge.call("connect", ip="127.0.0.1:28595")
    bridge.wait(lambda: len(_rows(game)) == 2, 30, what="remote armor recipient joins")
    _code(game, 'LobbyAddBot();', "menu")
    bot = next(p["id"] for p in _rows(game) if p["bot"])
    _code(game, f'LobbySetBotDifficulty({bot},2);'  # Begin at Casual alongside the later recruit.
          f'LobbySetSelection("{CAMPAIGN}","{CAMPAIGN}","Data/Levels/{FIRST}",false);'
          'LobbySetModeSetting("progression",1);LobbySetModeSetting("progression_shared",1);'
          'LobbySetModeSetting("progression_gain_checkpoint",1);LobbySetModeSetting("progression_timer",0);LobbyStart();', "menu")
    _ready(game, FIRST)
    _ready(guest, FIRST)
    _skip(game)
    members = sorted(p["id"] for p in _rows(game))
    buyer = next(p["id"] for p in _rows(game) if p["host"])

    def data(target=buyer, **kw):
        return bridge.call("progression", actor=buyer, target=target, **kw)

    def cards(target=buyer):
        return {c["id"]: c for c in data(target)["view"]["cards"]}

    def builds():
        return {p["id"]: p["armor"] for p in data()["ledger"]["players"]}

    _code(game, 'for(int n=1;n<=1000;++n) ProgressionCheckpoint(n,483);ProgressionBeginShop(false);')
    bridge.wait(lambda: data()["view"].get("shop_open"), 15, what="shared armor shop")
    assert data()["view"]["held"] > 12000
    assert cards()["armor_0"]["armor_material"] == 2  # No invented wood vital mesh.
    assert "tier_total" not in cards()["speed"] and "tier_total" not in cards()["recruit"]

    recipients = []
    def buy(slot, tier, target=buyer):
        key = f"armor_{slot}"
        card = cards(target)[key]
        assert card["armor_material"] == card["rarity"] == tier, card
        before = builds()
        assert card["tier_total"] == len(members)
        assert card["tier_owned"] == sum(before.get(id, [0]*9)[slot] >= tier for id in members)
        response = data(target, action="buy", key=key)
        assert response["submitted"]
        after = builds()
        changed = [id for id in members if before.get(id,[0]*9)[slot] != after[id][slot]]
        assert len(changed) == 1, (before,after)
        recipient = changed[0]
        assert after[recipient][slot] == tier
        recipients.append(recipient)
        return recipient

    assert buy(3,1) == members[0]
    bridge.call("input", controller=0, hold={"menu_scroll_down": 1}, steps=-1)
    bridge.wait(lambda: any("armor_5" in p.get("visible_cards", []) for p in bridge.status()["progression_ui"]),
                10, what="shared tier cards visible")
    bridge.call("input", controller=0, release=["menu_scroll_down"])
    ctx.shot(game, "shared_tier_progress")
    assert buy(4,1) == members[1]  # Rotation spans cards, rather than restarting per slot.
    assert buy(3,1,bot) == members[1]  # Selecting a bot cannot bypass shared distribution.
    assert cards()["armor_3"]["armor_material"] == 1
    assert buy(3,1) == bot  # Skip the recipients who already own this tier.
    # Wear the wood first, then replace only the shoulder on the same arm.
    for _ in members:
        buy(5,1)
    def close_and_check(shoulder):
        assert data(action="ready")["submitted"]
        def wearing(peer):
            avatars = {p["avatar_id"] for p in _rows(peer)}
            worn = [{(a["region"],a["material"]) for a in c["armor_attachments"] if a["enabled"] and a["fit_valid"]}
                    for c in peer.bridge.state() if c["id"] in avatars]
            return len(worn) == len(members) and all({(8,1),(32,shoulder)} <= slots for slots in worn)
        bridge.wait(lambda: wearing(game) and wearing(guest),30,what="wood forearm and same-side shoulder on every shared avatar")
        _code(game, "ProgressionBeginShop(false);")
        bridge.wait(lambda: data()["view"].get("shop_open"),15,what="reopen shared shop")
    close_and_check(1)
    for _ in members:
        buy(5,2)
    close_and_check(2)
    _code(game, 'SetConfigValueInt("armor_localized",1);')
    bridge.wait(lambda: data()["view"]["stats"]["armor_mode"] == 1, 10, what="localized armor HUD")
    stats = data()["view"]["stats"]
    assert stats["armor_regions"] & 40 == 40
    _code(game, 'SetConfigValueInt("armor_localized",0);')
    bridge.wait(lambda: data()["view"]["stats"]["armor_whole_body"] and
                data()["view"]["stats"]["armor_mode"] == 0, 10, what="legacy whole-body armor HUD")
    _code(game, 'SetConfigValueInt("armor_localized",2);')
    for tier in (2,3,4):
        for n in range(len(members)):
            assert cards()["armor_3"]["armor_material"] == tier
            buy(3,tier,bot if n == 1 else buyer)
        assert all(builds()[id][3] == tier for id in members)
        if tier == 2:
            assert data(action="ready")["submitted"]
            def chitin_on_forearm(peer):
                avatars = {p["avatar_id"] for p in _rows(peer)}
                guards = [a for c in peer.bridge.state() if c["id"] in avatars
                          for a in c["armor_attachments"] if a["enabled"] and a["region"] == 8 and a["material"] == 2]
                return len(guards) == len(members) and all(a["fit_valid"] and a["bones"][0]["id"] == 9 for a in guards)
            bridge.wait(lambda: chitin_on_forearm(game) and chitin_on_forearm(guest), 25,
                        what="chitin follows the stock forearm bone on both peers")
            _code(game, "ProgressionBeginShop(false);")
            bridge.wait(lambda: data()["view"].get("shop_open"),15,what="reopen after checking chitin")
    assert "armor_3" not in cards()
    assert cards()["armor_4"]["armor_material"] == 1  # Other slots retain their own gate.
    # The first vital tier must also reach everyone before Dog armor is offered.
    for _ in members:
        buy(0,2)
    assert cards()["armor_0"]["armor_material"] == 3
    ctx.shot(game,"all_material_cards")
    assert bridge.call("progression",actor=buyer,action="ready")["submitted"]
    bridge.wait(lambda: not data()["view"].get("shop_open"),15,what="shared armor issued")
    def issued():
        avatars = {p["avatar_id"] for p in _rows(game)}
        actors = [c for c in bridge.state() if c["id"] in avatars]
        return len(actors) == len(members) and all(any(p["material"] == 4 and p["region"] == 8 and
               "dog_armour_grey/" in p["path"] for p in c["armor_attachments"]) for c in actors)
    bridge.wait(issued,20,what="every shared recipient wears real grey armor")
    # Exhaust one weapon card too, then recruit while the host is carrying
    # a supplied weapon. The new seat reopens both cards at its base tier.
    _code(game, 'ProgressionBeginShop(false);')
    assert data(action="buy",key="staff")["submitted"]
    assert (cards()["staff"]["tier_owned"], cards()["staff"]["tier_total"]) == (1, len(members))
    equipment = data()["view"]["equipment"]
    assert equipment[0]["equip_target"] == buyer and all(row["owned_staff"] for row in equipment)
    original = next(row["equip_target"] for row in equipment if row["main_category"] == "staff")
    recipient = next(id for id in members if id != original)
    assert data(recipient,action="equip",key="staff")["submitted"]
    assert [row["equip_target"] for row in data()["view"]["equipment"] if row["main_category"] == "staff"] == [recipient]
    for _ in members[1:]:
        assert data(action="buy",key="staff")["submitted"]
    assert "staff" not in cards() and "armor_3" not in cards()
    host_body = next(p["avatar_id"] for p in _rows(game) if p["host"])
    _code(game, 'int id=CreateObject("Data/Items/flint_knife.xml",true);'
          f'ReadObjectFromID({host_body}).AttachItem(ReadObjectFromID(id),_at_grip,false);'
          'coop_start_files={"Data/Items/flint_knife.xml"};coop_start_slots={1};')
    assert cards()["speed"]["cost"] == 16 * len(members)
    assert data(action="buy",key="speed")["submitted"]
    assert data(action="buy",key="recruit")["submitted"]
    new = next(p for p in _rows(game) if p["id"] not in members)
    bridge.wait(lambda: data(new["id"])["view"].get("shop_open"),15,what="fresh recruit joins shared shop")
    assert builds()[new["id"]] == [0]*9
    assert cards()["armor_3"]["armor_material"] == 1 and "staff" in cards()
    assert (cards()["armor_3"]["tier_owned"], cards()["armor_3"]["tier_total"]) == (len(members),len(members)+1)
    assert not data(new["id"])["view"]["owned_staff"]
    assert data(action="ready")["submitted"]
    bridge.wait(lambda: _probe(game,f'coop_armed_ids.find({new["avatar_id"]}) >= 0') == "true",
                15,what="story starting equipment pass processes the new recruit")
    def new_bot_ready():
        c = next((c for c in bridge.state() if c["id"] == new["avatar_id"]), None)
        return c and c["weapon_slots"][:4] == [-1]*4 and not any(a["region"] for a in c["armor_attachments"])
    bridge.wait(new_bot_ready, 15, what="recruit starts without copied equipment")
    _code(game,'ProgressionBeginShop(false);')
    assert data(action="buy",key="armor_3")["submitted"] and builds()[new["id"]][3] == 1
    assert data(action="buy",key="staff")["submitted"] and data(new["id"])["view"]["owned_staff"]
    assert "staff" not in cards() and cards()["armor_3"]["armor_material"] == 2
    roster = members + [new["id"]]
    def ranks(key):
        return {p["id"]: p[key] for p in data()["ledger"]["players"]}

    before = ranks("speed")
    assert [before[id] for id in roster] == [1, 1, 1, 0]
    cost = 23 * len(members) + 16
    assert cards()["speed"]["cost"] == cost
    held = data()["view"]["held"]
    assert data(action="buy", key="speed")["submitted"]
    assert data()["view"]["held"] == held - cost
    assert ranks("speed") == {id: before[id] + 1 for id in roster}
    served = []
    for _ in (bot,new["id"]):
        before = ranks("ai")
        assert data(action="buy",key="ai")["submitted"]
        after = ranks("ai")
        served.extend(id for id in roster if after[id] == before[id]+1)
    assert sorted(served) == sorted([bot,new["id"]]), (served, ranks("ai"))
    # Host-only floor sales pay the shared balance.
    data(action="sell_floor")
    before = data()["view"]["held"]
    _code(game,'CreateObject("Data/Items/flint_knife.xml",true);')
    def chat_open():
        return any(w["name"] == "Online Chat Write" for w in bridge.call("ui_state")["windows"])
    bridge.call("key", key="Return", down=True)
    bridge.wait(chat_open, 5, what="chat opens over the shop")
    bridge.call("key", key="Return", down=False)
    bridge.call("key", key="F")
    assert data()["view"]["held"] == before and data()["view"]["floor_sale_count"] == 1
    bridge.call("key", key="Return", down=True)
    bridge.wait(lambda: not chat_open(), 5, what="chat closes")
    bridge.call("key", key="Return", down=False)
    bridge.wait(lambda: not bridge.call("ui_state")["want_text_input"], 5, what="shop regains keyboard")
    bridge.call("key", key="F")
    bridge.wait(lambda: data()["view"]["held"] == before + 25, 5, what="F sells the loose dagger")
    assert not script_errors(game) and not script_errors(guest), (script_errors(game),script_errors(guest))
    return {"passed":True,"metrics":{"members":members,"recipients":recipients},"notes":[]}
