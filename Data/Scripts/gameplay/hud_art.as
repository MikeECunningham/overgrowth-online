// Copyright (c) 2026 crxhvrd. All rights reserved except as licensed.
// SPDX-License-Identifier: LicenseRef-PolyForm-Strict-1.0.0
// Not open source. PolyForm Strict 1.0.0 with additional permissions: see LICENSES/README.md
// Do not copy, port or rewrite this file, in any programming language, for another project without permission.
//
// How the HUD looks: in the menus' ink (ink_menu.as), with pictures of its own
// (Data/Textures/OvergrowthOnline/ui/hud_*.png, Tools/make_hud_textures.py). hud.as decides what is
// shown. Sizes are in units of a 1080 high screen, times the player's sizes (Settings, HUD): HudU().
// Text and strokes (hud_layer.as) are always under the shapes drawn here.

// ---- pictures --------------------------------------------------------------------

// (the species first, in their order; the feed's glyphs in theirs, hud.as kGlyph*)
const array<string> kArtNames = {"rabbit", "wolf", "dog", "rat", "cat", "fist", "skull", "blade", "fall", "heart",
    "shield", "shield_gone", "drop", "guard", "threat", "goal", "target", "you", "bar", "disc", "ring"};
const int kArtGlyphs = 5;
const int kArtBlade = 7;
const int kArtShield = 10;
const int kArtShieldGone = 11;
const int kArtDrop = 12;
const int kArtGuard = 13;
const int kArtThreat = 14;
const int kArtGoal = 15;
const int kArtTarget = 16;
const int kArtYou = 17;
const int kArtBar = 18;
const int kArtDisc = 19;
const int kArtRing = 20;

array<TextureAssetRef> hud_art;

void HudArtLoad() {
    if(hud_art.length() != 0) return;
    for(uint i = 0; i < kArtNames.length(); ++i) {
        // (with its smaller copies: most are shown at a fifth of their size)
        hud_art.insertLast(LoadTexture("Data/Textures/OvergrowthOnline/ui/hud_" + kArtNames[i] + ".png",
            TextureLoadFlags_NoConvert | TextureLoadFlags_NoReduce));
    }
}

const vec3 kArtBone(0.914f, 0.882f, 0.824f);
const vec3 kArtInk(0.055f, 0.047f, 0.039f);
const vec3 kArtSteel(0.62f, 0.75f, 0.85f);
const vec3 kArtMoss(0.55f, 0.67f, 0.30f);
const vec3 kArtOchre(0.89f, 0.706f, 0.353f);
const vec3 kArtRust(0.79f, 0.27f, 0.17f);
const vec3 kArtBlood(0.62f, 0.09f, 0.07f);

float hud_part = 1.0f;   // the size of the part being drawn (the health panel's, the tags'...)
float hud_panel_size = 1.0f;
float hud_tag_size = 1.0f;
float hud_dt = 0.0f;
float hud_drawn_at = 0.0f;

float HudU() {
    return hud_scale * hud_part * hud_size_height / 1080.0f;
}

vec3 HudMix(const vec3 &in a, const vec3 &in b, float t) {
    t = max(0.0f, min(1.0f, t));
    return a * (1.0f - t) + b * t;
}

// c: its middle; up: where its top points
void HudPic(int art, const vec2 &in c, float size, uint color, const vec2 &in up = vec2(0.0f, -1.0f)) {
    vec2 v = up * (size * 0.5f);
    vec2 h(-v.y, v.x);
    ImDrawList_AddImageQuad(hud_art[art], hud_origin + c + v - h, hud_origin + c + v + h, hud_origin + c - v + h, hud_origin + c - v - h,
        vec2(0.0f, 0.0f), vec2(1.0f, 0.0f), vec2(1.0f, 1.0f), vec2(0.0f, 1.0f), color);
}

// Over the world: with a shadow
void HudPicLit(int art, const vec2 &in c, float size, const vec3 &in color, float a, const vec2 &in up = vec2(0.0f, -1.0f)) {
    float o = max(1.0f, size * 0.05f);
    HudPic(art, c + vec2(o, o), size, HudCol(kArtInk, a * 0.75f), up);
    HudPic(art, c, size, HudCol(color, a), up);
}

int HudSpeciesArt(MovementObject@ char) {
    return max(0, min(4, char.GetIntVar("species")));
}

// ---- bars ------------------------------------------------------------------------

// What a bar remembers of its character: the health just lost stays a moment, pale, then runs out
class HudGauge {
    float last = -1.0f;
    float trail = -1.0f;
    float hold = 0.0f;
    float hurt = -10.0f;       // when it was hit last
    int shields = -1;
    float broke = -10.0f;      // when a shield broke last
}

void HudGaugeStep(HudGauge@ g, float value, int shields) {
    if(g.last < 0.0f) {
        g.trail = value;
        g.shields = shields;
    } else if(value < g.last - 0.002f) {
        g.hurt = the_time;
        g.hold = the_time + 0.4f;
    }
    g.last = value;

    if(value >= g.trail) {
        g.trail = value;
    } else if(the_time >= g.hold) {
        g.trail = max(value, g.trail - hud_dt * 0.8f);
    }

    if(shields < g.shields) g.broke = the_time;
    g.shields = shields;
}

vec3 HudHealthColor(float h) {
    return h > 0.45f ? HudMix(kArtOchre, kArtMoss, (h - 0.45f) / 0.2f) : HudMix(kArtRust, kArtOchre, (h - 0.2f) / 0.2f);
}

// A part of a leaning bar, from one share of its width to another
void HudSlab(const vec2 &in at, float w, float h, float lean, float from, float to, uint color, bool rough) {
    if(w * (to - from) < 0.75f) return;
    vec2 a = at + vec2(w * from + lean, 0.0f), b = at + vec2(w * to + lean, 0.0f);
    vec2 c = at + vec2(w * to, h), d = at + vec2(w * from, h);
    if(rough) {
        ImDrawList_AddImageQuad(hud_art[kArtBar], hud_origin + a, hud_origin + b, hud_origin + c, hud_origin + d, vec2(from, 0.0f), vec2(to, 0.0f), vec2(to, 1.0f), vec2(from, 1.0f), color);
    } else {
        ImDrawList_AddQuadFilled(hud_origin + a, hud_origin + b, hud_origin + c, hud_origin + d, color);
    }
}

// Health: what is left, what was just lost (pale), what won't heal back (dark, hatched)
void HudHealthBar(const vec2 &in at, float w, float h, float lean, float value, float cap, HudGauge@ g, float a, bool big) {
    value = max(0.0f, min(1.0f, value));
    cap = max(value, min(1.0f, cap));
    float rim = big ? h * 0.2f : max(1.0f, h * 0.22f);
    HudSlab(at - vec2(rim, rim), w + rim * 2.0f, h + rim * 2.0f, lean, 0.0f, 1.0f, HudCol(kArtInk, 0.85f * a), false);
    HudSlab(at, w, h, lean, 0.0f, cap, HudCol(kArtBone, 0.10f * a), big);

    if(cap < 0.995f) {
        HudSlab(at, w, h, lean, cap, 1.0f, HudCol(vec3(0.30f, 0.08f, 0.05f), 0.85f * a), big);
        if(big) {
            for(float x = w * cap + h * 0.5f; x < w; x += h * 0.5f) {
                ImDrawList_AddLine(hud_origin + at + vec2(x + lean, 0.0f), hud_origin + at + vec2(x - h * 0.35f, h), HudCol(kArtInk, 0.65f * a), max(1.0f, h * 0.09f));
            }
        }
    }

    if(g !is null) HudSlab(at, w, h, lean, value, max(value, g.trail), HudCol(kArtBone, 0.9f * a), big);
    vec3 color = HudHealthColor(value);
    if(g !is null) color = HudMix(kArtBone, color, (the_time - g.hurt) / 0.18f);  // (a blink at each hit)
    HudSlab(at, w, h, lean, 0.0f, value, HudCol(color, a), big);

    if(big) {
        for(int q = 1; q < 4; ++q) {
            float x = w * 0.25f * q;
            ImDrawList_AddLine(hud_origin + at + vec2(x + lean, 0.0f), hud_origin + at + vec2(x, h), HudCol(kArtInk, 0.6f * a), max(1.0f, h * 0.09f));
        }
    }
}

// The knockout shield: a shield a point (aschar.as ko_shield); while one is left there is no
// knockout. The lost ones cracked; the one just lost flies apart. at: the first one's left, the middle
void HudShields(const vec2 &in at, float size, float gap, int left, int most, HudGauge@ g, float a) {
    left = max(0, min(most, left));
    for(int k = 0; k < most; ++k) {
        vec2 c = at + vec2(size * 0.5f + k * (size + gap), 0.0f);
        if(k < left) {
            HudPicLit(kArtShield, c, size, kArtSteel, a);
        } else {
            HudPicLit(kArtShieldGone, c, size, kArtSteel * 0.85f, a * 0.6f);
        }
        float t = g is null ? 1.0f : (the_time - g.broke) / 0.4f;
        if(k == left && t < 1.0f) HudPic(kArtShield, c, size * (1.0f + t), HudCol(kArtBone, a * (1.0f - t)));
    }
}

// ---- the player's panel ----------------------------------------------------------

const float kPanelEdge = 24.0f;   // from the screen's edges
const float kPanelBar = 300.0f;

// How far up the panel reaches, in screen pixels (what stands above it: the tally, the cheats)
float HudPanelTop() {
    return hud_h - (kPanelEdge + 104.0f) * hud_scale * hud_panel_size * hud_size_height / 1080.0f;
}

void HudDrawPlayer(MovementObject@ player, HudGauge@ g) {
    hud_part = hud_panel_size;
    float u = HudU();
    float temp = player.GetFloatVar("temp_health");
    float blood = player.GetFloatVar("blood_health");
    float guard = max(0.0f, min(1.0f, player.GetFloatVar("block_health")));
    int most = player.GetIntVar("max_ko_shield");
    float low = temp < 0.3f ? 0.5f + 0.5f * sin(the_time * 6.0f) : 0.0f;
    float hurt = max(0.0f, 1.0f - (the_time - g.hurt) / 0.35f);

    // The head, in a ring: the team's colour in the arena
    float d = 84.0f * u;
    vec2 head(kPanelEdge * u + d * 0.5f, hud_h - kPanelEdge * u - d * 0.5f);
    vec2 bar(head.x + d * 0.5f + 12.0f * u, head.y - 13.0f * u);
    float w = kPanelBar * u, h = 19.0f * u, lean = 7.0f * u;
    HudBrush("panel", vec2(head.x - d * 0.35f, head.y - 50.0f * u), vec2(bar.x + w + 62.0f * u, head.y + 52.0f * u),
        vec4(kArtInk, 0.72f * hud_opacity));

    bool team = player.team_cloth > 0.0f || player.team_glow > 0.0f;
    vec3 ring = HudMix(team ? player.team_ink : kArtBone, kArtRust, max(hurt, low));
    HudPic(kArtDisc, head, d, HudCol(kArtInk, 0.95f));
    HudPic(kArtRing, head, d * 1.04f, HudCol(ring, 0.95f));
    HudPic(HudSpeciesArt(player), head + vec2(0.0f, -1.0f * u), d * (0.62f + 0.05f * hurt), HudCol(HudMix(kArtBone, kArtRust, max(hurt, low * 0.7f)), 1.0f));

    HudHealthBar(bar, w, h, lean, temp, player.GetFloatVar("permanent_health"), g, 1.0f, true);

    // The guard, a thin line under it: only while it is worn down
    if(guard < 0.985f) {
        vec2 at = bar + vec2(-3.0f * u, h + 7.0f * u);
        HudSlab(at - vec2(u, u), w * 0.6f + 2.0f * u, 6.0f * u, 2.2f * u, 0.0f, 1.0f, HudCol(kArtInk, 0.85f), false);
        HudSlab(at, w * 0.6f, 4.0f * u, 1.5f * u, 0.0f, guard, HudCol(guard > 0.25f ? kArtSteel : kArtRust, 0.95f), false);
        HudPic(kArtGuard, at + vec2(w * 0.6f + 13.0f * u, 2.0f * u), 15.0f * u, HudCol(guard > 0.25f ? kArtSteel : kArtRust, 0.95f));
    }

    // Under it: the shields; bleeding, how much blood is left
    float y = bar.y + h + 28.0f * u, x = bar.x - 4.0f * u;
    if(most > 0) {
        float gap = 3.0f * u;
        float size = min(25.0f * u, (w * 0.72f - gap * (most - 1)) / most);
        HudShields(vec2(x, y), size, gap, player.GetIntVar("ko_shield"), most, g, 1.0f);
        x += most * (size + gap) + 9.0f * u;
    }
    if(blood < 0.99f) {
        float beat = 1.0f + 0.12f * sin(the_time * 5.0f);
        HudPicLit(kArtDrop, vec2(x + 9.0f * u, y), 19.0f * u * beat, HudMix(kArtRust, kArtBlood, 0.3f), 1.0f);
        vec2 at(x + 22.0f * u, y - 3.5f * u);
        HudSlab(at - vec2(1.5f * u, 1.5f * u), 63.0f * u, 10.0f * u, 3.0f * u, 0.0f, 1.0f, HudCol(kArtInk, 0.85f), false);
        HudSlab(at, 60.0f * u, 7.0f * u, 2.5f * u, 0.0f, max(0.0f, blood), HudCol(kArtRust, 1.0f), false);
    }

    // Over it: what is in the hand
    int weapon = HudWeaponOf(player);
    if(weapon != -1 && ObjectExists(weapon)) {
        string label = ReadItemID(weapon).GetLabel();
        float lh = HudLineHeight(kHudFontSmall);
        vec2 at = bar + vec2(lean, -lh - 6.0f * u);
        HudPic(kArtBlade, at + vec2(7.0f * u, lh * 0.52f), 18.0f * u, HudCol(kArtOchre, 1.0f));
        label = label == "" ? "Weapon" : ToUpper(label.substr(0, 1)) + label.substr(1);
        HudText("panel_line", label, kHudFontSmall, at + vec2(22.0f * u, 0.0f), kHudLeft, vec4(kArtBone, 0.95f * hud_opacity));
    }

    // This level's tally, on top
    if(hud_history.dealt > 0.0f || hud_history.taken > 0.0f || hud_history.kos > 0) {
        string tally = "Dealt " + int(hud_history.dealt + 0.5f) + "    Taken " + int(hud_history.taken + 0.5f) + "    KOs " + hud_history.kos;
        float lh = HudLineHeight(kHudFontSmall);
        vec2 at((kPanelEdge + 6.0f) * u, HudPanelTop() - lh - 4.0f * u);
        vec2 size = HudText("tally", tally, kHudFontSmall, at, kHudLeft, vec4(kArtBone * 0.92f, 0.95f * hud_opacity));
        if(size.x > 0.0f) {
            HudBrush("tally", at - vec2(lh * 0.8f, lh * 0.15f), at + vec2(size.x + lh, lh * 1.15f), vec4(kArtInk, 0.55f * hud_opacity));
        }
    }
    hud_part = 1.0f;
}

// ---- above characters --------------------------------------------------------------

const float kNameFar = 15.0f;   // a player's name is seen from here

void HudDrawTags(MovementObject@ player, int player_id) {
    hud_part = hud_tag_size;
    float u = HudU();
    vec3 from = player !is null ? player.position : hud_cam_pos;
    float farthest = max(kNameFar, hud_tag_range);

    for(int i = 0, len = int(hud_now.length()); i < len; ++i) {
        HudChar@ rec = hud_now[i];
        if(rec is null || rec.id == player_id) continue;
        float dist = distance(hud_now_pos[i], from);
        if(dist > farthest) continue;
        int id = rec.id;
        bool named = MPIsPlayer(id);
        bool ally = rec.ally;
        if(ally && !named && !hud_tag_allies) continue;

        float far = named ? farthest : hud_tag_range;
        MovementObject@ char = ReadCharacter(i);
        if(dist > far || (named && !char.visible)) continue;

        vec3 head = char.rigged_object().GetAvgIKChainPos("head") + vec3(0.0f, 0.45f, 0.0f);
        vec2 s;
        if(!HudProject(head, s)) continue;
        if(the_time >= rec.sight_next || the_time < rec.sight_next - 1.0f) {
            rec.sight_next = the_time + 0.06f + 0.004f * (id % 10);
            rec.hidden = distance(col.GetRayCollision(hud_cam_pos, head), head) > 0.6f;  // behind something
        }
        bool hidden = rec.hidden;
        if(hidden && !named) continue;

        bool awake = rec.ko == _awake;
        float a = min(1.0f, (far - dist) / (far * 0.3f)) * (awake ? 1.0f : 0.5f) * (hidden ? 0.6f : 1.0f);
        vec3 color = rec.color;
        bool barred = awake && !hidden;
        float w = 78.0f * u, h = 7.0f * u;
        vec2 bar(s.x - w * 0.5f + 8.0f * u, s.y - 4.0f * u);

        // Its head, and beside it the health: over the shields it has
        float face = 25.0f * u;
        HudPicLit(HudSpeciesArt(char), barred ? vec2(bar.x - 15.0f * u, bar.y + 4.0f * u) : s, face, HudMix(color, kArtBone, 0.25f), a);
        if(barred) {
            HudHealthBar(bar, w, h, 2.5f * u, rec.temp, char.GetFloatVar("permanent_health"), rec.gauge, a, false);
            int most = char.GetIntVar("max_ko_shield");
            if(most > 0) {
                float gap = 1.5f * u, size = min(16.0f * u, (w - gap * (most - 1)) / most);
                HudShields(bar + vec2(-1.0f * u, h + 11.0f * u), size, gap, rec.gauge.shields, most, rec.gauge, a);
            }
        }

        string over = named ? MPPlayerName(id) : "";
        int style = !named && hud_tag_style && char.HasVar("aio_style") ? char.GetIntVar("aio_style") : -1;
        if(style >= 0 && style < int(kHudStyles.length())) over = kHudStyles[style];
        if(over != "") {
            int font = named ? kHudFontText : kHudFontSmall;
            float up = HudLineHeight(font) + (barred ? 3.0f : 16.0f) * u;
            HudText("tag" + id, over, font, vec2(s.x, bar.y - up), kHudCentre, vec4(HudMix(color, kArtBone, named && ally ? 0.8f : 0.55f), a * hud_opacity));
        }
    }
    hud_part = 1.0f;
}

// ---- attackers out of view ---------------------------------------------------------

void HudDrawThreats(MovementObject@ player, int player_id) {
    if(player is null) return;
    float u = HudU();

    vec3 from = player.position;

    for(int i = 0, len = int(hud_now.length()); i < len; ++i) {
        HudChar@ rec = hud_now[i];
        if(rec is null || rec.ally || rec.id == player_id || rec.ko != _awake) continue;

        vec3 d = hud_now_pos[i] - from;
        float dist = length(d);
        if(dist > 10.0f) continue;
        MovementObject@ char = ReadCharacter(i);
        bool attacking = char.GetIntVar("state") == kHudAttackState && char.GetIntVar("target_id") == player_id;
        bool coming = dist < 7.0f && dot(char.velocity, normalize(d) * -1.0f) > 3.0f;
        vec2 s;
        if((!attacking && !coming) || HudObjOnScreen(char.position, s)) continue;

        vec2 way = HudWayTo(char.position);
        if(way.x == 0.0f && way.y == 0.0f) continue;
        vec2 at = vec2(hud_w, hud_h) * 0.5f + way * min(hud_w, hud_h) * 0.42f;
        HudPicLit(kArtThreat, at, (attacking ? 50.0f + 5.0f * sin(the_time * 12.0f) : 36.0f) * u, kArtRust, attacking ? 1.0f : 0.65f, way);
    }
}

// Seen from above, where something is from the camera: up is ahead
vec2 HudWayTo(const vec3 &in point) {
    vec3 rel = point - hud_cam_pos;
    vec2 way(dot(rel, hud_cam_right), -dot(rel, hud_cam_fwd));
    return length(way) < 0.01f ? vec2(0.0f) : normalize(way);
}

// ---- the objective's marks -----------------------------------------------------------

void HudObjDiamond(const vec2 &in c, float r, float a) {
    HudPicLit(kArtGoal, c, r * 2.4f, kArtOchre, a);
}

void HudObjPointer(const vec2 &in c, float r, float a) {
    HudPicLit(kArtTarget, c, r * 2.6f, kArtOchre, a);
}

// Off screen: at the edge of a circle round the middle, towards it
void HudObjEdgeArrow(const string &in key, const vec3 &in target, const string &in label) {
    vec2 way = HudWayTo(target);
    if(way.x == 0.0f && way.y == 0.0f) return;
    float u = HudU();
    vec2 tip = vec2(hud_w, hud_h) * 0.5f + way * min(hud_w, hud_h) * 0.45f;
    HudPicLit(kArtThreat, tip, 34.0f * u, kArtOchre, 0.95f, way);
    if(label != "") HudObjText(key, tip - way * (20.0f * u + HudLineHeight(kHudFontSmall)), label, kArtOchre, 0.95f);
}

// ---- the map -------------------------------------------------------------------------

float HudMapRadius() {
    return hud_map_size * 0.45f * HudU();
}

void HudDrawMinimap(MovementObject@ player, int player_id) {
    float u = HudU(), r = HudMapRadius();
    // The shared round strip straddles the top corners of the two left views.
    float edge = r + 22.0f * u;
    vec2 c(hud_w - edge, hud_histories.length() > 2 ? hud_h - edge : edge);
    vec3 origin = player !is null ? player.position : hud_cam_pos;
    vec3 fwd = hud_map_rotate ? GetLocalCamera(hud_view).GetFlatFacing() : vec3(0.0f, 0.0f, -1.0f);
    fwd = length_squared(fwd) < 0.01f ? vec3(0.0f, 0.0f, -1.0f) : normalize(fwd);
    vec3 right(-fwd.z, 0.0f, fwd.x);
    float reach = r * 0.90f, scale = reach / hud_map_range;
    float dot_size = max(0.8f, min(1.5f, r / (75.0f * u))) * u;

    HudPic(kArtDisc, c, r * 2.0f, HudCol(kArtInk, 0.66f));
    ImDrawList_AddCircle(hud_origin + c, reach * 0.5f, HudCol(kArtBone, 0.13f), 40, max(1.0f, u));
    HudPic(kArtRing, c, r * 2.06f, HudCol(kArtBone, 0.85f));

    // North: a notch on the ring
    vec2 north(dot(vec3(0.0f, 0.0f, -1.0f), right), -dot(vec3(0.0f, 0.0f, -1.0f), fwd));
    HudPicLit(kArtTarget, c + north * r * 0.93f, 15.0f * dot_size, kArtBone, 1.0f, north * -1.0f);

    if(hud_map_items) {
        for(int i = 0, len = GetNumItems(); i < len; ++i) {
            ItemObject@ item = ReadItem(i);
            if(item.GetType() != _weapon || item.IsHeld() || item.StuckInWhom() != -1) continue;
            vec3 rel = item.GetPhysicsPosition() - origin;
            vec2 m(dot(rel, right), -dot(rel, fwd));
            if(length(m) < hud_map_range) HudPic(kArtBlade, c + m * scale, 11.0f * dot_size, HudCol(kArtOchre, 0.8f));
        }
    }

    uint down = HudCol(kArtBone * 0.6f, 0.6f), rim = HudCol(kArtInk, 0.9f);

    for(int pass = 0; pass < 2; ++pass) {  // (those standing over those down)
        for(int i = 0, len = int(hud_now.length()); i < len; ++i) {
            HudChar@ rec = hud_now[i];
            if(rec is null || rec.id == player_id || (rec.ko == _awake) != (pass == 1)) continue;
            vec3 rel = hud_now_pos[i] - origin;
            vec2 m(dot(rel, right), -dot(rel, fwd));
            if(length(m) > hud_map_range) continue;
            vec2 p = c + m * scale;
            if(pass == 0) {
                ImDrawList_AddCircleFilled(hud_origin + p, 2.0f * dot_size, down, 8);
            } else {
                ImDrawList_AddCircleFilled(hud_origin + p, 5.0f * dot_size, rim, 14);
                ImDrawList_AddCircleFilled(hud_origin + p, 3.7f * dot_size, rec.dot, 12);
            }
        }
    }

    // The objective: its place (on the ring when farther), a ring round whom to beat
    if(hud_objectives && hud_obj_line != "") {
        if(hud_obj_has_point) {
            vec3 rel = hud_obj_point - origin;
            vec2 m(dot(rel, right), -dot(rel, fwd));
            if(length(m) > hud_map_range) m = normalize(m) * hud_map_range;
            HudPicLit(kArtGoal, c + m * scale, 18.0f * dot_size, kArtOchre, 1.0f);
        }
        for(uint i = 0; i < hud_obj_targets.length(); ++i) {
            vec3 rel = ReadCharacterID(hud_obj_targets[i]).position - origin;
            vec2 m(dot(rel, right), -dot(rel, fwd));
            if(length(m) < hud_map_range) {
                ImDrawList_AddCircle(hud_origin + c + m * scale, 7.0f * dot_size, HudCol(kArtOchre, 0.95f), 16, 1.5f * dot_size);
            }
        }
    }

    // You, in the middle: where you go, else where the camera looks
    vec3 face = GetLocalCamera(hud_view).GetFlatFacing();
    if(player !is null && length_squared(vec3(player.velocity.x, 0.0f, player.velocity.z)) > 0.5f) {
        face = vec3(player.velocity.x, 0.0f, player.velocity.z);
    }
    vec2 way(dot(face, right), -dot(face, fwd));
    HudPicLit(kArtYou, c, 17.0f * dot_size, kArtBone, 1.0f, length(way) > 0.01f ? normalize(way) : vec2(0.0f, -1.0f));
}

// ---- the feed --------------------------------------------------------------------------

const array<vec3> kGlyphInk = {kArtOchre, kArtBone, kArtSteel, kArtRust, kArtMoss};  // (hud.as kGlyph*)

// One side of a line, measured or drawn: the head, the name. Returns its width
float HudFeedSide(float x, float y, HudFeedWho@ w, float a, const string &in key, bool draw) {
    if(w.none) return 0.0f;
    float lh = HudLineHeight(kHudFontText), head = lh * 1.12f;
    if(draw) {
        HudPicLit(w.species, vec2(x + head * 0.5f, y + lh * 0.5f), head, w.color, a);
        HudText(key, w.text, kHudFontText, vec2(x + head * 1.18f, y), kHudLeft, vec4(HudMix(w.color, kArtBone, w.player ? 0.55f : 0.35f), a * hud_opacity));
    }
    return head * 1.18f + HudTextSize(key, w.text, kHudFontText).x;
}

bool HudFeedMeasured(const string &in key, const string &in text, int font) {
    if(text == "" || HudTextSize(key, text, font).x > 0.0f) return true;
    HudText(key, text, font, vec2(0.0f), kHudLeft, vec4(0.0f));  // (known the frame after: it waits hidden)
    return false;
}

void HudDrawFeed() {
    for(int i = int(hud_history.feed_lines.length()) - 1; i >= 0; --i) {
        if(the_time - hud_history.feed_lines[i].t0 > hud_history.feed_lines[i].life) hud_history.feed_lines.removeAt(i);
    }

    float u = HudU(), lh = HudLineHeight(kHudFontText), gap = lh * 0.45f;
    float right = hud_w - 30.0f * u;
    float y = hud_map ? HudMapRadius() * 2.0f + 42.0f * u : 26.0f * u;

    for(int i = int(hud_history.feed_lines.length()) - 1; i >= 0; --i) {  // newest first
        if(hud_histories.length() > 2 && y + lh * 1.6f >= hud_h - HudMapRadius() * 2.0f - 30.0f * u) break;
        HudFeedLine@ l = hud_history.feed_lines[i];
        float age = the_time - l.t0;
        float a = min(1.0f, (l.life - age) / 1.0f) * min(1.0f, age / 0.12f);
        string ka = "feed" + l.key + "a", kb = "feed" + l.key + "b", kt = "feed" + l.key + "t";
        string tail = l.count > 1 ? "x" + l.count : "";
        bool ready = HudFeedMeasured(ka, l.a.none ? "" : l.a.text, kHudFontText);
        ready = HudFeedMeasured(kb, l.b.none ? "" : l.b.text, kHudFontText) && ready;
        ready = HudFeedMeasured(kt, tail, kHudFontSmall) && ready;
        if(!ready) continue;

        float tail_w = tail == "" ? 0.0f : gap + HudTextSize(kt, tail, kHudFontSmall).x;
        float wa = HudFeedSide(0.0f, 0.0f, l.a, 0.0f, ka, false), wb = HudFeedSide(0.0f, 0.0f, l.b, 0.0f, kb, false);
        float x = right - (wa + (l.a.none ? 0.0f : gap) + lh + gap + wb + tail_w);
        HudBrush("feed" + l.key, vec2(x - lh * 1.1f, y - 0.24f * lh), vec2(hud_w - 8.0f * u, y + 1.24f * lh),
            vec4(l.mine ? HudMix(kArtInk, kArtRust, 0.35f) : kArtInk, (l.mine ? 0.92f : 0.8f) * a * hud_opacity));

        HudFeedSide(x, y, l.a, a, ka, true);
        x += wa + (l.a.none ? 0.0f : gap);
        HudPicLit(kArtGlyphs + l.glyph, vec2(x + lh * 0.5f, y + lh * 0.5f), lh * 0.98f, kGlyphInk[l.glyph], a);
        x += lh + gap;
        HudFeedSide(x, y, l.b, a, kb, true);
        if(tail != "") HudText(kt, tail, kHudFontSmall, vec2(x + wb + gap, y + lh * 0.1f), kHudLeft, vec4(kArtOchre, a * hud_opacity));
        y += lh * 1.6f;
    }
}
