//-----------------------------------------------------------------------------
//           Name: gameplay/hud.as
//    Description: The HUD, drawn by gameplay.as (its look: hud_art.as)
//                 in every level: the player's health panel, a radar
//                 minimap, name and health tags above nearby characters,
//                 and arrows at the screen edge for attackers out of view.
//                 Settings: GUI tab, ohud_* config keys.
//-----------------------------------------------------------------------------

// ---- settings ------------------------------------------------------------------

bool hud_on = true;
bool hud_health = true;
bool hud_map = true;
bool hud_map_rotate = true;
bool hud_map_items = true;
bool hud_tags = true;
bool hud_tag_allies = true;
bool hud_tag_style = false;
bool hud_threats = true;
float hud_map_range = 40.0f;
float hud_map_size = 170.0f;
float hud_tag_range = 14.0f;
float hud_scale = 1.0f;
float hud_opacity = 0.9f;
float hud_settings_next = 0.0f;

bool HudCfgBool(const string &in key, bool fallback) {
    return ConfigHasKey(key) ? GetConfigValueBool(key) : fallback;
}

float HudCfgFloat(const string &in key, float fallback) {
    return ConfigHasKey(key) ? GetConfigValueFloat(key) : fallback;
}

void HudRefreshSettings() {
    hud_settings_next = the_time + 0.5f;
    hud_on = HudCfgBool("ohud_enabled", true);
    hud_health = HudCfgBool("ohud_health", true);
    hud_map = HudCfgBool("ohud_minimap", true);
    hud_map_rotate = HudCfgBool("ohud_map_rotate", true);
    hud_map_items = HudCfgBool("ohud_map_items", true);
    hud_tags = HudCfgBool("ohud_tags", true);
    hud_tag_allies = HudCfgBool("ohud_tag_allies", true);
    hud_tag_style = HudCfgBool("ohud_tag_style", false);
    hud_threats = HudCfgBool("ohud_threats", true);
    hud_map_range = HudCfgFloat("ohud_map_range", 40.0f);
    hud_map_size = HudCfgFloat("ohud_map_size", 170.0f);
    hud_tag_range = HudCfgFloat("ohud_tag_range", 14.0f);
    hud_scale = HudCfgFloat("ohud_scale", 1.0f);
    hud_opacity = HudCfgFloat("ohud_opacity", 0.9f);
    hud_panel_size = HudCfgFloat("ohud_panel_size", 1.0f);
    hud_tag_size = HudCfgFloat("ohud_tag_size", 1.0f);
    hud_text_size = HudCfgFloat("ohud_text_size", 1.0f);
    hud_dmg = HudCfgBool("ohud_dmg", true);
    hud_dmg_all = HudCfgBool("ohud_dmg_all", false);
    hud_feed = HudCfgBool("ohud_feed", true);
    hud_feed_players = HudCfgBool("ohud_feed_players", false);
    hud_bars = HudCfgBool("ofin_bars", true);
    hud_objectives = HudCfgBool("ohud_objectives", true);
}

// ---- finisher letterbox ---------------------------------------------------------------

bool hud_bars = true;

// How far a finisher shot is blended in on the player's camera (aschar.as ofin_weight)
float HudCinematic(MovementObject@ player) {
    if(player is null || !hud_bars || !player.HasVar("ofin_weight")) {
        return 0.0f;
    }

    float w = player.GetFloatVar("ofin_weight");
    return w * w * (3.0f - 2.0f * w);
}

void HudDrawLetterbox(float cine) {
    float bar = hud_h * 0.11f * cine;
    HudRectFilled(vec2(0.0f, 0.0f), vec2(hud_w, bar), 0xFF000000, 0.0f);
    HudRectFilled(vec2(0.0f, hud_h - bar), vec2(hud_w, hud_h), 0xFF000000, 0.0f);
}

// ---- helpers ---------------------------------------------------------------------

// The game's ImGui (1.85) divides by zero on a rounded corner whose radius
// ends up just over 0 (a rect barely bigger than twice its rounding: a health
// bar running out, a small pip; a crash on 2026-10-16). Round only rects big
// enough for it (a NaN corner rounds nothing either)
float HudSafeRounding(const vec2 &in a, const vec2 &in b, float rounding) {
    float side = min(max(b.x - a.x, a.x - b.x), max(b.y - a.y, a.y - b.y));
    return side >= rounding * 2.0f + 4.0f ? rounding : 0.0f;
}

void HudRectFilled(const vec2 &in a, const vec2 &in b, uint col, float rounding = 0.0f) {
    ImDrawList_AddRectFilled(hud_origin + a, hud_origin + b, col, HudSafeRounding(a, b, rounding));
}

void HudRect(const vec2 &in a, const vec2 &in b, uint col, float rounding = 0.0f) {
    ImDrawList_AddRect(hud_origin + a, hud_origin + b, col, HudSafeRounding(a, b, rounding));
}

uint HudCol(const vec3 &in c, float a) {
    uint r = uint(max(0.0f, min(1.0f, c.x)) * 255.0f);
    uint g = uint(max(0.0f, min(1.0f, c.y)) * 255.0f);
    uint b = uint(max(0.0f, min(1.0f, c.z)) * 255.0f);
    uint al = uint(max(0.0f, min(1.0f, a * hud_opacity)) * 255.0f);
    return (al << 24) | (b << 16) | (g << 8) | r;
}

const int kHudAttackState = 2;  // aschar.as _attack_state (character-script constant)

const vec3 kHudGrey = vec3(0.62f, 0.59f, 0.54f);

const array<string> kHudSpecies = {"Rabbit", "Wolf", "Dog", "Rat", "Cat"};
const array<string> kHudStyles = {"Balanced", "Kicker", "Boxer", "Trickster", "Brawler", "Skirmisher"};

// World point to screen pixels. Camera::GetFOV is the horizontal FOV; the
// engine draws with vertical = max(2 atan(tan(h/2) / aspect), h / (4/3))
vec3 hud_cam_pos;
vec3 hud_cam_fwd;
vec3 hud_cam_right;
vec3 hud_cam_up;
float hud_tan_v = 1.0f;
float hud_aspect = 1.0f;
float hud_w = 1.0f;
float hud_h = 1.0f;

// All drawing and projections below use pixels relative to one view.
// The art and text layers translate them to the window at the last step.
uint hud_view = 0;
vec2 hud_origin(0.0f);
float hud_size_height = 1.0f;

void HudSetUpCamera() {
    vec4 viewport = GetLocalViewport(hud_view);
    hud_origin = vec2(viewport.x * GetScreenWidth(), viewport.y * GetScreenHeight());
    hud_w = viewport.z * GetScreenWidth();
    hud_h = viewport.a * GetScreenHeight();
    // Wide stacked views have room for more legible panels than a quarter screen.
    hud_size_height = hud_h * (viewport.z > viewport.a ? 1.45f : viewport.z < 1.0f ? 1.22f : 1.0f);
    hud_aspect = hud_w / max(1.0f, hud_h);
    hud_cam_pos = GetLocalCamera(hud_view).GetPos();
    hud_cam_fwd = normalize(GetLocalCamera(hud_view).GetFacing());
    hud_cam_right = normalize(cross(hud_cam_fwd, GetLocalCamera(hud_view).GetUpVector()));
    hud_cam_up = cross(hud_cam_right, hud_cam_fwd);
    float h_rad = GetLocalCamera(hud_view).GetFOV() * 0.0174533f;
    float v_rad = max(2.0f * atan(tan(h_rad * 0.5f) / hud_aspect), h_rad / (4.0f / 3.0f));
    hud_tan_v = tan(v_rad * 0.5f);
}

bool HudProject(const vec3 &in p, vec2 &out s) {
    vec3 d = p - hud_cam_pos;
    float z = dot(d, hud_cam_fwd);

    if(z < 0.2f) {
        return false;
    }

    float x = dot(d, hud_cam_right) / (z * hud_tan_v * hud_aspect);
    float y = dot(d, hud_cam_up) / (z * hud_tan_v);
    s = vec2((x + 1.0f) * 0.5f * hud_w, (1.0f - y) * 0.5f * hud_h);
    return s.x > -50.0f && s.x < hud_w + 50.0f && s.y > -50.0f && s.y < hud_h + 50.0f;
}

int HudPlayerId() {
    if(GetLocalViewCount() > 1) {
        for(int i = 0, len = GetNumCharacters(); i < len; ++i) {
            MovementObject@ fighter = ReadCharacter(i);
            if(fighter.controlled && !fighter.remote && fighter.controller_id == int(hud_view)) {
                return fighter.GetID();
            }
        }
        return -1;
    }

    if(MPOnline()) {
        // online other players' characters are controlled too
        return mp_me != -1 && MovementObjectExists(mp_me) ? mp_me : -1;
    }

    for(int i = 0, len = GetNumCharacters(); i < len; ++i) {
        if(ReadCharacter(i).controlled) {
            return ReadCharacter(i).GetID();
        }
    }

    return -1;
}

int HudWeaponOf(MovementObject@ char) {
    return char.GetArrayIntVar("weapon_slots", char.GetIntVar("primary_weapon_slot"));
}

// Enemy red, ally green
vec3 HudColorOf(MovementObject@ char, MovementObject@ player) {
    if(char.team_cloth > 0.0f || char.team_glow > 0.0f) {
        return char.team_ink;  // (an arena team's colour, as on its clothes)
    }

    if(player is null) {
        return kHudGrey;
    }

    return player.OnSameTeam(char) ? kArtMoss : kArtRust;
}


// ---- names, damage numbers and the combat log ---------------------------------
// Every frame each character's health is compared with the last frame:
// temp_health drops on every hit (TakeDamage), blood_health drops on cuts
// (and slowly while bleeding); attacked_by_id says who hit it last. A drop
// is a hit by that attacker; a knockout goes to whoever hit it within 5 s.
// Records are dropped the frame a character is gone: the engine reuses
// ids for reinforcements, and a new fighter must not inherit a name.

bool hud_dmg = true;
bool hud_dmg_all = false;
bool hud_feed = true;
bool hud_feed_players = false;  // the feed: only lines with a player in them

class HudChar {
    int id = -1;
    float temp = 1.0f;
    float blood = 1.0f;
    float bleed = 0.0f;       // slow bleeding, summed until it is worth a number
    int ko = 0;
    int hitter = -1;
    float hit_time = -10.0f;
    bool seen = false;
    HudGauge@ gauge = HudGauge();  // (hud_art.as)
    // (looked up now and then, a different moment for each: HudLookAgain)
    float look_next = -1.0f;
    bool ally = false;
    vec3 color;
    uint dot = 0;             // that colour, for the map
    float sight_next = -1.0f;
    bool hidden = false;      // something stands between it and the camera
}

// This frame's characters in the engine's order, read once by HudTrack for all that is drawn of them
// (null: a static one)
array<HudChar@> hud_now;
array<vec3> hud_now_pos;
HudChar@ hud_me;

void HudLookAgain(HudChar@ rec, MovementObject@ char, MovementObject@ player) {
    rec.look_next = the_time + 0.2f + 0.01f * (rec.id % 10);
    rec.ally = player !is null && player.OnSameTeam(char);
    rec.color = HudColorOf(char, player);
    rec.dot = HudCol(rec.color, 1.0f);
}

int hud_next_key = 0;  // (the text layer's labels follow these, not array slots)

class HudNumber {
    int key = hud_next_key++;
    int victim = -1;
    vec3 pos;
    float value = 0.0f;
    string text;
    vec3 color;
    float t0 = 0.0f;
}

// One side of a feed line: "You", a player's nickname, or an icon and species
class HudFeedWho {
    bool none = true;         // (no attacker: it fell, or nobody hit it lately)
    string text;
    int icon = 0;             // 0 none, 1 enemy, 2 teammate
    int species = 0;
    vec3 color;
    bool player = false;
}

const int kGlyphKO = 0;       // fist: knocked out
const int kGlyphKill = 1;     // skull: killed
const int kGlyphBlade = 2;    // blade: killed with a weapon, a cut throat
const int kGlyphFall = 3;     // arrow down: lava, water, a fall
const int kGlyphRevive = 4;   // plus: got up again (a teammate's revive)

class HudFeedLine {
    int key = hud_next_key++;
    HudFeedWho@ a;
    int glyph = 0;
    HudFeedWho@ b;
    float t0 = 0.0f;
    float life = 4.5f;
    bool mine = false;        // you or another player is in it: framed, kept longer
    int count = 1;            // the same line again soon after: "x2"
}

// The most recent hit, occlusion, team colors, and feed belong to the
// viewer. Reuse scratch arrays for this frame but never a sibling's history.
class HudHistory {
    int looked_as = -2;
    float looked_opacity = -1.0f;
    array<HudChar@> chars;
    array<HudNumber@> numbers;
    array<HudFeedLine@> feed_lines;
    float dealt = 0.0f;
    float taken = 0.0f;
    int kos = 0;
}

array<HudHistory> hud_histories;
HudHistory@ hud_history;

void HudSelectView(uint index) {
    hud_view = index;
    @hud_history = hud_histories[index];
}

// (Overgrowth Online: HudTrack asks in the characters' order, and the records are in it too:
// the record after the last one found is usually the one; a search otherwise)
uint hud_cursor = 0;

HudChar@ HudCharFor(MovementObject@ char) {
    int id = char.GetID();

    if(hud_cursor < hud_history.chars.length() && hud_history.chars[hud_cursor].id == id) {
        return hud_history.chars[hud_cursor++];
    }

    for(uint i = 0; i < hud_history.chars.length(); ++i) {
        if(hud_history.chars[i].id == id) {
            hud_cursor = i + 1;
            return hud_history.chars[i];
        }
    }

    HudChar@ rec = HudChar();
    rec.id = id;
    rec.temp = char.GetFloatVar("temp_health");
    rec.blood = char.GetFloatVar("blood_health");
    rec.ko = char.GetIntVar("knocked_out");
    hud_history.chars.insertLast(rec);
    return rec;
}

// Who it is in the feed, seen from our player: "You", a player's nickname, or
// an icon (enemy or teammate) and species for anyone else
HudFeedWho@ HudWho(int id, MovementObject@ player, int player_id) {
    HudFeedWho@ w = HudFeedWho();

    if(id == -1 || !MovementObjectExists(id)) {
        return w;
    }

    w.none = false;
    w.species = HudSpeciesArt(ReadCharacterID(id));
    w.color = HudCharColor(id, player, player_id);

    if(id == player_id) {
        w.text = "You";
        w.player = true;
    } else if(MPIsPlayer(id)) {
        string nick = MPPlayerName(id);
        w.text = nick != "" ? nick : "Player";
        w.player = true;
    } else {
        MovementObject@ char = ReadCharacterID(id);
        int species = char.GetIntVar("species");
        w.text = species >= 0 && species < int(kHudSpecies.length()) ? kHudSpecies[species] : "Fighter";
        w.icon = player !is null && player.OnSameTeam(char) ? 2 : 1;
    }

    return w;
}

vec3 HudCharColor(int id, MovementObject@ player, int player_id) {
    if(id == player_id) {
        return kArtOchre;
    }

    if(id == -1 || !MovementObjectExists(id)) {
        return kHudGrey;
    }

    return HudColorOf(ReadCharacterID(id), player) * 0.7f + vec3(0.3f);
}

void HudAddNumber(MovementObject@ victim, float value, const string &in text, const vec3 &in color) {
    int id = victim.GetID();
    vec3 head = victim.rigged_object().GetAvgIKChainPos("head") + vec3(0.0f, 0.6f, 0.0f);

    // A quick string of hits reads as one number
    for(uint i = 0; i < hud_history.numbers.length(); ++i) {
        HudNumber@ n = hud_history.numbers[i];

        if(n.victim == id && n.text == "" && text == "" && the_time - n.t0 < 0.35f) {
            n.value += value;
            n.pos = head;
            n.t0 = the_time;
            n.color = color;
            return;
        }
    }

    HudNumber@ n = HudNumber();
    n.victim = id;
    n.pos = head;
    n.value = value;
    n.text = text;
    n.color = color;
    n.t0 = the_time;
    hud_history.numbers.insertLast(n);
}

bool HudSameWho(HudFeedWho@ x, HudFeedWho@ y) {
    return x.none == y.none && x.text == y.text && x.icon == y.icon;
}

void HudAddEvent(int attacker, int glyph, int victim, MovementObject@ player, int player_id) {
    HudFeedLine@ line = HudFeedLine();
    @line.a = HudWho(attacker, player, player_id);
    line.glyph = glyph;
    @line.b = HudWho(victim, player, player_id);
    line.mine = line.a.player || line.b.player;
    line.life = line.mine ? 8.0f : 4.5f;
    line.t0 = the_time;

    if(!line.mine && hud_feed_players) {
        return;
    }

    // The same thing again soon after (a big fight): one line, counted
    if(!line.mine) {
        for(uint i = 0; i < hud_history.feed_lines.length(); ++i) {
            HudFeedLine@ l = hud_history.feed_lines[i];

            if(!l.mine && l.glyph == glyph && HudSameWho(l.a, line.a) && HudSameWho(l.b, line.b) && the_time - l.t0 < 3.0f) {
                ++l.count;
                l.t0 = the_time;
                return;
            }
        }
    }

    hud_history.feed_lines.insertLast(line);

    while(hud_history.feed_lines.length() > 5) {
        hud_history.feed_lines.removeAt(0);
    }
}

// How it went down: a hazard, a blade (a weapon, a cut throat), a beating
int HudDownGlyph(MovementObject@ char, int ko, int killer) {
    if(char.GetIntVar("zone_killed") != 0) {
        return kGlyphFall;
    }

    if(ko != _dead) {
        return kGlyphKO;
    }

    bool armed = killer != -1 && MovementObjectExists(killer) && HudWeaponOf(ReadCharacterID(killer)) != -1;
    return armed || char.GetBoolVar("cut_throat") ? kGlyphBlade : kGlyphKill;
}

// A teammate's revive (coop_revive.as, online): "ohl coop_revived #<reviver> #<revived>"
void HudFeedReceive(const string &in message) {
    if(!hud_feed || message.length() < 18 || message.substr(0, 17) != "ohl coop_revived ") {
        return;
    }

    array<string> t = MPTokens(message);

    if(t.length() < 4) {
        return;
    }

    hud_histories.resize(GetLocalViewCount());
    for(uint i = 0; i < hud_histories.length(); ++i) {
        HudSelectView(i);
        int player_id = HudPlayerId();
        MovementObject@ player = null;
        if(player_id != -1 && MovementObjectExists(player_id)) {
            @player = ReadCharacterID(player_id);
        }
        HudAddEvent(MPId(t[2]), kGlyphRevive, MPId(t[3]), player, player_id);
    }
    HudSelectView(0);
}

void HudTrack(MovementObject@ player, int player_id) {
    for(uint i = 0; i < hud_history.chars.length(); ++i) {
        hud_history.chars[i].seen = false;
    }
    hud_cursor = 0;
    @hud_me = null;
    int count = GetNumCharacters();
    hud_now.resize(count);
    hud_now_pos.resize(count);
    bool all = hud_history.looked_as != player_id || hud_history.looked_opacity != hud_opacity;
    hud_history.looked_as = player_id;
    hud_history.looked_opacity = hud_opacity;

    for(int i = 0; i < count; ++i) {
        MovementObject@ char = ReadCharacter(i);

        if(char.static_char) {
            @hud_now[i] = null;
            continue;
        }

        HudChar@ rec = HudCharFor(char);
        rec.seen = true;
        @hud_now[i] = rec;
        hud_now_pos[i] = char.position;

        if(rec.id == player_id) {
            @hud_me = rec;
        }

        if(all || the_time >= rec.look_next || the_time < rec.look_next - 1.0f) {
            HudLookAgain(rec, char, player);
        }

        float temp = char.GetFloatVar("temp_health");
        float blood = char.GetFloatVar("blood_health");
        int ko = char.GetIntVar("knocked_out");
        float hit = max(0.0f, rec.temp - temp);
        float drop = max(0.0f, rec.blood - blood);
        bool bled = false;

        if(drop > 0.015f) {
            hit = max(hit, drop);  // a cut (it can pull temp_health down with it)
        } else {
            rec.bleed += drop;  // bleeding: summed up

            if(rec.bleed > 0.05f) {
                hit += rec.bleed;
                rec.bleed = 0.0f;
                bled = true;
            }
        }

        HudGaugeStep(rec.gauge, temp, char.GetIntVar("ko_shield"));
        rec.temp = temp;
        rec.blood = blood;
        int attacker = char.GetIntVar("attacked_by_id");

        if(hit * 100.0f >= 0.5f) {
            float value = hit * 100.0f;
            rec.hitter = attacker;
            rec.hit_time = the_time;

            if(attacker == player_id && player_id != -1) {
                hud_history.dealt += value;
            }

            if(char.GetID() == player_id) {
                hud_history.taken += value;
            }

            if(hud_dmg && char.GetID() != player_id && (hud_dmg_all || (attacker == player_id && player_id != -1))) {
                HudAddNumber(char, value, "", bled ? kArtRust * 0.85f : (value >= 30.0f ? kArtOchre : kArtBone));
            }
        }

        if(rec.ko == _awake && ko != _awake) {
            // Down: whoever hit it last, if that was recent
            int killer = the_time - rec.hit_time < 5.0f ? rec.hitter : -1;

            if(killer == player_id && player_id != -1) {
                ++hud_history.kos;
            }

            if(hud_feed) {
                HudAddEvent(killer != char.GetID() ? killer : -1, HudDownGlyph(char, ko, killer), char.GetID(), player, player_id);
            }

            if(hud_dmg && char.GetID() != player_id && (hud_dmg_all || killer == player_id)) {
                HudAddNumber(char, 0.0f, ko == _dead ? "KILL" : "KO", kArtRust);
            }
        }

        rec.ko = ko;
    }

    HudForgetGone();
}

// Gone characters: forget them
void HudForgetGone() {
    for(int i = int(hud_history.chars.length()) - 1; i >= 0; --i) {
        if(!hud_history.chars[i].seen) {
            hud_history.chars.removeAt(i);
        }
    }
}

// ---- online: one set of names ------------------------------------------------------
void HudDrawNumbers() {
    for(int i = int(hud_history.numbers.length()) - 1; i >= 0; --i) {
        HudNumber@ n = hud_history.numbers[i];
        float age = the_time - n.t0;

        if(age > 1.3f) {
            hud_history.numbers.removeAt(i);
            continue;
        }

        vec2 s;

        if(!HudProject(n.pos + vec3(0.0f, age * 0.8f, 0.0f), s)) {
            continue;
        }

        string text = n.text != "" ? n.text : "" + int(n.value + 0.5f);
        float a = age < 0.9f ? 1.0f : 1.0f - (age - 0.9f) / 0.4f;
        HudText("num" + n.key, text, kHudFontNumber, s - vec2(0.0f, HudLineHeight(kHudFontNumber) * 0.5f), kHudCentre,
            vec4(n.color, a * hud_opacity));
    }
}

// ---- objectives ---------------------------------------------------------------------
// The campaign's next goal, offline and online alike. Story levels: the level
// hotspot (overgrowth_level.as) holds goal_<n> ("reach <checkpoint>",
// "reach_skippable <checkpoint>", "defeat <ids>", "spawn_defeat [no_delay] <ids>",
// "defeat_optional <ids>") and "progress", the goal now (a guest's follows the
// host's). An optional defeat is passed by doing the next goal, so that one leads
// and the optional enemies get a dimmer mark. Lugaru levels (lugaru_level.as) are
// won when no enemy is awake. A line top left, a mark on the target, an arrow at
// the edge when it is out of view, and the minimap.

bool hud_objectives = true;
int hud_obj_hotspot = -1;   // the level hotspot (object id)
int hud_obj_index = -1;     // ... its ReadHotspot index
bool hud_obj_lugaru = false;
float hud_obj_scan_next = 0.0f;
int hud_obj_progress = -1;  // the goal the checkpoint below is for
int hud_obj_checkpoint = -1;
float hud_obj_point_next = 0.0f;
bool hud_obj_point_found = false;
vec3 hud_obj_found_point;

// This frame's objective
string hud_obj_line = "";
string hud_obj_sub = "";
bool hud_obj_has_point = false;
vec3 hud_obj_point;
array<int> hud_obj_targets;
array<int> hud_obj_optional;

void HudObjScan() {
    hud_obj_hotspot = -1;
    hud_obj_index = -1;
    hud_obj_lugaru = false;
    hud_obj_progress = -1;

    for(int i = 0, len = GetNumHotspots(); i < len; ++i) {
        Hotspot@ h = ReadHotspot(i);
        ScriptParams@ p = ReadObjectFromID(h.GetID()).GetScriptParams();

        if(p.HasParam("goal_0") && h.HasVar("progress")) {
            hud_obj_hotspot = h.GetID();
            hud_obj_index = i;
            hud_obj_lugaru = false;
            return;
        }

        if(p.HasParam("press_attack_to_restart") && p.HasParam("death_message")) {
            hud_obj_hotspot = h.GetID();
            hud_obj_index = i;
            hud_obj_lugaru = true;
        }
    }
}

bool HudObjValid() {
    return hud_obj_hotspot != -1 && ObjectExists(hud_obj_hotspot) && hud_obj_index < GetNumHotspots() &&
        ReadHotspot(hud_obj_index).GetID() == hud_obj_hotspot;
}

// goal_<n>: its type ("" when there is none) and the ids in it
string HudObjGoal(ScriptParams@ p, int n, array<int>@ ids) {
    ids.resize(0);

    if(n < 0 || !p.HasParam("goal_" + n)) {
        return "";
    }

    string s = p.GetString("goal_" + n);
    TokenIterator it;
    it.Init();

    if(!it.FindNextToken(s)) {
        return "";
    }

    string type = it.GetToken(s);

    while(it.FindNextToken(s)) {
        string t = it.GetToken(s);

        if(t != "" && t != "no_delay") {
            ids.insertLast(atoi(t));
        }
    }

    return type;
}

// The ones still standing (and in the level: not spawned yet = disabled)
void HudObjAwake(array<int>@ ids, array<int>@ awake) {
    awake.resize(0);

    for(uint i = 0; i < ids.length(); ++i) {
        int id = ids[i];

        if(ObjectExists(id) && ReadObjectFromID(id).GetType() == _movement_object && ReadObjectFromID(id).GetEnabled() &&
                ReadCharacterID(id).GetIntVar("knocked_out") == _awake) {
            awake.insertLast(id);
        }
    }
}

// The checkpoint hotspot "reach <checkpoint>" means (fall-death ones aside),
// the nearest if there are several
bool HudObjCheckpoint(int checkpoint, const vec3 &in from, vec3 &out pos) {
    bool found = false;
    float best = 1e9f;

    for(int i = 0, len = GetNumHotspots(); i < len; ++i) {
        Object@ obj = ReadObjectFromID(ReadHotspot(i).GetID());
        ScriptParams@ p = obj.GetScriptParams();

        if(!p.HasParam("checkpoint_id") || p.GetInt("checkpoint_id") != checkpoint || p.HasParam("fall_death") ||
                (p.HasParam("level_hotspot_id") && p.GetInt("level_hotspot_id") != hud_obj_hotspot)) {
            continue;
        }

        float d = distance(obj.GetTranslation(), from);

        if(d < best) {
            best = d;
            pos = obj.GetTranslation();
            found = true;
        }
    }

    return found;
}

string HudObjCount(int n, const string &in one, const string &in many) {
    return n == 1 ? one : many;
}

void HudObjUpdate(MovementObject@ player, int player_id) {
    hud_obj_line = "";
    hud_obj_sub = "";
    hud_obj_has_point = false;
    hud_obj_targets.resize(0);
    hud_obj_optional.resize(0);

    if(the_time >= hud_obj_scan_next) {
        hud_obj_scan_next = the_time + 2.0f;

        if(!HudObjValid()) {
            HudObjScan();
        }
    }

    if(!HudObjValid()) {
        return;
    }

    vec3 from = player !is null ? player.position : hud_cam_pos;

    if(hud_obj_lugaru) {
        if(player is null) {
            return;
        }

        for(int i = 0, len = GetNumCharacters(); i < len; ++i) {
            MovementObject@ char = ReadCharacter(i);

            if(char.GetID() != player_id && !char.static_char && !player.OnSameTeam(char) &&
                    char.GetIntVar("knocked_out") == _awake && ReadObjectFromID(char.GetID()).GetEnabled()) {
                hud_obj_targets.insertLast(char.GetID());
            }
        }

        if(hud_obj_targets.length() > 0) {
            hud_obj_line = HudObjCount(hud_obj_targets.length(), "Defeat the last enemy", "Defeat every enemy");
            hud_obj_sub = hud_obj_targets.length() + " left";
        }

        return;
    }

    int progress = ReadHotspot(hud_obj_index).GetIntVar("progress");
    ScriptParams@ p = ReadObjectFromID(hud_obj_hotspot).GetScriptParams();
    array<int> ids;
    int n = progress;
    string type = HudObjGoal(p, n, ids);

    // Optional fights (passed by doing a later goal): their enemies marked,
    // the first goal after them leads
    for(int k = 0; k < 8 && type == "defeat_optional"; ++k) {
        array<int> awake;
        HudObjAwake(ids, awake);

        for(uint i = 0; i < awake.length(); ++i) {
            hud_obj_optional.insertLast(awake[i]);
        }

        ++n;
        type = HudObjGoal(p, n, ids);
    }

    if((type == "reach" || type == "reach_skippable") && ids.length() > 0) {
        // (a look through every hotspot: when the goal changes, and each second for the nearest)
        if(n != hud_obj_progress || hud_obj_checkpoint != ids[0] || the_time >= hud_obj_point_next) {
            hud_obj_progress = n;
            hud_obj_checkpoint = ids[0];
            hud_obj_point_next = the_time + 1.0f;
            hud_obj_point_found = HudObjCheckpoint(ids[0], from, hud_obj_found_point);
        }

        hud_obj_has_point = hud_obj_point_found;
        hud_obj_point = hud_obj_found_point;

        if(hud_obj_has_point) {
            hud_obj_line = "Go to the marker";
            hud_obj_sub = int(distance(from, hud_obj_point) + 0.5f) + " m";
        }
    } else if(type == "defeat" || type == "spawn_defeat" || type == "defeat_optional") {
        HudObjAwake(ids, hud_obj_targets);

        if(hud_obj_targets.length() > 0) {
            hud_obj_line = HudObjCount(hud_obj_targets.length(), "Defeat the enemy", "Defeat the enemies");
            hud_obj_sub = hud_obj_targets.length() + " left";
        }
    }

    if(hud_obj_line == "" && hud_obj_optional.length() > 0) {
        hud_obj_line = HudObjCount(hud_obj_optional.length(), "Defeat the enemy", "Defeat the enemies");
        hud_obj_sub = hud_obj_optional.length() + " left (optional)";
    }
}

// A small gold label (a distance) centred on c
void HudObjText(const string &in key, const vec2 &in c, const string &in text, const vec3 &in color, float a) {
    HudText(key, text, kHudFontSmall, c - vec2(0.0f, HudLineHeight(kHudFontSmall) * 0.5f), kHudCentre, vec4(color, a));
}

bool HudObjOnScreen(const vec3 &in p, vec2 &out s) {
    return HudProject(p, s) && s.x > 0.0f && s.x < hud_w && s.y > 0.0f && s.y < hud_h;
}

vec3 HudObjHead(int id) {
    return ReadCharacterID(id).rigged_object().GetAvgIKChainPos("head") + vec3(0.0f, 0.95f, 0.0f);
}

string hud_obj_logged = "";

void HudDrawObjectives(MovementObject@ player) {
    string now = hud_obj_line == "" ? "" : hud_obj_line + (hud_obj_has_point ? " (marker)" : "") +
        (hud_obj_targets.length() > 0 ? " " + hud_obj_targets.length() + " to defeat" : "") +
        (hud_obj_optional.length() > 0 ? ", " + hud_obj_optional.length() + " optional" : "");

    if(now != hud_obj_logged) {
        hud_obj_logged = now;
        Log(info, "[Gameplay] objective: " + (now == "" ? "none" : now));
    }

    if(hud_obj_line == "") {
        return;
    }

    vec3 from = player !is null ? player.position : hud_cam_pos;
    float u = HudU();
    float bob = sin(the_time * 3.0f) * 3.0f * u;

    // The line, top left, on a stroke of ink: its mark, "Objective", the goal under it, its count in ochre
    float head_h = HudLineHeight(kHudFontHead);
    float lh = HudLineHeight(kHudFontText);
    vec2 at(72.0f * u, 24.0f * u);
    vec2 head_size = HudText("obj_head", "Objective", kHudFontHead, at, kHudLeft, vec4(kArtOchre, 0.95f * hud_opacity));
    vec2 line_size = HudText("obj_line", hud_obj_line, kHudFontText, at + vec2(0.0f, head_h), kHudLeft,
        vec4(kArtBone, hud_opacity));
    vec2 sub_size = HudText("obj_sub", hud_obj_sub, kHudFontText, at + vec2(line_size.x + lh * 0.6f, head_h), kHudLeft,
        vec4(kArtOchre, 0.95f * hud_opacity));
    float w = max(head_size.x, line_size.x + (hud_obj_sub == "" ? 0.0f : lh * 0.6f + sub_size.x));
    if(head_size.x > 0.0f && line_size.x > 0.0f) {
        HudBrush("obj", vec2(8.0f * u, at.y - lh * 0.4f), at + vec2(w + lh * 1.8f, head_h + lh * 1.4f),
            vec4(kArtInk, 0.72f * hud_opacity));
        HudPic(kArtGoal, vec2(46.0f * u, at.y + (head_h + lh) * 0.5f), 38.0f * u, HudCol(kArtOchre, 1.0f));
    }

    // The checkpoint
    if(hud_obj_has_point) {
        vec2 s;
        string dist = int(distance(from, hud_obj_point) + 0.5f) + " m";

        if(HudObjOnScreen(hud_obj_point, s)) {
            HudObjDiamond(s + vec2(0.0f, bob), 14.0f * u, 0.95f);
            HudObjText("obj_dist", s + vec2(0.0f, 18.0f * u + HudLineHeight(kHudFontSmall) * 0.5f + bob), dist,
                kArtOchre, 0.9f);
        } else {
            HudObjEdgeArrow("obj_dist", hud_obj_point, dist);
        }
    }

    // The enemies: a pointer on each in view, the nearest's arrow if none is
    int nearest = -1;
    float nearest_d = 1e9f;
    bool any_seen = false;

    for(uint i = 0; i < hud_obj_targets.length(); ++i) {
        vec3 p = HudObjHead(hud_obj_targets[i]);
        vec2 s;
        float d = distance(from, p);

        if(d < nearest_d) {
            nearest_d = d;
            nearest = hud_obj_targets[i];
        }

        if(HudObjOnScreen(p, s)) {
            HudObjPointer(s + vec2(0.0f, bob), 8.0f * u, 0.95f);
            any_seen = true;
        }
    }

    if(nearest != -1 && !any_seen) {
        HudObjEdgeArrow("obj_enemy", HudObjHead(nearest), int(nearest_d + 0.5f) + " m");
    }

    for(uint i = 0; i < hud_obj_optional.length(); ++i) {
        vec2 s;

        if(HudObjOnScreen(HudObjHead(hud_obj_optional[i]), s)) {
            HudObjPointer(s + vec2(0.0f, bob), 6.0f * u, 0.45f);
        }
    }
}

// ---- entry point (DrawGUI) ------------------------------------------------------------

void HudDraw() {
    if(the_time >= hud_settings_next) {
        HudRefreshSettings();
    }

    if(EditorModeActive() || level.DialogueCameraControl() || menu_open || pause_open) {  // (it would be over the menu)
        HudLayerHide();
        return;
    }

    HudArtLoad();
    hud_dt = max(0.0f, min(0.1f, the_time - hud_drawn_at));
    hud_drawn_at = the_time;
    hud_histories.resize(GetLocalViewCount());
    HudLayerBegin();
    for(uint i = 0; i < hud_histories.length(); ++i) {
        HudSelectView(i);
        HudDrawView();
    }
    HudSelectView(0);
    HudLayerEnd();
}

void HudDrawView() {
    HudSetUpCamera();
    int player_id = HudPlayerId();
    MovementObject@ player = null;

    if(player_id != -1) {
        @player = ReadCharacterID(player_id);
    }
    float cine = HudCinematic(player);
    bool shown = hud_on && cine < 0.02f;  // a finisher shot hides the HUD

    bool note = ui_time < camera_note_until && cine <= 0.0f;

    if(!hud_on && cine <= 0.0f && !note) {
        return;
    }

    ImGui_SetNextWindowPos(hud_origin, ImGuiSetCond_Always);
    ImGui_SetNextWindowSize(vec2(hud_w, hud_h), ImGuiSetCond_Always);
    ImGui_PushStyleColor(ImGuiCol_WindowBg, vec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui_Begin("gameplay_hud" + hud_view, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus);

    if(hud_on) {
        HudTrack(player, player_id);
    }

    if(hud_on && hud_objectives) {
        HudObjUpdate(player, player_id);
    } else {
        hud_obj_line = "";
    }

    if(shown && hud_objectives) {
        HudDrawObjectives(player);
    }

    if(shown && hud_tags) {
        HudDrawTags(player, player_id);
        Online_NamesByHud();  // (the other players' names are in the tags)
    }

    if(hud_on && hud_dmg) {
        HudDrawNumbers();
    }

    if(shown && hud_feed) {
        HudDrawFeed();
    }

    if(shown) {
        CheatHudLine();
    }

    if(shown && hud_threats) {
        HudDrawThreats(player, player_id);
    }

    if(shown && hud_map) {
        HudDrawMinimap(player, player_id);
    }

    if(shown && hud_health && player !is null && player.GetIntVar("knocked_out") == _awake) {
        if(hud_me is null) {  // (a static one)
            hud_cursor = 0;
            @hud_me = HudCharFor(player);
        }
        HudDrawPlayer(player, hud_me.gauge);
    }

    if(cine > 0.0f) {
        HudDrawLetterbox(cine);
    }

    if(note) {  // (the camera key)
        HudText("camera", camera_note, kHudFontNumber, vec2(hud_w * 0.5f, hud_h * 0.8f), kHudCentre, vec4(1.0f, 1.0f, 1.0f, min(1.0f, (camera_note_until - ui_time) * 3.0f)));
    }

    ImGui_End();
    ImGui_PopStyleColor();
}
