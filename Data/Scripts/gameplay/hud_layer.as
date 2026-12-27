//-----------------------------------------------------------------------------
//           Name: gameplay/hud_layer.as
//    Description: The HUD's text and brushstrokes in the game's own style: the
//                 menus' IMGUI (game fonts with their shadow, the brushstroke
//                 texture), placed every frame in screen pixels. The HUD's shapes
//                 (bars, icons, the minimap) stay ImGui draw lists, drawn above.
//                 Stock 1.4 has every call used here.
//
//                 Each frame: HudLayerBegin(), then HudText()/HudBrush() for what
//                 is shown, then HudLayerEnd() (hides the rest, lays out, draws).
//                 A label that is new or in another font waits one frame hidden: its
//                 size is known only after the layout (no jump into place).
//-----------------------------------------------------------------------------

const int kHudFontHead = 0;   // edosz small caps: headings ("Objective"), damage numbers
const int kHudFontText = 1;   // Lato: names, lines
const int kHudFontSmall = 2;  // Lato, smaller: distances, styles, the tally
const int kHudFontNumber = 3; // edosz, big: damage numbers

const int kHudLeft = 0;
const int kHudCentre = 1;
const int kHudRight = 2;

const string kHudBrush = "Textures/OvergrowthOnline/ui/brush.png";  // (white: tinted)

class HudItem {
    IMText@ text;
    IMImage@ image;
    string name;
    string shown;
    string font_name;
    int font_size = 0;
    bool used = false;
    bool was_used = false; // in the frame before
    bool fresh = true;     // text or font changed: hidden until measured
}

IMGUI@ hud_gui;
IMContainer@ hud_root;
array<HudItem@> hud_items;
dictionary hud_item_index;
int hud_item_count = 0;
vec2 hud_gui_screen(0.0f, 0.0f);
float hud_layer_scale = -1.0f;

// What the game draws a screen pixel as in GUI space (2560 wide)
vec2 HudToGui(const vec2 &in screen) {
    // (its middle 16:9 on a wider screen)
    float side = (float(GetScreenWidth()) - screenMetrics.screenSize.x) * 0.5f;
    return vec2((hud_origin.x + screen.x - side) / screenMetrics.GUItoScreenXScale, (hud_origin.y + screen.y) / screenMetrics.GUItoScreenYScale);
}

float HudGuiToScreen() {
    return screenMetrics.GUItoScreenXScale;
}

float hud_text_size = 1.0f;

// The fonts' sizes: a 1440 high screen's pixels, times the player's sizes (Settings, HUD)
int HudFontSize(int font) {
    float base = font == kHudFontHead ? 34.0f : font == kHudFontText ? 28.0f : font == kHudFontSmall ? 24.0f : 52.0f;
    float gui = hud_size_height / 1440.0f / max(0.01f, screenMetrics.GUItoScreenYScale);
    return max(8, int(base * hud_scale * hud_part * hud_text_size * gui + 0.5f));
}

// Game fonts have Latin letters only: other text (a Cyrillic nickname) in Lato,
// the font of the game's dialogue
bool HudPlainText(const string &in text) {
    for(uint i = 0; i < text.length(); ++i) {
        if(text[i] >= 128) {
            return false;
        }
    }
    return true;
}

string HudFontName(int font, const string &in text) {
    if(!HudPlainText(text)) {
        return "Lato-Regular";
    }
    return (font == kHudFontHead || font == kHudFontNumber) ? "edosz" : "Lato-Regular";
}

void HudLayerSetUp() {
    vec2 screen(GetScreenWidth(), GetScreenHeight());

    if(hud_gui !is null && screen.x == hud_gui_screen.x && screen.y == hud_gui_screen.y && hud_layer_scale == hud_scale) {
        return;
    }

    if(hud_gui is null) {
        @hud_gui = CreateIMGUI();
    } else {
        hud_gui.clear();
    }

    hud_gui.setHeaderHeight(0);
    hud_gui.setFooterHeight(0);
    hud_gui.setup();
    IMContainer root(screenMetrics.GUISpace.x, screenMetrics.GUISpace.y);
    @hud_root = root;
    hud_gui.getMain().setElement(root);
    hud_items.resize(0);
    hud_item_index.deleteAll();
    hud_item_count = 0;
    hud_gui_screen = screen;
    hud_layer_scale = hud_scale;
}

string HudItemKey(const string &in part) {
    return hud_view == 0 ? part : hud_view + ":" + part;
}

HudItem@ HudItemFor(const string &in part, bool image) {
    string key = HudItemKey(part);
    HudItem@ item;

    if(hud_item_index.get(key, @item)) {
        return item;
    }

    @item = HudItem();
    item.name = "hud" + (hud_item_count++);

    if(image) {
        IMImage brush(kHudBrush);
        brush.setClip(false);
        @item.image = brush;
        hud_root.addFloatingElement(brush, item.name, vec2(0.0f), 1);
    } else {
        IMText text("", FontSetup("Lato-Regular", 28, vec4(1.0f), true));
        @item.text = text;
        hud_root.addFloatingElement(text, item.name, vec2(0.0f), 3);
    }

    hud_items.insertLast(item);
    hud_item_index.set(key, @item);
    return item;
}

void HudLayerBegin() {
    HudLayerSetUp();

    for(uint i = 0; i < hud_items.length(); ++i) {
        hud_items[i].was_used = hud_items[i].used;
        hud_items[i].used = false;
    }
}

// A line of text this frame. at: in screen pixels, the top of the text; its left
// edge, middle or right edge by align. Returns its size in screen pixels (zero the
// frame it first shows).
vec2 HudText(const string &in key, const string &in text, int font, const vec2 &in at, int align, const vec4 &in color) {
    if(text == "") {
        return vec2(0.0f);
    }

    HudItem@ item = HudItemFor("t:" + key, false);
    string font_name = HudFontName(font, text);
    int font_size = HudFontSize(font);

    if(font_name != item.font_name || font_size != item.font_size) {
        item.text.setFont(FontSetup(font_name, font_size, vec4(1.0f), true));
        item.font_name = font_name;
        item.font_size = font_size;
        item.fresh = true;
    }

    if(text != item.shown) {
        item.text.setText(text);
        // (a number that counts stays in sight, placed by its last size for this frame)
        if(item.shown == "" || !item.was_used) item.fresh = true;
        item.shown = text;
    }

    item.used = true;
    vec2 size = item.fresh ? vec2(0.0f) : item.text.getSize() * HudGuiToScreen();
    vec2 left = at;

    if(align == kHudCentre) {
        left.x -= size.x * 0.5f;
    } else if(align == kHudRight) {
        left.x -= size.x;
    }

    item.text.setColor(color);
    // The shared IMGUI text layer has no per-viewport scissor. Never paint
    // a name or a damage number across the edge of another player's view.
    bool inside = hud_histories.length() <= 1 || (left.x >= 0.0f && left.y >= 0.0f &&
                  left.x + size.x <= hud_w && left.y + size.y <= hud_h);
    item.text.setVisible(inside && !item.fresh && color.a > 0.01f);
    hud_root.moveElement(item.name, HudToGui(left));
    return size;
}

// How big a text will be (the label keyed `key` measures it; zero until it has)
vec2 HudTextSize(const string &in key, const string &in text, int font) {
    HudItem@ item;

    if(!hud_item_index.get(HudItemKey("t:" + key), @item) || item.fresh || item.shown != text ||
            item.font_name != HudFontName(font, text) || item.font_size != HudFontSize(font)) {
        return vec2(0.0f);
    }

    return item.text.getSize() * HudGuiToScreen();
}

// The game's brushstroke behind something: a to b in screen pixels
void HudBrush(const string &in key, const vec2 &in a, const vec2 &in b, const vec4 &in color) {
    HudItem@ item = HudItemFor("b:" + key, true);
    item.used = true;
    item.fresh = false;
    vec2 ga = HudToGui(vec2(max(0.0f, a.x), max(0.0f, a.y)));
    vec2 gb = HudToGui(vec2(min(hud_w, b.x), min(hud_h, b.y)));
    item.image.setSize(vec2(max(1.0f, gb.x - ga.x), max(1.0f, gb.y - ga.y)));
    item.image.setColor(color);
    item.image.setVisible(color.a > 0.01f);
    hud_root.moveElement(item.name, ga);
}

// The height of a font's line in screen pixels
float HudLineHeight(int font) {
    return float(HudFontSize(font)) * 1.15f * screenMetrics.GUItoScreenYScale;
}

void HudLayerEnd() {
    if(hud_gui is null) {
        return;
    }

    for(uint i = 0; i < hud_items.length(); ++i) {
        HudItem@ item = hud_items[i];

        if(!item.used) {
            if(item.text !is null) {
                item.text.setVisible(false);
            } else {
                item.image.setVisible(false);
            }
        }
    }

    hud_gui.update();  // (the layout: sizes of new and changed text)
    hud_gui.render();

    for(uint i = 0; i < hud_items.length(); ++i) {
        if(hud_items[i].text !is null && hud_items[i].used) {
            hud_items[i].fresh = false;
        }
    }
}

// Nothing shown (HUD off, the editor, a cutscene): every item hidden
void HudLayerHide() {
    if(hud_gui is null) {
        return;
    }

    for(uint i = 0; i < hud_items.length(); ++i) {
        hud_items[i].used = false;
    }

    HudLayerEnd();
}
