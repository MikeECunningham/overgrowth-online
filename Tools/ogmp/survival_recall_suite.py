"""Four equipment sockets, real death drops and purchased weapon recall across two peers."""
import json
from pathlib import Path
from .campaign_scaling_suite import RENDER_KEYS
from .mode_settings_suite import SANDBOX_MAP, _code, _probe
from .newcampaign_local_suite import _ready, _rows
from .scenarios import script_errors


def survival_recall(ctx):
    keys = {**RENDER_KEYS, "player_invincible": "true"}
    host = ctx.instance("recall_host", width=1280, height=800, keys={**keys, "mp_port": "29586"})
    guest = ctx.instance("recall_guest", keys={**keys, "mp_port": "29587"})
    peers = (host, guest)

    def wait(fn, label):
        return host.bridge.wait(fn, 40, step=.12, what=label)

    def director(code):
        _code(host, code, "level", "level_specific")

    def items(peer):
        return peer.bridge.call("state")["items"]

    def item(peer, common):
        return next(i for i in items(peer) if i["common_id"] == common)

    def avatar(peer, seat):
        return next(p["avatar_id"] for p in _rows(peer) if p["id"] == seat)

    def held(common, seat):
        return all(item(p, common)["held_by"] == avatar(p, seat) for p in peers)

    def make(path):
        before = {i["common_id"] for i in items(host)}
        director(f'CreateObject("{path}",true);')
        new = next(i["common_id"] for i in items(host) if i["common_id"] not in before and i["file"] == path)
        wait(lambda: all(any(i["common_id"] == new for i in items(p)) for p in peers), "world weapon replicated")
        return new

    def attach(common, actor, socket="_at_grip", mirror="false"):
        director(f'ReadObjectFromID({actor}).AttachItem(ReadObjectFromID({item(host, common)["id"]}),{socket},{mirror});')

    _code(host, 'LobbyBeginHost();')
    guest.bridge.call("connect", ip="127.0.0.1:29586")
    wait(lambda: len(_rows(host)) == 2, "guest joins")
    _code(host, f'LobbySetSelection("survival","","{SANDBOX_MAP}",false);')
    seats = _rows(host)
    owner = next(p["id"] for p in seats if p["host"])
    visitor = next(p["id"] for p in seats if not p["host"])
    for p in seats:
        _code(host, f'LobbySetPlayerTeam({p["id"]},1);')
    _code(host, 'LobbySetModeSetting("survival_seed",8);LobbySetModeSetting("progression",1);'
          'LobbySetModeSetting("progression_shop",1);LobbySetModeSetting("progression_shared",1);'
          'LobbySetModeSetting("progression_gain_round",1);LobbySetModeSetting("progression_free_buffs",0);'
          'LobbySetModeSetting("progression_timer",0);LobbyStart();')
    for peer in peers:
        _ready(peer, SANDBOX_MAP)

    def raiders():
        return [c for c in host.bridge.state() if "survival_enemies" in c["teams"] and c["enabled"] and not c["knocked_out"]]

    foes = wait(raiders, "first wave deploys")
    for c in foes:
        _code(host, 'this_mo.static_char=true;this_mo.ReceiveScriptMessage("set_combat_allowed false");', c["id"])

    def action(target, command, key=""):
        return host.bridge.call("progression", actor=owner, target=target, action=command, key=key)["submitted"]
    def inventory(target):
        view = host.bridge.call("progression", actor=owner)["view"]
        return next(member["inventory"] for member in view["equipment"] if member["equip_target"] == target)
    def issued(seat):
        return next((r for r in inventory(seat) if r.get("label")=="Cat rapier" and r.get("purchased")), None)

    hero, remote = avatar(host, owner), avatar(host, visitor)
    sword = make("Data/Items/Bastard.xml")
    attach(sword, remote)
    wait(lambda: held(sword, visitor), "guest carries the non-purchased bastard sword")
    director(f'array<int> winners={{{hero},{remote}}};for(int w=3;w<200;++w) ProgressionSurvivalClear(1,w,winners);'
             'ProgressionBeginShop(false);')
    wait(lambda: len(inventory(visitor)) == 4, "four real sockets exposed in the shop")
    assert any("support_item" in row for row in inventory(visitor))
    assert action(owner,"buy","rapier")
    wait(lambda: issued(owner), "empty host received the bought rapier")
    old_socket = next(i for i,r in enumerate(inventory(owner)) if r["assigned"]=="rapier")
    assert "rapier" not in inventory(visitor)[2]["choices"]
    def host_panel():
        return next(row for row in host.bridge.status()["progression_ui"] if row["actor"] == owner)
    def click_rect(key, button):
        rect = wait(lambda: host_panel().get("weapon_rects", {}).get(key), "slot control is visible: "+key)
        point = dict(x=round((rect[0]+rect[2])*.5), y=round((rect[1]+rect[3])*.5))
        for buttons in (0,button,0):
            host.bridge.call("pointer", **point, buttons=buttons)
            host.bridge.status()
    assert host_panel()["columns"]
    click_rect(f"socket_{old_socket}@{owner}",4)
    wait(lambda: inventory(visitor)[2]["choices"].count("rapier") == 1, "one unassigned shared copy")
    # Both physical and assigned slots fit side-by-side in the equipment column.
    click_rect(f"socket_2@{owner}",1)
    wait(lambda: f"equip_2:rapier@{owner}" in host_panel().get("weapon_rects",{}), "unassigned rapier in socket dropdown")
    click_rect(f"socket_2@{owner}",1)
    assert action(visitor,"equip_slot","2:rapier")
    wait(lambda: issued(visitor) and issued(visitor)["slot"]=="Left belt", "rapier reaches the requested hip")
    rapier = issued(visitor)["item"]
    wait(lambda: held(rapier,visitor) and held(sword,visitor), "both peers retain the held 2H sword alongside the owned rapier")
    assert "rapier" not in inventory(owner)[2]["choices"]
    assert not action(owner,"equip_slot","2:rapier")
    assert action(owner,"force_finish")

    victim = avatar(guest,visitor)
    _code(guest, 'SetKnockedOut(_dead);Ragdoll(_RGDL_LIMP);', victim)
    wait(lambda: all(item(p, sword)["held_by"] < 0 and item(p, rapier)["held_by"] < 0 for p in peers),
         "remote death drops both hand and belt weapons")
    attach(rapier, foes[0]["id"], "_at_sheathe")
    wait(lambda: item(host, rapier)["held_by"]==foes[0]["id"], "live raider has the acquired purchase")
    director("Online_RecallSurvivalWeapons();")
    assert item(host, rapier)["held_by"] == foes[0]["id"], "recall stole a living enemy's weapon"
    for c in raiders():
        _code(host, 'SetKnockedOut(_dead);Ragdoll(_RGDL_LIMP);', c["id"])
    wait(lambda: _probe(host, "int(phase)", "level", "level_specific") == "4", "finishing camera")
    wait(lambda: item(host, rapier)["held_by"] < 0, "defeated raider dropped its sheathed weapon")
    director("due=the_time;")
    wait(lambda: host.bridge.call("progression", actor=owner)["view"]["shop_open"], "shop opens after battle")
    assert all(item(p, sword)["held_by"] < 0 for p in peers), "ordinary floor loot was recalled"
    def prepared(peer):
        return {c["common_id"] for c in peer.bridge.state()
                if not c["enabled"] and float(c["pos"][1]) > -98 and
                _probe(peer, f'ReadObjectFromID({c["id"]}).GetScriptParams().HasParam("Survival Staged")', "level") == "true"}
    wait(lambda: prepared(host) & prepared(guest), "next battery has dormant bodies on both peers")
    assert not raiders()
    assert action(owner,"force_finish")
    director("due=the_time;")
    wait(lambda: held(rapier,visitor), "revived guest receives the same owned weapon")
    assert all(item(p, sword)["held_by"] < 0 for p in peers)
    director("Online_RecallSurvivalWeapons();")
    assert all(item(p, sword)["held_by"] < 0 for p in peers)
    director("SessionSave(2);")
    card = Path(host.writedir, "Data/SessionSaves/slot2.json")
    wait(card.is_file, "saved survival inventory")
    data = json.loads(card.read_text())
    rows = data["world"]["survival_floor"]
    assert any(row["path"] == "Data/Items/Bastard.xml" and "purchase" not in row for row in rows), rows
    accounts = data["session_mods"]["og-online-progression"]["runtime"]["players"]
    assert next(a for a in accounts if a["id"]==visitor)["assigned_weapons"][2]=={"category":"rapier","purchase":owner}
    assert _probe(host,"SessionLoad(2)","level") == "true"
    wait(lambda: all(p.bridge.status()["online"]["lobby_waiting"] and not p.bridge.status()["level_loaded"] for p in peers),
         "resumed lobby")
    _code(host,"LobbyStart();")
    for p in peers: _ready(p,SANDBOX_MAP)
    wait(lambda: all(any(i["file"]=="Data/Items/Bastard.xml" and i["held_by"] < 0 for i in items(p)) for p in peers),
         "unowned drop restored to floor on both peers")
    wait(lambda: all(any(i["file"]=="Data/Items/Rapier.xml" and i["held_by"] == avatar(p,visitor) for i in items(p)) for p in peers),
         "saved rapier belongs to the selected guest")
    director("ProgressionBeginShop(false);")
    wait(lambda: host.bridge.call("progression",actor=owner)["view"]["shop_open"], "shop after cold resume")
    assert action(owner,"buy","rapier")
    wait(lambda: sum(r.get("assigned")=="rapier" for r in inventory(visitor)) == 2, "two copies assigned to one fighter")
    for slot,r in enumerate(inventory(visitor)):
        if r["assigned"]=="rapier": assert action(visitor,"equip_slot",f"{slot}:none")
    assert inventory(visitor)[0]["choices"].count("rapier") == 1
    assert action(visitor,"equip_slot","0:rapier") and action(visitor,"equip_slot","1:rapier")
    wait(lambda: all(inventory(visitor)[i].get("purchased") for i in (0,1)), "both rapiers occupy distinct hands")
    assert inventory(visitor)[0]["item"] != inventory(visitor)[1]["item"]
    assert not action(owner,"equip_slot","2:rapier"), "a third socket cannot use either assigned copy"
    assert not script_errors(host) and not script_errors(guest)
    return {"passed": True, "metrics": {"remote_death_drops": 2, "purchases_recalled": 1, "unowned_left_on_floor": 1,
                                         "copies_in_separate_hands": 2, "floor_save_restored": True}}
