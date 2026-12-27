//-----------------------------------------------------------------------------
//           Name: menu_common.as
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

#include "controller.as"
#include "levelinfo.as"
#include "save/general.as"
#include "ink_menu.as"

// Overgrowth Online: how big the menus are (Settings, Screen). The engine asks a menu's script for it
// (ScriptableUI); a menu inside a level sets it round its own work: the other GUIs count on 2560 x 1440
float menu_most = 2.0f;  // a screen with no room for more: MenuFits, in its script

bool MenuFits(float most) {
    menu_most = most;
    return true;
}

float MenuSize() {
    return ConfigHasKey("menu_size") ? min(menu_most, max(70, min(130, GetConfigValueInt("menu_size"))) / 100.0f) : 1.0f;
}

// How much of its usual height a list can keep, where bigger menus leave less of the screen
float MenuSqueeze() {
    return min(1.0f, max(0.6f, (screenMetrics.GUISpace.y - 260.0f) / 1180.0f));
}

void MenuSpace(bool on, float most = 2.0f) {
    screenMetrics.SetMenuSize(on ? min(most, MenuSize()) : 1.0f);
}

// Common items for all menus in the system

vec4 white = HexColor("#fff");
vec4 brightYellow = HexColor("#ffe600");
vec4 mediumYellow = HexColor("#ffde00");
vec4 khakiYellow = HexColor("#8b864e");
vec4 gold = HexColor("#EEC900");
vec4 butterMilk = HexColor("#FEF1B5");
vec4 button_background_color = HexColor("#000000");
vec4 button_border_color = HexColor("#404040");

// (Overgrowth Online: in the ink style, ink_menu.as)
FontSetup button_font("edosz", 56, HexColor("#CFC5B3"), true);
FontSetup button_font_mouse_over("edosz", 56, HexColor("#FFFFFF"), true);
FontSetup button_font_disabled("edosz", 56, HexColor("#6E665A"), true);
FontSetup title_font("edosz", 112, HexColor("#E9E1D2"), true);
FontSetup button_font_small("edosz", 40 , HexColor("#CFC5B3"), true);
FontSetup button_font_extra_small("Lato-Regular", 29 , HexColor("#CFC5B3"), true);
FontSetup button_font_small_last_played("edosz", 50 , HexColor("#000000"), true);
FontSetup button_font_large("edosz", 52 , HexColor("#CFC5B3"), true);
FontSetup noteFont("OpenSans-Regular", 40, mediumYellow, false);
FontSetup extra_small_font("OptimusPrinceps", 35, HexColor("#CCCCCC"), true);
FontSetup small_font("Lato-Regular", 34, HexColor("#CFC5B3"), true);
FontSetup creditFontSmall("OptimusPrinceps", 70, white, false);
FontSetup creditFontBig("OptimusPrinceps", 120, white, false);
int move_time = 75;
int move_dist = 12;
int move_dir = 1;
IMMouseOverMove move_button_text( move_time, vec2(move_dist * move_dir, 0), inQuartTween );
IMMouseOverMove move_button_background( move_time, vec2(move_dist * move_dir, 0), inQuartTween );
IMMouseOverSound button_hover_sound("");  // (Overgrowth Online: was footstep_mud.xml, it squeaked over every button, user 12-19)
IMSoundOnClick button_press_sound("");  // (was hit/hit_hard.xml: silent menus, user 12-19)

IMMouseOverScale mouseover_scale( move_time, 50.0f, inQuartTween );
IMMouseOverScale mouseover_scale_background( move_time, 50.0f, inQuartTween );
IMMouseOverScale mouseover_scale_arrow( move_time, 50.0f, inQuartTween );
IMMouseOverScale mouseover_scale_button( move_time, 12.0f, inQuartTween );

const vec4 kInsaneColor = HexColor("#C05CFF");  // Overgrowth Online: the Insane difficulty

int fade_in_time = 500;
int move_in_time = 250;
int move_in_distance = 300;
float text_trailing_space = 40.0f;
float default_button_width = 500.0f;
float menu_width = 2000.0f;
float menu_height = 900.0f;
bool menu_numbered = true;

float checkbox_size = 35.0f;
float checkmark_size = 40.0f;
int active_slider = -1;
float drag_offset = 0.0f;
string drag_config;

const bool kAnimateMenu = false;

IMMouseOverPulseColor text_color_mouse_over(button_font_mouse_over.color, button_font_mouse_over.color, 5.0f);
IMMouseOverPulseColor mouseover_color_background(vec4(0.1f,0.1f,0.1f,1), vec4(0.1f,0.1f,0.1f,1), 5.0f);
IMMouseOverPulseColor mouseover_pulse_full(vec4(1.0f,1.0f,1.0f,1.0f), vec4(1.0f,1.0f,1.0f,1.0f), 1.0f);

IMPulseAlpha pulse(1.0f, 0.0f, 2.0f);
IMMouseOverShowBorder show_borders();

IMMouseOverFadeIn hover_fade_in(100, inSineTween);
IMMouseOverFadeIn hover_fade_in_half(10, inSineTween, 0.5f);

string button_background_diamond = "Textures/ui/menus/main/button-diamond.png";
string button_background_diamond_light = "Textures/ui/menus/main/button-diamond-light.png";
string button_background_diamond_thin = "Textures/ui/menus/main/button-diamond-thin.png";
string button_background_flag = "Textures/ui/menus/main/button-flag.png";
string button_background_flag_extended = "Textures/ui/menus/main/button-flag-extended.png";
string button_back = "Textures/ui/menus/main/button-back.png";
string brushstroke_background = "Textures/ui/menus/main/brushStroke.png";
string white_background = "Textures/ui/menus/main/white_square.png";
string black_background = "Textures/ui/menus/main/black_square.png";
string button_back_square = "Textures/ui/menus/main/button_square.png";
string button_background_rectangle = "Textures/ui/menus/main/button-back-rect.png";
string checkmark = "Textures/ui/menus/main/checkmark.png";
string checkbox = "Textures/ui/menus/main/checkbox.png";
string settings_sidebar = "Textures/ui/menus/main/settings_sidebar.png";
string slider_button = "Textures/ui/menus/main/slider_button.png";
string slider_bar = "Textures/ui/menus/main/slider_bar.png";
string slider_bar_vertical = "Textures/ui/menus/main/slider_bar_vertical.png";
string slider_button_vert = "Textures/ui/menus/main/button-diamond-light-vertical.png";

string star_faded = "Textures/ui/menus/main/no_difficulty.png";
string star_filled = "Textures/ui/menus/main/casual_difficulty.png";

string head_faded = "Textures/ui/menus/main/no_difficulty.png";
string head_filled = "Textures/ui/menus/main/hardcore_difficulty.png";

string skull_faded = "Textures/ui/menus/main/no_difficulty.png";
string skull_filled = "Textures/ui/menus/main/expert_difficulty.png";

string play_icon = "Textures/ui/menus/main/icon-rabbit.png";
string online_icon = "Textures/ui/menus/main/icon-steam.png";  // (icon-online.png is not in the 1.4 data)
string forward_chevron = "Textures/ui/menus/main/icon-continue.png";
string close_icon = "Textures/ui/menus/main/icon-x.png";
//string lock_icon = "Textures/ui/menus/main/icon-lock.png";
string settings_icon = "Textures/ui/menus/main/icon-flower.png";
string mods_icon = "Textures/ui/menus/main/icon-eye.png";
string exit_icon = "Textures/ui/menus/main/icon-totem.png";
string arrow_icon = "Textures/ui/menus/main/icon-navigation.png";
string steam_icon = "Textures/ui/menus/main/icon-steam.png";
string retry_icon = "Textures/ui/menus/main/icon-retry.png";
string media_icon = "Textures/ui/menus/main/icon-box.png";
string spinner_icon = "Textures/ui/menus/main/icon-steam.png";
string navigation_arrow = "Textures/ui/menus/main/navigation_large.png";
string line_connector = "Textures/ui/t2/black_line_1.png";
string navigation_arrow_slim = "Textures/ui/menus/main/navigation_large_slim.png";
string no_results = "Textures/ui/arena_mode/10_kills.png";

string level_preview_image = "Textures/LugaruMenu/Wonderer.jpg";
string color_overlay_image = "Textures/ui/white_level_info_overlay.png";

array<LevelInfo@> levels;
string campaign_name;
//When changing the amount of rows/items also change the size of the items so it will fit onscreen.
uint max_rows = 3;
uint max_items = 4;
bool check_locked = true;
uint current_start_item = 0;
array<GUIElement@> gui_elements;
array<GUIElement@> category_elements;
array<BackgroundObject@> bgobjects;
array<PopupData@> popup_queue;

class GUIElement{
    IMContainer@ container;
    IMContainer@ parent;
    IMContainer@ restore_container;
    string name;
    string config_name;
    GUIElement@ next;
    bool element_open = false;
    bool option_state = false;
    bool unsaved_values = false;
    GUIElement(){};
    void Update(){};
    void ToggleElement(){};
    void EnableElement(){};
    void DisableElement(){};
    void CloseOptionMenu(){};
    void SwitchOption(string value){};
    void SwitchOption(uint32 value){};
    void PutCurrentValue(){};
    void SaveValueToConfig(){};
    void ResetKeyBinding(){};
    void AddTooltip(){};
    void RemoveTooltip(){};
    bool StartDrag(vec2 pointer){ return false; }
    void DragTo(vec2 pointer){}
    void SetNext(GUIElement@ _next) {
        @next = @_next;
    }
    void EnableNext() {
        if(next !is null) {
            DisableElement();
            next.EnableElement();
        }
    }
    void SetPauseBehaviors(bool pause) {
        if(container !is null) {
            container.setPauseBehaviors(pause);
        }
        if(restore_container !is null)
            restore_container.setPauseBehaviors(pause);
    }
}

class CategoryButton : GUIElement{
    InkLine@ line;
    CategoryButton(string _name, InkLine@ _line){
        @line = @_line;
        @container = _line.box;
        name = _name;
    }
    void EnableElement(){
        line.SetOn(true);
        element_open = true;
    }
    void DisableElement(){
        line.SetOn(false);
        element_open = false;
    }
}

class KeyRebind : GUIElement{
    string binding_category;
    string binding;
    IMText@ current_value;
    KeyRebind(string _name, IMText@ _current_value, IMContainer@ _parent, IMContainer@ _restore_container, string _binding_category, string _binding){
        @restore_container = @_restore_container;
        @parent = @_parent;
        name = _name;
        binding = _binding;
        binding_category = _binding_category;
        @current_value = @_current_value;
        PutCurrentValue();
    }
    void ResetKeyBinding(){
        ResetBinding(binding_category, binding);
    }
    void ToggleElement(){
        if(element_open){
            DisableElement();
            element_open = false;
        }else{
            EnableElement();
            element_open = true;
        }
    }
    void EnableElement(){
        vec2 orig_size = parent.getSize();
        parent.clear();
        parent.setSize(orig_size);
        IMText current_value("Press key.", button_font_small);
        parent.setElement(InkValue(current_value, orig_size.x, orig_size.y));
        element_open = true;        
    }
    void PutCurrentValue(){
        string binding_value = GetBindingValue(binding_category,binding);
        if(binding_category == "key") {
            if(binding_value.substr(0, 5) != "mouse") {
                current_value.setText(GetLocaleStringForScancode(GetCodeForKey(binding_value)));
            } else {
                current_value.setText(GetStringForMouseString(binding_value));
            }
        } else if(binding_category.findFirst("gamepad_") == 0) {
            current_value.setText(GetStringDescriptionForBinding(binding_category, binding));  // (its icon)
        } else {
            current_value.setText("N/A");
        }
    }
    void DisableElement(){
        vec2 orig_size = parent.getSize();
        parent.clear();
        parent.setSize(orig_size);
        parent.setElement(restore_container);
        element_open = false;
    }
}

class BasicButton : GUIElement{
    BasicButton(){
    }
}

class ModItem : GUIElement{
    string error_message;
    IMContainer@ tooltip_container;
    ModItem(IMContainer@ _parent, string _error_message){
        @parent = @_parent;
        error_message = _error_message;
    }
    void AddTooltip(){
        
        @tooltip_container = IMContainer(200, 100);
        tooltip_container.setClip(false);
        IMDivider tooltip_divider("tooltip_divider", DOVertical);
        tooltip_divider.setZOrdering(9);
        tooltip_container.setElement(tooltip_divider);
        
        IMText@ current_line = IMText("", button_font_extra_small);
        tooltip_divider.append(current_line);
        array<string> status_divided = error_message.split(" ");
        int error_line_chars = 0;
        int error_max_char_per_line = 10;
        int error_num_lines = 1;
        int error_max_lines = 5;
        
        for(uint i = 0; i < status_divided.size(); i++){
            current_line.setText( current_line.getText() + status_divided[i] + " ");
            error_line_chars += status_divided[i].length();
            if(error_line_chars > error_max_char_per_line){
                error_num_lines++;
                if(error_num_lines > error_max_lines){
                    break;
                }
                error_line_chars = 0;
                IMText new_line("", button_font_extra_small);
                @current_line = @new_line;
                tooltip_divider.append(@current_line);
            }
        }
        IMImage background(white_background);
        background.setColor(vec4(0.1,0.1,0.1,0.95));
        background.setSize(vec2(500, 500));
        background.setZOrdering(8);
        tooltip_container.setPadding(5,5,5,5);
        tooltip_container.addFloatingElement(background, "background", vec2(0.0f));
        parent.addFloatingElement(tooltip_container, "tooltip", vec2(parent.getSizeX(), parent.getSizeY() / 2.0f - (error_num_lines * 20.0f)));
    }
    void RemoveTooltip(){
        tooltip_container.clear();
    }
}

class Checkbox : GUIElement{
    IMImage@ tick;
    Checkbox(string _name, IMContainer@ _parent, IMImage@ _tick, string _config_name){
        @tick = @_tick;
        @parent = @_parent;
        name = _name;
        config_name = _config_name;
        PutCurrentValue();
    }
    void ToggleElement(){
        if(option_state){
            DisableElement();
            option_state = false;
        }else{
            EnableElement();
            option_state = true;
        }
    }
    void PutCurrentValue(){
        if(config_name.length() != 0) {
            if(GetConfigValueBool(config_name)){
                if(option_state == false){
                    ToggleElement();
                }
            }else{
                if(option_state == true){
                    ToggleElement();
                }
            }
        } else {
            ToggleElement();
        }
    }
    void EnableElement(){
        tick.setColor(kInkValue);
    }
    void DisableElement(){
        tick.setColor(InkAlpha(kInkValue, 0.0f));
    }
    void SwitchOption(string value){
        ToggleElement();
        if(config_name.length() != 0) {
            SetConfigValueBool(config_name, option_state);
            ReloadStaticValues();
            RefreshAllOptions();
        }
    }
}

// Overgrowth Online: what the next slider shows after its number (AddUnitSlider)
string slider_unit = "%";

string SliderText(float value, const string &in unit) {
    if(unit == "clock") {  // (the value is the hour; of the day set, cheats_menu.as)
        if(ConfigHasKey("ow_time_on") && !GetConfigValueBool("ow_time_on")) return "Not set";
        int minutes = int(value * 60.0f + 0.5f) % (24 * 60);
        return (minutes < 600 ? "0" : "") + (minutes / 60) + ":" + (minutes % 60 < 10 ? "0" : "") + (minutes % 60);
    }
    return int(value + (value < 0.0f ? -0.5f : 0.5f)) + unit;
}

class Slider : GUIElement{
    string unit;
    IMImage@ slider_image;
    IMImage@ fill;  // (Overgrowth Online: the bar's filled part, if it has one)
    IMText@ value_label;
    float slider_value = 0.0f; //slider pos between 0.0f and 1.0f

    float max_value = 100.0f;
    float min_value = 0.0f;
    float max_x_slide = 100.0f;
    float config_value;
    float max_percentage;
    float min_percentage;
    bool exponential_curve;
    Slider(string _name, IMContainer@ _parent, IMImage@ _slider_image, IMText@ _value_label, string _config_name, float _max_value, float _max_percentage = 100.0f, float _min_value = 0.0f, float _min_percentage = 0.0f, bool _exponential_curve = false){
        @slider_image = @_slider_image;
        @parent = @_parent;
        @value_label = @_value_label;
        name = _name;
        config_name = _config_name;
        max_value = _max_value;
        min_value = _min_value;
        max_x_slide = parent.getSizeX() - slider_image.getSizeX();
        max_percentage = _max_percentage;
        min_percentage = _min_percentage;
        exponential_curve = _exponential_curve;
        unit = slider_unit;
        PutCurrentValue();
    }

    void PutCurrentValue(){
        config_value = GetConfigValueFloat(config_name);
        float ratio = max_value > min_value ? min(1.0f, max(0.0f, (config_value - min_value) / (max_value - min_value))) : 0.0f;
        slider_value = exponential_curve ? sqrt(ratio) : ratio;
        Show();
    }

    void Show(){
        value_label.setText(SliderText(min_percentage + (max_percentage-min_percentage) * slider_value, unit));
        slider_image.setDisplacementX( max_x_slide * slider_value );
        if(fill !is null){
            fill.setSizeX(max(1.0f, max_x_slide * slider_value + slider_image.getSizeX() * 0.5f));
        }
    }

    void SetFraction(float value){
        float fraction = min(1.0f, max(0.0f, value));
        if(fraction == slider_value) return;
        slider_value = fraction;
        float ratio = exponential_curve ? fraction * fraction : fraction;
        config_value = min_value + (max_value - min_value) * ratio;
        SetConfigValueFloat(config_name, config_value);
        Show();
    }

    float TrackX(){
        return parent.getScreenPosition().x / screenMetrics.GUItoScreenXScale;
    }

    bool StartDrag(vec2 pointer){
        if(!parent.isMouseOver() || max_x_slide <= 0.0f) return false;
        // Keep a press on the thumb exactly where it was grabbed. A press
        // elsewhere on the track places the centre under the pointer.
        drag_offset = slider_image.isMouseOver() ?
            pointer.x - TrackX() - slider_image.getDisplacementX() : slider_image.getSizeX() * 0.5f;
        return true;
    }

    void DragTo(vec2 pointer){
        SetFraction((pointer.x - TrackX() - drag_offset) / max_x_slide);
    }

    void SwitchOption(string value){
        if(value == "+") SetFraction(slider_value + 0.05f);
        else if(value == "-") SetFraction(slider_value - 0.05f);
        RefreshAllOptions();
    }
}

class ScrollBar : GUIElement{
    IMImage@ slider_image;
    int last_row, row;
    float travel;
    ScrollBar(IMContainer@ track, IMImage@ thumb, int current, int maximum, float distance){
        @slider_image = thumb;
        @parent = track;
        last_row = maximum;
        row = current;
        travel = distance;
    }

    float TrackY() {
        return parent.getScreenPosition().y / screenMetrics.GUItoScreenYScale;
    }

    bool StartDrag(vec2 pointer){
        bool handle = slider_image.isMouseOver();
        if((!handle && !parent.isMouseOver()) || travel <= 0.0f || last_row <= 0) return false;
        drag_offset = handle ? pointer.y - TrackY() - travel * row / last_row : slider_image.getSizeY() * 0.5f;
        return true;
    }

    void DragTo(vec2 pointer){
        // Rows can be rebuilt during capture. The grab point and the track's
        // physical travel stay fixed even for a list with thousands of rows.
        float fraction = min(1.0f, max(0.0f, (pointer.y - TrackY() - drag_offset) / travel));
        int target = int(fraction * last_row + 0.5f);
        if(target != row) imGUI.receiveMessage(IMMessage("shift_menu", target - row));
    }
}

class DropdownMenu : GUIElement{
    IMText@ button_label;
    IMContainer@ row;  // (Overgrowth Online: the whole row, that opens it)
    DropdownConfiguration@ configuration;
    DropdownMenu(string _name, IMText@ _button_label, IMContainer@ _parent, IMContainer@ _restore_container, DropdownConfiguration@ _configuration){
        @parent = @_parent;
        @restore_container = @_restore_container;
        @button_label = @_button_label;
        name = _name;
        @configuration = @_configuration;
        PutCurrentValue();
    }
    void ToggleElement(){
        if(element_open){
            DisableElement();
            element_open = false;
        }else{
            EnableElement();
            element_open = true;
        }
    }
    void PutCurrentValue(){
        configuration.SetCurrentValue(button_label);
    }
    void SetRowOpen(bool open){
        // (the row's hovering isn't the list's)
        parent.sendMouseOverToChildren(!open);
        if(row !is null) row.sendMouseOverToChildren(!open);
        InkRowsQuiet(open);
    }
    void DisableElement(){
        parent.removeElement("choices");
        SetRowOpen(false);
        DisableControllerSubmenu();
    }
    // The list, over the rows under this one; lower lines when it would go past the screen
    void EnableElement(){
        EnableControllerSubmenu();
        SetRowOpen(true);

        array<string> options = configuration.GetDisplayOptions();
        float scale = max(0.01f, screenMetrics.GUIToScreen(vec2(1.0f)).y);
        float top = parent.getScreenPosition().y / scale + kInkRowHeight;
        float height = max(30.0f, min(56.0f, (screenMetrics.GUISpace.y - 20.0f - top) / max(1.0f, float(options.size()))));
        FontSetup font(button_font_small.fontName, int(height * 0.66f), kInkLine, true);
        float width = parent.getSizeX() + 20.0f;

        IMDivider choices_divider(name, DOVertical);
        choices_divider.setZOrdering(6);
        int current_index = 0;
        for(uint i = 0; i < options.size(); i++){
            bool chosen = i == uint(configuration.GetCurrentOptionIndex());
            if(chosen) current_index = i;
            IMContainer choice(width, height);
            choice.setAlignment(CARight, CACenter);
            IMImage background_image(kInkPlate);
            background_image.setSize(vec2(width, height + 1.0f));
            background_image.setColor(HexColor("#1D1916"));
            background_image.addMouseOverBehavior(ink_plate_solid, "");
            choice.addFloatingElement(background_image, "background", vec2(0.0f), 6);

            IMDivider inside(DOHorizontal);
            inside.setZOrdering(8);
            IMText choice_text(options[i], InkFont(options[i], font));
            choice_text.setColor(chosen ? kInkValue : kInkLine);
            choice_text.setZOrdering(8);
            choice_text.addMouseOverBehavior(ink_text_over, "");
            inside.append(choice_text);
            inside.appendSpacer(20.0f);
            choice.setElement(inside);
            choice.sendMouseOverToChildren(true);

            IMMessage onclick("option_changed");
            onclick.addString(name);
            onclick.addString(options[i]);
            choice.addLeftMouseClickBehavior( IMFixedMessageOnClick( onclick ), "" );
            InkChoice(choice, onclick);
            choices_divider.append(choice);
        }
        parent.addFloatingElement(choices_divider, "choices", vec2(0.0f, kInkRowHeight), 6);
        SetCurrentControllerItem(current_index);
    }
    void SwitchOption(string value){
        CloseAllOptionMenus();
        configuration.SetConfigValue(value);
        ReloadStaticValues();
        RefreshAllOptions();
    }
}

class ResolutionDropdownMenu : DropdownMenu{
    ResolutionDropdownMenu(string _name, IMText@ _button_label, IMContainer@ _parent, IMContainer@ _restore_container, DropdownConfiguration@ _configuration)
    {
        super(_name, _button_label, _parent, _restore_container, _configuration);
    }
    
    void SwitchOption(string value){    
        if(value == "Custom") {
            SetConfigValueBool("custom_resolution", true);

            CloseAllOptionMenus();
            IMMessage message("switch_category");
            message.addString("Screen");  // (Overgrowth Online: the page it is on)
            imGUI.receiveMessage(message);
        }
        else {
            SetConfigValueBool("custom_resolution", false);
            DropdownMenu::SwitchOption(value);

            IMMessage message("switch_category");
            message.addString("Screen");  // (Overgrowth Online: the page it is on)
            imGUI.receiveMessage(message);
        }
    }
}

class DropdownConfigurationBaseClass{
    string config_name;
    string display_name;
    array<string> config_names;
    array<string>@ display_values;
    int current_option_index = 0;
    array<string> GetDisplayOptions(){
        return display_values;
    }
    void SetCurrentValue(IMText@ label){}
    void SetConfigValue(string value){}
}
class DropdownConfigurationStringArray : DropdownConfigurationBaseClass{
    array<string>@ config_values;
    DropdownConfigurationStringArray(array<string> _config_values, array<string> _display_values){
        @config_values = @_config_values;
        @display_values = @_display_values;
    }
    void SetCurrentValue(IMText@ label){
        string current_value = GetConfigValueString(config_name);
        current_option_index = config_values.find(current_value);
        if(current_option_index != -1){
            label.setText(display_values[current_option_index]);
        } else {
            label.setText(current_value);
        }
    }
    void SetConfigValue(string value){
        int index = display_values.find(value);
        if(index != -1){
            SetConfigValueString(config_name, config_values[index]);
        }
    }
}

class DropdownConfigurationStringArrayDefault : DropdownConfigurationBaseClass{
    array<string>@ config_values;
    string default_text;
    DropdownConfigurationStringArrayDefault(array<string> _config_values, array<string> _display_values, string _default_text){
        @config_values = @_config_values;
        @display_values = @_display_values;
        default_text = _default_text;
    }
    void SetCurrentValue(IMText@ label){
        string current_value = GetConfigValueString(config_name);
        current_option_index = config_values.find(current_value);
        if(current_option_index != -1){
            label.setText(display_values[current_option_index]);
        } else {
            label.setText(current_value + default_text);
        }
    }
    void SetConfigValue(string value){
        int index = display_values.find(value);
        if(index != -1){
            SetConfigValueString(config_name, config_values[index]);
        }
    }
}

class DropdownConfigurationIntArray : DropdownConfigurationBaseClass{
    array<int>@ config_values;
    DropdownConfigurationIntArray(array<int> _config_values, array<string> _display_values){
        @config_values = @_config_values;
        @display_values = @_display_values;
    }
    void SetCurrentValue(IMText@ label){
        int current_value = GetConfigValueInt(config_name);
        current_option_index = config_values.find(current_value);
        if(current_option_index != -1){
            label.setText(display_values[current_option_index]);
        }
    }
    void SetConfigValue(string value){
        int index = display_values.find(value);
        if(index != -1){
            SetConfigValueInt(config_name, config_values[index]);
        }
    }
}

class DropdownConfigurationvec2Array : DropdownConfigurationBaseClass{
    array<vec2>@ config_values;
    DropdownConfigurationvec2Array(array<vec2> _config_values, array<string> _display_values){
        @config_values = @_config_values;
        @display_values = @_display_values;
    }
    void SetCurrentValue(IMText@ label){
        if(GetConfigValueBool("custom_resolution"))
            label.setText("Custom");
        else {
            vec2 current_values = vec2( GetConfigValueInt(config_names[0]), GetConfigValueInt(config_names[1]) );
            label.setText(current_values.x + "x" + current_values.y);
        }
    }
    void SetConfigValue(string value){
        int index = display_values.find(value);
        if(index != -1){
            SetConfigValueInt(config_names[0], int(config_values[index].x ));
            SetConfigValueInt(config_names[1], int(config_values[index].y ));
        }
    }
}

class DropdownConfigurationMultival : DropdownConfigurationBaseClass{
    array<array<int>>@ config_values;
    DropdownConfigurationMultival(array<array<int>> _config_values, array<string> _display_values){
        @config_values = @_config_values;
        @display_values = @_display_values;
    }
    void SetCurrentValue(IMText@ label){
        array<int> current_values;
        for(uint i = 0; i < config_names.size(); i++){
            int value = GetConfigValueInt(config_names[i]);
            current_values.insertLast(value);
        }

        int index = -1;
        for(uint i = 0; i < config_values.size(); i++){
            bool match = true;
            for(uint j = 0; j < config_values[i].size(); j++){
                if(current_values[j] != config_values[i][j]){
                    match = false;
                    break;
                }
            }

            if(match){
                index = i;
                break;
            }
        }

        if(index != -1)
            label.setText(display_values[index]);
        else
            label.setText("Custom");
    }
    void SetConfigValue(string value){
        int index = display_values.find(value);
        if(index != -1){
            for(uint i = 0; i < config_values[index].size(); i++) {
                string key = config_names[i];
                int val = config_values[index][i];
                SetConfigValueInt(key, val);
            }
        }
    }
}

class DropdownConfiguration{
    DropdownConfigurationBaseClass@ conf;
    
    DropdownConfiguration(array<string> config_values, array<string> display_values, string config_name){
        @conf = DropdownConfigurationStringArray(config_values, display_values);
        conf.config_name = config_name;
    }
    DropdownConfiguration(array<string> config_values, array<string> display_values, string config_name, string default_text){
        @conf = DropdownConfigurationStringArrayDefault(config_values, display_values, default_text);
        conf.config_name = config_name;
    }
    DropdownConfiguration(array<int> config_values, array<string> display_values, string config_name){
        @conf = DropdownConfigurationIntArray(config_values, display_values);
        conf.config_name = config_name;
    }
    DropdownConfiguration(array<vec2> config_values, array<string> display_values, array<string> config_names){
        @conf = DropdownConfigurationvec2Array(config_values, display_values);
        conf.config_names = config_names;
    }
    DropdownConfiguration(array<array<int>> config_values, array<string> display_values, array<string> config_names){
        @conf = DropdownConfigurationMultival(config_values, display_values);
        conf.config_names = config_names;
    }
    array<string> GetDisplayOptions(){
        return conf.GetDisplayOptions();
    }
    void SetCurrentValue(IMText@ label){
        conf.SetCurrentValue(label);
    }
    void SetConfigValue(string value){
        conf.SetConfigValue(value);
    }
    int GetCurrentOptionIndex(){
        return conf.current_option_index;
    }
}

void SetNext(string current, string next) {
    GUIElement@ currentElement;
    GUIElement@ nextElement;

    for(uint i = 0; i < gui_elements.size(); ++i) {
        if(gui_elements[i].name == current)
            @currentElement = @gui_elements[i];
        else if(gui_elements[i].name == next)
            @nextElement = @gui_elements[i];
    }

    if(!SetNext(currentElement, nextElement))
        Log(info, "Tried setting next with non-existing elements: " + current + ", and " + next);
}

bool SetNext(GUIElement@ currentElement, GUIElement@ nextElement) {
    if(currentElement !is null && nextElement !is null) {
        currentElement.SetNext(nextElement);
        return true;
    } else {
        return false;
    }
}

void RefreshAllOptions(){
    for(uint i = 0; i < gui_elements.size(); i++){
        gui_elements[i].PutCurrentValue();
    }
}

void ResetAllKeyBindings(){
    for(uint i = 0; i < gui_elements.size(); i++){
        gui_elements[i].ResetKeyBinding();
    }
}

void CloseAllOptionMenus(){
    for(uint i = 0; i < gui_elements.size(); i++){
        if(gui_elements[i].element_open){
            gui_elements[i].DisableElement();
            gui_elements[i].element_open = false;
        }
    }
}

bool OptionMenuOpen(){
    bool open_menu = false;
    for(uint i = 0; i < gui_elements.size(); i++){
        if(gui_elements[i].element_open){
            open_menu = true;
            break;
        }
    }
    return open_menu;
}

void CreateMenu(IMDivider@ menu_holder, array<LevelInfo@>@ _levels, string _campaign_name, uint start_at, uint _max_items = max_items, 
                uint _max_rows = max_rows, bool _check_locked = check_locked, bool _menu_numbered = menu_numbered, 
                float _menu_width = menu_width, float _menu_height = menu_height, bool show_difficulty_stars = false, bool fade_stars = true, bool single_star = false, bool difficulty_icons = false ){

    float arrow_width = 200.0f;
    float arrow_height = 400.0f;
    //The extra space is needed for the arrow scaleonmouseover animation, or else they push the other elements.
    float extra = 50.0f;
    current_start_item = start_at;
    
    max_items = _max_items;
    max_rows = _max_rows;
    check_locked = _check_locked;
    menu_width = _menu_width;
    menu_height = _menu_height;
    menu_numbered = _menu_numbered;
    
    levels = _levels;
    campaign_name = _campaign_name;
    
    //Create the actual level select menu between the two arrows.
    IMContainer menu_container(menu_width, menu_height);
    IMDivider level_holder("level_holder", DOVertical);
    menu_container.setElement(level_holder);
    level_holder.setAlignment(CALeft, CACenter);
    
    IMDivider@ current_row;
    uint nr_rows = 0;

    float item_width = menu_width / _max_items;
    float item_height = menu_height / _max_rows;

    for(uint i = 0; (i + start_at) < levels.size(); i++){
        if(i % _max_items == 0 || i == 0){
            nr_rows++;
            if(nr_rows > _max_rows){
                break;
            }else{
                IMDivider new_row_container("row_container" + i, DOHorizontal);
                @current_row = @new_row_container;
                level_holder.append(new_row_container);
            }
        }
        bool unlocked = false;

        if(levels[i+start_at].unlocked || check_locked == false) { 
            unlocked = true;
        }

        bool is_last_played = false;
        if(levels[i+start_at].last_played){
            is_last_played = true;
        }
        CreateMenuItem(current_row, levels[i + start_at], unlocked, is_last_played, (i + start_at + 1), item_width, item_height, show_difficulty_stars, fade_stars, single_star, difficulty_icons);
    }

    //The left arrow in the level select menu.
    IMContainer left_arrow_container("left_arrow_container", DOHorizontal);
    left_arrow_container.setSize(vec2(arrow_width + extra, arrow_height + extra));
    if(MenuCanShift(-1)){
        IMImage left_arrow( kInkChevron );
        if(kAnimateMenu){
            left_arrow.addUpdateBehavior(IMMoveIn ( move_in_time, vec2(move_in_distance * -1, 0), inQuartTween ), "");
        }
        IMMessage on_click("shift_menu", -1);
        left_arrow_container.addFloatingElement(left_arrow, "left_arrow", vec2((arrow_width + extra - 90.0f) * 0.5f, (arrow_height + extra - 90.0f) * 0.5f), 1);
        left_arrow.setSize(vec2(90.0f));
        left_arrow.setRotation(180);
        left_arrow.setColor(button_font.color);
        left_arrow.addMouseOverBehavior(ink_text_over, "");
        left_arrow.addLeftMouseClickBehavior( IMFixedMessageOnClick(on_click), "");
        AddControllerItem(left_arrow_container, on_click);
    }
    menu_holder.append(left_arrow_container);

    menu_holder.append(menu_container);

    //The right arrow in the level select menu.
    IMContainer right_arrow_container("right_arrow_container", DOHorizontal);
    right_arrow_container.setAlignment(CACenter, CACenter);
    right_arrow_container.setSize(vec2(arrow_width + extra, arrow_height + extra));
    if(MenuCanShift(1)){
        IMImage right_arrow( kInkChevron );
        if(kAnimateMenu){
            right_arrow.addUpdateBehavior(IMMoveIn ( move_in_time, vec2(move_in_distance * 1, 0), inQuartTween ), "");
        }
        IMMessage on_click("shift_menu", 1);
        right_arrow_container.addFloatingElement(right_arrow, "right_arrow", vec2((arrow_width + extra - 90.0f) * 0.5f, (arrow_height + extra - 90.0f) * 0.5f), 1);
        right_arrow.setSize(vec2(90.0f));
        right_arrow.setColor(button_font.color);
        right_arrow.addMouseOverBehavior(ink_text_over, "");
        right_arrow.addLeftMouseClickBehavior( IMFixedMessageOnClick(on_click), "");
        AddControllerItem(right_arrow_container, on_click);
    }
    menu_holder.append(right_arrow_container);
}

void CreateMenuItem(IMDivider@ row, LevelInfo@ level, bool unlocked, bool last_played, int number, float level_item_width, float level_item_height, bool show_stars, bool fade_stars, bool single_star, bool difficulty_icons){
    float background_size_offset = 50.0f;
    float background_icon_size = int((level_item_width + level_item_height) / 4.0f);
    vec4 background_icon_color = vec4(0.1f,0.1f,0.1f,1.0f);

    IMImage background_icon( level.lock_icon );
    if(kAnimateMenu){
        background_icon.addUpdateBehavior(IMFadeIn( fade_in_time, inSineTween ), "");
    }
    background_icon.scaleToSizeX(background_icon_size);
    background_icon.setColor(background_icon_color);
    
    FontSetup menu_item_font(button_font_small.fontName, int((level_item_width + level_item_height) / max(13.0f, level.name.length() * 0.65f)) , button_font_small.color, button_font_small.shadowed);

    //This divider has all the elements of a level.
    IMDivider level_divider("button_divider" + number, DOHorizontal);

    //The container is used to add floating elements.
    IMContainer level_container("level_container" + number, level_item_width, level_item_height);
    level_container.sendMouseOverToChildren(true);
    level_divider.sendMouseOverToChildren(true);
    level_divider.append(level_container);
    IMImage background( kInkPlate );
    if(kAnimateMenu){
        background.addUpdateBehavior(IMFadeIn( fade_in_time, inSineTween ), "");
    }
    background.setSize(vec2(level_item_width - background_size_offset, level_item_height - background_size_offset));

    if( level.disabled ) {
        background.setColor(InkAlpha(kInkDark, 0.5f));
    } else if(last_played){
            background.setColor(InkAlpha(kInkValue, 0.8f));  // (Overgrowth Online: ochre)
    } else {
        background.setColor(InkAlpha(kInkDark, 0.85f));
    }
    //Calculate the middle of the container so that elements added to it can calculate when to be as floating elements.
    float middle_y = level_container.getSizeY() / 2.0f;
    float middle_x = level_container.getSizeX() / 2.0f;

    level_container.addFloatingElement(background, "background", vec2(middle_x - (background.getSizeX() / 2.0f), middle_y - (background.getSizeY() / 2.0f)), 1);
    level_container.addFloatingElement(background_icon, "background_icon", vec2(middle_x - (background_icon.getSizeX() / 2.0f), middle_y - (background_icon.getSizeY() / 2.0f)), 2);

    IMMessage on_click("run_file");
    IMMessage on_hover_enter("hover_enter_file");
    IMMessage on_hover_leave("hover_leave_file");
    IMMessage nil_message("");
    float number_background_width = level_item_width / 7.0f;
    float star_width = level_item_width / 10.0f;
    float preview_size_offset = 75.0f;
    float text_holder_height = level_item_width / 8.0f;
    if(unlocked){
        //Add sound effects
        level_divider.addLeftMouseClickBehavior( button_press_sound, "" );
        level_divider.addMouseOverBehavior(button_hover_sound, "");

        IMImage level_preview( level.image );
        level_preview.setSize(vec2(level_item_width - preview_size_offset, level_item_height - preview_size_offset));
        level_container.addFloatingElement(level_preview, "preview", vec2(middle_x - (level_preview.getSizeX() / 2.0f), middle_y - (level_preview.getSizeY() / 2.0f)), 3);

        if(level.completed_levels != -1 && level.total_levels != -1) {
            IMImage fade_background( white_background );
            fade_background.setSize(vec2(level_item_width - preview_size_offset, level_item_height - preview_size_offset));
            level_container.addFloatingElement(fade_background, "fade_background", vec2(middle_x - (level_preview.getSizeX() / 2.0f), middle_y - (level_preview.getSizeY() / 2.0f)), 4);
            fade_background.setColor(vec4(0.0f, 0.0f, 0.0f, 0.0f));
            fade_background.addMouseOverBehavior(hover_fade_in_half, "");
        }
        
        if(level.disabled) {
            IMImage color_overlay( color_overlay_image );
            color_overlay.setSize(vec2(level_item_width - preview_size_offset, level_item_height - preview_size_offset));
            level_container.addFloatingElement(color_overlay, "preview_overlay", vec2(middle_x - (level_preview.getSizeX() / 2.0f), middle_y - (level_preview.getSizeY() / 2.0f)), 5);
            color_overlay.setColor(vec4(0.3f,0.3f,0.3f,0.50f));
        } else if(level.coming_soon){
            IMContainer text_holder(0,0);
            IMText coming_soon("COMING SOON", FontSetup("edosz", int(level_item_width / 5.5) , HexColor("#CCCCCC")));
            coming_soon.setZOrdering(7);
            text_holder.setElement(coming_soon);
            level_preview.setColor(vec4(0.25f,0.25f,0.25f,0.5f));
            level_container.addFloatingElement(text_holder, "coming_soon", vec2(0.0f, level_item_height / 5.0f));
            coming_soon.setRotation(15);
        } else {
            on_click.addString(level.file);
            on_click.addInt(number - 1);
            on_hover_enter.addString(level.file);
            on_hover_enter.addInt(number - 1);
            on_hover_leave.addString(level.file);
            on_hover_leave.addInt(number - 1);
            level_divider.addLeftMouseClickBehavior( IMFixedMessageOnClick(on_click), "" );
            level_divider.addMouseOverBehavior(IMFixedMessageOnMouseOver(on_hover_enter, nil_message, on_hover_leave), "");
            background.addMouseOverBehavior(ink_plate_solid, "");  // (Overgrowth Online: its frame turns red)
            if(kAnimateMenu){
                level_preview.addUpdateBehavior(IMFadeIn( fade_in_time, inSineTween ), "");
            }
        }

        //This is the background for the level name.
        IMImage title_background( kInkPlate );
        title_background.setColor(InkAlpha(kInkDark, 0.88f));
        if(level.disabled) {
            title_background.setColor(vec4(0.3f,0.3f,0.3f,0.50f));
        }         
        if(kAnimateMenu){
            title_background.addUpdateBehavior(IMFadeIn( fade_in_time, inSineTween ), "");
        }
        title_background.setSize(vec2(level_item_width - preview_size_offset, text_holder_height));
        level_container.addFloatingElement(title_background, "title_background", vec2(middle_x - (title_background.getSizeX() / 2.0f), level_container.getSizeY() - preview_size_offset * 0.5f - title_background.getSizeY()), 4);

        //This is the text used to show the level name.
        string level_name = GetLocalizedLevelName(GetConfigValueString("language"), level.file);
        IMText level_text(level_name.isEmpty() ? level.name : level_name, menu_item_font);
        if(level.disabled) {
            level_text.setColor(vec4(0.3f,0.3f,0.3f,0.50f));
        }         
        
        if(kAnimateMenu){
            level_text.addUpdateBehavior(IMFadeIn( fade_in_time, inSineTween ), "");
        }
        IMDivider text_holder_holder("text_holder_holder", DOVertical);
        IMDivider text_holder("text_holder", DOHorizontal);
        text_holder.setSize(vec2(level_item_width, text_holder_height));
        text_holder_holder.setSize(vec2(level_item_width, text_holder_height));
        text_holder_holder.append(text_holder);
        text_holder.append(level_text);
        level_text.setZOrdering(7);
        level_container.addFloatingElement(text_holder_holder, "title_text", vec2(middle_x - (text_holder.getSizeX() / 2.0f), level_container.getSizeY() - preview_size_offset * 0.5f - text_holder.getSizeY()), 4);

        if( level.disabled == false ) {
            uint star_count = 3;
            uint highest_star_index = level.highest_diff;

            if( show_stars && level.hide_stars == false ) {
                IMImage star_background( kInkPlate );
                star_background.setColor(InkAlpha(kInkDark, 0.7f));
                if(kAnimateMenu){
                    star_background.addUpdateBehavior(IMFadeIn( fade_in_time, inSineTween ), "");
                }

                float star_background_width = star_width * star_count + (star_width*0.5f) * (star_count+1) - (star_width*0.2f) * 2;

                if( single_star ) {
                    star_background_width = star_width + (star_width*0.5f) * 2 - (star_width*0.2f) * 2;
                }

                star_background.setSize(vec2(star_background_width, star_width*1.3f));
                star_background.setZOrdering(7);
                if( fade_stars ) {
                    star_background.setColor(InkAlpha(kInkDark, 0.5f));
                }
                level_container.addFloatingElement(star_background, "star_background", vec2(middle_x + (level_preview.getSizeX() / 2.0f) * 1.1f - star_background_width , 0.0f), 4);

                uint rendered = 0;

                for( uint i = 0; i < star_count; i++ ) {
                    if( i == highest_star_index-1 || single_star == false ) {
                        //The background for the level number.
                        string used_image = star_faded;
                        if( i == 1 ) {
                            used_image = head_faded;
                        }
                        if( i == 2 ) {
                            used_image = skull_faded;
                        }

                        if( i < highest_star_index ) {
                            used_image = star_filled;
                            if( i == 1 ) {
                                used_image = head_filled;
                            }
                            if( i == 2 ) {
                                used_image = skull_filled;
                            }
                        }
                        IMImage level_star( used_image );

                        if( fade_stars ) {
                            level_star.setColor(vec4(1.0f,1.0f,1.0f,0.5f));
                            level_star.addMouseOverBehavior(mouseover_pulse_full, "");
                        }
                        if(kAnimateMenu){
                            level_star.addUpdateBehavior(IMFadeIn( fade_in_time, inSineTween ), "");
                        }
                        level_star.setSize(vec2(star_width, star_width));

                        level_star.setZOrdering(8);
                        level_star.setClip(false);
                        IMContainer level_star_container(star_width, star_width);
                        level_star_container.addFloatingElement(level_star, "level_star_" + i, vec2(0), 6);

                        level_star_container.sendMouseOverToChildren(true);

                        level_container.addFloatingElement(level_star_container, "level_star_" + i, vec2(middle_x + (level_preview.getSizeX() / 2.0f) * 1.1f - star_background_width - (star_width*0.2f)  + (level_star_container.getSizeX()*0.5f) + (level_star_container.getSizeX()*1.5f) * rendered, middle_y - (level_preview.getSizeY() / 2.0f) - (level_star_container.getSizeY() / 2.0f) * 1.20f ) , 4);
                        rendered++;
                    }
                }
            }
        }
    }

    if( level.disabled == false ) {
        if(difficulty_icons) {
            if(level.level_played || level.highest_diff > 0) {
                //The background for the level number.
                IMImage level_number_background( kInkPlate );
                if(kAnimateMenu){
                    level_number_background.addUpdateBehavior(IMFadeIn( fade_in_time, inSineTween ), "");
                }
                level_number_background.setSize(vec2(number_background_width, number_background_width));
                //Because it's rotated it needs a bit more space or else the edges get cut off.
                float extra = number_background_width / 2.0f;
                //Create a new container to ensure that the number and background are centered to each other.
                    level_number_background.setColor(InkAlpha(kInkDark, 0.92f));
                level_number_background.setZOrdering(6);
                level_number_background.setClip(false);
                IMContainer level_number_container(number_background_width, number_background_width);
                level_number_container.addFloatingElement(level_number_background, "level_number_background", vec2(0), 6);

                level.highest_diff;
                //The background for the level number.
                string used_image = star_faded;

                if( level.highest_diff == 1 ) {
                    used_image = star_filled;
                }
                if( level.highest_diff == 2 ) {
                    used_image = head_filled;
                }
                if( level.highest_diff >= 3 ) {
                    used_image = level.highest_diff > 3 ? play_icon : skull_filled;
                }

                IMImage level_number( used_image );
                if( level.highest_diff > 3 ) {
                    level_number.setColor(kInsaneColor);
                }

                float number_width = level_item_width / 10.0f;

                if(kAnimateMenu){
                    level_number.addUpdateBehavior(IMFadeIn( fade_in_time, inSineTween ), "");
                }

                level_number.setSize(vec2(number_width, number_width));
                level_number.setZOrdering(8);
                level_number.setClip(false);
                level_number_container.setElement(level_number);
                level_container.addFloatingElement(level_number_container, "difficulty_icon", vec2(middle_x - (background.getSizeX() / 2.0f) - (level_number_container.getSizeX() / 2.0f) * 0.6f, middle_y - (background.getSizeY() / 2.0f) - (level_number_container.getSizeY() / 2.0f) * 0.6f) , 4);
            }
        } else if(menu_numbered) {
            //The background for the level number.
            IMImage level_number_background( kInkPlate );
            if(kAnimateMenu){
                level_number_background.addUpdateBehavior(IMFadeIn( fade_in_time, inSineTween ), "");
            }
            level_number_background.setSize(vec2(number_background_width, number_background_width));
            //Because it's rotated it needs a bit more space or else the edges get cut off.
            float extra = number_background_width / 2.0f;
            //Create a new container to ensure that the number and background are centered to each other.
            level_number_background.setColor(InkAlpha(kInkDark, 0.92f));
            level_number_background.setZOrdering(6);
            level_number_background.setClip(false);
            IMContainer level_number_container(number_background_width, number_background_width);
            level_number_container.addFloatingElement(level_number_background, "level_number_background", vec2(0), 6);

            //The number of the level shown in the top left corner.
            IMText level_number(""+number, button_font_small);
            if(kAnimateMenu){
                level_number.addUpdateBehavior(IMFadeIn( fade_in_time, inSineTween ), "");
            }
            level_number.setZOrdering(8);
            level_number.setClip(false);
            level_number_container.setElement(level_number);
            level_container.addFloatingElement(level_number_container, "level_number", vec2(middle_x - (background.getSizeX() / 2.0f) - (level_number_container.getSizeX() / 2.0f) * 0.6f, middle_y - (background.getSizeY() / 2.0f) - (level_number_container.getSizeY() / 2.0f) * 0.6f) , 4);
        }

        if(level.completed_levels != -1 && level.total_levels != -1) {
            IMText completed_text(level.completed_levels + "/" + level.total_levels, FontSetup("edosz", 120, HexColor("#CCCCCC"), true));
            completed_text.setAlpha(0.0f);
            completed_text.addMouseOverBehavior(hover_fade_in, "");

            IMDivider title_text_holder_holder("title_text_holder_holder", DOVertical);
            IMDivider title_text_holder("title_text_holder", DOHorizontal);
            title_text_holder.setSize(vec2(level_item_width, level_item_height));
            title_text_holder_holder.setSize(vec2(level_item_width, level_item_height));
            title_text_holder_holder.append(title_text_holder);
            title_text_holder.append(completed_text);
            completed_text.setZOrdering(10);
            level_container.addFloatingElement(title_text_holder_holder, "completed_text", vec2(middle_x - title_text_holder_holder.getSizeX() / 2.0f, middle_y - title_text_holder_holder.getSizeY() / 2.0f), 1);
        }
        
        ControllerItem new_controller_item();
        if(number % max_items == 0){
            IMMessage press_right("shift_menu", 1);
            @new_controller_item.message_right = press_right;
        }else if((number + (max_items - 1))  % max_items == 0){
            IMMessage press_left("shift_menu", -1);
            @new_controller_item.message_left = press_left;
        }
        @new_controller_item.message = on_click;
        level_container.setName("menu_item" + (number - 1));
        @new_controller_item.element = level_container;
        level_container.sendMouseOverToChildren(true);
        AddControllerItem(@new_controller_item);
    }
    row.append(level_divider);

}

bool MenuCanShift(int direction) {
    int new_start_item = current_start_item + (max_rows * max_items * direction);
    if(uint(new_start_item) < levels.size() && new_start_item > -1){
        return true;
    } else{
        return false;
    }
}

int ShiftMenu(int direction) {
    if(!MenuCanShift(direction))return current_start_item;
    //Create a new divider and add the menu again, just like in init, but start at some other level.
    current_start_item += (max_rows * max_items * direction);
    return current_start_item;
}

int NrCustomLevels() {
    int number = 0;
    array<ModID>@ active_sids = GetActiveModSids();
    for( uint i = 0; i < active_sids.length(); i++ ) {
        array<ModLevel>@ menu_items = ModGetSingleLevels(active_sids[i]); 
        for( uint k = 0; k < menu_items.length(); k++ ) {
            number++;
        }
    }
    return number;
}

void AddButton(string text, IMDivider@ parent, string icon_path = "null", string background_path = button_background_diamond, 
                bool animated = true, float button_width = default_button_width, float _text_trailing_space = text_trailing_space, 
                IMMouseOverBehavior@ background_anim = move_button_background, IMMessage@ message = null, float no_icon_spacing = 0.0f, float button_horizontal_spacing = 60.0f,
                bool reversed = false) {
    // (Overgrowth Online: a line of the ink style, ink_menu.as: no icon, no diamond behind it. The
    // arguments stay for the scripts that give them)
    IMDivider main_divider(DOHorizontal);
    IMMessage@ on_click = message !is null ? message : IMMessage(text);
    main_divider.addLeftMouseClickBehavior( IMFixedMessageOnClick(on_click), "" );
    main_divider.addLeftMouseClickBehavior( button_press_sound, "" );
    main_divider.addMouseOverBehavior(button_hover_sound, "");
    main_divider.sendMouseOverToChildren(true);
    InkChoice(main_divider, on_click);

    InkLine line(text, button_width, 85.0f, button_font);
    main_divider.append(line.box);
    parent.append(IMSpacer(DOVertical, 14.0f));
    parent.append( main_divider );
}

void AddFunctionButton(string text, IMDivider@ parent, IMFuncOnClick@ click_behaviour, string icon_path = "null",
                string background_path = button_background_diamond, bool animated = true, float button_width = default_button_width,
                float _text_trailing_space = text_trailing_space, IMMouseOverBehavior@ background_anim = move_button_background,
                float no_icon_spacing = 0.0f, float button_horizontal_spacing = 60.0f, bool reversed = false, int z = 1) {
    IMDivider main_divider(DOHorizontal);
    main_divider.addLeftMouseClickBehavior(click_behaviour, "" );
    main_divider.addLeftMouseClickBehavior( button_press_sound, "");
    main_divider.addMouseOverBehavior(button_hover_sound, "");
    main_divider.sendMouseOverToChildren(true);

    InkLine line(text, button_width, 85.0f, button_font, false, z);
    main_divider.append(line.box);
    parent.append(IMSpacer(DOVertical, 14.0f));
    parent.append( main_divider );
}

void AddButtonReversed(string text, IMDivider@ parent, string icon_path, string background_path, bool animated, float button_width) {
    AddButton(text, parent, icon_path, background_path, animated, button_width, text_trailing_space, move_button_background, null, 0.0f, 60.0f, true);
}

void AddButton(string text, IMDivider@ parent, float _text_trailing_space, string icon = "null") {
    AddButton(text, parent, icon, button_background_diamond, true, 500.0f, _text_trailing_space, mouseover_scale_button, null, 0.0f, 60.0f);
}

void AddBackButton(bool change_diff = false, bool single_star = false, string credits_script = ""){
    float button_trailing_space = kInkLeft - kInkIndent;
    float button_width = 260.0f;
    bool animated = false;
    
    IMDivider right_panel("right_panel", DOHorizontal);
    right_panel.setBorderColor(vec4(0,1,0,1));
    right_panel.setAlignment(CALeft, CABottom);
    right_panel.append(IMSpacer(DOHorizontal, button_trailing_space));
    AddButton("Back", right_panel, arrow_icon, button_back, animated, button_width);
    if( change_diff ){
        right_panel.appendSpacer(70.0f);
        float width = 470.0f;
        string difficulty = GetConfigValueString("difficulty_preset");
        AddButton("Change Difficulty", right_panel, "null", button_background_diamond, animated, width, 40.0f, move_button_background, IMMessage("change_difficulty"), 30.0f);
        uint star_count = 3;
        bool insane = GetCurrentDifficulty() > 3;  // (Expert's skull in its own colour)
        uint highest_star_index = min(3, GetCurrentDifficulty())-1;

        float star_width = 70.0f;
        float star_background_width = (star_width*1.5f) * star_count + (star_width*0.3f);

        if( single_star ) {
            star_background_width = (star_width*1.5f) + (star_width*0.3f);
        }

        IMDivider star_divider(DOHorizontal);
        IMContainer star_container(star_background_width,star_width*1.3f);

        IMImage star_background( kInkPlate );
        star_background.setColor(InkAlpha(kInkDark, 0.6f));
        star_background.setSize(vec2(star_background_width, star_width*1.3f));
        star_background.setZOrdering(7);
        star_container.addFloatingElement(star_background, "star_background", vec2(0.0f, 0.0f), 4);

        uint rendered = 0;
        for( uint i = 0; i < star_count; i++ ) {
            //The background for the level number.
            if( i == highest_star_index || single_star == false ) {
                string used_image = star_faded;
                if( i == 1 ) {
                    used_image = head_faded;
                }
                if( i == 2 ) {
                    used_image = skull_faded;
                }
                if( int(i) < GetCurrentDifficulty() ) {
                    used_image = star_filled;
                    if( i == 1 ) {
                        used_image = head_filled;
                    }
                    if( i == 2 ) {
                        used_image = skull_filled;
                    }
                }
                if(insane && i == highest_star_index) {
                    used_image = play_icon;
                }
                IMImage level_star( used_image );
                if(insane && i == highest_star_index) {
                    level_star.setColor(kInsaneColor);
                }
                if(kAnimateMenu){
                    level_star.addUpdateBehavior(IMFadeIn( fade_in_time, inSineTween ), "");
                }
                level_star.setSize(vec2(star_width, star_width));

                level_star.setZOrdering(8);
                level_star.setClip(false);
                IMContainer level_star_container(star_width, star_width);
                level_star_container.addFloatingElement(level_star, "diff_star_" + i, vec2(0), 6);

                star_container.addFloatingElement(level_star_container, "diff_star_" + i, vec2( star_width*1.5f * rendered + star_width * 0.15f * 2.5f, star_width * 0.15f ) , 4);
                rendered++;
            }
        }

        star_divider.append(star_container);
        right_panel.appendSpacer(30.0f);
        right_panel.append(star_divider);
    }
    if(credits_script != "") {
        right_panel.appendSpacer(750.0f);
        IMMessage credits_message("credits",credits_script);
        AddButton("Credits", right_panel, "null", button_background_diamond, animated, 300.0f, 40.0f, move_button_background, credits_message, 30.0f);
    }
    imGUI.getFooter().setAlignment(CALeft, CACenter);
    imGUI.getFooter().setElement(right_panel);
}

void AddTitleHeader(string title, IMDivider@ parent){
    IMDivider header_holder("header_holder", DOHorizontal);
    header_holder.append(IMSpacer(DOHorizontal, kInkLeft));
    IMText header_text(title, InkFont(title, title_font));
    header_text.setZOrdering(3);
    header_holder.append(header_text);
    imGUI.getHeader().setAlignment(CALeft, CABottom);
    parent.append(header_holder);
    parent.appendSpacer(40);
}

void AddVerticalBar(){
    float bar_width = 150.0f;
    float bar_x_pos = 300.0f;
    
    IMImage bar( "Textures/ui/menus/main/white_square.png" );
    bar.setSize(vec2(bar_width, screenMetrics.GUISpace.y));
    bar.setColor(button_background_color);
    imGUI.getBackgroundLayer().addFloatingElement( bar, "bar", vec2(bar_x_pos, 0.0f), 2);
}

string GetRandomBackground(){
    array<string> background_paths;
    int counter = 0;
    while(true){
        string path = "Textures/ui/menus/main/bg/background_" + counter + ".jpg";
        if(FileExists("Data/" + path)){
            background_paths.insertLast(path);
            counter++;
        }else{
            break;
        }
    }
    if(background_paths.size() < 1){
        return "Textures/error.tga";
    }else{
        return background_paths[rand()%background_paths.size()];
    }
}

// (Overgrowth Online: a row of the ink style. The list opens under it)
void AddDropDown(string text, IMDivider@ parent, DropdownConfiguration@ configuration, string extra_text = "", bool resolution = false){
    IMContainer@ row = InkRow(text, kInkRow, kInkRowHeight, extra_text);
    IMContainer parent_container(kInkRow - kInkRowValue, kInkRowHeight);
    parent_container.sendMouseOverToChildren(true);

    const float chevron_size = 28.0f;
    IMContainer main_button_container(kInkRow - kInkRowValue, kInkRowHeight);
    IMText current_value_text("NA", button_font_small);
    main_button_container.addFloatingElement(InkValue(current_value_text, kInkRow - kInkRowValue - 48.0f, kInkRowHeight), "value", vec2(0.0f), 2);
    IMImage chevron(kInkChevron);
    chevron.setSize(vec2(chevron_size));
    chevron.setColor(kInkValue);
    chevron.setRotation(-90);
    main_button_container.addFloatingElement(chevron, "chevron", vec2(kInkRow - kInkRowValue - chevron_size, (kInkRowHeight - chevron_size) * 0.5f), 2);

    parent_container.addFloatingElement(main_button_container, "main_button", vec2(0.0f));
    row.addFloatingElement(parent_container, "value_box", vec2(kInkRowValue, 0.0f));

    IMMessage dropdown_message("ui_element_clicked", text);
    row.addLeftMouseClickBehavior( IMFixedMessageOnClick(dropdown_message), "");
    InkChoice(row, dropdown_message);
    DropdownMenu@ menu;
    if(resolution) @menu = ResolutionDropdownMenu(text, current_value_text, parent_container, main_button_container, @configuration);
    else @menu = DropdownMenu(text, current_value_text, parent_container, main_button_container, @configuration);
    @menu.row = row;
    gui_elements.insertLast(menu);
    parent.append(row);
}

void AddResolutionDropDown(string text, IMDivider@ parent, DropdownConfiguration@ configuration, string extra_text = ""){
    AddDropDown(text, parent, configuration, extra_text, true);
}

void AddTextboxNumeric(IMDivider@ parent, string textbox_name, string config_value, int min_value, int max_value){
    float textbox_width = 150.0f;
    float textbox_height = 75.0f;
    
    IMText text("0", button_font_small);

    IMContainer text_container(textbox_width, textbox_height);
    text_container.addLeftMouseClickBehavior(IMFixedMessageOnClick("enable_element", textbox_name), "");

    IMDivider text_divider(DOHorizontal);
    text_divider.setAlignment(CACenter, CACenter);
    text_divider.append(text);
    text_divider.setZOrdering(4);
    text.setZOrdering(4);
    text_container.setElement(text_divider);

    parent.append(text_container);

    TextboxNumeric textbox(textbox_name, config_value, min_value, max_value);
    textbox.SetText(@text);
    textbox.PutCurrentValue();

    gui_elements.insertLast(@textbox);
}

void AddCustomResolutionInput(IMDivider@ parent){
    float whole_option_width = kInkRowValue * 2.0f;
    
    IMDivider main_divider("main_divider" + "resolution", DOHorizontal);
    IMDivider left_divider("left_divider" + "resolution", DOHorizontal);
    IMDivider right_divider("right_divider" + "resolution", DOHorizontal);
    
    left_divider.setAlignment(CALeft, CACenter);
    main_divider.setAlignment(CALeft, CACenter);
    
    IMText label("Custom resolution", button_font_small);
    left_divider.append(label);
    left_divider.setSizeX(whole_option_width / 2.0f);
    
    AddTextboxNumeric(right_divider, "textbox_screenwidth", "screenwidth", 640, 9999);
    right_divider.append(IMText("x", button_font_small));
    AddTextboxNumeric(right_divider, "textbox_screenheight", "screenheight", 400, 9999);

    IMContainer button_holder(200.0f, 75.0f);
    
    IMMessage on_click("save_unsaved_changes"); // SwitchOption doesn't do anything to a numeric input box, so this is fine
    IMText button_label("Apply", button_font_small);
    button_label.addMouseOverBehavior(text_color_mouse_over, "");
    button_label.addLeftMouseClickBehavior(IMFixedMessageOnClick(on_click), "");
    button_holder.setElement(button_label);
    
    AddControllerItem(button_holder, on_click);
    right_divider.append(button_holder);

    SetNext("textbox_screenwidth", "textbox_screenheight");
    SetNext("textbox_screenheight", "textbox_screenwidth");

    main_divider.append(left_divider);
    main_divider.append(right_divider);
    
    parent.append(main_divider);
}

void AddLabel(string text, IMDivider@ parent){
    IMContainer main_container(kInkRow, 44.0f);
    main_container.setAlignment(CALeft, CACenter);
    IMText title(text, ink_note_font);
    main_container.setElement(title);
    parent.append(main_container);
}

void AddKeyRebind(string text, IMDivider@ parent, string binding_category, string binding){
    IMContainer@ row = InkRow(text);
    IMContainer rebind_holder(kInkRow - kInkRowValue, kInkRowHeight);
    rebind_holder.sendMouseOverToChildren(true);
    IMMessage rebind_message("rebind_activate", gui_elements.size());
    row.addLeftMouseClickBehavior( IMFixedMessageOnClick(rebind_message), "");

    IMText current_value("NA", button_font_small);
    IMContainer@ rebind_button = InkValue(current_value, kInkRow - kInkRowValue, kInkRowHeight);
    rebind_holder.setElement(rebind_button);
    row.addFloatingElement(rebind_holder, "value_box", vec2(kInkRowValue, 0.0f), 2);

    InkChoice(row, rebind_message);
    gui_elements.insertLast(KeyRebind(text, current_value, rebind_holder, rebind_button, binding_category, binding));
    parent.append(row);
}

void AddBasicButton(string text, string message, float button_width, IMDivider@ parent){
    IMContainer main_container(kInkRow, 84.0f);
    main_container.setAlignment(CALeft, CACenter);
    main_container.setElement(InkTile(text, IMMessage(message), button_width, 54.0f, false));
    gui_elements.insertLast(BasicButton());
    parent.append(main_container);
}

void AddCategoryButton(string text, IMDivider@ parent){
    IMMessage message("switch_category");
    message.addString(text);
    InkLine line(text, 380.0f, 76.0f * MenuSqueeze(), button_font_large);
    line.OneOfMany();
    line.box.setName("Category_" + text);
    line.box.addLeftMouseClickBehavior( IMFixedMessageOnClick(message), "" );
    line.box.addLeftMouseClickBehavior( button_press_sound, "" );
    line.box.addMouseOverBehavior(button_hover_sound, "");
    parent.append(line.box);
    parent.appendSpacer(8.0f * MenuSqueeze());
    InkChoice(line.box, message);
    category_elements.insertLast(CategoryButton(text, line));
}

void AddCheckBox(string text, IMDivider@ parent, string config_name, float leading_trailing_space = 200.0f){
    // (Overgrowth Online: a whole row, or one of two columns: those give no space before it)
    float row_width = leading_trailing_space > 0.0f ? kInkRow : kInkColumn;
    IMContainer@ row = InkRow("", row_width);
    IMImage@ tick = InkTick(row, text, kInkRowHeight);

    IMMessage onclick("option_changed");
    onclick.addString(text);
    onclick.addString("true");
    row.addLeftMouseClickBehavior( IMFixedMessageOnClick( onclick ), "");
    InkChoice(row, onclick);
    gui_elements.insertLast(Checkbox(text, row, tick, config_name));
    parent.append(row);
}

// (Overgrowth Online: in one row, or, big, its bar under its name over the whole width; track: a
// picture for its bar)
void AddSlider(string text, IMDivider@ parent, string config_name, float max_value, float max_percentage = 100.0f, float min_value = 0.0f, float min_percentage = 0.0f, bool exponential_curve = false,
               bool big = false, float width = kInkRow, string track = ""){
    float height = big ? 104.0f : kInkRowHeight;
    const float value_width = big ? 300.0f : 160.0f;
    IMContainer@ row = big ? IMContainer(width, height) : InkRow(text, width, height);
    float bar_at = big ? 0.0f : kInkRowValue;
    InkBar bar(big ? width : width - bar_at - value_width, 46.0f, track);
    row.addFloatingElement(bar.box, "bar", vec2(bar_at, big ? 50.0f : (height - 46.0f) * 0.5f), 2);

    IMText value("25%", big ? button_font_large : button_font_small);
    row.addFloatingElement(InkValue(value, value_width, big ? 56.0f : height), "value", vec2(width - value_width, 0.0f), 2);
    if(big) {
        IMText name(text, InkFont(text, button_font_large));
        name.setZOrdering(2);
        row.addFloatingElement(name, "name", vec2(0.0f), 2);
        row.sendMouseOverToChildren(false);
    }

    IMMessage message_left("option_changed");
    message_left.addString(text);
    message_left.addString("-");
    IMMessage message_right("option_changed");
    message_right.addString(text);
    message_right.addString("+");
    AddControllerItem(row, null, message_left, message_right, null, null);

    Slider slider(text, bar.box, bar.knob, value, config_name, max_value, max_percentage, min_value, min_percentage, exponential_curve);
    @slider.fill = bar.fill;
    slider.Show();
    gui_elements.insertLast(slider);
    parent.append(row);
}

// Overgrowth Online: a slider from low to high shown as shown_low to shown_high with its unit
void AddUnitSlider(string text, IMDivider@ parent, string config_name, float low, float high, float shown_low, float shown_high, string unit,
                   bool big = false, float width = kInkRow, string track = ""){
    slider_unit = unit;
    AddSlider(text, parent, config_name, high, shown_high, low, shown_low, false, big, width, track);
    slider_unit = "%";
}

void AddScrollBar(IMDivider@ parent, float bar_width, float bar_height, int num_items, int max_items, int current_item){
    float slider_button_size = 22.0f;
    bar_height -= 100.0f;  // page arrows
    if(num_items <= max_items || max_items <= 0 || bar_height <= slider_button_size){
        parent.appendSpacer(bar_width);
        return;
    }
    float button_height = max(slider_button_size, bar_height * max_items / num_items);
    float travel = bar_height - button_height;

    IMDivider main_divider("slider_main_divider", DOVertical);
    IMContainer main_container("scrollbar", bar_width, bar_height);
    AddNextPageArrow(main_divider, -1);
    
    main_container.setAlignment(CACenter, CACenter);
    
    IMContainer slider_holder(bar_width, bar_height);
    slider_holder.setAlignment(CACenter, CACenter);

    IMImage slider_image(kInkPlate);
    slider_image.setColor(InkAlpha(kInkBone, 0.25f));
    slider_image.setZOrdering(2);
    slider_image.setSize(vec2(5.0f, bar_height));
    slider_image.setClip(false);
    slider_holder.setElement(slider_image);

    IMImage slider_button_image( kInkPlate );
    slider_button_image.setColor(button_font.color);
    slider_button_image.addMouseOverBehavior(text_color_mouse_over, "");
    slider_button_image.setClip(false);
    slider_button_image.setZOrdering(3);
    slider_button_image.setSize(vec2(slider_button_size, button_height));

    float slider_pos_y = travel * current_item / (num_items - max_items);
    slider_holder.addFloatingElement(slider_button_image, "slider_button", vec2(bar_width / 2.0f - slider_button_size / 2.0f, slider_pos_y));
    slider_holder.setName("slider_container");

    main_divider.append(slider_holder);
    
    IMMessage message_up("shift_menu", -1);
    IMMessage message_down("shift_menu", 1);
    
    AddControllerItem(main_container, null, null, null, message_up, message_down);
    gui_elements.insertLast(ScrollBar(slider_holder, slider_button_image, current_item, num_items - max_items, travel));
    AddNextPageArrow(main_divider, 1);
    main_container.setElement(main_divider);
    parent.append(main_container);
}

void ToggleUIElement(string name){
    for(uint i = 0; i < gui_elements.size(); i++){
        if(gui_elements[i].name == name){
            gui_elements[i].ToggleElement();
        }
    }
}

/// Holds all required data for a popup and creates the IMContainer that is to be added to the screen
/// Can be overridden to allow all sorts of popups
class PopupData {
    string title;
    string body;

    IMContainer@ CreatePopup() {
        float width = 100000; // We set the width really high to encapsulate the entire screen

        IMImage background(kInkPlate);
        background.setColor(InkAlpha(kInkDark, 0.94f));
        background.setSize(vec2(width, 200 + CalculateLineCount(body) * 48));

        IMImage dim(kInkPlate);  // (Overgrowth Online: the whole menu behind it, darker)
        dim.setColor(InkAlpha(kInkDark, 0.8f));
        dim.setSize(vec2(width, 6000.0f));
        dim.setClip(false);

        IMDivider left_panel("left_panel", DOVertical);
        left_panel.setAlignment(CALeft, CACenter);
        left_panel.append(IMSpacer(DOVertical, 100));

        IMDivider horizontal_buttons_holder(DOHorizontal);
        horizontal_buttons_holder.setZOrdering(15002);

        IMDivider buttons_holder("buttons_holder", DOVertical);
        buttons_holder.setAlignment(CACenter, CACenter);
        horizontal_buttons_holder.append(buttons_holder);
        left_panel.append(horizontal_buttons_holder);
        
        IMText header_text(title, button_font);
        buttons_holder.append(header_text);

        IMContainer@ body_container = CreateTextBlock(body);
        buttons_holder.append(body_container);

        // Add back button
        float button_trailing_space = 130.0f;
        float button_width = 130.0f;
        AddFunctionButton("Ok!", buttons_holder, IMFuncOnClick(function() { RemovePopup(); }), "null", button_background_diamond, true, button_width, button_trailing_space, move_button_background, 30.0f, 60.0f, false, 15001);

        // Attach everything to main div
        IMContainer container("main");
        container.setSizeX(width);
        container.addFloatingElement(dim, "dim", vec2(UNDEFINEDSIZE, UNDEFINEDSIZE), 14990);
        container.addFloatingElement(@background, "background", vec2(UNDEFINEDSIZE, UNDEFINEDSIZE), 15000);
        container.setElement(left_panel);
        return @container;
    }

    /// This method mirrors parts the "CreateTextBlock" body, as we can't easily return the linecount in AngelScript
    int CalculateLineCount(string text, int max_chars_per_line = 45) {
        int line_chars = 0;
        int num_lines = 1;
        
        array<string> words = join(text.split("\n"), " \n ").split(" ");
        for(uint i = 0; i < words.size(); i++) {
            if(words[i] == "\n" || line_chars + words[i].length() > max_chars_per_line) {
                num_lines++;
            }

            if(words[i] != "\n") {
                line_chars += words[i].length();
            }
        }

        return num_lines;
    }

    /// TODO IMText doesn't fully support new lines. Preferably, we should add support for it through C++.
    /// We create a seperate method to generate a textblock with linebreaks instead
    IMContainer@ CreateTextBlock(string text, int max_chars_per_line = 45) {
        IMContainer body_container(500, 0);
        body_container.setAlignment(CACenter, CACenter);

        IMDivider body_div("body_div", DOVertical);
        body_div.setZOrdering(15001);
        body_container.setElement(body_div);

        IMText@ current_line = @IMText("", button_font_small);
        body_div.append(@current_line);

        int line_chars = 0;
        array<string> words = join(text.split("\n"), " \n ").split(" ");
        for(uint i = 0; i < words.size(); i++) {
            // Add linebreak
            if(words[i] == "\n" || line_chars + words[i].length() > max_chars_per_line) {
                line_chars = 0;
                IMText new_line("", button_font_small);
                @current_line = @new_line;
                body_div.append(@current_line);
            }

            // Append Text
            if(words[i] != "\n") {
                current_line.setText(current_line.getText() + words[i] + " ");
                line_chars += words[i].length();
            }
        }

        return body_container;
    }
}

void QueueBasicPopup(string title, string body) {
    PopupData popup();
    popup.title = title;
    popup.body = body;

    QueuePopup(popup);
}

void QueuePopup(PopupData@ popup) {
    popup_queue.insertLast(popup);

    if(!HasPopup()) {
        TryQueueNextPopup();
    }
}

bool HasPopup() {
    array<IMElement@> floating_elements = imGUI.getMain().getFloatingContents();
    for(uint i = 0; i < floating_elements.length(); i++) {
        if(floating_elements[i].getName() == "ingame_popup") {
            return true;
        }
    }
    return false;
}

bool TryQueueNextPopup() {
    if(popup_queue.length() > 0) {
        // Pop Queue
        PopupData popup_data = popup_queue[0];
        popup_queue.removeAt(0);

        // Create and attach the dequeued popup
        IMContainer@ popup_container = popup_data.CreatePopup();
        imGUI.getMain().getContents().setPauseBehaviors(true);
        imGUI.getMain().addFloatingElement(popup_container, "ingame_popup", vec2(UNDEFINEDSIZE, UNDEFINEDSIZE));
        return true;
    }
    return false;
}

void RemovePopup() {
    imGUI.getMain().getContents().setPauseBehaviors(false);
    if(!TryQueueNextPopup()) {
        imGUI.getMain().removeElement("ingame_popup");
    }
}

void AddNextPageArrow(IMDivider@ parent, int direction){
    float arrow_width = 50.0f;
    float arrow_height = 50.0f;
    //The extra space is needed for the arrow scaleonmouseover animation, or else they push the other elements.
    float extra = 50.0f;

    IMImage arrow( kInkPath + "arrow.png" );
    arrow.addMouseOverBehavior( text_color_mouse_over, "" );
    IMContainer arrow_container("arrow_container" + direction, DOHorizontal);
    arrow_container.setSize(vec2(arrow_width + extra, arrow_height + extra));
    if(kAnimateMenu){
        arrow.addUpdateBehavior(IMMoveIn ( move_in_time, vec2(move_in_distance * -1, 0), inQuartTween ), "");
    }
    arrow.setClip(false);
    if(direction != -1){
        arrow.setRotation(180);
    }
    arrow.scaleToSizeX(arrow_width);
    arrow_container.setSize(vec2(arrow.getSizeX(), arrow.getSizeY()));
    arrow_container.addFloatingElement(arrow, "arrow" + direction, vec2( 0.0f ));
    arrow.setColor(button_font.color);
    arrow.addLeftMouseClickBehavior( IMFixedMessageOnClick("shift_menu", direction), "");
    parent.append(arrow_container);
}

// Draw the fancy scrolling ribbon background/foreground
// Assumes:
//  - the GUI has at least one background and foreground layer
//  - there's nothing else in the first background and first foreground layer
class RibbonEffect {

    IMGUI@ theGUI;  // GUI to modify

    // Coordinates (in GUI space) for the various
    // Foreground objects
    vec2 fgUpper1Position;
    vec2 fgUpper2Position;
    vec2 fgLower1Position;
    vec2 fgLower2Position;
    // Background objects
    vec2 bgRibbonUp1Position;
    vec2 bgRibbonUp2Position;
    vec2 bgRibbonDown1Position;
    vec2 bgRibbonDown2Position;

    vec4 bgColor;
    vec4 fgColor;
    vec4 ribbonUpColor;
    vec4 ribbonDownColor;



    RibbonEffect( IMGUI@ _GUI,
              vec4 _bgColor = vec4(1.0,1.0,1.0,0.8 ),
              vec4 _fgColor = vec4( 0.7,0.7,0.7,0.7 ),
              vec4 _ribbonUpColor = vec4( 0.0,0.0,0.0,1.0 ),
              vec4 _ribbonDownColor = vec4( 0.0,0.0,0.0,1.0 ) ) {
        @theGUI = @_GUI;
        bgColor = _bgColor;
        fgColor = _fgColor;
        ribbonUpColor = _ribbonUpColor;
        ribbonDownColor = _ribbonDownColor;
    }

    // Derive the starting offsets the various visual components
    void resetPositions() {
        fgUpper1Position =      vec2( 0,    0 );
        fgUpper2Position =      vec2( 2560, 0 );
        fgLower1Position =      vec2( 0,    screenMetrics.GUISpace.y/2 );
        fgLower2Position =      vec2( 2560, screenMetrics.GUISpace.y/2 );
        bgRibbonUp1Position =   vec2( 0, 0 );
        bgRibbonUp2Position =   vec2( 0, screenMetrics.GUISpace.y );
        bgRibbonDown1Position = vec2( 0, 0 );
        bgRibbonDown2Position = vec2( 0, -screenMetrics.GUISpace.y );
    }

    // Make this a separate function so we can call it on resize
    void reset() {

        resetPositions();

        // get references to the foreground and background containers
        IMContainer@ background = theGUI.getBackgroundLayer();
        IMContainer@ foreground = theGUI.getForegroundLayer();

        background.clear();
        background.clear();

        // Make a new image
        IMImage backgroundImage("Textures/ui/menus/ribbon/blue_gradient_c_nocompress.tga");
        // fill the screen
        backgroundImage.setSize(vec2(2560.0, screenMetrics.GUISpace.y));
        backgroundImage.setColor( bgColor );
        // Call it bgBG and give it a z value of 1 to put it furthest behind
        background.addFloatingElement( backgroundImage, "bgBG", vec2( 0, 0 ), 1 );

        // Make a new image for half the upper image
        IMImage fgImageUpper1("Textures/ui/menus/ribbon/red_gradient_border_c.tga");
        fgImageUpper1.setSize(vec2(2560, screenMetrics.GUISpace.y/2));
        fgImageUpper1.setColor( fgColor );
        // use only the top half(ish) of the image
        fgImageUpper1.setImageOffset( vec2(0,0), vec2(1024, 600) );
        // flip it upside down
        fgImageUpper1.setRotation( 180 );
        // Call it gradientUpper1
        foreground.addFloatingElement( fgImageUpper1, "gradientUpper1", fgUpper1Position, 2 );

        // repeat for a second image so we can scroll unbrokenly
        IMImage fgImageUpper2("Textures/ui/menus/ribbon/red_gradient_border_c.tga");
        fgImageUpper2.setSize(vec2(2560, screenMetrics.GUISpace.y/2));
        fgImageUpper2.setColor( fgColor );
        fgImageUpper2.setImageOffset( vec2(0,0), vec2(1024, 600) );
        fgImageUpper2.setRotation( 180 );
        foreground.addFloatingElement( fgImageUpper2, "gradientUpper2", fgUpper2Position, 2 );

        // repeat again for the bottom image(s) (not flipped this time)
        IMImage bgImageLower1("Textures/ui/menus/ribbon/red_gradient_border_c.tga");
        bgImageLower1.setSize(vec2(2560, screenMetrics.GUISpace.y/2));
        bgImageLower1.setColor( fgColor );
        bgImageLower1.setImageOffset( vec2(0,0), vec2(1024, 600) );
        foreground.addFloatingElement( bgImageLower1, "gradientLower1", fgLower1Position, 2 );

        IMImage fgImageLower2("Textures/ui/menus/ribbon/red_gradient_border_c.tga");
        fgImageLower2.setSize(vec2(2560, screenMetrics.GUISpace.y/2));
        fgImageLower2.setColor( fgColor );
        fgImageLower2.setImageOffset( vec2(0,0), vec2(1024, 600) );
        foreground.addFloatingElement( fgImageLower2, "gradientLower2", fgLower2Position, 2 );

        // Repeat this same process for the two 'ribbons' which will, instead' go up and down
        IMImage bgRibbonUp1("Textures/ui/menus/ribbon/giometric_ribbon_c.tga");
        bgRibbonUp1.setImageOffset( vec2(256,0), vec2(768, 1024) );
        // Fill the left half of the screen
        bgRibbonUp1.setSize(vec2(1280, screenMetrics.GUISpace.y));
        bgRibbonUp1.setColor( ribbonUpColor );
        // Put this at the front of the blue background (z=3)
        background.addFloatingElement( bgRibbonUp1, "ribbonUp1", bgRibbonUp1Position, 3 );

        IMImage bgRibbonUp2("Textures/ui/menus/ribbon/giometric_ribbon_c.tga");
        bgRibbonUp2.setImageOffset( vec2(256,0), vec2(768, 1024) );
        bgRibbonUp2.setSize(vec2(1280, screenMetrics.GUISpace.y));
        bgRibbonUp2.setColor( ribbonUpColor );
        background.addFloatingElement( bgRibbonUp2, "ribbonUp2", bgRibbonUp2Position, 3 );

        IMImage bgRibbonDown1("Textures/ui/menus/ribbon/giometric_ribbon_c.tga");
        bgRibbonDown1.setImageOffset( vec2(256,0), vec2(768, 1024) );
        bgRibbonDown1.setSize(vec2(1280, screenMetrics.GUISpace.y));
        bgRibbonDown1.setColor( ribbonDownColor );
        background.addFloatingElement( bgRibbonDown1, "ribbonDown1", bgRibbonDown1Position, 3 );

        IMImage bgRibbonDown2("Textures/ui/menus/ribbon/giometric_ribbon_c.tga");
        bgRibbonDown2.setImageOffset( vec2(256,0), vec2(768, 1024) );
        bgRibbonDown2.setSize(vec2(1280, screenMetrics.GUISpace.y));
        bgRibbonDown2.setColor( ribbonDownColor );
        background.addFloatingElement( bgRibbonDown2, "ribbonDown2", bgRibbonDown2Position, 3 );

    }

    // Go through the motions
    void update() {
        // Calculate the new positions
        fgUpper1Position.x -= 2;
        fgUpper2Position.x -= 2;
        fgLower1Position.x -= 1;
        fgLower2Position.x -= 1;
        bgRibbonUp1Position.y -= 1;
        bgRibbonUp2Position.y -= 1;
        bgRibbonDown1Position.y += 1;
        bgRibbonDown2Position.y += 1;

        // wrap the images around
        if( fgUpper1Position.x == 0 ) {
            fgUpper2Position.x = 2560;
        }

        if( fgUpper2Position.x == 0 ) {
            fgUpper1Position.x = 2560;
        }

        if( fgLower1Position.x == 0 ) {
            fgLower2Position.x = 2560;
        }

        if( fgLower2Position.x == 0 ) {
            fgLower1Position.x = 2560;
        }

        if( bgRibbonUp1Position.y <= -screenMetrics.GUISpace.y ) {
            bgRibbonUp1Position.y = screenMetrics.GUISpace.y;
        }

        if( bgRibbonUp2Position.y <= -screenMetrics.GUISpace.y ) {
            bgRibbonUp2Position.y = screenMetrics.GUISpace.y;
        }

        if( bgRibbonDown1Position.y >= screenMetrics.GUISpace.y ) {
            bgRibbonDown1Position.y = -screenMetrics.GUISpace.y;
        }

        if( bgRibbonDown2Position.y >= screenMetrics.GUISpace.y ) {
            bgRibbonDown2Position.y = -screenMetrics.GUISpace.y;
        }

        // Get a reference to the first background container
        IMContainer@ background = theGUI.getBackgroundLayer();
        IMContainer@ foreground = theGUI.getForegroundLayer();

        // Update the images position in the container
        foreground.moveElement( "gradientUpper1", fgUpper1Position );
        foreground.moveElement( "gradientUpper2", fgUpper2Position );
        foreground.moveElement( "gradientLower1", fgLower1Position );
        foreground.moveElement( "gradientLower2", fgLower2Position );
        background.moveElement( "ribbonUp1",      bgRibbonUp1Position );
        background.moveElement( "ribbonUp2",      bgRibbonUp2Position );
        background.moveElement( "ribbonDown1",    bgRibbonDown1Position );
        background.moveElement( "ribbonDown2",    bgRibbonDown2Position );
    }

};

// keep track of the math for our backgrounds
class BackgroundObject {
    int z;          // z ordering
    vec2 startPos; // where does it start rendering?
    float sizeX;     // how big is this in the x direction?
    vec2 shiftSize; // how much to shift it by for parallax
    string filename;// what file to load for this
    string GUIname; // name used to find this in the GUI
    float alpha;    // alpha value
    bool fadeIn;    // should we fade in

    BackgroundObject( string _fileName, string _GUIname, int _z,
                      vec2 _startPos, float _sizeX, vec2 _shiftSize, float _alpha,
                      bool _fadeIn ) {
        z = _z;
        startPos = _startPos;
        sizeX = _sizeX;
        shiftSize = _shiftSize;
        filename = _fileName;
        GUIname = _GUIname;
        alpha = _alpha;
        fadeIn = _fadeIn;
    }

    void addToGUI( IMGUI@ theGUI ) {
        // Set it to our background image
        IMImage backgroundImage( filename );

        backgroundImage.setSkipAspectFitting(true);
        backgroundImage.setCenter(true);

        if((backgroundImage.getSizeX() / backgroundImage.getSizeY()) > (screenMetrics.getScreenWidth() / screenMetrics.getScreenHeight())) {
            backgroundImage.scaleToSizeY(screenMetrics.getScreenHeight());
        } else {
            backgroundImage.scaleToSizeX(screenMetrics.getScreenWidth());
        }

        backgroundImage.setAlpha(alpha);

        if(fadeIn && kAnimateMenu) {
            backgroundImage.addUpdateBehavior( IMFadeIn( 2000, inSineTween ), filename + "-fadeIn" );
        }

        // Now set this as the element in the background container, this will center it
        theGUI.getBackgroundLayer().addFloatingElement( backgroundImage,
                                                           GUIname,
                                                           startPos,
                                                           z );
    }

    void adjustPositionByMouse( IMGUI@ theGUI ) {
        vec2 mouseRatio = vec2( theGUI.guistate.mousePosition.x/screenMetrics.GUISpace.x,
                                theGUI.guistate.mousePosition.y/screenMetrics.GUISpace.y );

        vec2 shiftPosition = vec2( shiftSize.x * mouseRatio.x,
                                   0 );//int( float(shiftSize.y) * mouseRatio.y ) );

        theGUI.getBackgroundLayer().moveElement( GUIname, startPos + shiftPosition );
    }

}

// Draw the picture for the background
void setBackGround(float alpha = 1.0) {
    // Clear the current background
    bgobjects.resize(0);
    imGUI.getBackgroundLayer( 0 ).clear();
    
    bgobjects.insertLast(BackgroundObject( GetInterlevelData("background"),
                                            "Background",
                                            1,
                                            vec2(0,0),
                                            screenMetrics.GUISpace.x,
                                            vec2(0,0),
                                            alpha,
                                            false ));
    for( uint i = 0; i < bgobjects.length(); ++i ) {
        bgobjects[i].addToGUI( imGUI );
    }
    InkShade(ink_shade_width, ink_shade_dim);  // (Overgrowth Online)
}

string ToLowerCase(string input){
    string output;
    for(uint i = 0; i < input.length(); i++){
        if(input[i] >= 65 &&  input[i] <= 90){
            string lower_case('0');
            lower_case[0] = input[i] + 32;
            output += lower_case;
        }else{
            string new_character('0');
            new_character[0] = input[i];
            output += new_character;
        }
    }
    return output;
}

class Search {
    bool active = false;
    bool pressed_return = false;
    int initial_sequence_id;
    IMText@ search_field;
    IMDivider@ parent;
    IMContainer@ clear_search;
    string query = "";
    int current_index = 0;
    int cursor_offset = 0;
    float long_press_input_timer = 0.0f;
    float long_press_timer = 0.0f;
    float long_press_threshold = 0.5f;
    float long_press_interval = 0.1f;
    uint max_query_length = 20;
    Search(){
        
    }
    void ResetSearch(){
        query = "";
        active = false;
        pressed_return = false;
    }
    void Activate(){
        if(active){return;}
        query = "";
        active = true;
        array<KeyboardPress> inputs = GetRawKeyboardInputs();
        if(inputs.size() > 0){
            initial_sequence_id = inputs[inputs.size()-1].s_id;
        }else{
            initial_sequence_id = -1;
        }
        parent.clear();
        parent.clearLeftMouseClickBehaviors();
        IMText new_search_field("", button_font_small);
        parent.append(new_search_field);
        @search_field = @new_search_field;
        IMText cursor("_", button_font_small);
        cursor.addUpdateBehavior(pulse, "");
        cursor.setZOrdering(4);
        parent.append(cursor);
    }
    void Deactivate(){
        active = false;
    }
    void SetSearchField(IMText@ _search_field, IMDivider@ _parent, IMContainer@ _clear_search){
        @search_field = @_search_field;
        @parent = @_parent;
        @clear_search = @_clear_search;
    }
    void Update(){
        if(active){
            if(GetInputPressed(0, "menu_left")){
                if((cursor_offset) < int(query.length())){
                    cursor_offset++;
                    SetCurrentSearchQuery();
                }
            }
            else if(GetInputPressed(0, "menu_right")){
                if(cursor_offset > 0){
                    cursor_offset--;
                    SetCurrentSearchQuery();
                }
            }
            if(long_press_timer > long_press_threshold){
                if(GetInputDown(0, "backspace")){
                    long_press_input_timer += time_step;
                    if(long_press_input_timer > long_press_interval){
                        long_press_input_timer = 0.0f;
                        //Check if there are enough chars to delete the last one.
                        if(query.length() - cursor_offset > 0){
                            uint new_length = query.length() - 1;
                            if(new_length >= 0 && new_length <= max_query_length){
                                query.erase(query.length() - cursor_offset - 1, 1);
                                SetCurrentSearchQuery();
                                return;
                            }
                        }else{
                            return;
                        }
                    }
                }else if(GetInputDown(0, "delete")){
                    long_press_input_timer += time_step;
                    if(long_press_input_timer > long_press_interval){
                        long_press_input_timer = 0.0f;
                        //Check if there are enough chars to delete the next one.
                        if(cursor_offset > 0){
                            query.erase(query.length() - cursor_offset, 1);
                            cursor_offset--;
                            SetCurrentSearchQuery();
                        }
                        return;
                    }
                }else if(GetInputDown(0, "menu_left")){
                    long_press_input_timer += time_step;
                    if(long_press_input_timer > long_press_interval){
                        long_press_input_timer = 0.0f;
                        if((cursor_offset) < int(query.length())){
                            cursor_offset++;
                            SetCurrentSearchQuery();
                        }
                    }
                    return;
                }else if(GetInputDown(0, "menu_right")){
                    long_press_input_timer += time_step;
                    if(long_press_input_timer > long_press_interval){
                        long_press_input_timer = 0.0f;
                        if(cursor_offset > 0){
                            cursor_offset--;
                            imGUI.receiveMessage( IMMessage("refresh_menu_by_name") );
                        }
                    }
                    return;
                }else{
                    long_press_input_timer = 0.0f;
                }
                if(!GetInputDown(0, "delete") && !GetInputDown(0, "backspace") && !GetInputDown(0, "menu_left") && !GetInputDown(0, "menu_right")){
                    long_press_timer = 0.0f;
                }
            }else{
                if(GetInputDown(0, "delete") || GetInputDown(0, "backspace") || GetInputDown(0, "menu_left") || GetInputDown(0, "menu_right")){
                    long_press_timer += time_step;
                }else{
                    long_press_timer = 0.0f;
                }
            }
            
            array<KeyboardPress> inputs = GetRawKeyboardInputs();
            if(inputs.size() > 0){
                uint16 possible_new_input = inputs[inputs.size()-1].s_id;
                if(possible_new_input != uint16(initial_sequence_id)){
                    uint32 keycode = inputs[inputs.size()-1].keycode;
                    initial_sequence_id = inputs[inputs.size()-1].s_id;
                    //Print("new input = "+ keycode + "\n");
                    
                    array<int> ignore_keycodes = {27};
                    if(ignore_keycodes.find(keycode) != -1 || keycode > 500){
                        return;
                    }
                    //Enter/return pressed
                    if(keycode == 13){
                        current_index = 0;
                        cursor_offset = 0;
                        active = false;
                        pressed_return = true;
                        imGUI.receiveMessage( IMMessage("refresh_menu_by_name") );
                        return;
                    }
                    //Backspace
                    else if(keycode == 8){
                        //Check if there are enough chars to delete the last one.
                        if(query.length() - cursor_offset > 0){
                            uint new_length = query.length() - 1;
                            if(new_length >= 0 && new_length <= max_query_length){
                                query.erase(query.length() - cursor_offset - 1, 1);
                                active = true;
                                SetCurrentSearchQuery();
                                return;
                            }
                        }else{
                            return;
                        }
                    }
                    //Delete pressed
                    else if(keycode == 127){
                        if(cursor_offset > 0){
                            query.erase(query.length() - cursor_offset, 1);
                            cursor_offset--;
                            active = true;
                        }
                        SetCurrentSearchQuery();
                        return;
                    }
                    if(query.length() == 20){
                        return;
                    }
                    string new_character('0');
                    new_character[0] = keycode;
                    query.insert(query.length() - cursor_offset, new_character);
                    
                    active = true;
                    SetCurrentSearchQuery();
                }
            }
        }
    }
    void SetCurrentSearchQuery(){
        GetSearchResults(query);
        current_index = 0;
        imGUI.receiveMessage( IMMessage("refresh_menu_by_name") );
    }
    void ShowSearchResults(){
        if(active && !pressed_return){
            parent.clear();
            @search_field = IMText("", button_font_small);
            parent.append(search_field);
            IMText cursor("_", button_font_small);
            cursor.addUpdateBehavior(pulse, "");
            if(cursor_offset > 0){
                string first_part = query.substr(0, query.length() - cursor_offset);
                search_field.setText(first_part);
                parent.append(cursor);
                string second_part = query.substr(query.length() - cursor_offset, query.length());
                IMText second_search_field(second_part, button_font_small);
                parent.append(second_search_field);
            }else{
                search_field.setText(query);
                parent.append(cursor);
            }
        }
        //The search field is active but if the clear text button was pressed do nothing.
        else if(!active && pressed_return && query != ""){
            pressed_return = false;
            search_field.setText(query);
            IMImage clear_button(close_icon);
            clear_button.setColor(button_font.color);
            clear_button.setZOrdering(3);
            clear_search.setElement(clear_button);
            clear_button.scaleToSizeX(50.0f);
            parent.clearLeftMouseClickBehaviors();
            clear_button.addMouseOverBehavior(text_color_mouse_over, "");
            clear_button.addLeftMouseClickBehavior(IMFixedMessageOnClick("clear_search_results"), "");
            AddControllerItem(clear_search, IMMessage("clear_search_results"));
        }else if(query != "" && !pressed_return){
            search_field.setText(query);
            IMImage clear_button(close_icon);
            clear_button.setColor(button_font.color);
            clear_button.setZOrdering(3);
            clear_search.setElement(clear_button);
            clear_button.scaleToSizeX(50.0f);
            parent.clearLeftMouseClickBehaviors();
            clear_button.addMouseOverBehavior(text_color_mouse_over, "");
            clear_button.addLeftMouseClickBehavior(IMFixedMessageOnClick("clear_search_results"), "");
            AddControllerItem(clear_search, IMMessage("clear_search_results"));
        }else if(query == "" && pressed_return){
            pressed_return = false;
            imGUI.receiveMessage( IMMessage("clear_search_results") );
        }
    }
    void GetSearchResults(string query){
        
    }
}

// Text validator base class, used for limiting text input
class TextValidator {
    bool IsLegalKeycode(int keycode) { return true; }
}

class AlphaNumericalTextValidator : TextValidator {
    bool IsLegalKeycode(int keycode) override {
        // Only allow basic characters including basic special symbols
        return (48 <= keycode && keycode <= 57) // 0 - 1
                || (65 <= keycode && keycode <= 90) // A-Z
                || (97 <= keycode && keycode <= 122); // a - z
    }
}

class BasicSymbolsTextValidator : TextValidator {
    bool IsLegalKeycode(int keycode) override {
        return 32 <= keycode && keycode <= 126;
    }
}

class IPTextValidator : TextValidator {
    bool IsLegalKeycode(int keycode) override {
        return (48 <= keycode && keycode <= 57)
                || keycode == 46 // .
                || keycode == 58; // :
    }
}

class TextBox {
    bool masked = false;
    bool active = false;
    int initial_sequence_id = -1;
    IMText@ text_field;
    string default_text = "default_text";
    IMDivider@ parent;
    string last_input_text = "";
    string input_text = "";
    int cursor_offset = 0;
    float long_press_cooldown = 0.0f;
    float long_press_threshold = 0.5f;
    float long_press_interval = 0.1f;
    TextValidator@ validator = BasicSymbolsTextValidator();
    string on_enter_message = "";
    string on_value_changed_message = "";
    uint max_length = 20;
    FontSetup text_font = button_font_small;

    bool show_cursor = false;
    
    TextBox(){}

    string GetText() {
        return input_text;
    }

    void ClearText() {
        input_text = "";
        active = false;
    }

    void Activate() {
        if(active) { return; }

        active = true;
        show_cursor = true;

        array<KeyboardPress> inputs = GetRawKeyboardInputs();
        if(inputs.size() > 0){
            initial_sequence_id = inputs[inputs.size()-1].s_id;
        }
        UpdateText();
    }

    void Deactivate() {
        active = false;
    }

    void SetTextField(IMDivider@ _parent) {
        @parent = @_parent;
    }

    void ClampCursor() {
        cursor_offset = max(0, min(input_text.length() - 1, cursor_offset));
    }

    void Update() {
        if(active) {
            // Get immediate arrow key inputs based on key configurations
            if(GetInputPressed(0, "menu_left")) {
                InputArrowLeft();
            } else if(GetInputPressed(0, "menu_right")) {
                InputArrowRight();
            }

            UpdateLongPress();
            UpdateRawKeyboardInputs();

            // Notify when a value changes
            if(on_value_changed_message != "" && input_text != last_input_text) {
                imGUI.receiveMessage(IMMessage(on_value_changed_message));
                last_input_text = input_text;
            }
        }

        // Make sure to hide the cursor if we don't have focus
        if(!active && show_cursor) {
            show_cursor = false;
            UpdateText();
        }
    }

    void InputDelete() {
        //Check if there are enough chars to delete the next one.
        if(cursor_offset > 0) {
            input_text.erase(input_text.length() - cursor_offset, 1);
            cursor_offset--;
            active = true;
            UpdateText();
        }
    }

    void InputBackspace() {
        //Check if there are enough chars to delete the last one.
        if(input_text.length() - cursor_offset > 0) {
            uint new_length = input_text.length() - 1;
            if(new_length >= 0 && new_length <= max_length) {
                input_text.erase(input_text.length() - cursor_offset - 1, 1);
                active = true;
                UpdateText();
            }
        }
    }

    void InputReturn() {
        cursor_offset = 0;
        Deactivate();
        UpdateText();
        if(on_enter_message != "") {
            imGUI.receiveMessage(IMMessage(on_enter_message));
        }
    }

    void InputArrowRight() {
        cursor_offset--;
        ClampCursor();
        UpdateText();
    }

    void InputArrowLeft() {
        cursor_offset++;
        ClampCursor();
        UpdateText();
    }

    void InputCopy() {
        SetClipboard(input_text);
        UpdateText();
    }

    void InputPaste() {
        string new_text = GetClipboard();
        uint length = new_text.length();
        for (uint i = 0; i < length; i++) {
            int keycode = new_text[i];

            if(!validator.IsLegalKeycode(keycode))
                continue;

            if(input_text.length() >= max_length)
                break;

            input_text.insert(input_text.length() - cursor_offset, new_text.substr(i, 1));
        }
        UpdateText();
    }

    void UpdateLongPress() {
        // Decrease longpress cooldown
        long_press_cooldown -= time_step;

        // Reset cooldown if no button was held
        if(!(GetInputDown(0, "delete") || GetInputDown(0, "backspace") || GetInputDown(0, "menu_left") || GetInputDown(0, "menu_right"))){
            long_press_cooldown = long_press_threshold;
        }

        // Perform action when longpress cooldown hits 0
        if(long_press_cooldown < 0.0f) {
            // Reset cooldown, we are performing an action
            long_press_interval = long_press_interval;
            
            // Perform action
            if(GetInputDown(0, "backspace")) {
                InputBackspace();
            } else if(GetInputDown(0, "delete")) {
                InputDelete();
            } else if(GetInputDown(0, "menu_left")) {
                InputArrowLeft();
            } else if(GetInputDown(0, "menu_right")) {
                InputArrowRight();
            }
        }
    }

    bool HasFlag(int flags, int flag) {
        return flags & flag == flag;
    }

    void UpdateRawKeyboardInputs() {
        array<KeyboardPress> inputs = GetRawKeyboardInputs();
        if(inputs.size() > 0){
            uint16 possible_new_input = inputs[inputs.size()-1].s_id;
            if(possible_new_input != uint16(initial_sequence_id)){
                uint32 keycode = inputs[inputs.size()-1].keycode;
                uint32 modifier = inputs[inputs.size()-1].mod;
                initial_sequence_id = inputs[inputs.size()-1].s_id;

                // Handle special keys
                switch(keycode) {
                    case 13: // Enter/Return
                        InputReturn();
                        break;

                    case 8: // Backspace
                        InputBackspace();
                        break;
                    
                    case 127: // Delete
                        InputDelete();
                        break;

                    case 67: // C
                    case 99: // c
                        if(HasFlag(modifier, 64)) { // CTRL
                            InputCopy();
                            return;
                        }
                        break;

                    case 86: // V
                    case 118: // v
                        if(HasFlag(modifier, 64)) { // CTRL
                            InputPaste();
                            return;
                        }
                        break;
                }

                // Check if we included illlegal key codes
                if(!validator.IsLegalKeycode(keycode)) {
                    return;
                }

                // Don't go over the character limit
                if(input_text.length() >= max_length) {
                    return;
                }

                // Append new character
                string new_character('0');
                new_character[0] = keycode;
                input_text.insert(input_text.length() - cursor_offset, new_character);
                
                active = true;
                UpdateText();
            }
        }
    }

    void UpdateText() {
        string display = input_text;
        if(masked) for(uint i = 0; i < display.length(); ++i) display[i] = 42;
        parent.clear();
        @text_field = IMText("", text_font);
        parent.append(text_field);

        if(show_cursor) {
            IMText cursor("_", text_font);
            cursor.addUpdateBehavior(pulse, "");
            if(cursor_offset > 0) {
                string first_part = display.substr(0, display.length() - cursor_offset);
                text_field.setText(first_part);
                
                parent.append(cursor);

                string second_part = display.substr(display.length() - cursor_offset, display.length());
                IMText second_text_field(second_part, text_font);
                parent.append(second_text_field);
            } else {
                text_field.setText(display);
                parent.append(cursor);
            }
        } else {
            if(display != "") {
                text_field.setText(display);
            } else {
                text_field.setAlpha(0.5f);
                text_field.setText(default_text);
            }
            parent.clearLeftMouseClickBehaviors();
        }
    }
}

void AddNoResults(IMDivider@ parent, bool fadein){
    int fadein_time = 250;
    vec4 background_color = InkAlpha(kInkDark, 0.75f);
    vec2 inspector_size = vec2(1400, 700);
    float background_size_offset = 250.0f;
    
    IMContainer inspector_container(inspector_size.x, inspector_size.y);
    IMDivider inspector_divider("inspector_divider", DOVertical);
    inspector_container.setElement(inspector_divider);
    inspector_divider.setZOrdering(3);
    parent.append(inspector_container);
    
    //The main background
    IMImage main_background( white_background );
    if(fadein){
        main_background.addUpdateBehavior(IMFadeIn( fadein_time, inSineTween ), "");
    }
    main_background.setZOrdering(0);
    main_background.setSize(vec2(inspector_size.x - background_size_offset, inspector_size.y));
    inspector_container.addFloatingElement(main_background, "main_background", vec2(background_size_offset / 2.0f, 0.0f));
    main_background.setColor(background_color);
    
    IMText no_results_text("Nothing found.", button_font_large);
    inspector_divider.append(no_results_text);
    
    IMImage no_results_image(no_results);
    no_results_image.scaleToSizeX(100);
    inspector_divider.append(no_results_image);
}

void UpdateKeyboardMouse(){
    if(GetInputDown(0, "mousescrollup")){
        imGUI.receiveMessage(IMMessage( "shift_menu", -1));
    } else if(GetInputDown(0, "mousescrolldown")){
        imGUI.receiveMessage(IMMessage( "shift_menu", 1));
    }
}

void AddSearchbar(IMDivider@ parent, Search@ search){
    //Searchbar
    float searchbar_width = 500;
    float searchbar_height = 75;
    IMContainer searchbar_container(searchbar_width, searchbar_height);
    IMContainer clear_searchbar_container(0, searchbar_height);

    IMDivider searchbar_divider(DOHorizontal);
    searchbar_divider.setSize(vec2(searchbar_width, searchbar_height));
    searchbar_divider.setZOrdering(3);
    IMText search_text( "Search...", button_font_small );
    search_text.setAlpha(0.5f);
    
    IMContainer search_text_container(searchbar_width - searchbar_height, searchbar_height);
    search_text_container.addLeftMouseClickBehavior(IMFixedMessageOnClick("activate_search"), "");
    AddControllerItem(search_text_container, IMMessage("activate_search"));
    IMDivider search_text_divider(DOHorizontal);
    search_text_divider.setAlignment(CACenter, CACenter);
    search_text_divider.append(search_text);
    search_text_divider.setZOrdering(4);
    search_text.setZOrdering(4);
    search_text_container.setElement(search_text_divider);
    
    searchbar_divider.append(search_text_container);
    searchbar_divider.append(clear_searchbar_container);
    
    //Search object configuration
    search.SetSearchField(@search_text, @search_text_divider, @clear_searchbar_container);
    
    //Searchbar background
    IMImage searchbar_background( kInkPlate );
    searchbar_background.setColor(InkAlpha(kInkBone, 0.14f));
    searchbar_background.setSize(vec2(searchbar_width, searchbar_height));
    searchbar_container.setElement(searchbar_divider);
    searchbar_container.addFloatingElement(searchbar_background, "background", vec2(0,0));
        parent.append(searchbar_container);
}

void AddTextInput(IMDivider@ parent, TextBox@ textbox, string on_click_message_name, float width = 500) {
    float height = 75;
    IMContainer container(width, height);

    IMDivider divider(DOHorizontal);
    divider.setSize(vec2(width, height));
    divider.setZOrdering(3);
    
    IMContainer text_container(width - height, height);
    text_container.addLeftMouseClickBehavior(IMFixedMessageOnClick(on_click_message_name), "");
    AddControllerItem(text_container, IMMessage(on_click_message_name));
    IMDivider text_divider(DOHorizontal);
    text_divider.setAlignment(CACenter, CACenter);

    text_divider.setZOrdering(4);
    text_container.setElement(text_divider);
    
    divider.append(text_container);
    
    //Search object configuration
    textbox.SetTextField(@text_divider);
    textbox.UpdateText();
    
    //background
    IMImage background(kInkPlate);
    background.setColor(InkAlpha(kInkBone, 0.14f));
    background.setSize(vec2(width, height));
    container.setElement(divider);
    container.addFloatingElement(background, "background", vec2(0,0));
    parent.append(container);
}

// Run immediately after IMGUI samples the mouse. Hover only decides who
// owns a fresh press. Crossing a second widget can never steal a drag.
void UpdateMovingSlider(){
    UIMouseState state = imGUI.guistate.leftMouseState;
    vec2 pointer = imGUI.guistate.mousePosition;
    if(state == kMouseStillUp || OptionMenuOpen()){
        active_slider = -1;
        return;
    }
    if(state == kMouseDown){
        active_slider = -1;
        for(uint i = 0; i < gui_elements.length(); ++i){
            if(!gui_elements[i].StartDrag(pointer)) continue;
            active_slider = int(i);
            drag_config = gui_elements[i].config_name;
            break;
        }
    }
    if(active_slider < 0) return;
    if(uint(active_slider) >= gui_elements.length() || gui_elements[active_slider].config_name != drag_config){
        active_slider = -1;
        return;
    }
    gui_elements[active_slider].DragTo(pointer);
    if(state == kMouseUp){
        active_slider = -1;
        if(drag_config != "") RefreshAllOptions();
    }
}

class TextboxNumeric : GUIElement {
    int initial_sequence_id;
    IMText@ text;
    string old_query = "";
    string query = "";
    string config_value = "";
    int min_value;
    int max_value;
    float long_press_input_timer = 0.0f;
    float long_press_timer = 0.0f;
    float long_press_threshold = 0.5f;
    float long_press_interval = 0.1f;
    TextboxNumeric(string _name, string _config_value, int _min_value, int _max_value){
        name = _name;
        config_value = _config_value;
        min_value = _min_value;
        max_value = _max_value;
    }
    void EnableElement(){
        if(element_open)
            return;
            
        old_query = query;
        query = "";
        text.setText(query);
        element_open = true;
        array<KeyboardPress> inputs = GetRawKeyboardInputs();
        if(inputs.size() > 0){
            initial_sequence_id = inputs[inputs.size()-1].s_id;
        }else{
            initial_sequence_id = -1;
        }
    }
    void DisableElement(){
        if(!element_open)
            return;

        element_open = false;
        if(query.length() > 0)
            query = GetValidInput();
        else
            query = old_query;
        text.setText(query);
    }
    void SetText(IMText@ _text){
        @text = @_text;
    }
    void SaveValueToConfig() {
        SetConfigValueString(config_value, query);
        unsaved_values = false;
    }
    void PutCurrentValue() {
        query = GetConfigValueString(config_value);
        text.setText(query);
    }
    void Update(){
        if(element_open){
            if(long_press_timer > long_press_threshold){
                if(GetInputDown(0, "backspace")){
                    long_press_input_timer += time_step;
                    if(long_press_input_timer > long_press_interval){
                        long_press_input_timer = 0.0f;

                        Backspace();
                    }
                }else{
                    long_press_input_timer = 0.0f;
                }
                if(!GetInputDown(0, "backspace")){
                    long_press_timer = 0.0f;
                }
            }else{
                if(GetInputDown(0, "backspace")){
                    long_press_timer += time_step;
                }else{
                    long_press_timer = 0.0f;
                }
            }
            
            array<KeyboardPress> inputs = GetRawKeyboardInputs();
            if(inputs.size() > 0){
                uint16 possible_new_input = inputs[inputs.size()-1].s_id;
                if(possible_new_input != uint16(initial_sequence_id)){
                    uint32 keycode = inputs[inputs.size()-1].keycode;
                    initial_sequence_id = inputs[inputs.size()-1].s_id;
                    
                    if(keycode == int(SDLNumeric::K_ENTER) || keycode == int(SDLNumeric::KP_ENTER)){
                        imGUI.receiveMessage( IMMessage("save_unsaved_changes") );
                        return;
                    }
                    else if(keycode == int(SDLNumeric::K_ESCAPE)){
                        imGUI.receiveMessage( IMMessage("discard_unsaved_changes") );
                        query = old_query;
                        DisableElement();
                    }
                    else if(keycode == int(SDLNumeric::K_BACKSPACE)){
                        Backspace();
                        return;
                    }
                    else if(keycode == int(SDLNumeric::K_TAB)) {
                        //expected_disable = true;
                        EnableNext();
                        return;
                    }
                    else if(query.length() == 5)
                        return;

                    string new_character('0');

                    switch(keycode) {
                        case SDLNumeric::K_0:
                        case SDLNumeric::KP_0:
                            break;
                        case SDLNumeric::K_1:
                        case SDLNumeric::KP_1:
                            new_character[0] = int(SDLNumeric::K_1);
                            break;
                        case SDLNumeric::K_2:
                        case SDLNumeric::KP_2:
                            new_character[0] = int(SDLNumeric::K_2);
                            break;
                        case SDLNumeric::K_3:
                        case SDLNumeric::KP_3:
                            new_character[0] = int(SDLNumeric::K_3);
                            break;
                        case SDLNumeric::K_4:
                        case SDLNumeric::KP_4:
                            new_character[0] = int(SDLNumeric::K_4);
                            break;
                        case SDLNumeric::K_5:
                        case SDLNumeric::KP_5:
                            new_character[0] = int(SDLNumeric::K_5);
                            break;
                        case SDLNumeric::K_6:
                        case SDLNumeric::KP_6:
                            new_character[0] = int(SDLNumeric::K_6);
                            break;
                        case SDLNumeric::K_7:
                        case SDLNumeric::KP_7:
                            new_character[0] = int(SDLNumeric::K_7);
                            break;
                        case SDLNumeric::K_8:
                        case SDLNumeric::KP_8:
                            new_character[0] = int(SDLNumeric::K_8);
                            break;
                        case SDLNumeric::K_9:
                        case SDLNumeric::KP_9:
                            new_character[0] = int(SDLNumeric::K_9);
                            break;
                        default:
                            return;
                    }
                    
                    unsaved_values = true;
                    query.insert(query.length(), new_character);
                    text.setText(query);
                }
            }
        }
    }

    void Backspace() {
        if(query.length() > 0){
            query.erase(query.length() - 1, 1);
            text.setText(query);
        }
        return;
    }

    string GetValidInput() {
        int value = atoi(query);
        if(value < min_value)
            return "" + min_value;
        else if(value > max_value)
            return "" + max_value;
        else
            return query;
    }
}

class DualColumns {
    IMDivider@ main;
    IMDivider@ left;
    IMDivider@ right;

    DualColumns(string name, int width) {
        @main = IMDivider(name + "_main", DOHorizontal);
        @left = IMDivider(name + "_left", DOVertical);
        @right = IMDivider(name + "_right", DOVertical);

        main.setAlignment(CALeft, CATop);
        left.setAlignment(CALeft, CACenter);
        right.setAlignment(CALeft, CACenter);

        // (Overgrowth Online: two columns of the ink style's rows)
        left.setSizeX(kInkRow * 0.5f);
        right.setSizeX(kInkRow * 0.5f);

        main.append(left);
        main.append(right);
    }
}

class FullwidthColumn {
    IMDivider@ main;

    FullwidthColumn(string name, int width) {
        @main = IMDivider(name + "_main", DOVertical);

        main.setAlignment(CACenter, CACenter);
        main.setSizeX(width);
    }
}
