// Copyright (c) 2026 crxhvrd. All rights reserved except as licensed.
// SPDX-License-Identifier: LicenseRef-PolyForm-Strict-1.0.0
// Not open source. PolyForm Strict 1.0.0 with additional permissions: see LICENSES/README.md
// Do not copy, port or rewrite this file, in any programming language, for another project without permission.

// The menus' look, included by menu_common.as: a soft shade at the left with the game beside it,
// painted titles, plain lines of text, a red brush stroke behind the one chosen, ochre values.
// Sizes are in the menus' space, 2560 wide (1440 high at 16:9). Its pictures are white and tinted
// here (Tools/make_menu_textures.py).

const vec4 kInkBone = HexColor("#E9E1D2");   // titles
const vec4 kInkLine = HexColor("#CFC5B3");   // lines
const vec4 kInkSoft = HexColor("#B9AD98");   // notes
const vec4 kInkFaint = HexColor("#6E665A");  // can't be chosen
const vec4 kInkValue = HexColor("#E3B45A");  // values
const vec4 kInkRust = HexColor("#8E2F1C");   // the chosen one
const vec4 kInkFill = HexColor("#B5432A");   // a slider's filled part
const vec4 kInkDark = HexColor("#0E0C0A");

const string kInkPath = "Textures/OvergrowthOnline/ui/";
const string kInkBrush = kInkPath + "brush.png";
const string kInkPlate = kInkPath + "plate.png";
const string kInkChevron = kInkPath + "chevron.png";

FontSetup ink_title_font("edosz", 112, kInkBone, true);
FontSetup ink_note_font("Lato-Regular", 29, kInkSoft, true);
FontSetup ink_tile_font("Lato-Regular", 27, kInkLine, true);
FontSetup ink_pad_font("Lato-Regular", 40, kInkBone, true);
FontSetup ink_key_font("Lato-Regular", 28, kInkBone, true);

const float kInkLeft = 128.0f;       // the text's left edge
const float kInkTop = 105.0f;
const float kInkIndent = 10.0f;      // a line's text in its line
const float kInkRow = 960.0f;        // a row of options
const float kInkRowHeight = 62.0f;
const float kInkRowValue = 490.0f;   // where its value or its bar begins
const float kInkColumn = 470.0f;     // one of two columns of ticks

// (one for all: each element keeps its own state)
IMMouseOverFadeIn ink_brush_in(90, inSineTween, 1.0f);
IMMouseOverFadeIn ink_brush_dim(90, inSineTween, 0.45f);  // (beside the one that is chosen)
IMMouseOverFadeIn ink_row_in(90, inSineTween, 0.55f);
IMMouseOverPulseColor ink_text_over(vec4(1.0f), vec4(1.0f), 5.0f);
IMMouseOverPulseColor ink_plate_solid(kInkRust, kInkRust, 5.0f);  // (in a list, over what is behind it)
IMMouseOverPulseColor ink_plate_over(vec4(kInkRust.x, kInkRust.y, kInkRust.z, 0.8f), vec4(kInkRust.x, kInkRust.y, kInkRust.z, 0.8f), 5.0f);

vec4 InkAlpha(vec4 color, float alpha) {
    return vec4(color.x, color.y, color.z, alpha);
}

// (the game's own fonts have no Cyrillic, nor most of what players call themselves)
FontSetup InkFont(const string &in text, FontSetup base) {
    for(uint i = 0; i < text.length(); ++i) {
        if(text[i] == 0xEE) i += 2;  // (a controller's button: in every font)
        else if(text[i] >= 128) return FontSetup("Lato-Regular", int(base.size * 0.86f), base.color, base.shadowed);
    }
    return base;
}

// About how wide a text in Lato is (a text's own size isn't known until it is on the screen)
float InkWidth(const string &in text, float size) {
    float width = 0.0f;
    for(uint i = 0; i < text.length(); ++i) {
        if(text[i] == 0xEE) {  // (a controller's button)
            width += 1.0f;
            i += 2;
            continue;
        }
        string c = text.substr(i, 1);
        width += "iljI.,:;'| ".findFirst(c) >= 0 ? 0.25f : "ftr()-".findFirst(c) >= 0 ? 0.37f : "mwMW".findFirst(c) >= 0 ? 0.86f :
            "ABCDEFGHJKLNOPQRSTUVXYZ".findFirst(c) >= 0 ? 0.67f : (text[i] & 0xC0) == 0x80 ? 0.1f : 0.54f;
    }
    return width * size;
}

// Of a wider screen than 16:9, what is left of the menus at each side
float InkSide() {
    return max(0.0f, (float(GetScreenWidth()) / float(max(1, GetScreenHeight())) - 16.0f / 9.0f) * screenMetrics.GUISpace.x * 9.0f / 16.0f * 0.5f);
}

// How the screens of the main menu are shaded (setBackGround)
float ink_shade_width = 1600.0f;
float ink_shade_dim = 0.35f;

// Behind a menu: dark at the left, gone at width; dim darkens the rest too
void InkShade(float width, float dim = 0.0f) {
    IMContainer@ layer = imGUI.getBackgroundLayer(0);
    layer.removeElement("ink_dim");  // (a menu after another)
    layer.removeElement("ink_shade");
    // (pictures that skip the fitting are sized in the screen's pixels)
    float px = screenMetrics.GUItoScreenXScale;
    vec2 size = vec2(width + InkSide(), screenMetrics.GUISpace.y) * px + vec2(0.0f, 1.0f);
    if(dim > 0.0f) {
        IMImage all(kInkPlate);
        all.setSkipAspectFitting(true);
        all.setSize(vec2((screenMetrics.GUISpace.x + 2.0f * InkSide() + 4.0f) * px, size.y));
        all.setColor(InkAlpha(kInkDark, dim));
        layer.addFloatingElement(all, "ink_dim", vec2(0.0f), 2);
    }
    IMImage shade(kInkPath + "shade.png");
    shade.setSkipAspectFitting(true);
    shade.setSize(size);
    shade.setColor(kInkDark);
    layer.addFloatingElement(shade, "ink_shade", vec2(0.0f), 3);
}

// A whole screen to put things in at their places
IMContainer@ InkScreen() {
    IMContainer screen(screenMetrics.GUISpace.x, screenMetrics.GUISpace.y);
    imGUI.getMain().setAlignment(CALeft, CATop);
    imGUI.getMain().setElement(screen);
    return screen;
}

void InkTitle(IMContainer@ screen, const string &in title, const string &in under = "") {
    IMText head(title, InkFont(title, ink_title_font));
    screen.addFloatingElement(head, "ink_title", vec2(kInkLeft, kInkTop), 3);
    if(under != "") {
        IMText line(under, ink_note_font);
        screen.addFloatingElement(line, "ink_under", vec2(kInkLeft + 4.0f, kInkTop + 124.0f), 3);
    }
}

// The keys that do something here, along the bottom: "Esc", "Back", "Tab", "Hide the menu"...
// own: the screen's own row, changed with the device in use (pad_menu.as)
void InkKeys(IMContainer@ screen, const array<string> &in keys, bool own = true) {
    if(own) {
        @pad_keys_screen = screen;
        pad_keys = keys;
        pad_shown_kind = PadShownKind();
    }
    bool pad = PadShownKind() != 0;
    IMDivider row("ink_keys", DOHorizontal);
    row.setAlignment(CALeft, CACenter);
    for(uint i = 0; i + 1 < keys.length(); i += 2) {
        if(!pad && keys[i] == "LB RB") continue;
        if(row.getContainerCount() > 0) row.appendSpacer(34.0f);
        string button = pad ? PadKeyName(keys[i]) : "";
        if(button != "") {
            IMText icon(button, ink_pad_font);
            icon.setZOrdering(4);
            row.append(icon);
            row.appendSpacer(12.0f);
            IMText does(keys[i + 1], ink_note_font);
            does.setZOrdering(4);
            row.append(does);
            continue;
        }
        IMText key(keys[i], ink_key_font);
        key.setZOrdering(4);
        float width = max(44.0f, InkWidth(keys[i], 28.0f) + 24.0f);
        IMContainer cap(width, 42.0f);
        cap.setAlignment(CACenter, CACenter);
        IMImage plate(kInkPlate);
        plate.setSize(vec2(width, 42.0f));
        plate.setColor(InkAlpha(kInkBone, 0.16f));
        cap.addFloatingElement(plate, "plate", vec2(0.0f), 3);
        cap.setElement(key);
        row.append(cap);
        row.appendSpacer(12.0f);
        IMText what(keys[i + 1], ink_note_font);
        what.setZOrdering(4);
        row.append(what);
    }
    screen.addFloatingElement(row, "ink_keys", own ? vec2(kInkLeft, screenMetrics.GUISpace.y - 96.0f) :
                              vec2(screen.getSizeX() - 520.0f, screen.getSizeY() - 96.0f), 4);
}

// ---- lines ---------------------------------------------------------------------------------

// A line that is chosen: the brush behind it while the mouse or the keyboard is on it (on: always)
class InkLine {
    IMContainer@ box;
    IMImage@ brush;
    IMText@ label;

    bool one_of_many = false;

    InkLine(const string &in text, float width, float height, FontSetup font, bool on = false, int z = 1) {
        @box = IMContainer(width, height);
        box.setAlignment(CALeft, CACenter);
        @brush = IMImage(kInkBrush);
        float over = height * 0.10f;
        brush.setSize(vec2(width + height * 0.9f, height + 2.0f * over));
        brush.setClip(false);
        box.addFloatingElement(brush, "brush", vec2(height * -0.82f + kInkIndent, -over), z);

        IMDivider holder(DOHorizontal);
        holder.setAlignment(CALeft, CACenter);
        holder.setZOrdering(z + 2);
        holder.appendSpacer(kInkIndent);
        @label = IMText(text, InkFont(text, font));
        label.setZOrdering(z + 2);
        label.addMouseOverBehavior(ink_text_over, "");
        holder.append(label);
        box.setElement(holder);
        box.sendMouseOverToChildren(true);
        SetOn(on);
    }

    // One of several of which one is on: the pointer lights the others less
    void OneOfMany() {
        one_of_many = true;
        SetOn(false);
    }

    void SetOn(bool on) {
        brush.removeMouseOverBehavior("light");
        brush.addMouseOverBehavior(one_of_many && !on ? ink_brush_dim : ink_brush_in, "light");
        brush.setColor(InkAlpha(kInkRust, on ? 1.0f : 0.0f));
        label.setColor(on ? vec4(1.0f) : kInkLine);
    }
}

// The keyboard's choice: the element shows it itself, no frame around it
void InkChoice(IMElement@ element, IMMessage@ message) {
    AddControllerItem(element, message);
    element.controllerItem.skip_show_border = true;
}

// ---- tiles ---------------------------------------------------------------------------------

// A small faint plate with a word, and an icon over it if it has one; the chosen one is red
IMContainer@ InkTile(const string &in text, IMMessage@ message, float width, float height, bool on, const string &in icon = "") {
    IMContainer box(width, height);
    box.setAlignment(CACenter, CACenter);
    IMImage plate(kInkPlate);
    plate.setSize(vec2(width, height));
    plate.setColor(on ? kInkRust : InkAlpha(kInkBone, 0.10f));
    plate.addMouseOverBehavior(ink_plate_over, "");
    box.addFloatingElement(plate, "plate", vec2(0.0f), 1);

    IMDivider inside(DOVertical);
    inside.setAlignment(CACenter, CACenter);
    inside.setZOrdering(3);
    if(icon != "") {
        IMImage picture(icon);
        picture.scaleToSizeX(76.0f);
        picture.setColor(on ? vec4(1.0f) : kInkLine);
        picture.setZOrdering(3);
        picture.addMouseOverBehavior(ink_text_over, "");
        inside.append(picture);
    }
    IMText label(text, InkFont(text, ink_tile_font));
    label.setColor(on ? vec4(1.0f) : kInkLine);
    label.setZOrdering(3);
    label.addMouseOverBehavior(ink_text_over, "");
    inside.append(label);
    box.setElement(inside);

    box.sendMouseOverToChildren(true);
    box.addLeftMouseClickBehavior(IMFixedMessageOnClick(message), "");
    AddControllerItem(box, message);  // (framed: the chosen one is red already)
    return box;
}

// Tiles in rows, over the whole width; icons: one for each, or none
void InkTiles(IMDivider@ parent, const array<string> &in names, array<IMMessage@>@ messages, int columns, int selected,
              float width, float height, const array<string> &in icons = array<string>()) {
    const float gap = height > 100.0f ? 16.0f : 10.0f;
    float each = (width - gap * (columns - 1)) / float(columns);
    IMDivider@ row;
    for(uint i = 0; i < names.length(); ++i) {
        if(int(i) % columns == 0) {
            IMDivider line("ink_tiles" + i, DOHorizontal);
            @row = line;
            parent.append(row);
            parent.appendSpacer(gap);
        } else {
            row.appendSpacer(gap);
        }
        row.append(InkTile(names[i], messages[i], each, height, int(i) == selected, i < icons.length() ? icons[i] : ""));
    }
    // (a last row that isn't full stays at the left)
    int missing = (columns - int(names.length()) % columns) % columns;
    if(row !is null && missing > 0) row.appendSpacer((each + gap) * missing);
}

// ---- rows of options -----------------------------------------------------------------------

// A row: its name at the left, lit while the mouse or the keyboard is on it
// What lights up in the rows of the page; not while a list is open over them
array<IMElement@> ink_row_lights;

void InkRowsQuiet(bool quiet) {
    for(uint i = 0; i < ink_row_lights.length(); ++i) ink_row_lights[i].setPauseBehaviors(quiet);
}

IMContainer@ InkRow(const string &in text, float width = kInkRow, float height = kInkRowHeight, const string &in mark = "") {
    IMContainer row(width, height);
    row.setAlignment(CALeft, CACenter);
    IMImage lit(kInkBrush);
    lit.setSize(vec2(width + 60.0f, height));
    lit.setColor(InkAlpha(kInkRust, 0.0f));
    lit.setClip(false);
    lit.addMouseOverBehavior(ink_row_in, "");
    ink_row_lights.insertLast(lit);
    row.addFloatingElement(lit, "lit", vec2(-36.0f, 0.0f), 0);
    if(text != "") {
        IMDivider name(DOHorizontal);
        name.setAlignment(CALeft, CACenter);
        name.setZOrdering(2);
        IMText label(text, InkFont(text, button_font_small));
        label.setZOrdering(2);
        label.addMouseOverBehavior(ink_text_over, "");
        ink_row_lights.insertLast(label);
        name.append(label);
        if(mark != "") {
            name.appendSpacer(8.0f);
            IMText star(mark, small_font);
            star.setColor(kInkValue);
            star.setZOrdering(2);
            name.append(star);
        }
        row.setElement(name);
    }
    row.sendMouseOverToChildren(true);
    return row;
}

// Text at the right end of a box
IMContainer@ InkValue(IMText@ text, float width, float height) {
    IMContainer box(width, height);
    box.setAlignment(CARight, CACenter);
    text.setColor(kInkValue);
    text.setZOrdering(2);
    box.setElement(text);
    return box;
}

// A slider's bar: thin, filled to its slanted handle; track: a picture instead of the plain bar.
// Pressed anywhere on it, the handle goes there (UpdateMovingSlider)
class InkBar {
    IMContainer@ box;
    IMImage@ knob;
    IMImage@ fill;

    InkBar(float width, float height, const string &in track = "") {
        @box = IMContainer(width, height);
        box.setName("slider_container");
        const float thick = 11.0f;
        const float top = (height - thick) * 0.5f;
        IMImage line(track == "" ? kInkPlate : track);
        line.setSize(vec2(width, thick));
        line.setColor(track == "" ? InkAlpha(kInkBone, 0.24f) : vec4(1.0f));
        box.addFloatingElement(line, "track", vec2(0.0f, top), 1);
        if(track == "") {
            @fill = IMImage(kInkPlate);
            fill.setSize(vec2(1.0f, thick));
            fill.setColor(kInkFill);
            box.addFloatingElement(fill, "fill", vec2(0.0f, top), 2);
        }
        @knob = IMImage(kInkPath + "knob.png");
        knob.setSize(vec2(26.0f, 39.0f));
        knob.setColor(kInkBone);
        knob.setClip(false);
        knob.addMouseOverBehavior(ink_text_over, "");
        box.addFloatingElement(knob, "slider_button", vec2(0.0f, (height - 39.0f) * 0.5f), 3);
    }
}

// The box of something ticked or not, with its name; its tick (without colour when it's off)
IMImage@ InkTick(IMContainer@ row, const string &in text, float height) {
    const float size = 38.0f;
    IMImage box(kInkPath + "box.png");
    box.setSize(vec2(size));
    box.setColor(kInkSoft);
    row.addFloatingElement(box, "box", vec2(2.0f, (height - size) * 0.5f), 1);
    IMImage tick(kInkPath + "tick.png");
    tick.setSize(vec2(size * 1.1f));
    tick.setColor(InkAlpha(kInkValue, 0.0f));
    tick.setClip(false);
    row.addFloatingElement(tick, "tick", vec2(2.0f, (height - size) * 0.5f - 3.0f), 2);
    IMDivider name(DOHorizontal);
    name.setAlignment(CALeft, CACenter);
    name.setZOrdering(2);
    name.appendSpacer(58.0f);
    IMText label(text, InkFont(text, button_font_small));
    label.setZOrdering(2);
    label.addMouseOverBehavior(ink_text_over, "");
    name.append(label);
    row.setElement(name);
    return tick;
}

// Small words in a line that can be chosen, spread over the width; the chosen one ochre
void InkWords(IMDivider@ parent, const array<string> &in names, array<IMMessage@>@ messages, int selected, float width) {
    IMDivider row("ink_words", DOHorizontal);
    row.setAlignment(CALeft, CACenter);
    array<IMText@> words;
    float left = width;
    for(uint i = 0; i < names.length(); ++i) {
        IMText word(names[i], InkFont(names[i], ink_tile_font));
        word.setColor(int(i) == selected ? kInkValue : kInkSoft);
        word.setZOrdering(2);
        word.addMouseOverBehavior(ink_text_over, "");
        left -= InkWidth(names[i], 27.0f);
        words.insertLast(word);
    }
    for(uint i = 0; i < words.length(); ++i) {
        if(i > 0) row.appendSpacer(max(8.0f, left / float(words.length() - 1)));
        IMContainer box(InkWidth(names[i], 27.0f), 50.0f);
        box.setAlignment(CALeft, CACenter);
        box.setElement(words[i]);
        box.sendMouseOverToChildren(true);
        box.addLeftMouseClickBehavior(IMFixedMessageOnClick(messages[i]), "");
        AddControllerItem(box, messages[i]);
        row.append(box);
    }
    parent.append(row);
}
