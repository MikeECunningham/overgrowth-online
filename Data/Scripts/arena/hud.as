// The camp's retained widgets use a virtual canvas. Measure the actual font
// (including Lato for names) before centering or shortening a label.
#include "menu_common.as"
#include "camp/menu_widgets.as"

IMGUI@ imGUI;
bool arena_dirty = true;
bool arena_tab = false;
int arena_watch = -1;  // local object, read after character cameras in CoopSpectateUpdate
int arena_self = -1;
int arena_label = 0;
const vec4 arena_ink = InkAlpha(kInkDark, 0.82f);
const vec4 arena_paper = kInkBone;
const vec4 arena_gold = kInkValue;
#include "arena/side_colors.as"

// In the HUD's size (Settings, HUD): its space is as much smaller
void HudSpace(bool on) {
    screenMetrics.SetMenuSize(on && ConfigHasKey("ohud_scale") ? max(0.6f, min(1.4f, GetConfigValueFloat("ohud_scale"))) : 1.0f);
}

// A stroke of ink under a line
void Stroke(const vec2 &in at, const vec2 &in size, float alpha) {
    IMImage stroke(kInkBrush);
    stroke.setSize(size);
    stroke.setColor(InkAlpha(kInkDark, alpha * 0.85f));
    stroke.setClip(false);
    root.addFloatingElement(stroke, "stroke" + at.x + "_" + at.y, at, 1);
}

float arena_size = 1.0f;

void SetWindowDimensions(int w, int h) {
    HudSpace(true);
    imGUI.doScreenResize();
    HudSpace(false);
    arena_dirty = true;
}

void ArenaCanvas() {
    imGUI.clear();
    imGUI.setHeaderHeight(0);
    imGUI.setFooterHeight(0);
    imGUI.setup();
    IMContainer canvas(screenMetrics.GUISpace.x, screenMetrics.GUISpace.y);
    @root = canvas;
    imGUI.getMain().setAlignment(CALeft, CATop);  // (the panel is 2560 wide whatever the HUD size)
    imGUI.getMain().setElement(canvas);
    arena_label = 0;
}

void Label(const string &in value, float x, float y, float width, int px,
           const vec4 &in tint, bool head = false, bool left = false) {
    if(value == "") return;
    FontSetup font = NameFont(value, FontSetup(head ? "edosz" : "Lato-Regular", px, tint, true));
    // IMText only acquires dimensions once attached to an IMGUI owner.
    // Use its exact atlas and flags to fit, then let the container align it.
    string path = "Data/Fonts/" + font.fontName + ".ttf";
    int flags = font.fontName == "edosz" ? int(kSmallLowercase) : 0;
    float pixels = width * screenMetrics.GUItoScreenXScale;
    int size = int(font.size * screenMetrics.GUItoScreenYScale);
    string fitted = value;
    TextMetrics bounds = GetTextAtlasMetrics(path, size, flags, fitted);
    if(bounds.bounds_x > pixels && head) {
        font.size = max(32, int(px * pixels / bounds.bounds_x));
        size = int(font.size * screenMetrics.GUItoScreenYScale);
        bounds = GetTextAtlasMetrics(path, size, flags, fitted);
    }
    uint n = value.length();
    while(n > 0 && bounds.bounds_x > pixels) {
        --n;
        while(n > 0 && (value[n] & 192) == 128) --n;
        fitted = value.substr(0, n) + "...";
        bounds = GetTextAtlasMetrics(path, size, flags, fitted);
    }
    IMContainer box(width, px * 1.6f);
    box.setAlignment(left ? CALeft : CACenter, CACenter);
    IMText t(fitted, font);
    t.setZOrdering(5);
    box.setElement(t);
    root.addFloatingElement(box, "arena" + arena_label++,
        vec2(left ? x : x - width * 0.5f, y - px * 0.8f), 3);
}

string Objective(JSONValue s) {
    string rule = s["rule"].asString();
    int limit = s["limit"].asInt();
    string r = "Round " + s["round"].asInt();
    if(rule == "rounds") return r + " of " + limit;
    if(rule == "minutes") {
        int sec = s["clock"].asInt();
        return r + "    " + (sec == 0 ? "Final round" : (sec / 60) + (sec % 60 < 10 ? ":0" : ":") + (sec % 60) + " left");
    }
    return r + "    First to " + limit;
}

// Draw accents above their backing panels. The shared Panel helper uses
// the same layer for all rectangles, so overlapping fills can sort behind it.
void Accent(vec2 pos, vec2 size, vec4 tint) {
    IMImage fill(white_background);
    fill.setSize(size);
    fill.setColor(tint);
    fill.setClip(false);
    root.addFloatingElement(fill, "accent" + arena_label++, pos, 2);
}

string QueuePrompt(int place) {
    if(place == 1) return "You're next";
    string suffix = place == 2 ? "nd" : place == 3 ? "rd" : "th";
    return "You're " + place + suffix + " in line";
}

void DuelStrip(JSONValue rows, float cx, float width) {
    array<int> pair;
    string next, after;
    int mine = 0;
    for(uint i = 0; i < rows.size(); ++i) {
        int place = rows[i]["queue"].asInt();
        if(place == 0) pair.insertLast(i);
        if(place == 1) next = rows[i]["name"].asString();
        if(place == 2) after = rows[i]["name"].asString();
        if(arena_self >= 0 && arena_ids[i] == arena_self) mine = place;
    }
    if(pair.length() != 2) return;
    float block = width/2 - 40;
    Label("vs", cx, 128, 76, 42, arena_gold, true);
    for(int i = 0; i < 2; ++i) {
        JSONValue row = rows[pair[i]];
        bool own = arena_self >= 0 && arena_ids[pair[i]] == arena_self;
        vec4 tint = own ? arena_gold : arena_paper;
        float x = i == 0 ? cx - width/2 : cx + 40;
        Panel(vec2(x, 92), vec2(block, 70), arena_ink);
        Accent(vec2(x, 92), vec2(block, 5), tint);
        Label(row["name"].asString(), x+14, 128, block-92, 36, tint, true, true);
        Label("" + row["points"].asInt(), x+block-36, 128, 60, 46, tint, true);
        int wins = row["streak"].asInt();
        if(wins >= 2) {
            Stroke(vec2(x, 162), vec2(block, 58), 0.94f);
            Label(wins + " win streak", x+block/2, 190, block-20, 37, arena_gold, true);
        }
    }
    if(arena_tab) return;
    // Spectator orbit moves the watched player's name up and down the
    // centre of the screen. Keep the upcoming duelists beside it.
    float line = arena_watch >= 0 ? min(cx * 0.72f, 960.0f) : width;
    float center = arena_watch >= 0 ? 28 + line/2 : cx;
    if(next != "") {
        Panel(vec2(center-line/2, 248), vec2(line, 58), arena_ink);
        Label("Next: " + next + (after == "" ? "" : ", then " + after),
              center, 276, line-30, 36, arena_paper, true);
    }
    if(mine > 0) {
        Stroke(vec2(center-230, 308), vec2(460, 64), 0.94f);
        Label(QueuePrompt(mine), center, 339, 430, 40, arena_gold, true);
    }
}

void RoundStrip(JSONValue s, float cx, float width) {
    int sides = s["sides"].asInt();
    JSONValue rows = s["fighters"];
    string goal = Objective(s);
    bool horn = s["phase"].asInt() == int(kFighting) && s["seconds"].asInt() <= 10;
    if(horn) goal += "    " + s["seconds"].asInt() + "s";
    Stroke(vec2(cx - width/2, 8), vec2(width, 84), 0.93f);
    Label(goal, cx, 48, width - 60, 50, horn ? HexColor("#FFAC79") : arena_paper, true);
    if(LadderSnapshot()) {
        DuelStrip(rows, cx, width);
        return;
    }
    bool teams = sides >= 2;
    int count = teams ? sides : min(GetLocalViewCount() > 1 ? 4 : 3, int(rows.size()));
    if(count == 0) return;
    float block = min(teams ? 274.0f : 370.0f, width / count);
    array<int> order;
    for(uint k = 0; k < rows.size(); ++k) {
        uint i = 0;
        while(i < order.length() && rows[order[i]]["points"].asInt() >= rows[k]["points"].asInt()) ++i;
        order.insertAt(i, k);
    }
    for(int i = 0; i < count; ++i) {
        float x = cx + (i - count * 0.5f) * block;
        vec4 tint = teams ? side_ink[i+1] : arena_paper;
        int pts = 0, alive = 0, total = 0;
        bool own = false;
        for(uint j = 0; j < rows.size(); ++j) {
            if(teams ? rows[j]["side"].asInt() != i+1 : int(j) != order[i]) continue;
            if(rows[j]["up"].asBool()) ++alive;
            ++total;
            pts = rows[j]["points"].asInt();
            if(arena_self >= 0 && arena_ids[j] == arena_self) own = true;
            if(GetLocalViewCount() > 1 && MovementObjectExists(arena_ids[j])) {
                MovementObject@ m = ReadCharacterID(arena_ids[j]);
                if(m.controlled && !m.remote) own = true;
            }
        }
        Panel(vec2(x+4, 92), vec2(block-8, 70), arena_ink);
        Accent(vec2(x+4, 92), vec2(block-8, own ? 8 : 4), own ? arena_gold : tint);
        if(teams) {
            Accent(vec2(x+4, 100), vec2(54, 62), tint);
            Label("" + (i+1), x+32, 129, 52, 45, vec4(0.06f, 0.06f, 0.06f, 1), true);
            Label(alive + "/" + total + " up", x+block/2, 128, block-122, 34, tint);
        } else {
            Label(rows[order[i]]["name"].asString(), x+18, 128, block-92, 36,
                  alive == 0 ? HexColor("#ACA59A") : own ? arena_gold : tint, false, true);
        }
        Label("" + pts, x+block-36, 128, 56, 43, tint, true);
    }
}

void DrawScoreboard(JSONValue s, float cx, float cy, float w) {
    JSONValue rows = s["fighters"];
    // Keep the last row above the two-line join chat even at 800x450.
    bool duels = LadderSnapshot();
    float step = duels ? min(72.0f, 590.0f / rows.size()) : 72.0f;
    float height = 100 + step * rows.size();
    float x = cx - w/2;
    float y = min(cy - height/2, cy * 1.22f - height);
    // World nametags draw over IMGUI. Leave the watched fighter and
    // their name in the middle, clear of the board and its scores.
    if(duels) {
        x = 28;
        y = min(252.0f, cy * 1.22f - height);
    }
    Panel(vec2(x, y), vec2(w, height), vec4(0.04f, 0.035f, 0.03f, 0.95f));
    Stroke(vec2(x, y), vec2(w, 90), 0.9f);
    Label("Fighters", x+36, y+42, w*0.45f, 52, arena_gold, true, true);
    Label("State", x+w*0.65f, y+42, w*0.12f, 40, arena_paper, true);
    Label("Points", x+w*0.80f, y+42, w*0.14f, 40, arena_paper, true);
    Label("KOs", x+w*0.93f, y+42, w*0.10f, 40, arena_paper, true);
    y += 83;
    for(int side = 0; side <= s["sides"].asInt(); ++side) {
        for(uint i = 0; i < rows.size(); ++i) {
            JSONValue row = rows[i];
            if(row["side"].asInt() != side) continue;
            vec4 tint = side_ink[side];
            bool own = arena_self >= 0 && arena_ids[i] == arena_self;
            bool up = row["up"].asBool();
            Accent(vec2(x+23, y), vec2(w-38, step-5), vec4(tint.x, tint.y, tint.z, own ? 0.21f : 0.07f));
            Accent(vec2(x+15, y), vec2(8, step-5), tint);
            float mid = y + (step-6)/2;
            if(side > 0) Label("" + side, x+56, y+33, 48, 44, tint, true);
            float inset = duels ? 36 : 83;
            Label(row["name"].asString(), x+inset, mid, w*0.46f-inset-5, 37, own ? arena_gold : tint, duels, true);
            Label(own ? "You" : row["bot"].asBool() ? "Bot" : "", x+w*0.52f, mid, w*0.10f, 33, arena_gold, true);
            int place = duels ? row["queue"].asInt() : 0;
            string state = up ? "Up" : "Down";
            if(duels) state = place > 0 ? "Queued " + place : up ? "Fighting" : "Down";
            Label(state, x+w*0.65f, mid, w*0.15f, 37, place > 0 ? arena_gold : up ? arena_paper : HexColor("#FF9277"), duels);
            Label("" + row["points"].asInt(), x+w*0.80f, mid, 100, 44, arena_gold, true);
            Label("" + row["kos"].asInt(), x+w*0.93f, mid, 90, 40, arena_paper);
            y += step;
        }
    }
}

void RebuildArena() {
    ArenaCanvas();
    float cx = screenMetrics.GUISpace.x * 0.5f, cy = screenMetrics.GUISpace.y * 0.5f;
    float width = GetLocalViewCount() > 1 ? min(1480.0f, cx * 1.32f) : min(1120.0f, cx * 1.12f);
    if(arena_ids.length() > 0) RoundStrip(arena_state, cx, width);
    if(arena_tab && arena_ids.length() > 0) {
        float board = LadderSnapshot() ? min(cx * 0.72f, 960.0f) : min(cx * 1.25f, 1056.0f);
        DrawScoreboard(arena_state, cx, cy, board);
    } else if(shown_text != "") {
        Stroke(vec2(cx-width*0.5f, cy-83), vec2(width, 166), 0.92f);
        Label(shown_text, cx, cy, width-90, 95, arena_paper, true);
    }
    int at = arena_ids.find(arena_watch);
    if(arena_watch >= 0 && at >= 0) {
        string name = arena_state["fighters"][at]["name"].asString();
        string prompt = arena_self >= 0 && arena_ids.find(arena_self) < 0 ? "Joining next round    " : "";
        // The Overhaul vitals occupy the left 300 physical pixels at 800x450.
        float x = cx;
        if(LadderSnapshot())
            x = max(cx, min(310.0f / screenMetrics.GUItoScreenXScale + width*0.55f, cx*2 - width*0.55f));
        Stroke(vec2(x-width*0.55f, cy*2-130), vec2(width*1.1f, 100), 0.95f);
        Label(prompt + "Watching " + name + ": attack for next", x, cy*2-82, width, 48, arena_gold, true);
    }
}

int WatchTarget(int me) {
    int self = arena_ids.find(me);
    JSONValue rows = arena_state["fighters"];
    if(me >= 0 && self >= 0 && rows[self]["up"].asBool()) return -1;
    int at = arena_ids.find(arena_watch);
    if(at >= 0 && MovementObjectExists(arena_watch) && rows[at]["up"].asBool() && !GetInputPressed(0, "attack"))
        return arena_watch;
    for(uint i = 0; i < arena_ids.length(); ++i) {
        at = (at + 1) % int(arena_ids.length());
        int id = arena_ids[at];
        if(id >= 0 && id != me && rows[at]["up"].asBool() && MovementObjectExists(id)) return id;
    }
    return -1;
}

void UpdateArenaHUD() {
    HudSpace(true);
    if(arena_size != screenMetrics.GUISpace.x) {
        arena_size = screenMetrics.GUISpace.x;
        arena_dirty = true;
    }
    bool tab = GetInputDown(0, "tab") || GetInputDown(0, "scoreboard");
    int me = ArenaSelf();
    int target = WatchTarget(me);
    if(arena_dirty || tab != arena_tab || target != arena_watch || me != arena_self) {
        arena_tab = tab;
        arena_watch = target;
        arena_self = me;
        RebuildArena();
        arena_dirty = false;
    }
    imGUI.update();
    HudSpace(false);
}

void DrawGUI() {
    HudSpace(true);
    imGUI.render();
    HudSpace(false);
}
