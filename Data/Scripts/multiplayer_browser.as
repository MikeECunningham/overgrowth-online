//-----------------------------------------------------------------------------
//           Name: multiplayer_browser.as
//    Script Type: Menu
//    Description: Overgrowth Online: Join a game (docs_multiplayer_menu_plan.md, M2), in the
//                 game's own menu style (laid out as the Mods menu), three tabs:
//                 Public: the server browser, the public games anywhere (Steam lobbies:
//                 Online_PublicGames), nearest first. Friends: your Steam friends in
//                 Overgrowth Online, the hosts first (Online_FriendGames). Either: the
//                 games on the left, the chosen one on the right with its level's
//                 picture, who hosts, how many play, its mods and what a player must
//                 change to join it; Join. Direct IP: an address, and the last ones.
//                 Hosts choose who sees their camp in the camp's Access panel.
//        License: Apache-2.0
//-----------------------------------------------------------------------------

#include "menu_common.as"
#include "music_load.as"
#include "multiplayer_mods.as"

MusicLoad ml("Data/Music/menu.xml");

IMGUI@ imGUI;
const bool menu_fits = MenuFits(1.0f);  // (its list, side to side)

// (multiplayer_mods.as's ImGui lines use these; this screen draws none of them)
const vec4 kTitleColor = vec4(0.95f, 0.78f, 0.35f, 1.0f);
const vec4 kDimColor = vec4(0.6f, 0.6f, 0.6f, 1.0f);
const vec4 kWarnColor = vec4(1.0f, 0.45f, 0.35f, 1.0f);
const vec4 kGoodColor = vec4(0.55f, 0.85f, 0.45f, 1.0f);

const float kRefreshSeconds = 15.0f;
const float kReadSeconds = 0.5f;  // (each read compares every game's mods with ours)
const int kRowsShown = 7;
const float kListWidth = 1050.0f;
const float kRowHeight = 100.0f;
const vec2 kInspectorSize = vec2(1230.0f, 860.0f);
const vec2 kPreviewSize = vec2(608.0f, 342.0f);
const vec2 kButtonSize = vec2(460.0f, 90.0f);

FontSetup row_host_font("edosz", 50, HexColor("#CFC5B3"), true);
FontSetup row_game_font("Lato-Regular", 30, HexColor("#B9AD98"), true);
FontSetup row_stat_font("edosz", 40, HexColor("#CFC5B3"), true);
FontSetup status_font("edosz", 40, HexColor("#B9AD98"), true);
FontSetup info_font("Lato-Regular", 30, HexColor("#CFC5B3"), true);
FontSetup info_dim_font("Lato-Regular", 30, HexColor("#A89C88"), true);
FontSetup info_warn_font("Lato-Regular", 30, HexColor("#FF9F8C"), true);
FontSetup join_font_disabled("edosz", 60, HexColor("#6E665A"), true);
FontSetup tab_on_font("edosz", 48, HexColor("#FFFFFF"), true);
FontSetup tab_off_font("edosz", 48, HexColor("#B9AD98"), true);

class PublicGame {
    string lobby;    // (Friends: the friend's Steam id)
    string state;    // (Friends: host | playing | game, see SteamworksMatchmaking::FriendGames)
    string host;
    string game;
    string players;
    string marks;
    GameMods@ mods;
    int ping;        // ms, -1 unknown
}

array<PublicGame@> games;
string state = "none";   // busy | ready | failed | none (no Steam)
string tab = "public";   // public | friends | direct (config oo_join_tab: the last one)
TextBox text_box_ip;
string shown;            // what the screen was built from (rebuilt only when it changes)
string selected_lobby;   // kept across refreshes
int selected = 0;
int first_row = 0;
float refresh_timer = 0.0f;
float read_timer = 0.0f;
string notice;
bool inspector_fadein = true;

bool HasFocus() {
    return false;
}

void Ask() {
    Online_RequestPublicGames();
    refresh_timer = 0.0f;
}

// Test bridge (config oo_browser_sample, set by tests): sample rows in place
// of Steam's, for layout checks without real lobbies
string PublicGamesText() {
    if(ConfigHasKey("oo_browser_sample") && GetConfigValueBool("oo_browser_sample")) {
        string me = Online_GetVersion();
        return "ready\n" +
            "1\tFason7\tOvergrowth Story: White Flags\t3\t" + me + "\tsame\t38\t\t\t\t\tPassword + Ask\n" +
            "2\tDreamt\tArena: Waterfall Cave\t6\t" + me + "\tsame\t71\tHats Galore\t\t\t\n" +
            "3\tdekstrus\tDrika's Story\t2\t" + me + "\tother\t96\tHats Galore|Better Blood\tHats Galore\tBetter Blood\t\n" +
            "4\tEET79\tTherium-2: E-B3\t4\t0.39.9\tother\t154\t\t\t\t\n" +
            "5\tA very long host name that goes on\tLugaru Story: Village\t1\t" + me + "\tsame\t212\t\t\t\t\n" +
            "6\tcrow\tOvergrowth Story: Night Raid, a very long level name\t8\t" + me + "\tsame\t-1\t\t\t\t\n" +
            "7\trabbit\tArena: Magma Arena\t2\t" + me + "\tsame\t120\t\t\t\t\n" +
            "8\tturner\tOvergrowth Story: Slaver Path\t5\t" + me + "\tsame\t180\t\t\t\t";
    }
    return Online_PublicGames();
}

bool Sample() {
    return ConfigHasKey("oo_browser_sample") && GetConfigValueBool("oo_browser_sample");
}

// Friends (Online_FriendGames: id, name, host|playing|game, what, players, mods match,
// version, their mods...); tests: sample friends
string FriendGamesText() {
    if(Sample()) {
        string me = Online_GetVersion();
        return "11\tFason7\thost\tCamp, next: Lugaru Story: Village\t3\tsame\t" + me + "\n" +
            "12\tdekstrus\thost\tArena: Magma Arena\t2\tother\t" + me + "\tHats Galore|Old Mill\tHats Galore\t\t\t\tOld Mill\t1204988136=Hats Galore\n" +
            "13\tcrow\tplaying\tOvergrowth Story: Slaver Path\t4\tsame\t" + me + "\n" +
            "14\tturner\tgame\t\t\tsame\t" + me;
    }
    return Online_FriendGames();
}

bool FriendsAvailable() {
    return Sample() || Online_SteamFriendsAvailable();
}

int FriendOrder(const string &in friend_state) {
    return friend_state == "host" ? 0 : (friend_state == "playing" ? 1 : 2);
}

void ReadFriends() {
    string text = FriendGamesText();
    array<string>@ lines = text.split("\n");
    state = FriendsAvailable() ? "ready" : "none";
    games.resize(0);
    for(uint i = 0; i < lines.length(); ++i) {
        array<string>@ f = lines[i].split("\t");
        if(f.length() < 6) {
            continue;
        }
        PublicGame@ g = PublicGame();
        g.lobby = f[0];
        g.host = f[1];
        g.state = f[2];
        g.game = f[3];
        g.players = f[4];
        @g.mods = ReadGameMods(f, 7, f[5], f.length() > 6 ? f[6] : "");
        g.ping = -1;
        uint at = 0;  // hosts first, then friends in someone's game, then the rest
        while(at < games.length() && FriendOrder(games[at].state) <= FriendOrder(g.state)) {
            ++at;
        }
        games.insertAt(at, g);
    }
    Keep("friends|" + state + "|" + text);
}

// What a row of the chosen tab can do: join it (a friend: only one who hosts)
bool Joinable(PublicGame@ g) {
    return CanJoin(g.mods) && (tab != "friends" || g.state == "host");
}

void Read() {
    if(tab == "friends") {
        ReadFriends();
        return;
    }
    if(tab == "direct") {
        games.resize(0);
        Keep("direct");
        return;
    }
    string text = PublicGamesText();
    array<string>@ lines = text.split("\n");
    state = lines.length() > 0 ? lines[0] : "failed";
    games.resize(0);

    for(uint i = 1; i < lines.length(); ++i) {
        array<string>@ f = lines[i].split("\t");
        if(f.length() < 7) {
            continue;
        }
        PublicGame@ g = PublicGame();
        g.lobby = f[0];
        g.host = f[1];
        g.game = f[2];
        g.players = f[3];
        if(f.length() > 11) g.marks = f[11];
        @g.mods = ReadGameMods(f, 7, f[5], f[4]);
        g.ping = atoi(f[6]);

        // Nearest first (unknown pings last)
        uint at = 0;
        while(at < games.length() && Nearer(games[at], g)) {
            ++at;
        }
        games.insertAt(at, g);
    }

    Keep("public|" + text);
}

// The chosen game stays chosen (by its lobby) while it's listed; rebuilt on a change
void Keep(const string &in text) {
    selected = 0;
    for(uint i = 0; i < games.length(); ++i) {
        if(games[i].lobby == selected_lobby) {
            selected = int(i);
        }
    }
    if(games.length() > 0) {
        selected_lobby = games[selected].lobby;
    }
    if(first_row > int(games.length()) - kRowsShown) {
        first_row = int(games.length()) - kRowsShown;
    }
    if(first_row < 0) {
        first_row = 0;
    }

    if(text != shown) {
        shown = text;
        BuildUI();
    }
}

bool Nearer(PublicGame@ a, PublicGame@ b) {
    if(a.ping < 0) {
        return false;
    }
    return b.ping < 0 || a.ping <= b.ping;
}

void Initialize() {
    @imGUI = CreateIMGUI();
    PlaySong("overgrowth_main");
    imGUI.setHeaderHeight(200);
    imGUI.setFooterHeight(200);
    imGUI.setup();
    setBackGround(0.5f);  // (darkened, as the Mods menu)
    shown = "";
    if(ConfigHasKey("oo_browser_sample_select")) {  // (tests: which sample row is chosen)
        selected_lobby = GetConfigValueString("oo_browser_sample_select");
    }
    if(ConfigHasKey("oo_join_tab")) {
        string last = GetConfigValueString("oo_join_tab");
        if(last == "public" || last == "friends" || last == "direct") tab = last;
    }
    text_box_ip.on_enter_message = "connect";
    text_box_ip.input_text = GetConfigValueString("last_ip");
    text_box_ip.default_text = "Enter IP...";
    text_box_ip.max_length = 45;
    Ask();
    Read();
    if(shown == "") {  // (Read builds only on a change)
        BuildUI();
    }
}

void Dispose() {
    imGUI.clear();
}

bool CanGoBack() {
    return true;
}

// --- Building the screen ----------------------------------------------------------------

string Cut(const string &in text, uint max_length) {
    if(text.length() <= max_length) {
        return text;
    }
    return text.substr(0, max_length - 3) + "...";
}

string PingText(int ping) {
    return ping < 0 ? "? ms" : ping + " ms";
}

vec4 PingColor(int ping) {
    return ping < 0 ? kDimColor : (ping < 90 ? kGoodColor : (ping < 180 ? kTitleColor : kWarnColor));
}

string HostName(PublicGame@ g) {
    return g.host == "" ? "Someone" : g.host;
}

string GameName(PublicGame@ g) {
    return g.game == "" ? "Choosing a level" : g.game;
}

string PlayersText(PublicGame@ g) {
    string n = g.players == "" ? "1" : g.players;
    return n + (n == "1" ? " player" : " players");
}

// The level's picture: "Campaign: Level" is what hosts publish (Online::UpdateFriendPresence)
string Thumbnail(const string &in game_text) {
    string game = game_text;
    int next = game.findFirst("next: ");  // (a camp: "Camp · next: Campaign: Level")
    if(next >= 0) {
        game = game.substr(next + 6);
    }
    int colon = game.findFirst(": ");
    string camp_title = colon >= 0 ? game.substr(0, colon) : game;
    string level_title = colon >= 0 ? game.substr(colon + 2) : "";
    array<Campaign>@ campaigns = GetCampaigns();
    for(uint i = 0; i < campaigns.length(); ++i) {
        // (the Multiplayer menu shows the arena as "Arena (PvP)"; hosts publish its title)
        if(campaigns[i].GetTitle() != camp_title && campaigns[i].GetTitle() + " (PvP)" != camp_title) {
            continue;
        }
        array<ModLevel>@ levels = campaigns[i].GetLevels();
        for(uint k = 0; k < levels.length(); ++k) {
            if(levels[k].GetTitle() == level_title && levels[k].GetThumbnail() != "" && FileExists("Data/" + levels[k].GetThumbnail())) {
                return levels[k].GetThumbnail();
            }
        }
        if(campaigns[i].GetThumbnail() != "" && FileExists("Data/" + campaigns[i].GetThumbnail())) {
            return campaigns[i].GetThumbnail();
        }
    }
    return "";
}

// (rebuilt whole, as the Mods menu: header, main and footer get new elements)
void BuildUI() {
    gui_elements.resize(0);
    ink_row_lights.resize(0);
    ClearControllerItems();

    IMDivider header_divider("header_div", DOHorizontal);
    header_divider.setAlignment(CACenter, CACenter);
    AddTitleHeader("Join a game", header_divider);
    imGUI.getHeader().setElement(header_divider);

    IMDivider main_div("main_div", DOHorizontal);
    main_div.setAlignment(CACenter, CATop);
    imGUI.getMain().setAlignment(CACenter, CATop);
    imGUI.getMain().setElement(main_div);

    // Left: Refresh and what's found, the games, the note on mods
    IMDivider list_column("list_column", DOVertical);
    list_column.setAlignment(CALeft, CATop);
    main_div.append(list_column);
    AddTabs(list_column);
    list_column.appendSpacer(16.0f);
    if(tab == "direct") {
        AddDirect(main_div, list_column);
        AddBackButton();
        return;
    }
    AddTopBar(list_column);
    list_column.appendSpacer(10.0f);

    IMDivider rows_and_bar("rows_and_bar", DOHorizontal);
    rows_and_bar.setAlignment(CALeft, CATop);
    list_column.append(rows_and_bar);
    IMDivider rows("rows", DOVertical);
    rows.setAlignment(CALeft, CATop);
    rows_and_bar.append(rows);
    if(games.length() > 0) {
        AddHeadings(rows);
    }

    if(games.length() == 0) {
        AddEmptyPanel(list_column);
        AddBackButton();
        return;
    }

    for(int i = first_row; i < int(games.length()) && i < first_row + kRowsShown; ++i) {
        AddGameRow(rows, i);
    }
    for(int i = int(games.length()) - first_row; i < kRowsShown; ++i) {
        rows.appendSpacer(kRowHeight);  // (the panel beside keeps its place)
    }
    rows_and_bar.appendSpacer(10.0f);
    AddScrollBar(rows_and_bar, 50.0f, kRowHeight * kRowsShown, int(games.length()), kRowsShown, first_row);

    list_column.appendSpacer(20.0f);
    list_column.append(IMText("Everyone in a game needs the same mods on:", info_dim_font));
    list_column.append(IMText("pick a game to see what differs.", info_dim_font));

    main_div.appendSpacer(40.0f);
    AddInspector(main_div, games[selected]);
    inspector_fadein = false;

    AddBackButton();
}

// Refresh, and how many games are open (or why none)
void AddTopBar(IMDivider@ parent) {
    IMDivider bar("top_bar", DOHorizontal);
    bar.setAlignment(CALeft, CACenter);
    if(tab == "public") {
        AddButton(state == "busy" ? "Refreshing" : "Refresh", bar, retry_icon, button_background_diamond_thin, false, 460.0f,
                  text_trailing_space, move_button_background, IMMessage("refresh"));
        bar.appendSpacer(30.0f);
    }
    string status;
    int hosting = 0;
    for(uint i = 0; i < games.length(); ++i) {
        if(games[i].state == "host") ++hosting;
    }
    if(state == "none") {
        status = "Needs Steam";
    } else if(tab == "friends") {
        status = games.length() == 0 ? "" : games.length() + (games.length() == 1 ? " friend" : " friends") +
            " in Overgrowth, " + hosting + " hosting";
    } else if(state == "failed") {
        status = "Steam didn't answer";
    } else if(games.length() > 0) {
        status = games.length() + (games.length() == 1 ? " game open" : " games open") + ", nearest first";
    } else {
        status = "";  // (the panel below says why)
    }
    IMText status_text(status, status_font);
    bar.append(status_text);
    parent.append(bar);
}

const float kNamesWidth = 560.0f;
const float kPlayersWidth = 150.0f;
const float kPingWidth = 160.0f;

void AddHeadings(IMDivider@ parent) {
    IMDivider headings("headings", DOHorizontal);
    headings.setAlignment(CALeft, CABottom);
    headings.appendSpacer(100.0f);
    IMContainer host(kNamesWidth, 50.0f);
    host.setAlignment(CALeft, CABottom);
    host.setElement(IMText(tab == "public" ? "Host and game" : "Friend and game", info_dim_font));
    headings.append(host);
    IMContainer players(kPlayersWidth, 50.0f);
    players.setAlignment(CACenter, CABottom);
    players.setElement(IMText("Players", info_dim_font));
    headings.append(players);
    IMContainer ping(kPingWidth, 50.0f);
    ping.setAlignment(CACenter, CABottom);
    ping.setElement(IMText(tab == "public" ? "Ping" : "", info_dim_font));
    headings.append(ping);
    parent.append(headings);
}

// A game in the list: can I join (the Mods menu's checkbox: a tick, or a red "!"),
// who hosts and what, players, ping
void AddGameRow(IMDivider@ parent, int index) {
    PublicGame@ g = games[index];
    bool joinable = Joinable(g);
    float box = 50.0f;

    IMContainer row("game_row" + index, kListWidth, kRowHeight);
    row.setAlignment(CALeft, CACenter);
    row.sendMouseOverToChildren(true);
    IMDivider row_divider("game_row_divider" + index, DOHorizontal);
    row_divider.setAlignment(CALeft, CACenter);
    row.setElement(row_divider);

    IMImage background(kInkPlate);
    background.setColor(InkAlpha(kInkDark, 0.72f));
    background.setSize(vec2(kListWidth, kRowHeight - 10.0f));
    background.setClip(false);
    background.setZOrdering(0);
    if(index == selected) {
        background.setColor(kInkRust);  // (the Mods menu's chosen row)
    }
    background.addMouseOverBehavior(ink_plate_solid, "");
    row.addFloatingElement(background, "background", vec2(0.0f, 5.0f));

    row_divider.appendSpacer(25.0f);
    IMContainer box_container(box, box);
    box_container.setAlignment(CACenter, CACenter);
    IMImage box_image(checkbox);
    box_image.setSize(vec2(box));
    box_image.setClip(false);
    box_image.setZOrdering(2);
    box_container.addFloatingElement(box_image, "box", vec2(0.0f));
    if(joinable) {
        IMImage tick(checkmark);
        tick.scaleToSizeX(box);
        tick.setColor(vec4(0.0f, 1.0f, 0.0f, 1.0f));
        tick.setClip(false);
        tick.setZOrdering(6);
        box_container.addFloatingElement(tick, "tick", vec2(0.0f));
    } else {
        box_image.setColor(vec4(1.0f, 0.0f, 0.0f, 1.0f));
        IMText mark("!", button_font_small);
        mark.setColor(vec4(1.0f, 0.0f, 0.0f, 1.0f));
        mark.setZOrdering(6);
        box_container.setElement(mark);
    }
    row_divider.append(box_container);
    row_divider.appendSpacer(25.0f);

    IMContainer names(kNamesWidth, kRowHeight);
    names.setAlignment(CALeft, CACenter);
    IMDivider names_divider("names" + index, DOVertical);
    names_divider.setAlignment(CALeft, CACenter);
    names.setElement(names_divider);
    IMText host_text(Cut(HostName(g), 22), row_host_font);
    host_text.addMouseOverBehavior(text_color_mouse_over, "");
    host_text.setZOrdering(4);
    names_divider.append(host_text);
    IMText game_text(Cut(tab == "friends" ? FriendLine(g) : (g.marks == "" ? "" : g.marks + " / ") + GameName(g), 31), row_game_font);
    game_text.setZOrdering(4);
    names_divider.append(game_text);
    row_divider.append(names);


    IMContainer players(kPlayersWidth, kRowHeight);
    players.setAlignment(CACenter, CACenter);
    IMText players_text(tab == "friends" && g.state != "host" ? "" : (g.players == "" ? "1" : g.players), row_stat_font);
    players_text.setZOrdering(4);

    players.setElement(players_text);
    row_divider.append(players);

    IMContainer ping(kPingWidth, kRowHeight);
    ping.setAlignment(CACenter, CACenter);
    IMText ping_text(tab == "public" ? PingText(g.ping) : "", row_stat_font);
    ping_text.setColor(PingColor(g.ping));
    ping_text.setZOrdering(4);
    ping.setElement(ping_text);
    row_divider.append(ping);

    IMMessage choose("choose", index);
    row.addLeftMouseClickBehavior(IMFixedMessageOnClick(choose), "");
    row.addLeftMouseClickBehavior(button_press_sound, "");
    row.addMouseOverBehavior(button_hover_sound, "");

    // Controller: up/down walks the rows, scrolling past the shown ones; A joins
    ControllerItem item();
    @item.element = row;
    @item.message = IMMessage("join", index);
    @item.message_on_select = choose;
    item.execute_on_select = true;
    if(index == first_row && index > 0) {
        @item.message_up = IMMessage("shift_menu", -1);
    } else if(index == first_row + kRowsShown - 1 && index < int(games.length()) - 1) {
        @item.message_down = IMMessage("shift_menu", 1);
    }
    AddControllerItem(@item);

    parent.append(row);
}

// The chosen game: its picture, Join, then who, what, how many, ping, version, mods
void AddInspector(IMDivider@ parent, PublicGame@ g) {
    int fade_ms = 250;
    bool joinable = Joinable(g);

    IMContainer inspector(kInspectorSize.x, kInspectorSize.y);
    inspector.setAlignment(CACenter, CATop);
    IMDivider inspector_divider("inspector_divider", DOVertical);
    inspector_divider.setAlignment(CACenter, CATop);
    inspector.setElement(inspector_divider);
    parent.append(inspector);

    IMImage panel(kInkPlate);
    panel.setColor(InkAlpha(kInkDark, 0.8f));
    panel.setSize(kInspectorSize);
    panel.setZOrdering(0);
    inspector.addFloatingElement(panel, "panel", vec2(0.0f));
    if(inspector_fadein) {
        panel.addUpdateBehavior(IMFadeIn(fade_ms, inSineTween), "");
    }

    inspector_divider.appendSpacer(40.0f);
    IMDivider top("inspector_top", DOHorizontal);
    top.setAlignment(CACenter, CACenter);
    inspector_divider.append(top);

    // The picture, framed as the Mods menu frames a mod's
    IMContainer preview(kPreviewSize.x, kPreviewSize.y);
    preview.setAlignment(CACenter, CACenter);
    IMImage frame(kInkPlate);
    frame.setColor(vec4(0.2f, 0.2f, 0.2f, 1.0f));
    frame.setSize(kPreviewSize);
    frame.setZOrdering(3);
    frame.setClip(false);
    preview.addFloatingElement(frame, "frame", vec2(0.0f));
    string picture = Thumbnail(g.game);
    if(picture != "") {
        IMImage image(picture);
        image.setSize(kPreviewSize - 25.0f);
        image.setZOrdering(5);
        if(inspector_fadein) {
            image.addUpdateBehavior(IMFadeIn(fade_ms, inSineTween), "");
        }
        preview.setElement(image);
    } else {
        IMImage icon(online_icon);
        icon.scaleToSizeX(160.0f);
        icon.setColor(vec4(0.45f, 0.45f, 0.45f, 1.0f));
        icon.setZOrdering(5);
        preview.setElement(icon);
    }
    top.append(preview);
    top.appendSpacer(40.0f);

    // Join (or why not), and the ping beside the host
    IMDivider side("inspector_side", DOVertical);
    side.setAlignment(CALeft, CACenter);
    top.append(side);
    // (in Join's place, what helps: the page of a mod that's missing, or the Mods menu)
    string page = NextModPage(g.mods);
    bool mods_differ = !WrongVersion(g.mods) && g.mods.match == "other" && (tab != "friends" || g.state == "host");
    if(mods_differ && page != "") {
        AddButton("Get mod", side, "null", button_background_diamond, true, kButtonSize.x, text_trailing_space,
                  move_button_background, IMMessage("get_mod"));
    } else if(mods_differ && g.mods.enable.length() + g.mods.disable.length() > 0) {
        AddButton("Mods", side, "null", button_background_diamond, true, kButtonSize.x, text_trailing_space,
                  move_button_background, IMMessage("open_mods"));
    } else {
        AddJoinButton(side, joinable, g.marks.findFirst("Ask") >= 0);
    }
    side.appendSpacer(25.0f);
    IMText who(Cut(PlayersText(g), 30), row_host_font);
    side.append(who);
    side.appendSpacer(8.0f);
    IMText ping_text(tab == "public" ? "Ping " + PingText(g.ping) : Cut(FriendLine(g), 28), tab == "public" ? row_stat_font : info_font);
    if(tab == "public") ping_text.setColor(PingColor(g.ping));
    side.append(ping_text);
    side.appendSpacer(8.0f);
    string why = tab == "friends" && g.state != "host" ? (g.state == "playing" ? "Ask the host for an invite" : "Not hosting") : "Can't join yet";
    IMText state_text(joinable ? (g.marks == "" ? "Ready to join" : g.marks) : why, status_font);
    state_text.setColor(joinable ? kGoodColor : kWarnColor);
    side.append(state_text);

    inspector_divider.appendSpacer(70.0f);

    // Below: the details box, titled with the host's name (the Mods menu's brushstroke)
    vec2 box_size(kInspectorSize.x - 80.0f, kInspectorSize.y - kPreviewSize.y - 190.0f);
    IMContainer details(box_size.x, box_size.y);
    details.setAlignment(CALeft, CATop);
    IMImage border(kInkPlate);
    border.setColor(InkAlpha(kInkBone, 0.15f));
    border.setSize(box_size);
    border.setZOrdering(3);
    details.addFloatingElement(border, "border", vec2(0.0f));
    IMImage inside(kInkPlate);
    inside.setColor(kInkDark);
    inside.setSize(box_size - 10.0f);
    inside.setZOrdering(4);
    details.addFloatingElement(inside, "inside", vec2(5.0f));

    IMDivider pad("detail_pad", DOHorizontal);
    pad.setAlignment(CALeft, CATop);
    pad.setZOrdering(5);
    details.setElement(pad);
    pad.appendSpacer(35.0f);
    IMDivider lines("detail_lines", DOVertical);
    lines.setAlignment(CALeft, CATop);
    lines.setZOrdering(5);
    pad.append(lines);
    lines.appendSpacer(55.0f);
    AddDetail(lines, "Playing", GameName(g), info_font);
    AddDetail(lines, "Version", g.mods.version == "" ? "unknown" : g.mods.version +
              (g.mods.version == Online_GetVersion() ? " (as yours)" : " (yours: " + (Online_GetVersion() == "" ? "none" : Online_GetVersion()) + ")"),
              WrongVersion(g.mods) ? info_warn_font : info_font);
    if(g.mods.theirs.length() > 0) {
        AddDetail(lines, "Mods", ModList(g.mods.theirs), info_font);
    } else if(g.mods.match != "" && g.mods.version != "" && !WrongVersion(g.mods)) {
        AddDetail(lines, "Mods", "none", info_font);
    }
    if(WrongVersion(g.mods)) {
        AddDetail(lines, "To join", "Overgrowth Online " + g.mods.version + " (update, or ask the host to)", info_warn_font);
    } else if(g.mods.match == "other") {
        if(g.mods.install.length() > 0) {
            AddDetail(lines, "Get", ModList(g.mods.install), info_warn_font);
        }
        if(g.mods.enable.length() > 0) {
            AddDetail(lines, "Turn on", ModList(g.mods.enable), info_warn_font);
        }
        if(g.mods.disable.length() > 0) {
            AddDetail(lines, "Turn off", ModList(g.mods.disable), info_warn_font);
        }
        if(g.mods.update.length() > 0) {
            AddDetail(lines, "Another version", ModList(g.mods.update) + " (let Steam update it, or ask the host to)", info_warn_font);
        }
        if(g.mods.install.length() + g.mods.enable.length() + g.mods.disable.length() + g.mods.update.length() == 0) {
            AddDetail(lines, "Mods", "different from yours: this game would turn you away", info_warn_font);
        }
    }
    if(notice != "") {
        AddDetail(lines, "", notice, info_warn_font);
    }
    inspector_divider.append(details);

    string title = Cut(HostName(g), 26);
    vec2 title_size(max(320.0f, title.length() * 26.0f), 75.0f);
    IMContainer title_container(title_size.x, title_size.y);
    title_container.setAlignment(CACenter, CACenter);
    IMImage title_background(kInkBrush);
    title_background.setColor(InkAlpha(kInkRust, 0.85f));
    title_background.setSize(title_size);
    title_background.setAlpha(0.85f);
    title_background.setClip(false);
    title_background.setZOrdering(6);
    title_container.addFloatingElement(title_background, "title_background", vec2(0.0f));
    IMDivider title_divider("title_divider", DOVertical);
    title_divider.setAlignment(CACenter, CACenter);
    title_divider.setZOrdering(7);
    title_container.setElement(title_divider);
    IMText title_text(title, button_font_small);
    title_divider.append(title_text);
    details.addFloatingElement(title_container, "title", vec2(30.0f, -40.0f));
}

void AddJoinButton(IMDivider@ parent, bool joinable, bool ask) {
    IMContainer button(kButtonSize.x, kButtonSize.y + 10.0f);
    button.setAlignment(CACenter, CACenter);
    button.sendMouseOverToChildren(true);
    IMDivider divider("join_divider", DOHorizontal);
    divider.setAlignment(CACenter, CACenter);
    button.setElement(divider);
    IMImage icon(forward_chevron);
    icon.setSize(vec2(60.0f));
    icon.setZOrdering(6);
    divider.append(icon);
    divider.appendSpacer(25.0f);
    IMText text(ask ? "Ask to join" : "Join", joinable ? (ask ? row_stat_font : button_font_large) : join_font_disabled);
    text.setZOrdering(6);
    divider.append(text);
    IMImage background(kInkPlate);
    background.setColor(InkAlpha(kInkDark, 0.72f));
    background.setSize(kButtonSize);
    background.setClip(false);
    button.addFloatingElement(background, "background", vec2(0.0f, 5.0f));
    if(joinable) {
        icon.setColor(button_font_large.color);
        icon.addMouseOverBehavior(text_color_mouse_over, "");
        text.addMouseOverBehavior(text_color_mouse_over, "");
        background.addMouseOverBehavior(ink_plate_solid, "");
        IMMessage join("join", selected);
        button.addLeftMouseClickBehavior(IMFixedMessageOnClick(join), "");
        button.addLeftMouseClickBehavior(button_press_sound, "");
        button.addMouseOverBehavior(button_hover_sound, "");
        AddControllerItem(button, join);
    } else {
        icon.setColor(join_font_disabled.color);
        background.setColor(InkAlpha(kInkDark, 0.45f));
    }
    parent.append(button);
}

// "Label: text" in the details box, long text over two lines at most
void AddDetail(IMDivider@ parent, const string &in label, const string &in text, FontSetup font) {
    const uint kLineChars = 56;
    string line = label == "" ? text : label + ": " + text;
    array<string> words = line.split(" ");
    string current = "";
    int line_count = 0;
    for(uint i = 0; i < words.length(); ++i) {
        if(current != "" && current.length() + words[i].length() + 1 > kLineChars) {
            if(++line_count == 2) {
                current += "...";
                break;
            }
            AddDetailLine(parent, current, font);
            current = "    ";
        }
        current += (current == "" || current == "    " ? "" : " ") + words[i];
    }
    AddDetailLine(parent, current, font);
    parent.appendSpacer(6.0f);
}

void AddDetailLine(IMDivider@ parent, const string &in text, FontSetup font) {
    IMText line(text, font);
    line.setZOrdering(6);
    parent.append(line);
}

string ModList(const array<string> &in names) {
    string list = "";
    for(uint i = 0; i < names.length(); ++i) {
        list += (i > 0 ? ", " : "") + names[i];
    }
    return list;
}

// No games: why, and what to do (in the place of the list and the panel)
void AddEmptyPanel(IMDivider@ parent) {
    vec2 size(kListWidth + 100.0f + kInspectorSize.x, 560.0f);
    IMContainer panel(size.x, size.y);
    panel.setAlignment(CACenter, CACenter);
    IMImage background(kInkPlate);
    background.setColor(InkAlpha(kInkDark, 0.8f));
    background.setSize(size);
    background.setZOrdering(0);
    panel.addFloatingElement(background, "background", vec2(0.0f));
    IMDivider lines("empty_lines", DOVertical);
    lines.setAlignment(CACenter, CACenter);
    lines.setZOrdering(3);
    panel.setElement(lines);

    string title;
    string body;
    if(state == "none") {
        title = "Needs Steam";
        body = "Start Overgrowth from Steam, with Steam running, to see the games. Direct IP works without it.";
    } else if(state == "failed") {
        title = "Steam didn't answer";
        body = "Refresh to ask again.";
    } else if(state == "busy") {
        title = "Looking for games...";
        body = "";
    } else if(tab == "friends") {
        title = "None of your friends is in Overgrowth";
        body = "Host a camp and invite them from it: Invite friends, by the fire.";
    } else {
        title = "No public games right now";
        body = "Host one: Host a camp, on the Multiplayer screen.";
    }
    IMImage icon(no_results);
    icon.scaleToSizeX(100.0f);
    lines.append(icon);
    lines.appendSpacer(20.0f);
    lines.append(IMText(title, button_font_large));
    lines.appendSpacer(20.0f);
    if(body != "") {
        lines.append(IMText(body, info_font));
    }

    parent.appendSpacer(30.0f);
    parent.append(panel);
}

// A friend's line: what they do in Overgrowth
string FriendLine(PublicGame@ g) {
    if(g.state == "host") return "Hosting " + GameName(g);
    if(g.state == "playing") return "In someone's game";
    return "In Overgrowth, not hosting";
}

// The tabs over the list: the chosen one gold, the others grey
void AddTabs(IMDivider@ parent) {
    IMDivider bar("tabs", DOHorizontal);
    bar.setAlignment(CALeft, CACenter);
    array<string> labels = {"Public", "Friends", "Direct IP"};
    array<string> tabs = {"public", "friends", "direct"};
    for(uint i = 0; i < labels.length(); ++i) {
        bool on = tabs[i] == tab;
        IMContainer button(330.0f, 90.0f);
        button.setAlignment(CACenter, CACenter);
        button.sendMouseOverToChildren(true);
        IMImage background(kInkPlate);
        background.setColor(InkAlpha(kInkDark, 0.72f));
        background.setSize(vec2(330.0f, 80.0f));
        background.setClip(false);
        background.setColor(on ? kInkRust : InkAlpha(kInkDark, 0.72f));
        background.addMouseOverBehavior(ink_plate_solid, "");
        button.addFloatingElement(background, "background", vec2(0.0f, 5.0f), 1);
        IMText text(labels[i], on ? tab_on_font : tab_off_font);
        text.setZOrdering(4);
        text.addMouseOverBehavior(text_color_mouse_over, "");
        button.setElement(text);
        IMMessage choose("tab", int(i));
        button.addLeftMouseClickBehavior(IMFixedMessageOnClick(choose), "");
        button.addLeftMouseClickBehavior(button_press_sound, "");
        button.addMouseOverBehavior(button_hover_sound, "");
        AddControllerItem(button, choose);
        bar.append(button);
        bar.appendSpacer(20.0f);
    }
    parent.append(bar);
}

// The last addresses joined, newest first (config oo_recent_ips, "a|b|c")
array<string>@ RecentAddresses() {
    array<string> list;
    if(ConfigHasKey("oo_recent_ips")) {
        array<string>@ saved = GetConfigValueString("oo_recent_ips").split("|");
        for(uint i = 0; i < saved.length() && list.length() < 5; ++i) {
            if(saved[i] != "") list.insertLast(saved[i]);
        }
    }
    return list;
}

void ConnectTo(const string &in address) {
    if(address == "") {
        notice = "Type the host's address first.";
        BuildUI();
        return;
    }
    array<string>@ old = RecentAddresses();
    string list = address;
    for(uint i = 0; i < old.length() && i < 4; ++i) {
        if(old[i] != address) list += "|" + old[i];
    }
    SetConfigValueString("oo_recent_ips", list);
    SetConfigValueString("last_ip", address);
    SaveConfig();
    this_ui.SendCallback("multiplayer_menu_connecting.as");
    Online_Connect(address);
}

// Direct IP: the address and Connect, the recent ones; beside it, what to ask the host
void AddDirect(IMDivider@ main, IMDivider@ column) {
    IMDivider ip_row("ip_row", DOHorizontal);
    ip_row.setAlignment(CALeft, CACenter);
    AddTextInput(ip_row, text_box_ip, "activate_ip");
    ip_row.appendSpacer(20.0f);
    AddButton("Connect", ip_row, "null", button_background_diamond, true, 380.0f, text_trailing_space,
              move_button_background, IMMessage("connect"));
    column.append(ip_row);
    if(notice != "") {
        column.appendSpacer(10.0f);
        column.append(IMText(notice, info_warn_font));
    }
    column.appendSpacer(40.0f);
    array<string>@ recent = RecentAddresses();
    column.append(IMText(recent.length() > 0 ? "Recent" : "No recent addresses yet", info_dim_font));
    column.appendSpacer(10.0f);
    for(uint i = 0; i < recent.length(); ++i) {
        IMContainer row("recent_row" + i, kListWidth, kRowHeight);
        row.setAlignment(CALeft, CACenter);
        row.sendMouseOverToChildren(true);
        IMImage background(kInkPlate);
        background.setColor(InkAlpha(kInkDark, 0.72f));
        background.setSize(vec2(kListWidth, kRowHeight - 10.0f));
        background.setClip(false);
        background.setZOrdering(0);
        background.addMouseOverBehavior(ink_plate_solid, "");
        row.addFloatingElement(background, "background", vec2(0.0f, 5.0f));
        IMDivider pad("recent_pad" + i, DOHorizontal);
        pad.setAlignment(CALeft, CACenter);
        pad.appendSpacer(60.0f);
        IMText address(Cut(recent[i], 40), row_host_font);
        address.setZOrdering(4);
        address.addMouseOverBehavior(text_color_mouse_over, "");
        pad.append(address);
        row.setElement(pad);
        IMMessage again("recent", int(i));
        row.addLeftMouseClickBehavior(IMFixedMessageOnClick(again), "");
        row.addLeftMouseClickBehavior(button_press_sound, "");
        row.addMouseOverBehavior(button_hover_sound, "");
        AddControllerItem(row, again);
        column.append(row);
    }

    main.appendSpacer(40.0f);
    vec2 size(kInspectorSize.x, 560.0f);
    IMContainer help(size.x, size.y);
    help.setAlignment(CALeft, CATop);
    IMImage panel(kInkPlate);
    panel.setColor(InkAlpha(kInkDark, 0.8f));
    panel.setSize(size);
    panel.setZOrdering(0);
    help.addFloatingElement(panel, "panel", vec2(0.0f));
    IMDivider pad("help_pad", DOHorizontal);
    pad.setAlignment(CALeft, CATop);
    pad.setZOrdering(3);
    help.setElement(pad);
    pad.appendSpacer(50.0f);
    IMDivider lines("help_lines", DOVertical);
    lines.setAlignment(CALeft, CATop);
    pad.append(lines);
    lines.appendSpacer(50.0f);
    lines.append(IMText("Join by address", button_font_large));
    lines.appendSpacer(25.0f);
    array<string> help_lines = {
        "Ask the host for their address: their internet",
        "address, or the one on your home network.",
        "",
        "The host's router must let UDP port " + (ConfigHasKey("mp_port") ? GetConfigValueString("mp_port") : "25744") + " in.",
        "",
        "Steam friends don't need any of this:",
        "use the Friends tab, or an invite."};
    for(uint i = 0; i < help_lines.length(); ++i) {
        lines.append(IMText(help_lines[i], info_font));
        lines.appendSpacer(6.0f);
    }
    main.append(help);
}

// --- Running it ---------------------------------------------------------------------------

void Join(int index) {
    if(index < 0 || index >= int(games.length()) || !Joinable(games[index])) {
        return;
    }
    if(Sample()) {
        notice = "A sample game: nothing to join.";
        BuildUI();
    } else if(tab == "friends") {
        if(Online_JoinFriend(games[index].lobby)) {
            this_ui.SendCallback("multiplayer_menu_connecting.as");
        } else {
            notice = games[index].host + " isn't hosting any more.";
            BuildUI();
        }
    } else if(Online_JoinPublicGame(games[index].lobby)) {
        this_ui.SendCallback("multiplayer_menu_connecting.as");
    } else {
        notice = "Couldn't join that game. Refresh and try again.";
        BuildUI();
    }
}

void Update() {
    UpdateKeyboardMouse();
    text_box_ip.Update();

    while(imGUI.getMessageQueueSize() > 0) {
        IMMessage@ message = imGUI.getNextMessage();

        if(message.name == "Back") {
            this_ui.SendCallback("back");
        } else if(message.name == "refresh") {
            notice = "";
            if(state != "busy") {
                Ask();
            }
            shown = "";  // (rebuilt at the next read: "Refreshing")
        } else if(message.name == "choose") {
            int index = message.getInt(0);
            if(index >= 0 && index < int(games.length()) && index != selected) {
                selected = index;
                selected_lobby = games[index].lobby;
                notice = "";
                inspector_fadein = true;
                BuildUI();
            }
        } else if(message.name == "get_mod") {
            if(selected >= 0 && selected < int(games.length())) {
                string page = NextModPage(games[selected].mods);
                notice = OpenModPage(page) ? ModPageName(page) + ": press Subscribe on its page. It turns on when it's downloaded." :
                    "Its page needs the Steam overlay.";
                BuildUI();
            }
        } else if(message.name == "open_mods") {
            this_ui.SendCallback("mods");
        } else if(message.name == "join") {
            Join(message.getInt(0));
        } else if(message.name == "tab") {
            array<string> tabs = {"public", "friends", "direct"};
            int t = message.getInt(0);
            if(t >= 0 && t < 3 && tabs[t] != tab) {
                tab = tabs[t];
                SetConfigValueString("oo_join_tab", tab);
                selected_lobby = "";
                first_row = 0;
                notice = "";
                inspector_fadein = true;
                shown = "";
                Read();
            }
        } else if(message.name == "activate_ip") {
            text_box_ip.Activate();
        } else if(message.name == "connect") {
            ConnectTo(text_box_ip.GetText());
        } else if(message.name == "recent") {
            array<string>@ recent = RecentAddresses();
            int r = message.getInt(0);
            if(r >= 0 && r < int(recent.length())) ConnectTo(recent[r]);
        } else if(message.name == "shift_menu") {
            int to = first_row + message.getInt(0);
            if(to >= 0 && to <= int(games.length()) - kRowsShown) {
                first_row = to;
                BuildUI();
            }
        }
    }

    UpdateMenuGUI();
    if(!text_box_ip.active) {
        UpdateController();
    }
    UpdateMovingSlider();

    refresh_timer += time_step;
    if(refresh_timer > kRefreshSeconds) {
        Ask();
    }
    read_timer += time_step;
    if(read_timer > kReadSeconds) {
        read_timer = 0.0f;
        Read();
    }
}

void Resize() {
    imGUI.doScreenResize();
    setBackGround(0.5f);
}

void ScriptReloaded() {
    imGUI.clear();
    Initialize();
}

void DrawGUI() {
    imGUI.render();
}

void Draw() {
}

void Init(string str) {
}
