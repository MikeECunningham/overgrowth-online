// Per-seat experience readout and progression shop. Apache-2.0.
#include "progression_ui.h"
#include "difficulty_hud.h"

#include <imgui.h>
#include <GUI/dimgui/dimgui.h>
#include <GUI/dimgui/imgui_impl_sdl_gl3.h>
#include <Asset/assetmanager.h>
#include <Asset/Asset/texture.h>
#include <Editors/map_editor.h>
#include <Graphics/graphics.h>
#include <Graphics/textures.h>
#include <Internal/filesystem.h>
#include <Internal/config.h>
#include <Graphics/local_viewport.h>
#include <Game/level.h>
#include <Main/engine.h>
#include <Main/scenegraph.h>
#include <Online/friendly_progression.h>
#include <Online/weapon_categories.h>
#include <Online/armor_protection.h>
#include <Online/online.h>
#include <UserInput/input.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <iomanip>
#include <string>
#include <vector>

namespace ProgressionUI {
namespace {
constexpr ImU32 ink = IM_COL32(24, 21, 19, 249);
constexpr ImU32 ivory = IM_COL32(244, 236, 213, 255);
constexpr ImU32 muted = IM_COL32(196, 184, 160, 255);
constexpr ImU32 gold = IM_COL32(249, 201, 111, 255);
constexpr ImU32 green = IM_COL32(133, 225, 140, 255);
constexpr ImU32 purple = IM_COL32(207, 158, 246, 255);

struct Box {
    float x, y, w, h;
    ImVec2 min() const { return {x, y}; }
    ImVec2 max() const { return {x + w, y + h}; }
    bool contains(ImVec2 p) const { return p.x >= x && p.x < x+w && p.y >= y && p.y < y+h; }
};

// The Arena script draws a single scoreboard at the window's top left. Its
// occupied bounds last only for the frame in which the script actually drew it.
Box arena_score{};
int arena_score_frame = -1;
Box arena_announcement{};
int arena_announcement_frame = -1;

constexpr float stats_width = 174.0f;
constexpr float stats_line_height = 22.0f;
// Reserve room for armor effects and regional coverage lines.
constexpr float full_stats_height = 19 * stats_line_height + 25.0f;

float gameplay_scale(const Box& area) {
    const float scale = std::max(0.55f, std::min({1.16f, area.w / 420.0f, area.h / 480.0f}));
    // In very small split views, leave room below the centered stats for the XP bars.
    return std::min({scale, area.w / (stats_width + 24.0f), area.h / (full_stats_height + 2 * 58.0f)});
}

Box gameplay_viewport(unsigned index, unsigned count, ImVec2 display) {
    const auto vp = LocalViewports::ForPlayer(index, count);
    return {vp.left * display.x, (1 - vp.top) * display.y,
            (vp.right - vp.left) * display.x, (vp.top - vp.bottom) * display.y};
}

Box gameplay_wallet(const Box& area, float scale) {
    const float width = std::min(308 * scale, std::max(1.0f, area.w - 24 * scale));
    return {area.x + area.w - width - 12 * scale, area.y + area.h - 46 * scale, width, 34 * scale};
}

int stats_rows(const Json::Value& stats) {
    int rows = 11 + int(stats.isMember("luck_rank"));
    if (stats["armor_mode"].asInt() == 2) return rows + 5;
    if (stats["armor_whole_body"].asBool()) return rows + 5;
    const int mask = stats["armor_regions"].asInt();
    if (!mask) return rows + 1;
    for (int group : {7, 24, 96, 384}) rows += (mask & group) != 0;
    return rows + 5;
}

Box gameplay_stats(const Box& area, float scale, int rows = 21) {
    const float margin = 12.0f * scale;
    const float height = (rows * stats_line_height + 25.f) * scale;
    return {area.x + margin, area.y + (area.h - height) * 0.5f, stats_width * scale, height};
}

ImVec2 arena_units() {
    if (!ImGui::GetCurrentContext() || !FriendlyProgression::Enabled()) return {0, 0};
    const auto display = ImGui::GetIO().DisplaySize;
    const auto* graphics = Graphics::Instance();
    if (graphics->window_dims[0] <= 0 || graphics->window_dims[1] <= 0) return {0, 0};
    // Arena text uses framebuffer pixels and the player overlays use logical window pixels.
    return {display.x / graphics->window_dims[0], display.y / graphics->window_dims[1]};
}

// Keep the interpolated amounts across level loads. A commit moves XP between
// the two bars even when the server sends both new totals in one snapshot.
struct Wallet {
    bool seen = false;
    double held = 0, pool = 0, held_from = 0, pool_from = 0;
    double held_goal = 0, pool_goal = 0;
    unsigned commit = 0;
    double started = 0, duration = 0.4, strength = 0;
    double world_remaining = 0, encounter_expected = 0;
    double projected_held() const { return held + world_remaining; }
    double held_fraction() const { return held > 0 ? held / projected_held() : 0; }
    double pooled_fraction() const { return pool > 0 ? pool / std::max(pool, encounter_expected) : 0; }
    void update(const Json::Value& view, double now) {
        world_remaining = view["xp_scale"]["world_remaining"].asDouble();
        encounter_expected = view["xp_scale"]["encounter_expected"].asDouble();
        const double t = std::min(1.0, std::max(0.0, (now-started)/duration));
        const double ease = t*t*(3-2*t);
        held = held_from + (held_goal-held_from)*ease;
        pool = pool_from + (pool_goal-pool_from)*ease;
        const double next_held = view["held"].asDouble(), next_pool = view["pooled"].asDouble();
        const unsigned next_commit = view["commit_serial"].asUInt();
        if (!seen) {
            seen = true;
            held = held_from = held_goal = next_held;
            pool = pool_from = pool_goal = next_pool;
            commit = next_commit;
            return;
        }
        if (next_held == held_goal && next_pool == pool_goal && next_commit == commit) return;
        double amount = std::max(std::abs(next_held-held), std::abs(next_pool-pool));
        const double committed = view["commit_amount"].asDouble();
        bool transfer = next_commit != commit && committed > 0;
        if (transfer) {
            held = std::max(0.0, next_held-committed);
            pool = next_pool + committed;
            amount = committed;
        }
        held_from = held; pool_from = pool;
        held_goal = next_held; pool_goal = next_pool; commit = next_commit;
        const double magnitude = std::min(1.0, std::log1p(amount)/8.0);
        duration = transfer ? 0.48 + 0.90*magnitude : 0.18 + 0.38*magnitude;
        strength = 0.06 + 0.18*magnitude;
        started = now;
    }
    float pulse(double now) const {
        double t = std::min(1.0, std::max(0.0, (now-started)/duration));
        return float(1.0 + std::sin(t*3.14159265)*strength);
    }
};

enum class Page { Shop, Loadout };
struct Seat {
    Wallet wallet;
    bool shopping = false, dropdown = false;
    Page page = Page::Shop;
    unsigned target = UINT32_MAX;
    std::string focus, notice, socket_menu;
    double notice_until = 0, purchase_until = 0;
    unsigned purchase_serial = 0;
    std::array<float, 2> scroll{};
    int drag_column = -1;
    float drag_offset = 0;
    int old_dx = 0, old_dy = 0;
    bool stick_latched = false;
    double next_move = 0;
    bool accept_down = false, back_down = false, heal_down = false, ready_down = false, sell_floor_down = false;
    unsigned reward_generation = 0;
    uint16_t next_reward_key = 0, next_shop_key = 0;
    uint32_t next_reward_pad = 0;
    ImVec2 previous_mouse{-10000,-10000};
    void reset_list() { socket_menu.clear(); focus.clear(); scroll = {}; dropdown = false; drag_column = -1; }
};
std::map<uint32_t, Seat> seats;
Json::Value layout;
TextureAssetRef brush;
std::map<std::string, TextureAssetRef, std::less<>> thumbnails;

struct Artwork {
    const char* path;
    const char* abbreviation;
    bool mirror = false, blade = false, horizontal = false;
};

Artwork card_art(const std::string& id, int material) {
    if (id == "health") return {nullptr, "VIT"};
    if (id == "restore_health") return {nullptr, "HEAL"};
    if (id == "damage") return {nullptr, "DMG"};
    if (id == "bone_health") return {nullptr, "BONE"};
    if (id == "flesh_health") return {nullptr, "FLESH"};
    if (id == "fall_resistance") return {nullptr, "FALL"};
    if (id == "throw_distance") return {nullptr, "RNG"};
    if (id == "throw_speed") return {nullptr, "VEL"};
    if (id == "speed") return {nullptr, "SPD"};
    if (id == "stealth_passive") return {nullptr, "STL"};
    if (id == "stealth_active") return {nullptr, "SNK"};
    if (id == "luck") return {nullptr, "LCK"};
    // These are the same item and character previews as the stock editor.
    // Left/right pieces share a mesh, so mirror the preview on the right.
    if (material == ArmorProtection::Wood) return {"O2/large_wood_plate","WD"};
    // The base game ships no editor thumbnails for these families. Name the
    // real material instead of showing a dog plate as a chitin/grey purchase.
    if (material == ArmorProtection::Chitin) return {nullptr,"CHI"};
    if (material == ArmorProtection::Grey) return {nullptr,"GRY"};
    static const Artwork armor[] = {
        {"Object/dog_armor_breastplate", "CHS"}, {"Object/dog_armor_backplate","BCK"},
        {"Object/dog_armor_helmet","HLM"}, {"Object/dog_armor_lower_arm","ARM"},
        {"Object/dog_armor_lower_arm","ARM",true}, {"Object/dog_armor_shoulder_b","SHL"},
        {"Object/dog_armor_shoulder_b","SHL",true}, {"Object/dog_armor_hip_plate","THG"},
        {"Object/dog_armor_hip_plate","THG",true}
    };
    if (id.size() == 7 && id.compare(0, 6, "armor_") == 0 && id[6] >= '0' && id[6] <= '8')
        return armor[id[6] - '0'];
    if (const auto* weapon = WeaponCategories::Find(id)) {
        const auto& art = weapon->skins.front().artwork;
        return {art.empty() ? nullptr : art.c_str(), id == "dagger" ? "DGR" : id == "sword" ? "SWD" :
                weapon->offhand ? "KNF" : id == "spear" ? "SPR" : id == "staff" ? "STF" : "WPN", false, true, id == "staff"};
    }
    if (id == "race_upgrade") return {nullptr, "RACE"};
    if (id == "recruit") return {"Character/turner", "BOT"};
    return {"Character/rabbitguard", "AI"};
}

struct Tier {
    ImU32 surface, accent;
    const char* name;
};
constexpr Tier tiers[] = {
    {IM_COL32(56, 56, 56, 255), IM_COL32(205, 205, 205, 255), "Common"},
    {IM_COL32(30, 74, 47, 255), IM_COL32(136, 221, 146, 255), "Uncommon"},
    {IM_COL32(30, 59, 99, 255), IM_COL32(144, 196, 255, 255), "Rare"},
    {IM_COL32(78, 44, 99, 255), IM_COL32(224, 166, 255, 255), "Epic"},
    {IM_COL32(108, 54, 24, 255), IM_COL32(255, 182, 112, 255), "Legendary"}
};
void paint_heading(ImDrawList* draw, const Box& box) {
    if (!brush.valid()) return;
    draw->AddImage(reinterpret_cast<ImTextureID>(Textures::Instance()->ImGuiTextureID(brush)),
                   box.min(), box.max(), {0,0}, {1,1}, IM_COL32(255,255,255,210));
}
ImFont* font(bool heading) {
    ImFont* f = ImGui_ImplSdlGL3_MenuFont(heading);
    return f ? f : ImGui::GetFont();
}
void label(ImDrawList* draw, const Box& box, const std::string& s, float size, ImU32 color, bool heading = false, bool wrap = false) {
    if (box.w <= 0 || box.h <= 0) return;
    draw->PushClipRect(box.min(), box.max(), true);
    draw->AddText(font(heading), size, box.min(), color, s.c_str(), nullptr, wrap ? box.w : 0);
    draw->PopClipRect();
}
void draw_card_art(ImDrawList* draw, const Box& area, const Artwork& art, ImU32 accent) {
    if (art.path) {
        auto item = thumbnails.find(art.path);
        if (item == thumbnails.end()) {
            item = thumbnails.emplace(art.path, TextureAssetRef()).first;
            const std::string path = std::string(art.path).compare(0, 5, "Data/") == 0 ? art.path : std::string("Data/UI/spawner/thumbs/") + art.path + ".png";
            if (FindFilePath(path.c_str(), kAnyPath, false).isValid())
                item->second = Engine::Instance()->GetAssetManager()->LoadSync<TextureAsset>(path, PX_NOMIPMAP|PX_NOCONVERT|PX_NOREDUCE, 0);
        }
        const auto& texture = item->second;
        if (texture.valid()) {
            const ImTextureID image = Textures::Instance()->ImGuiTextureID(texture);
            if (art.blade) {
                // The spawner photographed each blade vertically with wide transparent
                // gutters. A diagonal crop makes its point and hilt readable on a card.
                const float length = std::min(area.w * 0.97f, area.h * 1.58f);
                const ImVec2 center{area.x+area.w/2,area.y+area.h/2};
                const ImVec2 up{length*0.455f,-length*0.207f};
                const ImVec2 side{length*0.052f,length*0.114f};
                auto corner = [&](float vertical, float horizontal) {
                    return ImVec2(center.x+vertical*up.x+horizontal*side.x,center.y+vertical*up.y+horizontal*side.y);
                };
                if (art.horizontal)
                    draw->AddImageQuad(image,corner(1,-1),corner(1,1),corner(-1,1),corner(-1,-1),
                                       {0,.45f},{0,.55f},{1,.55f},{1,.45f});
                else draw->AddImageQuad(image,corner(1,-1),corner(1,1),corner(-1,1),corner(-1,-1),
                                       {0.375f,0},{0.625f,0},{0.625f,1},{0.375f,1});
                return;
            }
            const float size = std::min(area.w, area.h);
            const float x = area.x + (area.w-size)/2, y = area.y + (area.h-size)/2;
            draw->AddImage(image, {x,y}, {x+size,y+size},
                           {art.mirror ? 1.f : 0.f,0}, {art.mirror ? 0.f : 1.f,1});
            return;
        }
    }
    const float size = std::min(area.h * 0.78f, area.w * 0.36f);
    const ImVec2 text_size = font(true)->CalcTextSizeA(size,10000,0,art.abbreviation);
    label(draw,{area.x+(area.w-text_size.x)/2,area.y+(area.h-text_size.y)/2,area.w,area.h},
          art.abbreviation,size,accent,true);
}
void balance(ImDrawList* draw, const Wallet& wallet, Box box, double now, float scale) {
    draw->AddRectFilled(box.min(), box.max(), IM_COL32(24,21,19,225), 3);
    const float inset = 6*scale, gap = 9*scale;
    float w = (box.w-2*inset-gap)*0.5f;
    float h = 3*scale;
    for (int i=0; i<2; ++i) {
        const float x = box.x+inset+i*(w+gap);
        const float y = box.y+box.h-inset-h;
        double amount = i ? wallet.pool : wallet.held;
        const double fill = i ? wallet.pooled_fraction() : wallet.held_fraction();
        ImU32 color = i ? purple : green;
        const char* caption = i ? "Pooled XP" : "Held XP";
        const std::string total = std::to_string(std::llround(amount));
        const float text_units = font(false)->CalcTextSizeA(1,10000,0,caption).x +
                                 font(true)->CalcTextSizeA(1,10000,0,total.c_str()).x*wallet.pulse(now);
        const float text_size = std::min({18*scale, w*0.14f, (w-5*scale)/std::max(1.f,text_units)});
        label(draw, {x,box.y+2*scale,w,box.h}, caption, text_size, color);
        const float prefix = font(false)->CalcTextSizeA(text_size, 10000, 0, caption).x + 5*scale;
        label(draw, {x+prefix,box.y+2*scale,w-prefix,box.h}, total, text_size*wallet.pulse(now), color, true);
        draw->AddRectFilled({x,y}, {x+w,y+h}, IM_COL32(83,75,77,255));
        draw->AddRectFilled({x,y}, {x+w*float(fill),y+h}, color);
    }
}
void draw_tier_bar(ImDrawList* draw, Box track, int owned, int total, ImU32 accent) {
    draw->AddRectFilled(track.min(), track.max(), IM_COL32(100, 93, 84, 255));
    const float step = track.w / total;
    if (owned > 0) draw->AddRectFilled(track.min(), {track.x + owned * step, track.y + track.h}, accent);
    if (step >= 5.f) {
        for (int i = 1; i < total; ++i) {
            const float x = track.x + i * step;
            draw->AddLine({x, track.y}, {x, track.y + track.h}, ink);
        }
    }
}
std::string number(double value, int precision = 2) {
    std::ostringstream text;
    text << std::fixed << std::setprecision(precision) << value;
    return text.str();
}
void stats_column(ImDrawList* draw, Box box, const Json::Value& stats, float scale, bool armor_details = true) {
    draw->AddRectFilled(box.min(), box.max(), ink, 3*scale);
    draw->AddLine(box.min(), {box.x+box.w,box.y}, gold, std::max(1.f,scale));
    scale = std::min(scale, box.h / (stats_rows(stats)*stats_line_height + 25.f));
    const float pad = 8*scale, size = 15*scale, line = stats_line_height*scale;
    float y = box.y+pad;
    label(draw,{box.x+pad,y,box.w-2*pad,line},stats["name"].asString(),18*scale,ivory,true);
    y += line+4*scale;
    auto row = [&](const char* title, const std::string& value, ImU32 color = ivory) {
        const float value_width = font(false)->CalcTextSizeA(size,10000,0,value.c_str()).x;
        const float title_width = std::max(1.f,box.w-2*pad-value_width-6*scale);
        const float title_size = std::min(size,title_width/std::max(1.f,font(false)->CalcTextSizeA(1,10000,0,title).x));
        label(draw,{box.x+pad,y,title_width,line},title,title_size,muted);
        label(draw,{box.x+box.w-pad-value_width,y,value_width+1,line},value,size,color);
        y += line;
    };
    row("Damage", "x"+number(stats["damage"].asDouble()));
    row("Bone health", "x"+number(stats["bone_health"].asDouble()));
    row("Flesh health", "x"+number(stats["flesh_health"].asDouble()));
    row("Fall resistance", number(stats["fall_resistance"].asDouble()*100,1)+"%");
    row("Throw distance", "x"+number(stats["throw_distance"].asDouble()));
    row("Throw speed", "x"+number(stats["throw_speed"].asDouble()));
    row("Movement", "x"+number(stats["movement"].asDouble()));
    row("Passive stealth", number((1-stats["passive_range"].asDouble())*100)+"%");
    row("Active stealth", number((1-stats["active_range"].asDouble())*100)+"%");
    if (stats.isMember("luck_rank")) {
        const bool shared = stats.isMember("shared_reward_chance");
        const double chance = stats[shared ? "shared_reward_chance" : "reward_chance"].asDouble();
        row("Luck", std::to_string(stats["luck_rank"].asInt()) + " (" + number(chance * 100, 1) + (shared ? "% party)" : "%)"));
    }
    y += 5*scale;
    const auto& armor = stats["armor"];
    int covered = 0;
    for (const auto& tier : armor) covered += tier.asInt() > 0;
    const int mode = stats["armor_mode"].asInt();
    const bool whole = stats["armor_whole_body"].asBool();
    const int mask = stats["armor_regions"].asInt();
    row("Armor", mode == 2 ? "Weighted" : mode == 1 ? "Localized" : "Legacy",gold);
    if (mode == 2) {
        row("Armor rating", number(stats["armor_rating"].asDouble(),4));
        const auto reduction = number(stats["armor_reduction"].asDouble()*100,2)+"%";
        row("Blunt hits", "-"+reduction,gold);
        row("Blood loss", "-"+reduction,gold);
        row("Coverage",stats["armor_rating"].asDouble() > 0 ? "Whole body" : "None");
    } else if (whole || mask) {
        row("Coverage", whole ? "Whole body" : "Listed areas");
        if (!whole) {
            std::string vital;
            for (const auto& part : {std::pair<int,const char*>{1,"Chest"},{2,"Back"},{4,"Head"}})
                if (mask & part.first) vital += (vital.empty() ? "" : ", ") + std::string(part.second);
            if (!vital.empty()) row("Vitals",vital);
            auto side = [&](const char* name,int left,int right) {
                if (mask & (left|right)) row(name, (mask & left) && (mask & right) ? "Both" : mask & left ? "Left" : "Right");
            };
            side("Forearms",8,16); side("Shoulders",32,64); side("Thighs",128,256);
        }
        row("Knife cuts","Half damage");
        row("Other cuts","0.30 base");
        row("Thrown blades","Deflects");
        row("Unarmed block","Possible");
    } else row("Protection","None");
    if (armor_details && box.y+box.h-y >= 9*line) {
        static const char* names[] = {"Chest","Back","Head","L forearm","R forearm","L shoulder","R shoulder","L thigh","R thigh"};
        for (unsigned region = 0; region < 9; ++region) {
            const int material = region < armor.size() ? armor[region].asInt() : 0;
            row(names[region], material == ArmorProtection::Grey ? "Grey" : material == ArmorProtection::Dog ?
                "Dog armor" : material ? ArmorProtection::MaterialName(material) : "None",
                material ? tiers[std::min(4,material)].accent : muted);
        }
    } else if (mode == 2) row("Armored slots", std::to_string(covered)+" / 9");
}
float input_depth(const PlayerInput* input, const char* key) {
    if (!input || !input->enabled || input->remote_controlled) return 0;
    auto it = input->key_down.find(key);
    return it != input->key_down.end() && it->second.count > 0 ? it->second.depth : 0.0f;
}

enum class Action { TargetMenu, Target, PageShop, PageLoadout, Buy, Heal, SocketMenu, Equip, EquipRace, Sell, SellFloor, Ready, ForceFinish, Loop };
struct Button {
    std::string id, title, detail, badge;
    Action action;
    Box box;
    bool active = true, in_list = false;
    uint32_t target = UINT32_MAX;
    unsigned rarity = 0;
    int armor_material = 0;
    unsigned column = 0;
    bool unaffordable = false;
    int tier_owned = 0, tier_total = 0;
};
struct Panel {
    Box bounds, wallet, heading, note, stats;
    std::array<Box, 2> list{};
    std::array<float, 2> total{};
    float scale;
    bool columns = false, compact_cards = false;
    std::vector<Button> buttons;
    struct Heading { const char* title; float y; };
    std::vector<Heading> sections;
    std::string empty_upgrades;
    Box empty_text{};
    float empty_font_size = 0;
};

std::string target_name(const Json::Value& rows, uint32_t id, const std::string& fallback) {
    for (const auto& row : rows)
        if (row["id"].asUInt() == id) return row["name"].asString();
    return fallback;
}

Panel build_panel(Seat& seat, Box area, const PlayerState& player, const Json::Value& v, bool keyboard_owner) {
    Panel p{};
    p.bounds = area;
    p.scale = std::max(0.48f, std::min({1.22f, area.w/490.0f, area.h/375.0f}));
    const float s = p.scale, pad = 12*s, gap = 6*s, line = 36*s;
    const float primary = std::max(30.f, 48*s);
    const float sidebar = 174*s;
    p.stats = {area.x+area.w-pad-sidebar,area.y+pad,sidebar,area.h-2*pad};
    const float x = area.x+pad, w = area.w-2*pad-sidebar-gap;
    float y = area.y+pad;
    p.heading = {x,y,w,30*s}; y += p.heading.h+gap;
    const float bottom = area.y+area.h-pad;
    p.wallet = {x,y,w,33*s}; y += p.wallet.h+gap;
    const bool paid = v["shop_enabled"].asBool();
    const bool ready = v["ready"].asBool();
    const bool loop = v["can_loop"].asBool();
    const bool force_finish = v["can_force_finish"].asBool();
    const int footer_count = 1 + int(loop) + int(force_finish);
    const float footer_width = (w - gap*(footer_count-1))/footer_count;
    const float ready_x = loop ? x+footer_width+gap : x;
    std::string ready_label = ready ? "Ready  [x]" : "Ready";
    ready_label += keyboard_owner ? "   [Space]" : "   [R2]";
    if (!v["spectating"].asBool()) p.buttons.push_back({"ready",ready_label, "", "", Action::Ready,
                         {ready_x,bottom-primary,footer_width,primary},paid || loop || !ready});
    if (force_finish)
        p.buttons.push_back({"force_finish", "Force finish", "Close the shop for everyone and continue.", "", Action::ForceFinish,
                             {x+w-footer_width,bottom-primary,footer_width,primary}});
    if (loop)
        p.buttons.push_back({"loop", v["loop"].asBool() ? "Loop campaign  [x]" : "Loop campaign  [ ]", "", "", Action::Loop,
                             {x,bottom-primary,footer_width,primary},true});
    const float note_height = (area.h < 430 ? 24 : 35)*s;
    p.note = {x,bottom-primary-gap-note_height,w,note_height};
    if (!paid) return p;
    const bool can_buy = v["can_buy"].asBool();
    if (!can_buy && seat.page == Page::Shop) seat.page = Page::Loadout;
    const auto& targets = v["targets"];
    const std::string name = target_name(targets, seat.target, player.playername);
    const auto& cards = v["cards"];
    const bool healing = v.isMember("heal_all_price");
    const bool choose = !v["shared"].asBool() && targets.size() > 1;
    const float target_width = healing && choose ? (w-gap)*.5f : w;
    if (choose)
        p.buttons.push_back({"target", name+"   v", "", "", Action::TargetMenu,{x,y,target_width,primary}});
    if (healing) {
        const double price = v["heal_all_price"].asDouble();
        const float offset = choose ? target_width+gap : 0;
        p.buttons.push_back({"heal_all", "Heal All   "+number(price, price == std::floor(price) ? 0 : 2)+" XP",
                             "Heal the most injured teammates first.", "", Action::Heal,
                             {x+offset,y,w-offset,primary},price>0,false,player.player_id});
    }
    if (choose || healing) y += primary+gap;
    p.columns = w >= 615*s && area.h >= 450 && !seat.dropdown;
    if (!p.columns && !seat.dropdown) {
        const int tabs = int(can_buy) + 1;
        const float tw = (w-gap*(tabs-1))/tabs;
        float tx = x;
        auto tab = [&](Action action, const char* key, const char* title, Page page) {
            p.buttons.push_back({key,title,"",seat.page == page ? "selected" : "",action,{tx,y,tw,line}});
            tx += tw+gap;
        };
        if (can_buy) tab(Action::PageShop, "shop", "Upgrades", Page::Shop);
        tab(Action::PageLoadout, "loadout", "Equipment", Page::Loadout);
        y += line+gap;
    } else if (p.columns) y += 23*s;
    const float lh = std::max(1.0f,p.note.y-gap-y);
    const float ew = p.columns && can_buy ? std::min(465*s,w*.46f) : w;
    p.list[0] = {x,y,p.columns && can_buy ? w-ew-gap : w,lh};
    if (p.columns && can_buy) p.list[1] = {x+w-ew,y,ew,lh};
    const float rail = 11*s;
    auto row = [&](unsigned c, Action action, std::string key, std::string title, bool active,
                   uint32_t target = UINT32_MAX, std::string detail = "") {
        const Box& list = p.list[c];
        p.buttons.push_back({key,title,detail,"",action,{list.x,list.y+p.total[c],list.w-rail,line},
                             active,true,target,0,0,c});
        p.total[c] += line+gap;
    };
    if (seat.dropdown) {
        for (const auto& tgt : targets) {
            uint32_t id = tgt["id"].asUInt();
            row(0,Action::Target,"target_"+std::to_string(id),tgt["name"].asString()+(tgt["bot"].asBool()?"  (bot)":""),true,id);
        }
        return p;
    }
    if (can_buy && (p.columns || seat.page == Page::Shop)) {
        Box list = p.list[0];
        int columns = std::max(1, static_cast<int>((list.w-rail+gap)/(141*s+gap)));
        p.compact_cards = list.h < 25*s+(list.w-rail-(columns-1)*gap)/columns;
        if (p.compact_cards) columns = std::max(1, static_cast<int>((list.w-rail+gap)/(220*s+gap)));
        const float size = (list.w-rail-(columns-1)*gap)/columns;
        const float height = p.compact_cards ? std::max(42*s,std::min(68*s,list.h-25*s)) : size;
        static const char* titles[] = {"Stats", "Limb guards", "Head armor", "Torso armor", "Daggers", "Main-hand weapons", "Characters"};
        std::array<std::vector<const Json::Value*>,7> groups;
        for (const auto& card : cards) {
            const auto id = card["id"].asString();
            if (id == "restore_health") continue;
            size_t group = 0;
            if (card["armor_material"].asInt()) {
                if (id == "armor_0" || id == "armor_1") group = 3;
                else group = id == "armor_2" ? 2 : 1;
            }
            else if (const auto* weapon = WeaponCategories::Find(id)) group = weapon->offhand ? 4 : 5;
            else if (id == "race_upgrade" || id == "recruit" || id == "ai") group = 6;
            groups[group].push_back(&card);
        }
        for (size_t group = 0; group < groups.size(); ++group) {
            if (groups[group].empty()) continue;
            p.sections.push_back({titles[group],list.y+p.total[0]});
            p.total[0] += 25*s;
            const float first_row = list.y+p.total[0];
            int index = 0;
            for (const auto* entry : groups[group]) {
                const auto& card = *entry;
                const int col = index%columns, r = index/columns;
                p.buttons.push_back({card["id"].asString(),card["label"].asString(),card["description"].asString(),
                                     std::to_string(card["cost"].asInt())+" XP",Action::Buy,
                                     {list.x+col*(size+gap),first_row+r*(height+gap),size,height},card["available"].asBool(),true,UINT32_MAX,
                                     static_cast<unsigned>(std::max(0,std::min(4,card["rarity"].asInt()))), card["armor_material"].asInt()});
                auto& button = p.buttons.back();
                button.tier_owned = card["tier_owned"].asInt();
                button.tier_total = card["tier_total"].asInt();
                if (button.tier_total > 1)
                    button.detail += "  " + std::to_string(button.tier_owned) + "/" + std::to_string(button.tier_total) + " have this upgrade.";
                if (card.isMember("shop_target")) {
                    p.buttons.back().target = card["shop_target"].asUInt();
                    p.buttons.back().id += "@"+std::to_string(p.buttons.back().target);
                }
                ++index;
            }
            p.total[0] += ((index+columns-1)/columns)*(height+gap)+gap;
        }
        if (p.sections.empty()) {
            const bool profile_unlocks = v.isMember("map_unlock_count");
            if (profile_unlocks && v["map_unlock_count"].asUInt() == 0) {
                p.empty_upgrades = "No upgrades unlocked for this map.";
            } else {
                p.empty_upgrades = healing ? "Healing is available in Equipment."
                                            : "No upgrades available for this character on this map.";
                if (choose) p.empty_upgrades += " Select another character to check their upgrades.";
            }
            if (profile_unlocks) {
                p.empty_upgrades += "\n\nEarn 1 token for 10 campaign clears, 10 Arena match wins, or 10 Survival batteries. "
                                    "Spend it on Roll upgrade in Settings > Profiles or your lobby entry. "
                                    "Everyone shares new unlocks on the next map.";
            }
            const float width = std::max(1.0f, list.w - rail - 2*gap);
            auto measure = [&](float size) {
                return font(false)->CalcTextSizeA(size, std::numeric_limits<float>::max(), width, p.empty_upgrades.c_str()).y;
            };
            p.empty_font_size = 17*s;
            float text_height = measure(p.empty_font_size);
            if (text_height + 2*gap > list.h) {
                p.empty_font_size = 15*s;
                text_height = measure(p.empty_font_size);
            }
            p.empty_text = {list.x+gap, list.y+gap, width, text_height};
            p.total[0] = text_height + 2*gap;
        }
    }
    const unsigned c = p.columns && can_buy ? 1 : 0;
    if (p.columns || seat.page == Page::Loadout) {
        if (v["can_sell_floor"].asBool()) {
            const double price = v["floor_sale_price"].asDouble();
            row(c,Action::SellFloor,"sell_floor","Sell floor trash   "+number(price,price == std::floor(price) ? 0 : 1)+" XP"+
                (keyboard_owner ? "   [F]" : "   [Square / X]"),
                v["floor_sale_count"].asInt() > 0,UINT32_MAX,
                "Sell loose weapons across the map for 10% of their base price.");
        }
        for (const auto& member : v["equipment"]) {
            const auto id = member["equip_target"].asUInt();
            const bool edit = can_buy && member["can_equip"].asBool();
            p.total[c] += gap;
            row(c,Action::Target,"heading_"+std::to_string(id),member["name"].asString(),false);
            if (member.isMember("heal_quote")) {
                const float width = p.buttons.back().box.w;
                const float name_width = width*.50f;
                p.buttons.back().box.w = name_width;
                p.total[c] -= line+gap;
                const int quote = member["heal_quote"].asInt();
                row(c,Action::Heal,"heal_member","Heal   "+std::to_string(quote)+" / "+
                    std::to_string(member["heal_max"].asInt())+" XP",can_buy && quote>0 && member["heal_funds"].asDouble()>0,id);
                p.buttons.back().box.x += name_width+gap;
                p.buttons.back().box.w = width-name_width-gap;
            }
            const auto first = p.buttons.size();
            for (unsigned slot = 0; slot < member["inventory"].size(); ++slot) {
                const auto& item = member["inventory"][slot];
                const std::string socket = std::to_string(slot);
                const std::string button = "socket_" + socket;
                const auto* assigned = WeaponCategories::Find(item["assigned"].asString());
                row(c,Action::SocketMenu,button,item["slot"].asString()+"  /  "+(assigned ? assigned->label : "None")+"  v",
                    edit, id, "Select an owned weapon. Right-click to clear this assignment.");
                const float width = p.buttons.back().box.w;
                const float split = width * .52f;
                p.buttons.back().box.w = split;
                p.total[c] -= line+gap;
                std::string title = item.get("label","Empty").asString();
                if (item.isMember("price")) {
                    const double price = item["price"].asDouble();
                    title += "   "+number(price, price == std::floor(price) ? 0 : 1)+" XP";
                }
                row(c,Action::Sell,item.get("sell_key","carried_"+socket).asString(),title,
                    edit && item.isMember("sell_key"),id,
                    item.isMember("price") ? "Sell this carried weapon for 50% of its base price." : "");
                p.buttons.back().box.x += split+gap;
                p.buttons.back().box.w = width-split-gap;
                if (seat.socket_menu == button+"@"+std::to_string(id)) {
                    row(c,Action::Equip,"equip_"+socket+":none","None",edit,id);
                    for (const auto& choice : item["choices"]) {
                        const auto* category = WeaponCategories::Find(choice.asString());
                        if (category) row(c,Action::Equip,"equip_"+socket+":"+category->id,category->label,edit,id);
                    }
                }
            }
            p.total[c] += gap;
            for (const auto& race : member["races"]) {
                const auto id = race["id"].asString();
                const bool selected = id == member["equipped_race"].asString();
                row(c,Action::EquipRace,"race_"+id, std::string(selected ? "(*)  " : "( )  ") + race["name"].asString(),
                    edit && !selected,UINT32_MAX,"Equip this race.");
            }
            for (size_t n = first; n < p.buttons.size(); ++n) p.buttons[n].target = id;
        }
        // Focus IDs are unique across repeated equipment controls.
        for (auto& button : p.buttons)
            if (button.target != UINT32_MAX && button.in_list && button.action != Action::Buy)
                button.id += "@"+std::to_string(button.target);

    }
    return p;
}

void dispatch(const Button& btn, Seat& s, uint32_t actor, const Json::Value& v, double now) {
    if (!btn.active) return;
    if (btn.action == Action::SocketMenu) {
        s.socket_menu = s.socket_menu == btn.id ? "" : btn.id;
        if (!s.socket_menu.empty()) s.focus = "equip_"+btn.id.substr(7,1)+":none@"+std::to_string(btn.target);
        return;
    }
    if (btn.action == Action::TargetMenu) { s.dropdown = !s.dropdown; s.scroll = {}; s.focus = s.dropdown ? "target_"+std::to_string(s.target) : "target"; return; }
    if (btn.action == Action::Target) { s.target = btn.target; s.reset_list(); s.focus = "target"; return; }
    if (btn.action == Action::PageShop || btn.action == Action::PageLoadout) {
        s.page = btn.action == Action::PageShop ? Page::Shop : Page::Loadout;
        s.reset_list(); s.focus = btn.id; return;
    }
    if (v["spectating"].asBool()) return;
    std::string action, key = btn.id;
    uint32_t target = btn.target == UINT32_MAX ? (v["shared"].asBool() ? actor : s.target) : btn.target;
    key = key.substr(0,key.find('@'));
    switch (btn.action) {
        case Action::Buy: action = "buy"; break;
        case Action::Heal: action = key == "heal_member" ? key : "buy"; break;
        case Action::Sell: action = "sell"; break;
        case Action::SellFloor: action = "sell_floor"; target = actor; break;
        case Action::Equip:
            action = "equip_slot"; key = key.substr(6);
            s.focus = s.socket_menu; s.socket_menu.clear(); break;
        case Action::EquipRace: action = "equip_race"; key = key.substr(5); break;
        case Action::Ready: action = "ready"; key.clear(); break;
        case Action::ForceFinish: action = "force_finish"; key.clear(); break;
        case Action::Loop: action = "loop"; key = v["loop"].asBool() ? "no" : "yes"; break;
        default: return;
    }
    if (!FriendlyProgression::Act(actor,target,action,key)) {
        s.notice = btn.action == Action::SellFloor ? "No loose weapons to sell." : "This choice is no longer available.";
        s.notice_until = now+1.8;
    }
}
// The buffer contains physical presses, including a tap released between frames.
size_t first_new_key(const Keyboard& keys, uint16_t& cursor) {
    const uint16_t unseen = keys.keycode_input_buffer_sequence_counter - cursor;
    cursor = keys.keycode_input_buffer_sequence_counter;
    const size_t count = std::min<size_t>(unseen,keys.keycode_input_buffer_count);
    return keys.keycode_input_buffer_count-count;
}
int reward_shortcut(Seat& seat, const Keyboard& keys, bool accepting) {
    const size_t first = first_new_key(keys,seat.next_reward_key);
    if (!accepting) return -1;
    for (size_t i = first; i < keys.keycode_input_buffer_count; ++i) {
        const auto& key = keys.keycode_input_buffer[i];
        if (key.mod & (KMOD_CTRL | KMOD_SHIFT | KMOD_ALT | KMOD_GUI)) continue;
        if (key.scancode >= SDL_SCANCODE_1 && key.scancode <= SDL_SCANCODE_4) return key.scancode-SDL_SCANCODE_1;
        if (key.scancode >= SDL_SCANCODE_KP_1 && key.scancode <= SDL_SCANCODE_KP_4) return key.scancode-SDL_SCANCODE_KP_1;
    }
    return -1;
}
SDL_Scancode shop_shortcut(Seat& seat, const Keyboard& keys, bool accepting) {
    const size_t first = first_new_key(keys,seat.next_shop_key);
    if (accepting) for (size_t i = first; i < keys.keycode_input_buffer_count; ++i) {
        const auto& key = keys.keycode_input_buffer[i];
        if (key.mod & (KMOD_CTRL | KMOD_SHIFT | KMOD_ALT | KMOD_GUI)) continue;
        const auto code = static_cast<SDL_Scancode>(key.scancode);
        if (code == SDL_SCANCODE_H || code == SDL_SCANCODE_SPACE || code == SDL_SCANCODE_E || code == SDL_SCANCODE_F) return code;
    }
    return SDL_SCANCODE_UNKNOWN;
}

void checkpoint_reward(ImDrawList* draw, const Box& viewport,
                       const PlayerState& player, Seat& seat, const Json::Value& view, bool keyboard_owner,
                       Json::Value& audit) {
    const auto& cards = view["reward_cards"];
    const unsigned generation = view["reward_generation"].asUInt();
    const bool already_shown = generation == seat.reward_generation;
    seat.reward_generation = generation;

    Input* devices = Input::Instance();
    const auto& io = ImGui::GetIO();
    int choice = reward_shortcut(seat, devices->getKeyboard(),
                                 already_shown && keyboard_owner && !io.WantTextInput && !io.WantCaptureKeyboard);
    // Use the seat's physical D-pad. Movement, jump and item use keep their
    // regular gameplay bindings while a choice is on screen.
    const auto pad_events = devices->GetJoystickInputs(player.local_index);
    for (const auto& press : pad_events) {
        if (already_shown && choice < 0 && int32_t(press.s_id - seat.next_reward_pad) >= 0 &&
            press.input >= ControllerInput::D_UP && press.input <= ControllerInput::D_LEFT)
            choice = press.input - ControllerInput::D_UP;
    }
    auto& pads = devices->GetOpenJoysticks();
    const int input_id = devices->GetLocalPlayerInputID(player.local_index);
    const bool has_pad = std::any_of(pads.begin(), pads.end(), [&](auto& p) { return p.second->player_input == input_id; });
    if (!pad_events.empty()) seat.next_reward_pad = pad_events.back().s_id + 1;

    const int cols = viewport.h > 1.4f * viewport.w ? 1 : 2;
    const int rows = (static_cast<int>(cards.size()) + cols - 1) / cols;
    const float panel_width = cols == 1 ? 300.f : 510.f;
    const float panel_height = 28.f + rows * (88.f + 5.f);
    // Give larger views larger type, while keeping every choice inside its seat.
    const float scale = std::min({.7f + std::min(viewport.w / 1200.f, viewport.h / 600.f),
                                  viewport.w / (panel_width + 20.f), viewport.h / (panel_height + 20.f)});
    const float gap = 5*scale, pad = 7*scale, heading = 28*scale;
    const float width = panel_width*scale;
    const float cell_w = (width-(cols-1)*gap)/cols;
    const float cell_h = 88*scale;
    const float top = viewport.y + (viewport.h-panel_height*scale)*.5f;
    const float left = viewport.x + (viewport.w-width)*.5f;
    const float right = left+width;
    draw->AddRectFilled({left,top},{right,top+heading},ink,3*scale);
    label(draw,{left+pad,top+scale,width-2*pad,heading},"Choose a free upgrade",17*scale,ivory,true);
    const bool show_pad = has_pad || !keyboard_owner;
    if (show_pad) {
        const float hint_w = font(true)->CalcTextSizeA(16*scale,10000,0,"D-PAD").x + pad;
        label(draw,{right-hint_w,top+3*scale,hint_w,heading},"D-PAD",16*scale,gold,true);
    }
    static const char* const directions[] = {"UP", "RIGHT", "DOWN", "LEFT"};
    audit["page"] = "reward";
    audit["visible_cards"] = Json::Value(Json::arrayValue);
    for (unsigned i=0; i<cards.size() && i<4; ++i) {
        const auto& card = cards[i];
        const Tier& tier = tiers[std::min(4,std::max(0,card["rarity"].asInt()))];
        const float x = left+(i%cols)*(cell_w+gap), y = top+heading+gap+(i/cols)*(cell_h+gap);
        std::string key = keyboard_owner ? std::to_string(i+1) : "";
        if (show_pad) key += (key.empty() ? std::string() : " / ") + directions[i];
        const float arrow_w = show_pad ? 14*scale : 0;
        const float key_w = font(true)->CalcTextSizeA(17*scale,10000,0,key.c_str()).x + 2*pad + arrow_w;
        draw->AddRectFilled({x,y},{x+cell_w,y+cell_h},tier.surface,3*scale);
        draw->AddRectFilled({x,y},{x+key_w,y+cell_h},ink,3*scale);
        draw->AddLine({x+key_w,y},{x+key_w,y+cell_h},tier.accent);
        if (show_pad) {
            static const ImVec2 direction[] = {{0,-1},{1,0},{0,1},{-1,0}};
            const ImVec2 d = direction[i];
            const float cx = x+pad+arrow_w*.5f, cy = y+cell_h*.5f, r = 6*scale;
            draw->AddTriangleFilled({cx+r*d.x,cy+r*d.y}, {cx-r*(d.x+d.y),cy-r*(d.y-d.x)},
                                    {cx-r*(d.x-d.y),cy-r*(d.y+d.x)}, gold);
        }
        label(draw,{x+pad+arrow_w,y+(cell_h-19*scale)/2,key_w-arrow_w,20*scale},key,17*scale,tier.accent,true);
        const float text_x = x+key_w+pad, text_w = std::max(1.f,cell_w-key_w-2*pad);
        const int total = card["tier_total"].asInt();
        const float text_bottom = y + cell_h - (total > 1 ? 8*scale : 0);
        if (total > 1) draw_tier_bar(draw, {text_x, text_bottom+2*scale, text_w, 4*scale},
                                     card["tier_owned"].asInt(), total, tier.accent);
        const auto title = card["label"].asString();
        const float name_size = 16*scale;
        const float name_h = font(true)->CalcTextSizeA(name_size,10000,text_w,title.c_str()).y;
        const float text_y = y+pad;
        label(draw,{text_x,text_y,text_w,text_bottom-text_y},title,name_size,ivory,true,true);
        const float detail_y = text_y+name_h+2*scale;
        const auto detail = card["description"].asString();
        const float available = text_bottom-detail_y;
        if (font(false)->CalcTextSizeA(15*scale,10000,text_w,detail.c_str()).y <= available)
            label(draw,{text_x,detail_y,text_w,available},detail,15*scale,muted,false,true);
        audit["visible_cards"].append(card["id"]);
    }
    if (choice >= 0 && static_cast<unsigned>(choice) < cards.size()) {
        FriendlyProgression::Act(player.player_id,player.player_id,"reward",cards[choice]["id"].asString(),generation);
    }
}
// Only list items scroll. Navigation through a row can reach partially visible
// cards without ever moving the focus belonging to another local player.
Box screen_box(const Button& b, const Seat& seat) {
    Box rect = b.box;
    if (b.in_list) rect.y -= seat.scroll[b.column];
    return rect;
}
bool visible(const Button& b, const Panel& p, const Seat& seat) {
    if (!b.in_list) return true;
    Box box = screen_box(b,seat);
    const auto& list = p.list[b.column];
    return box.y < list.y+list.h && box.y+box.h > list.y;
}
const Button* selected(const Panel& p, const std::string& id) {
    for (const auto& b : p.buttons) if (b.id == id) return &b;
    return nullptr;
}
void navigate(const Panel& p, Seat& seat, int dx, int dy) {
    const Button* current = selected(p,seat.focus);
    if (!current) return;
    const Box from = screen_box(*current,seat);
    const Button* best = nullptr;
    float best_cost = std::numeric_limits<float>::max();
    bool best_leaves_list = false;
    for (const auto& b : p.buttons) {
        if (&b == current || b.id.compare(0,8,"heading_") == 0) continue;
        Box r = screen_box(b,seat);
        // Treat the clipped list as a single region when entering from a tab
        // or footer. Once inside, allow movement through the entire list.
        if ((!current->in_list || current->column != b.column) && !visible(b,p,seat)) continue;
        float x = r.x+r.w/2 - (from.x+from.w/2);
        float y = r.y+r.h/2 - (from.y+from.h/2);
        float along = dx ? dx*x : dy*y;
        float across = std::fabs(dx ? y : x);
        if (along < 1) continue;
        float cost = along + across*2.25f;
        if (current->in_list && b.in_list) {
            if (dy && b.column != current->column) continue;
            if (dx && b.column == current->column && std::abs(b.box.y-current->box.y) > 1) continue;
        } else if (current->in_list) {
            if (dx || (dy > 0 && b.id != "ready") || (dy < 0 && b.box.y >= p.list[current->column].y)) continue;
        } else if (across > along*3.5f) continue;
        // Finish traversing this column before leaving it for a fixed control.
        const bool leaves_list = current->in_list && !b.in_list;
        if (!best || leaves_list < best_leaves_list || (leaves_list == best_leaves_list && cost < best_cost)) {
            best = &b;
            best_cost = cost;
            best_leaves_list = leaves_list;
        }
    }
    if (!best) return;
    seat.focus = best->id;
    if (best->in_list) {
        const auto& list = p.list[best->column];
        float& scroll = seat.scroll[best->column];
        float top = best->box.y-list.y, bottom = top+best->box.h;
        if (top < scroll) scroll = top;
        else if (bottom > scroll+list.h) scroll = std::max(top,bottom-list.h);
    }
}
void shop(ImDrawList* draw, const PlayerState& player, const Json::Value& view, Box area, Seat& seat,
          const PlayerInput* input, bool mouse_owner, double now, Json::Value& audit) {
    ImGuiIO& io = ImGui::GetIO();
    Panel p = build_panel(seat,area,player,view,mouse_owner);
    const float s = p.scale;
    if (!selected(p,seat.focus)) {
        seat.focus = "ready";
        for (const auto& b : p.buttons) if (b.in_list && b.id.compare(0,8,"heading_") != 0) { seat.focus = b.id; break; }
    }
    const bool hover_mouse = mouse_owner && area.contains(io.MousePos);
    const Button* old_focus = selected(p,seat.focus);
    unsigned focused_column = old_focus && old_focus->in_list ? old_focus->column : 0;
    const float previous_scroll = seat.scroll[focused_column];
    const float scroll_axis = input_depth(input,"menu_scroll_down") - input_depth(input,"menu_scroll_up");
    seat.scroll[focused_column] += scroll_axis*std::min(io.DeltaTime,0.1f)*600*s;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) seat.drag_column = -1;
    for (unsigned c = 0; c < p.list.size(); ++c) {
        const auto& list = p.list[c];
        const float limit = std::max(0.f,p.total[c]-list.h);
        if (limit > 0 && list.h > 0) {
            const float thumb = std::min(list.h,std::max(14*s,list.h*list.h/p.total[c]));
            const float travel = list.h-thumb;
            const float thumb_y = list.y+seat.scroll[c]/limit*travel;
            Box rail{list.x+list.w-10*s,list.y,10*s,list.h};
            if (hover_mouse && list.contains(io.MousePos)) {
                seat.scroll[c] -= io.MouseWheel*60*s;
                if (rail.contains(io.MousePos) && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    seat.drag_column = c;
                    seat.drag_offset = io.MousePos.y >= thumb_y && io.MousePos.y < thumb_y+thumb ? io.MousePos.y-thumb_y : thumb*.5f;
                }
            }
            if (seat.drag_column == int(c) && travel > 0)
                seat.scroll[c] = limit*(io.MousePos.y-list.y-seat.drag_offset)/travel;
        }
        seat.scroll[c] = std::max(0.f,std::min(limit,seat.scroll[c]));
    }
    const auto& active_list = p.list[focused_column];
    auto readable = [&](const Button& button) {
        const Box r = screen_box(button,seat);
        const float exposed = std::min(r.y+r.h,active_list.y+active_list.h)-std::max(r.y,active_list.y);
        return exposed >= std::min(r.h,active_list.h)*0.5f;
    };
    if (seat.scroll[focused_column] != previous_scroll && old_focus && old_focus->in_list && !readable(*old_focus)) {
        const float anchor = seat.scroll[focused_column] > previous_scroll ? active_list.y : active_list.y+active_list.h;
        float distance = std::numeric_limits<float>::max();
        for (const auto& b : p.buttons) {
            if (!b.in_list || b.id.compare(0,8,"heading_") == 0 || b.column != focused_column || !readable(b)) continue;
            Box r = screen_box(b,seat);
            float d = std::abs(r.y+r.h/2-anchor) + std::abs(r.x-old_focus->box.x)*2;
            if (d < distance) { distance = d; seat.focus = b.id; }
        }
    }
    const float stick_x = input_depth(input,"right") - input_depth(input,"left");
    const float stick_y = input_depth(input,"down") - input_depth(input,"up");
    const float tilt = std::max(std::abs(stick_x), std::abs(stick_y));
    if (tilt < .3f) seat.stick_latched = false;
    int dx = int(input_depth(input,"menu_right") > .5f) - int(input_depth(input,"menu_left") > .5f);
    int dy = int(input_depth(input,"menu_down") > .5f) - int(input_depth(input,"menu_up") > .5f);
    if (dy) dx = 0;
    if (dx || dy) {
        if ((!seat.old_dx && !seat.old_dy) || now >= seat.next_move) {
            navigate(p,seat,dx,dy);
            seat.next_move = now + (seat.old_dx == dx && seat.old_dy == dy ? .28 : .65);
        }
    } else if (tilt >= .6f && !seat.stick_latched) {
        if (std::abs(stick_x) > std::abs(stick_y)) navigate(p,seat,stick_x > 0 ? 1 : -1,0);
        else navigate(p,seat,0,stick_y > 0 ? 1 : -1);
        seat.stick_latched = true;
    }
    seat.old_dx = dx; seat.old_dy = dy;
    const bool accept = input_depth(input,"menu_return") > 0.5f;
    const bool back = input_depth(input,"menu_cancel") > 0.5f;
    const auto& keys = Input::Instance()->getKeyboard();
    const bool typing = IsWritingOnlineChat() || io.WantTextInput || (mouse_owner && keys.isScancodeDown(SDL_SCANCODE_RETURN,KIMF_ANY));
    const auto shortcut = shop_shortcut(seat,keys,mouse_owner && !typing);
    const bool sell_floor = input_depth(input,"menu_shop_sell_floor") > .5f;
    const bool sell_pressed = !typing && (shortcut == SDL_SCANCODE_F || (sell_floor && !seat.sell_floor_down));
    seat.sell_floor_down = sell_floor;
    const bool reserved = mouse_owner && (keys.isScancodeDown(SDL_SCANCODE_RETURN,KIMF_ANY) ||
                                          keys.isScancodeDown(SDL_SCANCODE_KP_ENTER,KIMF_ANY) ||
                                          keys.isScancodeDown(SDL_SCANCODE_SPACE,KIMF_ANY));
    const bool accept_press = !typing && !sell_pressed && (shortcut == SDL_SCANCODE_E || (accept && !seat.accept_down && !reserved && shortcut == SDL_SCANCODE_UNKNOWN));
    if (back && !seat.back_down) {
        if (!seat.socket_menu.empty()) { seat.focus = seat.socket_menu; seat.socket_menu.clear(); }
        else if (seat.dropdown) { seat.reset_list(); seat.focus = "target"; }
        else seat.focus = "ready";
    }
    seat.accept_down = accept; seat.back_down = back;
    draw->AddRectFilled(area.min(), area.max(), ink);
    draw->AddLine(area.min(), {area.x+area.w,area.y}, gold, std::max(1.f,s));
    std::string title = "Upgrade shop";
    if (!view["shop_enabled"].asBool()) title = view["can_loop"].asBool() ? "Campaign complete" : "Waiting for players";

    const auto purchase = view["purchase_serial"].asUInt();
    if (purchase != seat.purchase_serial) {
        seat.purchase_serial = purchase;
        seat.purchase_until = purchase ? now + 2.5 : 0;
    }
    paint_heading(draw,p.heading);
    const int seconds = view["seconds_left"].asInt();
    const std::string clock = seconds >= 0 ? std::to_string(seconds)+"s" : "";
    label(draw,{p.heading.x,p.heading.y,p.heading.w-(clock.empty()?0:52*s),p.heading.h},view["spectating"].asBool() ? "Shared shop  /  Host is shopping" : title+"  /  "+player.playername,25*s,ivory,true);
    if (!clock.empty()) label(draw,{p.heading.x+p.heading.w-49*s,p.heading.y,49*s,p.heading.h},clock,22*s,gold,true);
    if (p.wallet.w) {
        balance(draw,seat.wallet,p.wallet,now,s);
        stats_column(draw,p.stats,view["stats"],s);
    }
    if (p.columns) {
        const bool can_buy = view["can_buy"].asBool();
        for (int c = 0; c <= int(can_buy); ++c) {
            const auto& list = p.list[c];
            label(draw,{list.x,list.y-23*s,list.w,23*s}, can_buy && c==0 ? "Upgrades" : "Equipment",18*s,ivory,true);
        }
    }
    bool mouse_delta = io.MousePos.x != seat.previous_mouse.x || io.MousePos.y != seat.previous_mouse.y;
    seat.previous_mouse = io.MousePos;
    bool clicked = mouse_owner && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    const Button* chosen = nullptr;
    audit["visible_cards"] = Json::Value(Json::arrayValue);
    const auto& grid = p.list[0];
    if (!p.empty_upgrades.empty()) {
        Box text = p.empty_text;
        text.y -= seat.scroll[0];
        draw->PushClipRect(grid.min(), grid.max(), true);
        label(draw, text, p.empty_upgrades, p.empty_font_size, muted, false, true);
        draw->PopClipRect();
        audit["empty_upgrades"] = p.empty_upgrades;
    }
    if (!p.sections.empty()) {
        draw->PushClipRect(grid.min(),grid.max(),true);
        for (const auto& section : p.sections) {
            const float sy = section.y-seat.scroll[0];
            audit["sections"].append(section.title);
            if (sy+25*s <= grid.y || sy >= grid.y+grid.h) continue;
            label(draw,{grid.x,sy,grid.w-12*s,24*s},section.title,17*s,ivory,true);
            const float left = grid.x + font(true)->CalcTextSizeA(17*s,10000,0,section.title).x+8*s;
            draw->AddLine({left,sy+11*s},{grid.x+grid.w-12*s,sy+11*s},IM_COL32(137,119,92,255),s);
        }
        draw->PopClipRect();
    }
    for (const auto& b : p.buttons) {
        if (!visible(b,p,seat)) continue;
        Box box = screen_box(b,seat);
        if (b.action == Action::Heal || b.action == Action::Ready || b.action == Action::ForceFinish)
            for (float edge : {box.x,box.y,box.x+box.w,box.y+box.h}) audit["action_rects"][b.id].append(edge);
        if (b.action == Action::SocketMenu || b.action == Action::Equip || b.action == Action::Sell)
            for (float edge : {box.x, box.y, box.x+box.w, box.y+box.h}) audit["weapon_rects"][b.id].append(edge);
        if (b.action == Action::EquipRace)
            for (float edge : {box.x, box.y, box.x+box.w, box.y+box.h}) audit["race_rects"][b.id].append(edge);
        const auto& list = p.list[b.column];
        if (b.in_list) draw->PushClipRect(list.min(),list.max(),true);
        if (b.id.compare(0,8,"heading_") == 0) {
            label(draw,box,b.title,17*s,ivory,true);
            draw->AddLine({box.x,box.y+box.h-2*s},{box.x+box.w,box.y+box.h-2*s},gold,s);
            draw->PopClipRect();
            continue;
        }
        bool hovered = hover_mouse && box.contains(io.MousePos) && (!b.in_list || list.contains(io.MousePos));
        if (hovered && mouse_owner && b.active && b.action == Action::SocketMenu && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            FriendlyProgression::Act(player.player_id, b.target, "equip_slot", b.id.substr(7,1)+":none");
            seat.socket_menu.clear();
            seat.focus = b.id;
        }
        if (hovered && (mouse_delta || clicked)) seat.focus = b.id;
        bool focused = seat.focus == b.id;
        const bool card = b.action == Action::Buy;
        if (card || b.action == Action::Heal) audit["visible_cards"].append(b.id);
        const Tier& tier = tiers[b.rarity];
        ImU32 surface = card ? tier.surface : focused ? IM_COL32(86,67,40,255) : IM_COL32(47,41,34,255);
        ImU32 border = focused || b.badge == "selected" ? gold : card ? tier.accent : IM_COL32(97,83,65,255);
        if (b.action == Action::Heal) {
            surface = IM_COL32(40,69,57,255);
            border = focused ? gold : green;
        }
        if (now < seat.purchase_until && b.id == view["purchase_key"].asString()) {
            surface = IM_COL32(86,79,40,255);
            border = gold;
        }
        draw->AddRectFilled(box.min(),box.max(),surface,3*s);
        draw->AddRect(box.min(),box.max(),border,3*s,0,focused ? 3*s : s);
        if (b.tier_total > 1) {
            draw_tier_bar(draw, {box.x+6*s, box.y+box.h-7*s, box.w-12*s, 4*s}, b.tier_owned, b.tier_total, tier.accent);
            box.h -= 8*s;
        }
        const ImU32 item_text = b.active ? ivory : IM_COL32(255,115,108,255);
        if (card && p.compact_cards) {
            const float edge = 5*s, icon = std::min(box.h-2*edge,box.w*.25f);
            draw_card_art(draw,{box.x+edge,box.y+edge,icon,box.h-2*edge},card_art(b.id,b.armor_material),tier.accent);
            const float tx = box.x+icon+2*edge, width = box.w-icon-3*edge;
            const float badge_h = 16*s, title_h = box.h-2*edge-badge_h;
            float title_size = 16*s;
            while (title_size > 12*s && font(true)->CalcTextSizeA(title_size,10000,width,b.title.c_str()).y > title_h)
                title_size -= s;
            label(draw,{tx,box.y+edge,width,title_h},b.title,title_size,item_text,true,true);
            label(draw,{tx,box.y+box.h-edge-badge_h,width,badge_h},b.badge+"   "+tier.name,13*s,b.active ? tier.accent : item_text);
        } else if (card) {
            const float edge = 9*s, content = box.w - 2*edge, art_h = box.h * 0.44f;
            draw_card_art(draw,{box.x+edge,box.y+edge,content,art_h},card_art(b.id, b.armor_material),tier.accent);
            const float title_y = box.y+edge+art_h+4*s, footer_y = box.y+box.h-32*s;
            label(draw,{box.x+edge,title_y,content,footer_y-title_y},b.title,21*s,item_text,true,true);
            draw->AddLine({box.x+edge,footer_y},{box.x+box.w-edge,footer_y},tier.accent);
            const float badge_size = std::min(16*s,content/std::max(1.f,font(true)->CalcTextSizeA(1,10000,0,b.badge.c_str()).x));
            const float cost_w = font(true)->CalcTextSizeA(badge_size,10000,0,b.badge.c_str()).x;
            label(draw,{box.x+edge,footer_y+5*s,content,24*s},b.badge,badge_size,
                  b.active ? IM_COL32(208,255,174,255) : item_text,true);
            const float tier_size = std::min(13*s,(content-cost_w-4*s)/std::max(1.f,font(false)->CalcTextSizeA(1,10000,0,tier.name).x));
            const float tier_w = font(false)->CalcTextSizeA(tier_size,10000,0,tier.name).x;
            if (tier_size >= 10*s)
                label(draw,{box.x+box.w-edge-tier_w,footer_y+6*s,tier_w+1,24*s},tier.name,tier_size,tier.accent);
        } else {
            const float edge = 6*s;
            const float size = std::min(18*s,(box.w-2*edge)/std::max(1.f,font(false)->CalcTextSizeA(1,10000,0,b.title.c_str()).x));
            label(draw,{box.x+edge,box.y+(box.h-size)*.5f,box.w-2*edge,box.h},b.title,size,b.unaffordable ? item_text : (b.active ? ivory : muted));
        }
        if (b.in_list) draw->PopClipRect();
        if (b.active && ((clicked && hovered) || (accept_press && focused))) chosen = &b;
    }
    for (unsigned c = 0; c < p.list.size(); ++c) {
        const auto& list = p.list[c];
        if (list.h <= 0 || p.total[c] <= list.h) continue;
        const float thumb = std::min(list.h,std::max(14*s,list.h*list.h/p.total[c]));
        const float y = list.y+seat.scroll[c]/(p.total[c]-list.h)*(list.h-thumb);
        draw->AddRectFilled({list.x+list.w-8*s,list.y},list.max(), IM_COL32(55,50,45,255),3*s);
        draw->AddRectFilled({list.x+list.w-8*s,y},{list.x+list.w,y+thumb},gold,3*s);
    }
    const Button* focus = selected(p,seat.focus);
    if (now < seat.purchase_until) audit["highlight_purchase"] = view["purchase_key"];
    const std::string note = now < seat.purchase_until ? "Purchased  /  " + view["purchase_label"].asString() : seat.notice_until > now ? seat.notice : focus ? focus->detail : "";
    label(draw,p.note,note,16*s,muted,false,true);
    audit["focus"] = seat.focus;
    audit["target"] = seat.target;
    audit["scroll"] = seat.scroll[0];
    audit["equipment_scroll"] = seat.scroll[1];
    audit["columns"] = p.columns;
    audit["page"] = !view["shop_enabled"].asBool() ? "ready" :
                    seat.page == Page::Shop ? "shop" : seat.page == Page::Loadout ? "equipment" : "team";
    audit["stats_drawn"] = p.wallet.w > 0;
    const bool heal = input_depth(input,"menu_shop_heal") > .5f;
    const bool ready = input_depth(input,"menu_shop_ready") > .5f;
    if (shortcut == SDL_SCANCODE_H || (heal && !seat.heal_down && !typing)) {
        if (view["shared"].asBool()) chosen = selected(p,"heal_all");
        else if (!view["spectating"].asBool())
            FriendlyProgression::Act(player.player_id,player.player_id,"heal_member","");
    }
    if (shortcut == SDL_SCANCODE_SPACE || (ready && !seat.ready_down && !typing)) chosen = selected(p,"ready");
    seat.heal_down = heal; seat.ready_down = ready;
    if (sell_pressed && view["can_sell_floor"].asBool() && view["floor_sale_count"].asInt() > 0 &&
        !view["spectating"].asBool()) {
        FriendlyProgression::Act(player.player_id,player.player_id,"sell_floor","");
    } else if (chosen) dispatch(*chosen,seat,player.player_id,view,now);
}
}
void Clear() {
    seats.clear();
    brush.clear();
    thumbnails.clear();
    layout = Json::Value(Json::arrayValue);
}
vec2 LayoutArenaScore(float left, float top, float width, float height) {
    const ImVec2 units = arena_units();
    if (units.x <= 0 || units.y <= 0 || width <= 0 || height <= 0) return {left, 1.0f};
    const unsigned screens = std::max(1u, Online::Instance()->LocalLobbyPlayerCount());
    const Box area = gameplay_viewport(0, screens, ImGui::GetIO().DisplaySize);
    const float ui_scale = gameplay_scale(area);
    const Box stats = gameplay_stats(area, ui_scale);
    const float margin = 12.0f * ui_scale;
    Box score{left * units.x, top * units.y, width * units.x, height * units.y};
    float scale = std::min({1.0f, (area.w - margin - score.x) / score.w,
                            ((config["show_stats_readout"].toBool() ? stats.y : gameplay_wallet(area, ui_scale).y) - margin - score.y) / score.h});
    // In a very short split viewport, put a tall roster alongside the stats
    // before shrinking its 36px type below 13px. Keep the upper-left anchor otherwise.
    if (config["show_stats_readout"].toBool() && scale < 0.36f) {
        const float beside = stats.x + stats.w + margin;
        const float beside_scale = std::min({1.0f, (area.w - margin - beside) / score.w,
                                             (gameplay_wallet(area, ui_scale).y - margin - score.y) / score.h});
        if (beside_scale > scale) {
            score.x = beside;
            scale = beside_scale;
        }
    }
    scale = std::max(0.0f, scale);
    arena_score = {score.x, score.y, score.w * scale, score.h * scale};
    arena_score_frame = ImGui::GetFrameCount();
    return {score.x / units.x, scale};
}

vec2 LayoutArenaAnnouncement(float top, float width, float height) {
    const ImVec2 units = arena_units();
    if (units.x <= 0 || units.y <= 0 || width <= 0 || height <= 0) return {top, 1.0f};
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float w = width * units.x, h = height * units.y;
    const float desired_y = top * units.y;
    const float left = (display.x - w) / 2.0f;
    std::vector<std::pair<float, float>> occupied;
    auto reserve = [&](const Box& box, float gap) {
        if (box.x < left + w && box.x + box.w > left)
            occupied.emplace_back(box.y - gap, box.y + box.h + gap);
    };
    if (arena_score_frame == ImGui::GetFrameCount()) reserve(arena_score, 4.0f);
    const unsigned screens = std::max(1u, Online::Instance()->LocalLobbyPlayerCount());
    for (unsigned i = 0; i < screens; ++i) {
        const Box area = gameplay_viewport(i, screens, display);
        const float scale = gameplay_scale(area);
        if (config["show_stats_readout"].toBool()) reserve(gameplay_stats(area, scale), 6 * scale);
        reserve(gameplay_wallet(area, scale), 6 * scale);
    }
    // Fit the measured lines into the nearest free vertical interval. Prefer
    // their original size and baseline whenever there is room.
    occupied.emplace_back(display.y, display.y);
    std::sort(occupied.begin(), occupied.end());
    float available_top = 0.0f, best_y = desired_y, best_scale = 0.0f;
    for (const auto& interval : occupied) {
        const float end = std::min(interval.first, display.y);
        if (end > available_top) {
            const float scale = std::min(1.0f, (end - available_top) / h);
            const float y = std::max(available_top, std::min(desired_y, end - h * scale));
            if (scale > best_scale || (scale == best_scale && std::abs(y - desired_y) < std::abs(best_y - desired_y))) {
                best_scale = scale;
                best_y = y;
            }
        }
        available_top = std::max(available_top, interval.second);
    }
    arena_announcement = {(display.x - w * best_scale) / 2, best_y, w * best_scale, h * best_scale};
    arena_announcement_frame = ImGui::GetFrameCount();
    return {best_y / units.y, best_scale};
}

const Json::Value& Inspect() { return layout; }

void Draw(Engine& engine) {
    layout = Json::Value(Json::arrayValue);
    Online* online = Online::Instance();
    if (!FriendlyProgression::Enabled() || !online->IsActive() || online->LobbyWaiting()) { Clear(); return; }
    if (!engine.IsLevelLoaded() || !ImGui::GetCurrentContext() || Graphics::Instance()->media_mode()) {
        for (auto& entry : seats) entry.second.reward_generation = 0;
        return;
    }
    const auto* scene = engine.GetSceneGraph();
    if (scene->level->showing_results) return;
    if (FriendlyProgression::ShopOpen()) {
        if (!brush.valid() && FindFilePath("Data/Textures/ui/menus/main/brushStroke.png", kAnyPath, false).isValid())
            brush = engine.GetAssetManager()->LoadSync<TextureAsset>("Data/Textures/ui/menus/main/brushStroke.png", PX_NOMIPMAP|PX_NOCONVERT|PX_NOREDUCE, 0);
        if (brush.valid()) Textures::Instance()->EnsureInVRAM(brush);
    }
    const auto display = ImGui::GetIO().DisplaySize;
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    const double now = ImGui::GetTime();
    Input* devices = Input::Instance();
    const unsigned count = std::max(1u,online->LocalLobbyPlayerCount());
    std::set<uint32_t> present;
    for (const auto& player : online->GetLocalPlayerStates()) {
        if (player.is_bot) continue;
        if (online->IsHosting() && FriendlyProgression::ShopOpen() && online->ModeSetting("progression_shared") &&
            online->ModeSetting("progression_shop") && !online->IsLobbyHost(player.player_id)) continue;
        present.insert(player.player_id);
        Seat& seat = seats[player.player_id];
        if (seat.target == UINT32_MAX) seat.target = player.player_id;
        auto view = FriendlyProgression::View(player.player_id,online->ModeSetting("progression_shared") ? player.player_id : seat.target);
        if (!view["enabled"].asBool()) continue;
        const bool spectator = online->IsClient() && FriendlyProgression::ShopOpen() &&
            view["shared"].asBool() && view["shop_enabled"].asBool() && !view["reward_pending"].asBool();
        if (spectator) {
            view = FriendlyProgression::View(online->LobbyHostPlayerID(),online->LobbyHostPlayerID());
            view["spectating"] = true;
            view["can_force_finish"] = view["can_loop"] = view["reward_pending"] = false;
        }
        // A Survival battery's reward hand is the first part of that seat's intermission.
        const bool battery_reward = view["shop_open"].asBool() && online->IsSurvivalMode() && view["reward_pending"].asBool();
        bool open = view["shop_open"].asBool() && !battery_reward;
        const bool full_shop = open && (!spectator || count == 1) && view["shared"].asBool() && view["shop_enabled"].asBool();
        Box area = full_shop ? Box{0,0,display.x,display.y} : gameplay_viewport(std::max(0,player.screen-1),count,display);
        const vec2 inset = DifficultyHUD::ShopInset(player.player_id);
        if (!full_shop) area.w -= inset.x();
        if (!full_shop) area.h -= inset.y();
        if (area.w < 1 || area.h < 1) continue;
        const int actual = devices->GetLocalPlayerInputID(player.local_index);
        const PlayerInput* input = devices->GetController(actual);
        const bool keyboard_owner = int(player.local_index) == devices->LocalKeyboardPlayerIndex();
        const bool personal_menu = !battery_reward && engine.PlayerHasMenu(actual);
        const bool display_reward = !open && view["reward_pending"].asBool() &&
            !engine.waiting_for_input_ && !engine.paused && !personal_menu &&
            !online->TimeFrozen() && !online->CoopCutscene() && !online->RemoteCutsceneActive() &&
            scene->map_editor->state_ == MapEditor::kInGame &&
            !scene->level->HasScriptFocus() && !scene->level->DialogueCameraControl();
        if (!display_reward) seat.reward_generation = 0;
        seat.wallet.update(view,now);
        if (open && !seat.shopping) {
            seat.purchase_serial = 0;
            seat.purchase_until = 0;
            seat.next_shop_key = devices->getKeyboard().keycode_input_buffer_sequence_counter;
            seat.target = player.player_id;
            seat.page = view["can_buy"].asBool() ? Page::Shop : Page::Loadout;
            seat.reset_list();
            seat.accept_down = input_depth(input,"menu_return") > 0.5f;
            seat.heal_down = input_depth(input,"menu_shop_heal") > .5f;
            seat.ready_down = input_depth(input,"menu_shop_ready") > .5f;
            seat.sell_floor_down = input_depth(input,"menu_shop_sell_floor") > .5f;
            seat.back_down = input_depth(input,"menu_cancel") > 0.5f;
        }
        seat.shopping = open;
        Json::Value audit;
        audit["actor"] = player.player_id;
        audit["screen"] = player.screen;
        audit["shop"] = open;
        audit["spectating"] = spectator;
        audit["display_held"] = seat.wallet.held;
        audit["display_pooled"] = seat.wallet.pool;
        audit["green_max"] = seat.wallet.projected_held();
        audit["purple_max"] = seat.wallet.encounter_expected;
        audit["green_fraction"] = seat.wallet.held_fraction();
        audit["purple_fraction"] = seat.wallet.pooled_fraction();
        audit["stats"] = view["stats"];
        if (open) {
            bool valid = false;
            for (const auto& target : view["targets"]) valid |= target["id"].asUInt() == seat.target;
            if (!valid) seat.target = player.player_id;
        }
        draw->PushClipRect(area.min(),area.max(),true);
        if (open) shop(draw,player,view,area,seat,input,keyboard_owner,now,audit);
        else if (!engine.waiting_for_input_ && !personal_menu) {
            const float s = gameplay_scale(area);
            const Box wallet = gameplay_wallet(area,s);
            balance(draw,seat.wallet,wallet,now,s);
            const Box stats = gameplay_stats(area, s, stats_rows(view["stats"]));
            if (config["show_stats_readout"].toBool()) stats_column(draw,stats,view["stats"],s,false);
            if (display_reward) checkpoint_reward(draw,area,player,seat,view,keyboard_owner,audit);
            for (float value : {stats.x, stats.y, stats.x+stats.w, stats.y+stats.h}) audit["stats_rect"].append(value);
            if (arena_score_frame == ImGui::GetFrameCount())
                for (float value : {arena_score.x, arena_score.y, arena_score.x+arena_score.w, arena_score.y+arena_score.h})
                    audit["arena_score_rect"].append(value);
            if (arena_announcement_frame == ImGui::GetFrameCount())
                for (float value : {arena_announcement.x, arena_announcement.y, arena_announcement.x+arena_announcement.w, arena_announcement.y+arena_announcement.h})
                    audit["arena_announcement_rect"].append(value);
            audit["stats_drawn"] = config["show_stats_readout"].toBool();
        }
        draw->PopClipRect();
        layout.append(audit);
    }
    for (auto it=seats.begin(); it!=seats.end(); ) {
        if (!present.count(it->first)) it = seats.erase(it);
        else ++it;
    }
}
}
