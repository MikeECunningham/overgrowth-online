//-----------------------------------------------------------------------------
//           Name: multiplayer_menu.as
//      Developer: Wolfire Games LLC
//    Script Type:
//    Description:
//        License: Read below
//-----------------------------------------------------------------------------
//
//   Copyright 2022 Wolfire Games LLC
//
//   Licensed under the Apache License, Version 2.0 (the "License");
//   you may not use this file except in compliance with the License.
//   You may obtain a copy of the License at
//
//       http://www.apache.org/licenses/LICENSE-2.0
//
//   Unless required by applicable law or agreed to in writing, software
//   distributed under the License is distributed on an "AS IS" BASIS,
//   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
//   See the License for the specific language governing permissions and
//   limitations under the License.
//
//-----------------------------------------------------------------------------

#include "save/general.as"
#include "menu_common.as"
#include "music_load.as"
#include "multiplayer_mods.as"

const bool menu_fits = MenuFits(1.12f);  // (its cards, side by side)

// Overgrowth Online: the Multiplayer screen, the door to a camp (docs_multiplayer_menu_plan.md).
// Host a camp: straight into a camp with the last expedition card and access you had (the
// camp chooses everything else: the picker, rules, presets, Access). Join a game: public games,
// friends, an address (multiplayer_browser.as). Your character. Beside them: your next camp, and
// your Steam friends who play now, with Join.

MusicLoad ml("Data/Music/menu.xml");

IMGUI@ imGUI;

FontSetup invalid_name_font("edosz", 50 , HexColor("#ff5555"), true);

bool HasFocus() {
    return false;
}

void Initialize() {
    if (Online_IsHosting()) {
        Online_Close();
    }
    Online_DressingRoom("");  // (back from the dressing room: the camp level is the camp again)

    @imGUI = CreateIMGUI();
    PlaySong("overgrowth_main");

	imGUI.setHeaderHeight(200);
    imGUI.setFooterHeight(200);
	imGUI.setFooterPanels(200.0f, 1400.0f);
    imGUI.setup();
    friends_text = "-";
    ReadFriends();
    friends_timer = 2.0f;
    BuildUI();
	ink_shade_width = 3400.0f;  // (as far as the friends at the right)
	ink_shade_dim = 0.2f;
	setBackGround();
}

// Arena bots and the randomizer: what an arena card starts with when none was kept
// (online_arena.as reads the same keys)
int ArenaFighters() {
    return ConfigHasKey("oo_arena_bots") ? GetConfigValueInt("oo_arena_bots") : 2;
}

bool ArenaRandom() {
    return ConfigHasKey("oo_arena_random") && GetConfigValueBool("oo_arena_random");
}

const float kButtonWidth = 660.0f;
const float kThumbWidth = 640.0f;
const float kThumbHeight = 360.0f;
const float kFriendsWidth = 660.0f;
const int kFriendsShown = 5;
const vec4 kTitleColor = vec4(0.95f, 0.78f, 0.35f, 1.0f);  // (multiplayer_mods.as's ImGui lines; none here)
const vec4 kDimColor = vec4(0.6f, 0.6f, 0.6f, 1.0f);
const vec4 kWarnColor = vec4(1.0f, 0.45f, 0.35f, 1.0f);
FontSetup friend_name_font("edosz", 46, HexColor("#E9E1D2"), true);
FontSetup friend_line_font("Lato-Regular", 30, HexColor("#B9AD98"), false);
FontSetup section_font("edosz", 48, HexColor("#B9AD98"), true);
FontSetup card_title_font("edosz", 60, HexColor("#E9E1D2"), true);
FontSetup card_text_font("Lato-Regular", 40, HexColor("#CFC5B3"), false);
FontSetup card_hint_font("Lato-Regular", 32, HexColor("#A89C88"), false);

// How many public games are open now, beside "Browse games" (the browser's
// list: Online_PublicGames; asked again every 20 s, read every second)
FontSetup count_font("edosz", 40, HexColor("#B9AD98"), true);
IMText@ public_count_text;
float public_ask_timer = 0.0f;
float public_read_timer = 0.0f;

string PublicCountLabel() {
    array<string>@ lines = Online_PublicGames().split("\n");
    string state = lines.length() > 0 ? lines[0] : "failed";
    int open = 0;
    for(uint i = 1; i < lines.length(); ++i) {
        if(lines[i].split("\t").length() >= 7) {
            ++open;
        }
    }
    if(open > 0) {
        return open + " open";
    }
    return state == "busy" ? "looking..." : state == "ready" ? "none open" : " ";  // (failed, or no Steam: nothing; a space keeps its line)
}

void UpdatePublicCount() {
    public_ask_timer -= time_step;
    if(public_ask_timer <= 0.0f) {
        public_ask_timer = 20.0f;
        Online_RequestPublicGames();
    }
    public_read_timer -= time_step;
    if(public_read_timer <= 0.0f && public_count_text !is null) {
        public_read_timer = 1.0f;
        public_count_text.setText(PublicCountLabel());
    }
}

// ---- The camp (docs_lobby_plan.md) ----------------------------------------------------------
// The camp level: config oo_camp_level, else ours (Tools/camp/build_camp.py)
string CampLevel() {
    return ConfigHasKey("oo_camp_level") ? GetConfigValueString("oo_camp_level") : "Data/Levels/OvergrowthOnline/camp_lake.xml";
}

string JsonEsc(const string &in text) {
    string result = "";
    for(uint i = 0; i < text.length(); ++i) {
        string c = text.substr(i, 1);
        if(c == "\"" || c == "\\") {
            result += "\\";
        }
        result += c;
    }
    return result;
}

// The card for a campaign: its last played level, else its first
string CardFor(const string &in campaign_id_in) {
    string campaign_id = campaign_id_in;  // (GetCampaign takes a string it may change)
    Campaign camp = GetCampaign(campaign_id);
    array<ModLevel>@ levels = camp.GetLevels();
    if(levels.length() == 0) {
        return "";
    }
    uint at = 0;
    string last = GetLastLevelPlayed(campaign_id);
    for(uint i = 0; i < levels.length(); ++i) {
        if(levels[i].GetID() == last && last != "") {
            at = i;
        }
    }
    bool arena = campaign_id == "com-wolfire-arena";
    string thumb = levels[at].GetThumbnail();
    if(thumb == "" || !FileExists("Data/" + thumb)) {
        thumb = camp.GetThumbnail();
    }
    return "{\"mode\":\"" + (arena ? "arena" : "story") + "\",\"campaign\":\"" + JsonEsc(campaign_id) + "\"," +
        "\"level\":\"" + JsonEsc("Data/Levels/" + levels[at].GetPath()) + "\",\"level_id\":\"" + JsonEsc(levels[at].GetID()) + "\"," +
        "\"title\":\"" + JsonEsc(camp.GetTitle() + ": " + levels[at].GetTitle()) + "\",\"thumb\":\"" + JsonEsc(thumb) + "\"," +
        "\"bots\":" + (arena ? ArenaFighters() : 0) + ",\"random\":" + (arena && ArenaRandom() ? "true" : "false") + "}";
}

// The card the next camp opens with: the last one the host had (the engine keeps it:
// Online::RememberCamp), while its level is still there; else the "Story night" preset
string NextCard() {
    if(ConfigHasKey("oo_last_card")) {
        string saved = GetConfigValueString("oo_last_card");
        JSON j;
        if(j.parseString(saved)) {
            JSONValue card = j.getRoot();
            string mode = card["mode"].asString();
            string level = card["level"].asString();
            if((mode == "arena" || mode == "story" || mode == "build") && level != "" && FileExists(level)) {
                return saved;
            }
        }
    }
    return CardFor("com-wolfire-lugaru-campaign");
}

void HostCamp() {
    if(Online_LobbyOpen(CampLevel(), NextCard())) {
        Online_Host();
        this_ui.SendCallback(CampLevel());
    }
}

void AddWideButton(const string &in text, IMDivider@ parent, const string &in icon) {
    AddButton(text, parent, icon, button_background_diamond, true, kButtonWidth);
}

// A group's name above its buttons
void AddSection(IMDivider@ parent, const string &in title) {
    parent.append(IMSpacer(DOVertical, 18));
    IMDivider row(DOHorizontal);
    row.append(IMSpacer(DOHorizontal, 20));
    row.append(IMText(title, section_font));
    parent.append(row);
    parent.append(IMSpacer(DOVertical, 10));
}

// What the next camp starts with: its picture (a click hosts it), what and where
void AddNextCamp(IMDivider@ parent) {
    JSON j;
    j.parseString(NextCard());
    JSONValue card = j.getRoot();
    AddSection(parent, "Your next camp");

    IMContainer frame(kThumbWidth + 20.0f, kThumbHeight + 20.0f);
    frame.sendMouseOverToChildren(true);
    IMImage back(kInkPlate);
    back.setSize(vec2(kThumbWidth + 20.0f, kThumbHeight + 20.0f));
    back.setColor(InkAlpha(kInkDark, 0.85f));
    back.addMouseOverBehavior(ink_plate_solid, "");
    frame.addFloatingElement(back, "back", vec2(0.0f), 1);
    string thumb = card["thumb"].asString();
    if(thumb != "" && FileExists("Data/" + thumb)) {
        IMImage picture(thumb);
        picture.setSize(vec2(kThumbWidth, kThumbHeight));
        frame.addFloatingElement(picture, "picture", vec2(10.0f), 3);
    }
    frame.addLeftMouseClickBehavior(IMFixedMessageOnClick("Host a camp"), "");
    frame.addLeftMouseClickBehavior(button_press_sound, "");
    parent.append(frame);

    parent.append(IMSpacer(DOVertical, 12));
    string title = card["title"].asString();
    if(title == "") {
        title = "Not chosen yet";
    }
    string mode = card["mode"].asString();
    string what = mode == "arena" ? "Arena, player against player" : mode == "build" ? "Building a level together" : "Story, together";
    // (a dark backing: the menu's backgrounds can be bright snow)
    IMContainer words(kThumbWidth + 20.0f, 175.0f);
    words.setAlignment(CALeft, CATop);
    IMImage backing(kInkPlate);
    backing.setSize(vec2(kThumbWidth + 20.0f, 175.0f));
    backing.setColor(InkAlpha(kInkDark, 0.72f));
    words.addFloatingElement(backing, "backing", vec2(0.0f), 1);
    IMDivider lines(DOVertical);
    lines.setAlignment(CALeft, CATop);
    lines.setZOrdering(3);
    lines.append(IMSpacer(DOVertical, 10));
    array<string> texts = {Cut(title, 26), what, "Everyone meets by the fire."};
    for(uint i = 0; i < texts.length(); ++i) {
        IMDivider row(DOHorizontal);
        row.append(IMSpacer(DOHorizontal, 20));
        IMText text(texts[i], i == 0 ? card_title_font : i == 1 ? card_text_font : card_hint_font);
        text.setZOrdering(4);
        row.append(text);
        lines.append(row);
    }
    words.setElement(lines);
    parent.append(words);
}

// ---- Friends playing (Online_FriendGames: id, name, host|playing|game, what, players, mods...) --
class Friend {
    string id, name, state, game, players;
    GameMods@ mods;
}
array<Friend@> friends;
string friends_text = "-";  // (what the list was built from: rebuilt on a change)
float friends_timer = 0.0f;

bool Sample() {
    return ConfigHasKey("oo_browser_sample") && GetConfigValueBool("oo_browser_sample");
}

string FriendGamesText() {
    if(Sample()) {  // (tests: multiplayer_browser.as's sample friends)
        string me = Online_GetVersion();
        return "11\tFason7\thost\tCamp, next: Lugaru Story: Village\t3\tsame\t" + me + "\n" +
            "12\tdekstrus\thost\tArena: Magma Arena\t2\tother\t" + me + "\tHats Galore\tHats Galore\t\t\n" +
            "13\tcrow\tplaying\tOvergrowth Story: Slaver Path\t4\tsame\t" + me;
    }
    return Online_FriendGames();
}

// The friends who host or play now, hosts first ("in Overgrowth" only: not listed here)
bool ReadFriends() {
    string text = (Sample() || Online_SteamFriendsAvailable() ? "steam|" : "none|") + FriendGamesText();
    if(text == friends_text) return false;
    friends_text = text;
    friends.resize(0);
    array<string>@ lines = text.substr(text.findFirst("|") + 1).split("\n");
    for(uint i = 0; i < lines.length(); ++i) {
        array<string>@ f = lines[i].split("\t");
        if(f.length() < 6 || (f[2] != "host" && f[2] != "playing")) continue;
        Friend@ friend = Friend();
        friend.id = f[0];
        friend.name = f[1];
        friend.state = f[2];
        friend.game = f[3];
        friend.players = f[4];
        @friend.mods = ReadGameMods(f, 7, f[5], f.length() > 6 ? f[6] : "");
        uint at = 0;
        while(at < friends.length() && (friends[at].state == "host" || friend.state != "host")) ++at;
        friends.insertAt(at, friend);
    }
    return true;
}

void AddFriends(IMDivider@ parent) {
    AddSection(parent, "Friends playing");
    if(!Sample() && !Online_SteamFriendsAvailable()) {
        AddFriendNote(parent, "Joining friends needs Steam:", "start Overgrowth from Steam.");
        return;
    }
    if(friends.length() == 0) {
        AddFriendNote(parent, "No friends playing now.", "Host a camp, invite them from it.");  // (within the column)
        return;
    }
    for(uint i = 0; i < friends.length() && int(i) < kFriendsShown; ++i) {
        Friend@ f = friends[i];
        bool joinable = f.state == "host" && CanJoin(f.mods);
        IMContainer row("friend_row" + i, kFriendsWidth, 110.0f);
        row.setAlignment(CALeft, CACenter);
        IMImage back(kInkPlate);
        back.setSize(vec2(kFriendsWidth, 100.0f));
        back.setColor(InkAlpha(kInkDark, 0.8f));
        row.addFloatingElement(back, "back", vec2(0.0f, 5.0f), 1);
        IMDivider line(DOHorizontal);
        line.setAlignment(CALeft, CACenter);
        line.appendSpacer(24.0f);
        IMDivider words(DOVertical);
        words.setAlignment(CALeft, CACenter);
        IMText name(Cut(f.name, 16), friend_name_font);
        name.setZOrdering(4);
        words.append(name);
        string what = f.state == "host" ? (f.game == "" ? "Hosting" : f.game) + (f.players == "" ? "" : ", " + f.players) :
            "In someone's game";
        if(f.state == "host" && !CanJoin(f.mods)) what = "Different mods or version";
        IMText detail(Cut(what, 22), friend_line_font);
        detail.setZOrdering(4);
        words.append(detail);
        IMContainer words_box(kFriendsWidth - 310.0f, 100.0f);  // (Join beside, inside the row)
        words_box.setAlignment(CALeft, CACenter);
        words_box.setElement(words);
        line.append(words_box);
        row.setElement(line);
        if(joinable) {  // (pinned to the row's right end, whatever the words beside take)
            IMDivider join(DOHorizontal);
            AddButton("Join", join, "null", button_background_diamond_thin, true, 190.0f, text_trailing_space,
                      move_button_background, IMMessage("join_friend", int(i)));
            row.addFloatingElement(join, "join", vec2(kFriendsWidth - 205.0f, 12.0f), 5);
        }
        parent.append(row);
        parent.appendSpacer(8.0f);
    }
    if(int(friends.length()) > kFriendsShown) {
        AddFriendNote(parent, "+" + (int(friends.length()) - kFriendsShown) + " more in Join a game", "");
    }
}

void AddFriendNote(IMDivider@ parent, const string &in first, const string &in second) {
    IMDivider rows(DOVertical);
    rows.setAlignment(CALeft, CATop);
    IMDivider a(DOHorizontal);
    a.appendSpacer(20.0f);
    a.append(IMText(first, card_text_font));
    rows.append(a);
    if(second != "") {
        IMDivider b(DOHorizontal);
        b.appendSpacer(20.0f);
        b.append(IMText(second, card_hint_font));
        rows.append(b);
    }
    parent.append(rows);
}

string Cut(const string &in text, uint max_length) {
    return text.length() <= max_length ? text : text.substr(0, max_length - 2) + "..";
}

void BuildUI(){
    ClearControllerItems();
    IMDivider header_divider("header_div", DOHorizontal);
    header_divider.setAlignment(CACenter, CACenter);
    AddTitleHeader("Multiplayer", header_divider);
    imGUI.getHeader().setElement(header_divider);

    IMDivider mainDiv("mainDiv", DOHorizontal);
    mainDiv.setAlignment(CACenter, CATop);

    // Left: host, join, your character; an address to join
    IMDivider left_panel("left_panel", DOVertical);
    left_panel.setAlignment(CALeft, CATop);
    mainDiv.append(left_panel);
    mainDiv.append(IMSpacer(DOHorizontal, 70));

    AddSection(left_panel, "Play online");
    AddWideButton("Host a camp", left_panel, play_icon);          // camp/camp_level.as: everyone gathers there first
    AddWideButton("Join a game", left_panel, play_icon);          // public, friends, an address (multiplayer_browser.as)
    IMDivider count_row("count_row", DOHorizontal);               // how many public games are open
    count_row.append(IMSpacer(DOHorizontal, 110));
    @public_count_text = IMText(PublicCountLabel(), count_font);
    count_row.append(public_count_text);
    // (its own fixed height: its text changes every second, and with none the button under it moved up, user 12-21)
    IMContainer count_box("count_box", kButtonWidth, 52.0f);
    count_box.setAlignment(CALeft, CACenter);
    count_box.setElement(count_row);
    left_panel.append(count_box);
    AddWideButton("Your character", left_panel, settings_icon);   // character, colours and name

    // Middle: the camp Host a camp opens; right: friends who play now
    IMDivider middle("middle_panel", DOVertical);
    middle.setAlignment(CALeft, CATop);
    AddNextCamp(middle);
    mainDiv.append(middle);
    mainDiv.append(IMSpacer(DOHorizontal, 70));
    IMDivider right_panel("right_panel", DOVertical);
    right_panel.setAlignment(CALeft, CATop);
    AddFriends(right_panel);
    // (a fixed width: the screen is centred on all three, and the friends list, read again every 2 s, changed it, so
    // everything slid sideways, user 12-21)
    IMContainer right_box("right_box", kFriendsWidth, 760.0f);
    right_box.setAlignment(CALeft, CATop);
    right_box.setElement(right_panel);
    mainDiv.append(right_box);
    imGUI.getMain().setElement( @mainDiv );

    AddBackButton();  // (no Change Difficulty: the story card's difficulty goes to everyone)
}

void Dispose() {
    imGUI.clear();
}

bool CanGoBack() {
    return true;
}

void Update() {
    UpdateController();
	UpdateKeyboardMouse();
    UpdatePublicCount();
    friends_timer -= time_step;
    if(friends_timer <= 0.0f) {
        friends_timer = 2.0f;
        if(ReadFriends()) {
            BuildUI();
        }
    }
    while( imGUI.getMessageQueueSize() > 0 ) {
        IMMessage@ message = imGUI.getNextMessage();

        if (message.name == "Host a camp")
        {
            HostCamp();
        }
        else if (message.name == "join_friend")
        {
            int i = message.getInt(0);
            if(i >= 0 && i < int(friends.length()) && !Sample() && Online_JoinFriend(friends[i].id)) {
                this_ui.SendCallback("multiplayer_menu_connecting.as");
            }
        }
        else if (message.name == "Your character")
        {
            // The dressing room: the camp's level, your character by the fire (camp/dressing_room.as);
            // the flat screen only if that level is missing
            if(FileExists(CampLevel())) {
                Online_DressingRoom(CampLevel());
                this_ui.SendCallback(CampLevel());
            } else {
                this_ui.SendCallback("multiplayer_character_menu.as");
            }
        }
        else if (message.name == "Join a game")
        {
            this_ui.SendCallback("multiplayer_browser.as");
        }
        else if( message.name == "Back" )
        {
            this_ui.SendCallback( "back" );
        }

    }

	UpdateMenuGUI();
}

void Resize() {
    imGUI.doScreenResize(); // This must be called first
	setBackGround();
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
