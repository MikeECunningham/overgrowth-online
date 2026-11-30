"""A game-port hello must never reserve a seat. Exercise admission and a remote team switch."""
import json
import time
from pathlib import Path

from .mode_settings_suite import ARENA_MAP, RENDER_KEYS, _code, _probe
from .newcampaign_local_suite import _ready, _rows
from .scenarios import script_errors


def saved_hosts(ctx):
    host = ctx.instance("directory_host", width=900, height=600, keys={**RENDER_KEYS, "mp_port": "28751"})
    peer = ctx.instance("directory_guest", width=900, height=600, keys={**RENDER_KEYS, "mp_port": "28752"})
    browser = ctx.instance("directory_browser", width=680, height=480, keys={**RENDER_KEYS, "mp_port": "28753"})
    endpoint = "localhost:28751"

    def wait(fn, label):
        return host.bridge.wait(fn, 40, step=.12, what=label)

    def slots():
        return host.bridge.call("session_slots")["saved"]["slots"]

    def open_slot(team):
        before = {s["id"] for s in slots()}
        assert _probe(host, "LobbyAddSlot()", "level" if host.bridge.status()["level_loaded"] else "menu") == "true"
        slot = next(s for s in slots() if s["id"] not in before)
        assert slot["kind"] == "player" and slot["id"] not in [p["id"] for p in _rows(host)]
        target = "level" if host.bridge.status()["level_loaded"] else "menu"
        assert _probe(host, f'LobbySetPlayerTeam({slot["id"]},{team})', target) == "true"
        return slot["id"]

    def players_menu(message):
        return host.bridge.call("exec", target="player_menu", local_player=0,
                                code=f'imGUI.receiveMessage(IMMessage("{message}"));')

    def directory():
        return json.loads(_probe(browser, "SavedHostList()"))

    def hello(players=None, openings=None, waiting=None, late=None, automatic=None):
        _code(browser, "RefreshSavedHosts();")
        def matches():
            result = directory()
            if not result or result[0].get("state") != "online":
                return False
            row = result[0]
            expected = dict(players=players, open=openings, waiting=waiting, late=late, automatic=automatic)
            return row.get("ping", -1) >= 0 and all(v is None or row[k] == v for k, v in expected.items())
        wait(matches, "updated saved-host status")

    _code(host, 'ProfileEdit("create","Captain","","");ProfileEdit("create","Visitor","","");'
                'ProfileEdit("create","Scout","","");LobbyBeginHost();')
    host.bridge.call("menu", script="multiplayer_lobby.as")
    browser.bridge.call("menu", script="multiplayer_connect.as")
    assert _probe(browser, f'SaveHost("","Friends","{endpoint}")') == ""
    hello(players=1, waiting=True, automatic=True)
    assert len(_rows(host)) == len(slots()) == 1 and not host.bridge.status()["online"]["peers"]
    offline = "127.0.0.1:28754"
    assert not _probe(browser, f'SaveHost("","Away","{offline}")')
    wait(lambda: any(h.get("state") == "offline" and h["address"] == offline for h in directory()), "unanswered host times out")
    assert _probe(browser, f'RemoveSavedHost("{offline}")') == "true"
    assert _probe(browser, 'SaveHost("","Invalid","server:65536")')
    assert not _probe(browser, f'SaveHost("{endpoint}","Thursday","LOCALHOST:28751")')
    browser.stop()
    browser.start(reuse_profile=True)
    browser.bridge.call("menu", script="multiplayer_connect.as")
    assert directory()[0]["name"] == "Thursday"
    host.bridge.call("session_slots", action="admission", automatic=False)
    visitor = open_slot(2)
    couch = open_slot(1)
    hello(players=1, openings=2, automatic=False)
    ctx.shot(browser, "saved_hosts")
    peer.bridge.call("connect", ip=endpoint)
    wait(lambda: any(p["id"] == visitor and p["team"] == 2 for p in _rows(peer)), "hostname joins designated team")
    bookmark = Path(peer.writedir) / "Data/saved_hosts.json"
    wait(lambda: bookmark.exists() and json.loads(bookmark.read_text())[0]["address"] == endpoint, "successful join remembered")
    peer.bridge.call("menu", script="multiplayer_lobby.as")
    assert _probe(peer, "LobbyAddLocalPlayer()") == "true"
    wait(lambda: any(p["id"] == couch and p["local_index"] == 1 for p in _rows(host)), "remote couch takes second slot")
    assert _probe(host, f'LobbyProfileEdit({visitor},"select","","Visitor")') == "true"
    wait(lambda: any(p["name"] == "Visitor" and p["id"] == visitor for p in _rows(peer)), "remote guest assigned host profile")
    extra = open_slot(1)
    assert _probe(host, f"LobbySetSlotPlayer({extra},false)") == "true"
    hello(players=3, openings=0)
    assert _probe(host, "LobbySetAllowLatecomers(false)") == "true"
    _code(host, f'LobbySetSelection("deathmatch","","{ARENA_MAP}",false);LobbySetModeSetting("og-online-deathmatch.ffa",0);LobbyStart();')
    for inst in (host, peer):
        _ready(inst, ARENA_MAP)
    hello(players=3, waiting=False, late=False)
    # Vacating a bot during play keeps its logical unit and preassigned team.
    assert _probe(host, f"LobbySetSlotPlayer({extra},true)", "level") == "true"
    hello(players=3, openings=1)
    assert _probe(peer, "LobbyAddLocalPlayer()", "level") == "false"
    browser.bridge.call("connect", ip=endpoint)
    wait(lambda: not browser.bridge.status()["online"]["active"], "closed game rejects a new machine")
    assert extra not in [p["id"] for p in _rows(host)]
    host.bridge.call("input", controller=0, hold={"quit": 1}, steps=1)
    wait(lambda: 0 in host.bridge.status()["open_menu_players"], "host pause menu")
    players_menu("Players")
    host.bridge.call("exec", target="player_menu", local_player=0,
                     code='IMMessage m("option_changed"); m.addString("Allow latecomers"); m.addString("true"); imGUI.receiveMessage(m);')
    wait(lambda: host.bridge.call("session_slots")["saved"]["allow_latecomers"], "Players checkbox opens late joins")
    ctx.shot(host, "players_menu")
    host.bridge.call("exec", target="player_menu", local_player=0,
                     code='IMMessage m("option_changed"); m.addString("Profile P3"); m.addString("Scout"); imGUI.receiveMessage(m);')
    wait(lambda: any(p["id"] == couch and p["name"] == "Scout" for p in _rows(peer)), "Players assigns a remote guest profile")
    host.bridge.call("exec", target="player_menu", local_player=0, code='MenuBack();')
    players_menu("Continue")
    assert _probe(peer, "LobbyAddLocalPlayer()", "level") == "true"
    wait(lambda: any(p["id"] == extra and p["local_index"] == 2 for p in _rows(host)), "late couch takes vacated slot")
    body = next(p["avatar_id"] for p in _rows(peer) if p["id"] == visitor)
    prior = int(_probe(host, f"LobbyGetAssignedTeam({next(p['avatar_id'] for p in _rows(host) if p['id'] == visitor)})", "level"))
    target = 2 if prior == 1 else 1
    assert _probe(host, f"LobbySetRespawnTeam({visitor},{target})", "level") == "true"
    wait(lambda: _probe(peer, "knocked_out", body) != "0", "remote fighter dies")
    assert next(s for s in slots() if s["id"] == visitor)["next_team"] == target
    wait(lambda: _probe(peer, "knocked_out", body) == "0" and
         _probe(peer, f"LobbyGetAssignedTeam({body})", "level") == str(target), "new team on respawn")
    assert not next(s for s in slots() if s["id"] == visitor).get("next_team")
    last = open_slot(1)
    browser.bridge.call("menu", script="multiplayer_connect.as")
    assert _probe(browser, f'RemoveSavedHost("{endpoint}")') == "true"
    assert not directory()
    assert not _probe(browser, f'SaveHost("","Rejoin","{endpoint}")')
    hello(players=4, openings=1, waiting=False, late=True)
    # Activate the first saved host through the real Connect menu and its device capture.
    time.sleep(.35)
    for buttons in (0, 1, 0):
        browser.bridge.call("pointer", x=280, y=267, buttons=buttons)
        time.sleep(.12)
    wait(lambda: any(p["id"] == last for p in _rows(browser)), "saved host row rejoins a running match")
    for inst in (host, peer, browser):
        assert not script_errors(inst), script_errors(inst)
    return {"passed": True, "metrics": {"human_players": 5, "remote_respawn_team": target}}
