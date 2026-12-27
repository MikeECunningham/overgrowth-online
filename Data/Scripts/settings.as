//-----------------------------------------------------------------------------
//           Name: settings.as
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

#include "camera_presets.as"

const int kInvalidControllerButton = -1234; // Banking on controllers never having 1234 axes
const int kInvalidKeyboardButton = -1;
const int kInvalidMouseButton = -1;
const int kMaxShownKeybinds = 10;

IMDivider@ settings_content;
string current_screen;
int active_rebind = -1;
int controller_sequence_id;
int keyboard_sequence_id;
int mouse_sequence_id;

IMText@ apply_label;
IMText@ cancel_label;
IMText@ rebind_text;
IMText@ hint_text;
string rebind_key = "";
bool allow_rebind = true; // User must release menu_return before allowing another keybind

int potential_rebind_scancode;
int potential_rebind_mouse_button;
int potential_rebind_controller_button;
ScrollDir potential_rebind_scroll_dir;
enum ScrollDir { SCROLL_NONE, SCROLL_UP, SCROLL_DOWN, SCROLL_LEFT, SCROLL_RIGHT };

int show_keybinds_offset = 0;
IMContainer@ key_rebind_container;

const float background_height = 1440;  // (Overgrowth Online: the whole screen)
const float background_width = 2560;
IMContainer@ main_container;

bool controller_connected = false;

bool popup_open = false;
const string popup_name = "popup";
IMDivider@ OpenPopup(int width, int height) {
    if(popup_open) {
        main_container.removeElement(popup_name);
        main_container.setPauseBehaviors(false);
    }

    IMContainer popup_container(width, height);

    IMDivider popup(popup_name + "_main", DOVertical);
    popup.setZOrdering(10);
    popup_container.setElement(popup);

    IMImage background(white_background);
    background.setSizeX(width);
    background.setSizeY(height);
    background.setColor(HexColor("#1D1916"));

    popup_container.addFloatingElement(background, "background", vec2(0.0f, 0.0f), 9);

    main_container.setPauseBehaviors(true);
    main_container.addFloatingElement(popup_container, popup_name, vec2(screenMetrics.GUISpace.x * 0.5f - width * 0.5f, screenMetrics.GUISpace.y * 0.5f - height * 0.5f), 10);

    popup_open = true;
    return @popup;
}

void ClosePopup() {
    if(popup_open) {
        main_container.removeElement(popup_name);
        main_container.setPauseBehaviors(false);
        popup_open = false;
    }
}

// Overgrowth Online: another screen of pages in the settings' look (cheats_menu.as): its title,
// its pages and who fills them. Beside the game, which it is tried out on
funcdef bool SettingsPage(const string &in page);
funcdef bool SettingsMessage(IMMessage@ message);
string other_title = "";  // "": the settings
string other_under = "";  // a line under it
array<string> other_pages;
SettingsPage@ other_page;
SettingsMessage@ other_message;
array<string> other_keys;  // keys of its own, along the bottom (InkKeys)
int settings_fixed_items = 0;  // what the keyboard can choose beside the page

string landing_screen_override;
void BuildUI(string landing_screen){
    // (Overgrowth Online: in the ink style, ink_menu.as: the categories at the left, their page
    // beside them. No categories: a page alone, under the title, as cheats_menu.as's Weather)
    ExitRebindMode(false);

    gui_elements.resize(0);
    ink_row_lights.resize(0);
    category_elements.resize(0);

    bool alone = other_title != "" && other_pages.length() == 1;
    InkShade(alone ? 1650.0f : 3200.0f);
    @main_container = InkScreen();
    InkTitle(main_container, other_title == "" ? "Settings" : other_title, other_under);

    if(!alone) {
        IMDivider buttons_holder("categories", DOVertical);
        buttons_holder.setAlignment(CALeft, CATop);
        // Screen (the display, the frame rate, the renderer, anti-aliasing and upscaling) and
        // Graphics (the detail drawn; the old Advanced checkboxes too)
        for(uint i = 0; i < other_pages.length(); ++i) AddCategoryButton(other_pages[i], buttons_holder);
        if(other_title == "") {
            AddCategoryButton("Screen", buttons_holder);
            AddCategoryButton("Graphics", buttons_holder);
            AddCategoryButton("Ray Tracing", buttons_holder);
            AddCategoryButton("Audio", buttons_holder);
            AddCategoryButton("Game", buttons_holder);
            AddCategoryButton("Insane AI", buttons_holder);
            AddCategoryButton("HUD", buttons_holder);
            AddCategoryButton("Camera", buttons_holder);
            AddCategoryButton("Controls", buttons_holder);
        }
        controller_connected = IsControllerConnected();
        if(controller_connected && other_title == "") {
            AddCategoryButton("Gamepad", buttons_holder);
        }
        buttons_holder.appendSpacer(16.0f);
        AddButton("Back", buttons_holder, "null", "", true, 380.0f);
        main_container.addFloatingElement(buttons_holder, "categories", vec2(kInkLeft - kInkIndent, 285.0f - 45.0f * (1.0f - MenuSqueeze()) * 4.0f), 1);
        settings_fixed_items = category_elements.size() + 1;
    } else {
        controller_connected = IsControllerConnected();
        settings_fixed_items = 0;
    }

    IMDivider temp_settings_content("settings_content", DOVertical);
    temp_settings_content.setAlignment(CALeft, CATop);
    @settings_content = @temp_settings_content;
    main_container.addFloatingElement(settings_content, "content", alone ? vec2(kInkLeft, 285.0f) : vec2(640.0f, 150.0f), 1);

    // (beside the lists: they close. Its name: the last to be asked about a click)
    IMContainer outside(screenMetrics.GUISpace.x, screenMetrics.GUISpace.y);
    outside.addLeftMouseClickBehavior(IMFixedMessageOnClick("close_all_open_menus"), "");
    main_container.addFloatingElement(outside, "zz_outside", vec2(0.0f), 0);

    array<string> keys = {"Esc", "Back"};
    if(category_elements.length() > 1) {
        keys.insertLast("LB RB");
        keys.insertLast("Next page");
    }
    for(uint i = 0; i < other_keys.length(); ++i) keys.insertLast(other_keys[i]);
    InkKeys(main_container, keys);
    current_screen = "none";
    // (Overgrowth Online, diagnostics: config test_settings_screen opens the menu there)
    if(other_title == "" && landing_screen_override.isEmpty() && GetConfigValueString("test_settings_screen") != "") {
        landing_screen_override = GetConfigValueString("test_settings_screen");
    }
    if(landing_screen_override.isEmpty()) {
        SwitchSettingsScreen(landing_screen);
    } else {
        SwitchSettingsScreen(landing_screen_override);
        landing_screen_override = "";
    }
    controller_wraparound = false;
}

void RestoreCategoryButtons(){
    for(uint i = 0; i < category_elements.size(); i++){
        if(category_elements[i].element_open){
            category_elements[i].DisableElement();
            category_elements[i].element_open = false;
        }
    }
}

// Overgrowth Online: the controller's shoulder buttons
void TurnCategory(int turn) {
    int count = int(category_elements.length());
    for(int i = 0; i < count; ++i) {
        if(!category_elements[i].element_open) continue;
        IMMessage message("switch_category");
        message.addString(category_elements[(i + turn + count) % count].name);
        PadForget();  // (the choice goes along with the page)
        pad_first = "switch_category|" + category_elements[(i + turn + count) % count].name;
        if(current_item !is null) DeactivateCurrentItem();
        @current_item = null;
        pad_wait = 2;
        imGUI.receiveMessage(message);
        return;
    }
}

void SetActiveCategory(string name){
    for(uint i = 0; i < category_elements.size(); i++){
        if(category_elements[i].name == name){
            category_elements[i].EnableElement();
        }
    }
}

void SwitchSettingsScreen(string screen_name){
    if(screen_name == "Advanced"){
        screen_name = "Graphics";  // (Overgrowth Online: the old Advanced tab's options are there now)
    }
    settings_content.clear();
    gui_elements.resize(0);
    ink_row_lights.resize(0);
    page_keys.resize(0);
    page_defaults.resize(0);

    if(current_screen != screen_name) {
        show_keybinds_offset = 0;
    }

    ClearControllerItems(settings_fixed_items);

    RestoreCategoryButtons();
    SetActiveCategory(screen_name);

    if(other_page !is null && other_page(screen_name)) {
    }
    else if(screen_name == "Screen"){
        AddScreenSettingsScreen();
    }
    else if(screen_name == "Graphics"){
        AddGraphicsScreen();
    }
    else if(screen_name == "Ray Tracing"){
        AddRayTracingScreen();
    }
    else if(screen_name == "Audio"){
        AddAudioScreen();
    }
    else if(screen_name == "Game"){
        AddGameScreen();
    }
    else if(screen_name == "Insane AI"){
        AddInsaneScreen();
    }
    else if(screen_name == "HUD"){
        AddHUDScreen();
    }
    else if(screen_name == "Camera"){
        AddCameraScreen();
    }
    else if(screen_name == "Controls"){
        AddInputScreen();
    }
    else if(screen_name == "Gamepad"){
        AddControllerScreen();
    }
    list_created = false;
    current_screen = screen_name;
}

void checkCustomResolution(){
    vec2 currentResolution = vec2(GetConfigValueInt("screenwidth"), GetConfigValueInt("screenheight"));
    array<vec2> possibleResolutions = GetPossibleResolutions();

    bool found = false;
    for(uint i = 0; i < possibleResolutions.size(); ++i) {
        if(possibleResolutions[i] == currentResolution) {
            found = true;
            break;
        }
    }

    // Don't set custom_resolution to true automatically;
    // the user may have entered a possible resolution manually
    if(!found)
        SetConfigValueBool("custom_resolution", true);
}

// Overgrowth Online: the screen. How the frame reaches the display: the monitor, the
// resolution and window, the frame rate, the renderer, anti-aliasing and upscaling
void AddScreenSettingsScreen(){
    current_screen = "Screen";

    array<int> monitorIndices;
    array<string> monitorStrings;

    int monitorCount = GetMonitorCount();
    for(int i = 0; i < monitorCount; ++i) {
        monitorIndices.insertLast(i);
        monitorStrings.insertLast("" + (i + 1));
    }

    if(monitorCount > 1)
        AddDropDown("Target monitor", settings_content, DropdownConfiguration(monitorIndices, monitorStrings, "target_monitor"));

    array<vec2> possible_resolutions = GetPossibleResolutions();
    array<string> resolutions;
    for(uint i = 0; i < possible_resolutions.size(); i++){
        resolutions.insertLast(possible_resolutions[i].x + "x" + possible_resolutions[i].y);
    }
    resolutions.insertLast("Custom");

    array<string> config_names = {"screenwidth", "screenheight"};
    AddResolutionDropDown("Resolution", settings_content, DropdownConfiguration(possible_resolutions, resolutions, config_names ));

    if(GetConfigValueBool("custom_resolution"))
        AddCustomResolutionInput(settings_content);

    array<int> window_type_values = { 0, 1, 2, 3 };
    array<string> window_type_options = { "Windowed", "Fullscreen", "Windowed borderless", "Fullscreen borderless"};
    AddDropDown("Window mode", settings_content, DropdownConfiguration(window_type_values, window_type_options, "fullscreen"));

    // Overgrowth Online: VSync beside the frame rate cap (the cap with VSync off; the
    // menus keep their own)
    array<int> vsync_values = { 0, 1 };
    array<string> vsync_options = { "Off", "On" };
    AddDropDown("VSync", settings_content, DropdownConfiguration(vsync_values, vsync_options, "vsync"));

    array<array<int>> fps_values = { {0, 60}, {1, 30}, {1, 60}, {1, 120}, {1, 144}, {1, 165}, {1, 240} };
    array<string> fps_config_variables = { "limit_fps_in_game", "max_frame_rate" };
    array<string> fps_options = {"Off", "30", "60", "120", "144", "165", "240"};
    AddDropDown("Frame rate limit", settings_content, DropdownConfiguration(fps_values, fps_options, fps_config_variables));

    // Overgrowth Online: the renderer (a Vulkan start that fails comes back on OpenGL)
    array<string> renderer_values = {"gl", "vulkan"};
    array<string> renderer_options = {"OpenGL", "Vulkan"};
    AddDropDown("Renderer", settings_content, DropdownConfiguration( renderer_values, renderer_options, "renderer", "" ), "*");

    // Overgrowth Online: an upscaler, or else the anti-aliasing (TAA or MSAA). The upscalers
    // run on the Vulkan renderer (TAA at full resolution elsewhere): DLSS with an NVIDIA RTX
    // GPU, FSR on any; their modes draw the scene smaller and bring it up to the resolution
    int upscaler = GetConfigValueInt("upscaler");
    bool upscaling = upscaler != 0;
    array<int> upscaler_values = { 0, 1, 2 };
    array<string> upscaler_options = { "Off", "DLSS", "FSR 3.1" };
    AddDropDown("Upscaler", settings_content, DropdownConfiguration(upscaler_values, upscaler_options, "upscaler"));
    if(upscaling) {
        array<int> mode_values = { 0, 1, 2, 3, 4 };
        array<string> mode_options = { upscaler == 2 ? "Native AA" : "Native (DLAA)", "Quality", "Balanced", "Performance", "Ultra Performance" };
        AddDropDown("Upscaling mode", settings_content, DropdownConfiguration(mode_values, mode_options, "upscaler_quality"));
    } else {
        array<array<int>> aa_values = { {1, 0}, {2, 0}, {4, 0}, {8, 0}, {1, 1} };
        array<string> aa_config_variables = { "multisample", "temporal_aa" };
        array<string> aa_options = {"None", "MSAA 2X", "MSAA 4X", "MSAA 8X", "TAA"};
        AddDropDown("Anti-aliasing", settings_content, DropdownConfiguration(aa_values, aa_options, aa_config_variables));
    }
    if(upscaling) {
        AddSlider("Sharpness", settings_content, upscaler == 2 ? "fsr_sharpness" : "dlss_sharpness", 1.0f);
    } else if(GetConfigValueInt("temporal_aa") == 1) {
        AddSlider("Sharpness", settings_content, "temporal_aa_sharpness", 1.0f);
    }

    AddSlider("Brightness", settings_content, "brightness", 2.0f, 200.0f);

    // (how big these menus are; the HUD's size is on its page)
    if(!ConfigHasKey("menu_size")) SetConfigValueInt("menu_size", 100);
    array<int> size_values = { 80, 90, 100, 110, 120 };
    array<string> size_options = { "80%", "90%", "100%", "110%", "120%" };
    AddDropDown("Menu size", settings_content, DropdownConfiguration(size_values, size_options, "menu_size"));

    AddLabel("*Requires Restart", settings_content);
    if(GetConfigValueInt("upscaler") != 0 && GetConfigValueString("renderer") != "vulkan") {
        AddNote("Upscalers need the Vulkan renderer: TAA at full resolution on OpenGL", settings_content);
    }
}

// The graphics: the detail drawn (the preset, textures, objects, effects)
void AddGraphicsScreen(){
    current_screen = "Graphics";

    array<string> overall_settings = GetConfigValueOptions("overall");
    AddDropDown("Overall", settings_content, DropdownConfiguration(overall_settings, overall_settings, "overall"));

    array<int> anisotropy_values = { 1, 2, 4, 8 };
    array<string> anisotropy_options = {"none", "2X", "4X", "8X"};
    AddDropDown("Anisotropy", settings_content, DropdownConfiguration( anisotropy_values, anisotropy_options, "anisotropy" ));

    array<int> texture_detail_values = {0, 1, 2, 3};
    array<string> texture_detail_options = {"Full", "1/2", "1/4", "1/8"};
    AddDropDown("Texture Detail", settings_content, DropdownConfiguration( texture_detail_values, texture_detail_options, "texture_reduce"), "*");

    array<array<int>> detail_object_config_values = { {0, 1, 1, 0}, {1, 1, 1 ,0}, {1, 0, 0, 0}, {1, 0, 0, 1} };
    array<string> detail_object_config_variables = { "detail_objects", "detail_object_lowres", "detail_object_disable_shadows", "detail_object_decals" };
    array<string> detail_object_options = {"Off", "Low", "Medium", "High"};
    AddDropDown("Detail objects", settings_content, DropdownConfiguration( detail_object_config_values, detail_object_options, detail_object_config_variables ), "*");

    if(GetConfigValueString("renderer") == "vulkan") {  // (Overgrowth Online: generated maps' moving clouds, Graphics/clouds.h)
        array<int> cloud_values = { 0, 1, 2, 3 };
        array<string> cloud_options = { "Still sky", "Low", "Medium", "High" };
        AddDropDown("Clouds on generated maps", settings_content, DropdownConfiguration(cloud_values, cloud_options, "clouds"));
    }

    array<int> colour_values = { 0, 1 };  // (Overgrowth Online: post.frag's PhotoLook, or its film's curve)
    array<string> colour_options = { "Photorealistic", "Filmic" };
    AddDropDown("Colours on generated maps", settings_content, DropdownConfiguration(colour_values, colour_options, "colour_preset"));

    AddSlider("Motion Blur", settings_content, "motion_blur_amount", 1.0f);

    // (the old Advanced tab's, two columns: the shorter names left, the longer right, a
    // toggle and its refinement side by side; wider columns ran past the panel)
    DualColumns dual_columns("checkboxes_column", 860);
    AddCheckBox("Simple Shadows", dual_columns.left, "simple_shadows", 0.0f);
    AddCheckBox("No reflection capture", dual_columns.right, "no_reflection_capture", 0.0f);
    AddCheckBox("Simple Fog", dual_columns.left, "simple_fog", 0.0f);
    AddCheckBox("Fewer Detail Objects", dual_columns.right, "detail_objects_reduced", 0.0f);
    AddCheckBox("Simple Water", dual_columns.left, "simple_water", 0.0f);
    AddCheckBox("Enable Custom Shaders", dual_columns.right, "custom_level_shaders", 0.0f);
    AddCheckBox("GPU Particle Field", dual_columns.left, "particle_field", 0.0f);
    AddCheckBox("Simple GPU Particles", dual_columns.right, "particle_field_simple", 0.0f);
    AddCheckBox("Depth of field", dual_columns.left, "depth_of_field", 0.0f);
    AddCheckBox("Reduce depth of field", dual_columns.right, "depth_of_field_reduced", 0.0f);
    AddCheckBox("Character Fur", dual_columns.left, "fur", 0.0f);
    //AddCheckBox("Use tet mesh lighting", dual_columns.left, "tet_mesh_lighting", 0.0f);
    //AddCheckBox("Use ambient light volumes", dual_columns.right, "light_volume_lighting", 0.0f);
    settings_content.append(dual_columns.main);

    AddLabel("*Requires Restart", settings_content);
    AddNote("Ray-traced shadows, lighting and reflections: the Ray Tracing tab", settings_content);
}

// Overgrowth Online (RT): ray tracing, on a tab of its own. What this PC can do first; a
// preset that sets every effect and how many rays it takes (Custom once one is changed);
// the effects, one line each; one denoiser; then the tuning of the effects that are on;
// and only the problems that stop something working, each with what to change
void AddRayTracingScreen(){
    current_screen = "Ray Tracing";

    const int support = RayTracingSupport();
    const bool vulkan = (support & 1) != 0 || GetConfigValueString("renderer") == "vulkan";
    const bool can_trace = (support & 2) != 0;
    const bool has_nrd = (support & 4) != 0;
    const bool has_rr = (support & 8) != 0;
    if((support & 1) == 0) {
        AddSection(GetConfigValueString("renderer") == "vulkan" ? "Status: Vulkan is set; restart the game to use it"
                                                                  : "Status: needs the Vulkan renderer (Screen tab)", settings_content);
    } else if(!can_trace) {
        AddSection("Status: this GPU can't ray trace", settings_content);
    } else {
        string denoisers = has_nrd ? "NVIDIA NRD" : "the built-in denoiser";
        if(has_rr) {
            denoisers += ", DLSS Ray Reconstruction";
        }
        AddSection("Status: ready (" + denoisers + ")", settings_content);
    }

    // The preset: every effect, and the rays a pixel each takes (sun, AO, lights)
    array<string> preset_names = { "rt_shadows", "rt_ao", "rt_light_shadows", "rt_reflections", "rt_gi", "rt_grass", "rt_shadow_rays", "rt_ao_rays", "rt_light_rays" };
    array<array<int>> preset_values = {
        { 0, 0, 0, 0, 0, 0, 2, 2, 2 },   // Off
        { 1, 1, 0, 0, 0, 0, 1, 1, 1 },   // Low: shadows and AO
        { 1, 1, 1, 1, 0, 1, 1, 2, 1 },   // Medium: + light shadows, reflections, grass
        { 1, 1, 1, 1, 1, 1, 2, 2, 2 },   // High: + global illumination
        { 1, 1, 1, 1, 1, 1, 4, 4, 4 } }; // Ultra: more rays
    array<string> preset_options = { "Off", "Low", "Medium", "High", "Ultra" };
    AddDropDown("Preset", settings_content, DropdownConfiguration(preset_values, preset_options, preset_names));

    AddSection("Effects", settings_content);
    array<int> on_off_values = { 0, 1 };
    array<string> on_off = { "Off", "On" };
    array<string> sun_options = { "Shadow maps", "Ray traced" };
    AddDropDown("Sun shadows", settings_content, DropdownConfiguration(on_off_values, sun_options, "rt_shadows"));
    AddDropDown("Ambient occlusion", settings_content, DropdownConfiguration(on_off_values, on_off, "rt_ao"));
    AddDropDown("Lamp and fire shadows", settings_content, DropdownConfiguration(on_off_values, on_off, "rt_light_shadows"));
    AddDropDown("Reflections", settings_content, DropdownConfiguration(on_off_values, on_off, "rt_reflections"));
    AddDropDown("Global illumination", settings_content, DropdownConfiguration(on_off_values, on_off, "rt_gi"));
    AddDropDown("Grass in ray tracing", settings_content, DropdownConfiguration(on_off_values, on_off, "rt_grass"));

    // One denoiser: NRD, DLSS Ray Reconstruction (NRD's settings kept under it) or the
    // built-in one (no GI)
    array<array<int>> denoiser_values = { { 1, 0 }, { 1, 1 }, { 0, 0 } };
    array<string> denoiser_names = { "rt_nrd", "rt_rr" };
    array<string> denoiser_options = { "NVIDIA NRD", "DLSS Ray Reconstruction", "Built-in" };
    AddDropDown("Denoiser", settings_content, DropdownConfiguration(denoiser_values, denoiser_options, denoiser_names));

    // The tuning, for the effects that are on
    const bool shadows = GetConfigValueBool("rt_shadows");
    const bool ao = GetConfigValueBool("rt_ao");
    const bool gi = GetConfigValueBool("rt_gi");
    const bool grass = GetConfigValueBool("rt_grass");
    if(shadows || ao || gi || grass) {
        AddSection("Tuning", settings_content);
    }
    if(shadows) {
        array<string> soft_values = { "0.53", "1.5", "3" };
        array<string> soft_options = { "Sharp", "Soft", "Softer" };
        AddDropDown("Shadow softness", settings_content, DropdownConfiguration(soft_values, soft_options, "rt_sun_size"));
    }
    if(ao) {
        array<string> range_values = { "0.75", "1.5", "3" };
        array<string> range_options = { "Small", "Medium", "Large" };
        AddDropDown("AO radius", settings_content, DropdownConfiguration(range_values, range_options, "rt_ao_range"));
    }
    if(gi) {
        AddSlider("GI strength", settings_content, "rt_gi_strength", 2.0f, 200.0f);
        AddSlider("Bounce light", settings_content, "rt_gi_bounce", 3.0f, 300.0f);
    }
    if(grass) {
        array<string> grass_values = { "15", "25", "40" };
        array<string> grass_options = { "Near", "Medium", "Far" };
        AddDropDown("Grass distance", settings_content, DropdownConfiguration(grass_values, grass_options, "rt_grass_range"));
    }

    // What stops something working, and what to change
    const bool any = shadows || ao || gi || GetConfigValueBool("rt_light_shadows") || GetConfigValueBool("rt_reflections");
    if(any && !vulkan) {
        AddNote("Set the renderer to Vulkan (Screen tab) for ray tracing", settings_content);
    }
    const bool rr = GetConfigValueBool("rt_rr");
    if(gi && !rr && !GetConfigValueBool("rt_nrd")) {
        AddNote("Global illumination needs NVIDIA NRD or Ray Reconstruction as the denoiser", settings_content);
    }
    if(rr && GetConfigValueInt("upscaler") != 1) {
        AddNote("Ray Reconstruction needs DLSS as the upscaler (Screen tab)", settings_content);
    } else if(rr && (support & 1) != 0 && !has_rr) {
        AddNote("Ray Reconstruction isn't available on this PC: NRD is used", settings_content);
    }
    if(!rr && GetConfigValueBool("rt_nrd") && (support & 1) != 0 && can_trace && !has_nrd) {
        AddNote("NVIDIA NRD isn't available: the built-in denoiser is used", settings_content);
    }
}

// Overgrowth Online: a heading over a group of options, or a status line
void AddSection(string text, IMDivider@ parent){
    IMContainer section_container(kInkRow, 68.0f);
    IMText section(text, InkFont(text, button_font_small));
    section.setColor(kInkSoft);
    section_container.setAlignment(CALeft, CABottom);
    section_container.setElement(section);
    parent.append(section_container);
}

// Overgrowth Online: a line of explanation under the options (no asterisk: not a footnote)
void AddNote(string text, IMDivider@ parent){
    IMContainer note_container(kInkRow, 48.0f);
    IMText note(text, ink_note_font);
    note_container.setAlignment(CALeft, CACenter);
    note_container.setElement(note);
    parent.append(note_container);
}

void AddAudioScreen(){
    current_screen = "Audio";
    
    AddSlider("Music volume", settings_content, "music_volume", 1.0f, 100.0f, 0.0f, 0.0f, true);
    AddSlider("Master volume", settings_content, "master_volume", 1.0f, 100.0f, 0.0f, 0.0f, true);
}

void AddGameScreen(){
    current_screen = "Game";

    AddCheckBox("Show frame rate and frame time", settings_content, "fps_label");

    array<string> locale_values = GetLocaleShortcodes();
    array<string> locale_names = GetLocaleNames();
    AddDropDown("Language", settings_content, DropdownConfiguration( locale_values, locale_names, "language", " (English)" ));

    array<string> difficulty_options = GetConfigValueOptions("difficulty_preset");
    AddDropDown("Difficulty Preset", settings_content, DropdownConfiguration( difficulty_options, difficulty_options, "difficulty_preset" ));

    AddSlider("Game Speed", settings_content, "global_time_scale_mult", 1.0f, 100.0f, 0.5f, 50.0f);
    AddSlider("Game Difficulty", settings_content, "game_difficulty", 1.0f);

    AddCheckBox("Tutorials", settings_content, "tutorials");
    AddCheckBox("Automatic Ledge Grab", settings_content, "auto_ledge_grab"); 
    array<int> blood_amount_values = { 0, 1, 2};
    array<string> blood_amount_options = {"None", "No dripping", "Full"};
    AddDropDown("Blood Amount", settings_content, DropdownConfiguration( blood_amount_values, blood_amount_options, "blood" ));
    
    array<string> blood_color_values = {"0.4 0 0", "0 0.4 0", "0 0.4 0.4", "0.1 0.1 0.1"};
    array<string> blood_color_options = {"Red", "Green", "Cyan", "Black"};
    AddDropDown("Blood Color", settings_content, DropdownConfiguration( blood_color_values, blood_color_options, "blood_color" ));
    AddCheckBox("Splitscreen", settings_content, "split_screen");
}

// ---- Overgrowth Online: the HUD, the camera and the Insane AI ----------------------------------
// Their options are config keys the gameplay scripts read live (gameplay/, aschar.as, ai/). A page
// notes each option's default as it adds it: what a config without the key starts with, and Reset

array<string> page_keys, page_defaults;
string settings_page = "";  // a screen of several pages: the one shown

string Option(const string &in key, bool fallback) {
    if(!ConfigHasKey(key)) SetConfigValueBool(key, fallback);
    page_keys.insertLast(key);
    page_defaults.insertLast(fallback ? "true" : "false");
    return key;
}

string Option(const string &in key, float fallback) {
    if(!ConfigHasKey(key)) SetConfigValueFloat(key, fallback);
    page_keys.insertLast(key);
    page_defaults.insertLast("" + fallback);
    return key;
}

string Option(const string &in key, int fallback) {
    if(!ConfigHasKey(key)) SetConfigValueInt(key, fallback);
    page_keys.insertLast(key);
    page_defaults.insertLast("" + fallback);
    return key;
}

void ResetPage() {
    for(uint i = 0; i < page_keys.length(); ++i) {
        SetConfigValueString(page_keys[i], page_defaults[i]);
    }
}

// Small buttons side by side: a screen's pages (the open one red), or presets
void AddButtonRow(const array<string> &in names, const string &in message, const string &in selected) {
    array<IMMessage@> messages;
    for(uint i = 0; i < names.length(); ++i) {
        IMMessage on_click(message);
        on_click.addString(names[i]);
        messages.insertLast(on_click);
    }
    InkTiles(settings_content, names, messages, names.length(), names.find(selected), kInkRow, 54.0f);
    settings_content.appendSpacer(10.0f);
}

void AddPages(const array<string> &in names) {
    if(names.find(settings_page) < 0) settings_page = names[0];
    AddButtonRow(names, "settings_page", settings_page);
}

const array<string> kHUDPages = {"Parts", "Sizes"};
void AddHUDScreen(){
    current_screen = "HUD";

    AddPages(kHUDPages);
    if(settings_page == "Sizes") {
        AddUnitSlider("Whole HUD", settings_content, Option("ohud_scale", 1.0f), 0.6f, 2.0f, 60.0f, 200.0f, "%");
        AddUnitSlider("Health panel", settings_content, Option("ohud_panel_size", 1.0f), 0.6f, 2.0f, 60.0f, 200.0f, "%");
        AddUnitSlider("Name tags", settings_content, Option("ohud_tag_size", 1.0f), 0.6f, 2.0f, 60.0f, 200.0f, "%");
        AddUnitSlider("Minimap", settings_content, Option("ohud_map_size", 170.0f), 102.0f, 340.0f, 60.0f, 200.0f, "%");
        AddUnitSlider("Text", settings_content, Option("ohud_text_size", 1.0f), 0.7f, 1.6f, 70.0f, 160.0f, "%");
        AddUnitSlider("Opacity", settings_content, Option("ohud_opacity", 0.9f), 0.2f, 1.0f, 20.0f, 100.0f, "%");
        AddUnitSlider("Minimap range", settings_content, Option("ohud_map_range", 40.0f), 15.0f, 100.0f, 15.0f, 100.0f, " m");
        AddUnitSlider("Name tag range", settings_content, Option("ohud_tag_range", 14.0f), 4.0f, 40.0f, 4.0f, 40.0f, " m");
        AddBasicButton("Reset to defaults", "reset_page", 400, settings_content);
        return;
    }

    AddCheckBox("Show the HUD", settings_content, Option("ohud_enabled", true));
    DualColumns dual_columns("hud_columns", 800);
    AddCheckBox("Health panel", dual_columns.left, Option("ohud_health", true), 0.0f);
    AddCheckBox("Objectives", dual_columns.right, Option("ohud_objectives", true), 0.0f);
    AddCheckBox("Minimap", dual_columns.left, Option("ohud_minimap", true), 0.0f);
    AddCheckBox("Minimap rotates", dual_columns.right, Option("ohud_map_rotate", true), 0.0f);
    AddCheckBox("Minimap weapons", dual_columns.left, Option("ohud_map_items", true), 0.0f);
    AddCheckBox("Attacker arrows", dual_columns.right, Option("ohud_threats", true), 0.0f);
    AddCheckBox("Name tags", dual_columns.left, Option("ohud_tags", true), 0.0f);
    AddCheckBox("Tags on allies", dual_columns.right, Option("ohud_tag_allies", true), 0.0f);
    AddCheckBox("Style on name tags", dual_columns.left, Option("ohud_tag_style", false), 0.0f);
    AddCheckBox("Damage numbers", dual_columns.right, Option("ohud_dmg", true), 0.0f);
    AddCheckBox("Everyone's damage", dual_columns.left, Option("ohud_dmg_all", false), 0.0f);
    AddCheckBox("Combat log", dual_columns.right, Option("ohud_feed", true), 0.0f);
    AddCheckBox("Only players' events", dual_columns.left, Option("ohud_feed_players", false), 0.0f);
    settings_content.append(dual_columns.main);
    AddBasicButton("Reset to defaults", "reset_page", 400, settings_content);
}

const array<string> kCameraPages = {"View", "Feel", "Dynamic", "Finishers"};
void AddCameraScreen(){
    current_screen = "Camera";

    AddPages(kCameraPages);
    if(settings_page == "View") {
        AddButtonRow(CameraNames(), "camera_preset", CameraNow());
        AddUnitSlider("Distance", settings_content, Option("ocam_distance", 2.0f), 0.8f, 8.0f, 40.0f, 400.0f, "%");
        AddUnitSlider("Height", settings_content, Option("ocam_height", 0.0f), -0.3f, 1.5f, -30.0f, 150.0f, " cm");
        AddUnitSlider("Over the shoulder", settings_content, Option("ocam_shoulder", 0.0f), -1.0f, 1.0f, -100.0f, 100.0f, " cm");
        AddUnitSlider("Field of view", settings_content, Option("chase_camera_fov", 90.0f), 40.0f, 140.0f, 40.0f, 140.0f, " deg");
        AddUnitSlider("Distance when aiming", settings_content, Option("ocam_aim_dist", 0.25f), 0.1f, 1.0f, 10.0f, 100.0f, "%");
        AddUnitSlider("Pull back at speed", settings_content, Option("ocam_speed_pull", 0.0f), 0.0f, 1.0f, 0.0f, 100.0f, "%");
        AddUnitSlider("Pull back in fights", settings_content, Option("ocam_fight_pull", 0.0f), 0.0f, 1.0f, 0.0f, 100.0f, "%");
        AddUnitSlider("Wider view at speed", settings_content, Option("ocam_speed_fov", 0.0f), 0.0f, 25.0f, 0.0f, 25.0f, " deg");
        AddUnitSlider("Turn to the fight", settings_content, Option("ocam_lock", 0.0f), 0.0f, 1.0f, 0.0f, 100.0f, "%");
        AddUnitSlider("Swing behind you", settings_content, Option("ocam_swing", 0.0f), 0.0f, 1.0f, 0.0f, 100.0f, "%");
        AddUnitSlider("Keep from walls", settings_content, Option("ocam_radius", 0.15f), 0.05f, 0.4f, 5.0f, 40.0f, " cm");
    } else if(settings_page == "Feel") {
        AddUnitSlider("Turn smoothing", settings_content, Option("ocam_rot_smooth", 0.5f), 0.0f, 0.95f, 0.0f, 95.0f, "%");
        AddUnitSlider("Follow smoothing", settings_content, Option("ocam_follow_smooth", 0.8f), 0.0f, 0.95f, 0.0f, 95.0f, "%");
        AddUnitSlider("Shake on hits", settings_content, Option("ocam_shake", 1.0f), 0.0f, 2.0f, 0.0f, 200.0f, "%");
        AddUnitSlider("Vertical look speed", settings_content, Option("ocam_look_y", 1.0f), 0.3f, 2.0f, 30.0f, 200.0f, "%");
        AddUnitSlider("Look up limit", settings_content, Option("ocam_pitch_max", 50.0f), 0.0f, 85.0f, 0.0f, 85.0f, " deg");
        AddUnitSlider("Look down limit", settings_content, Option("ocam_pitch_min", -90.0f), -90.0f, -10.0f, -90.0f, -10.0f, " deg");
        AddSection("First person", settings_content);
        AddCheckBox("Play in first person", settings_content, Option("ocam_fp", false));
        array<int> key_values = {0, 1, 2, 3, 4};
        array<string> key_names = {"None", "V", "H", "C", "F6"};
        AddDropDown("Key that switches views", settings_content, DropdownConfiguration(key_values, key_names, Option("ocam_fp_key", 1)));
        AddCheckBox("It goes through the presets too", settings_content, Option("ocam_key_presets", true));
        AddUnitSlider("Its field of view", settings_content, Option("ocam_fp_fov", 95.0f), 60.0f, 120.0f, 60.0f, 120.0f, " deg");
        AddUnitSlider("Head motion", settings_content, Option("ocam_fp_bob", 0.5f), 0.0f, 1.0f, 0.0f, 100.0f, "%");
    } else if(settings_page == "Dynamic") {
        AddNote("A heavy, operated camera: it settles, leans and breathes", settings_content);
        AddCheckBox("Dynamic camera", settings_content, Option("ocam_dynamic", false));
        AddUnitSlider("Tightness", settings_content, Option("ocam_dyn_stiff", 1.0f), 0.4f, 2.5f, 40.0f, 250.0f, "%");
        AddUnitSlider("Room ahead of you", settings_content, Option("ocam_dyn_lead", 1.0f), 0.0f, 2.5f, 0.0f, 250.0f, "%");
        AddUnitSlider("Give", settings_content, Option("ocam_dyn_sway", 1.0f), 0.0f, 2.5f, 0.0f, 250.0f, "%");
        AddUnitSlider("Lean into turns", settings_content, Option("ocam_dyn_lean", 1.0f), 0.0f, 2.5f, 0.0f, 250.0f, "%");
        AddUnitSlider("Landings", settings_content, Option("ocam_dyn_land", 1.0f), 0.0f, 2.5f, 0.0f, 250.0f, "%");
        AddUnitSlider("Steps", settings_content, Option("ocam_dyn_bob", 0.5f), 0.0f, 2.5f, 0.0f, 250.0f, "%");
        AddUnitSlider("Breathing", settings_content, Option("ocam_dyn_hand", 0.6f), 0.0f, 2.0f, 0.0f, 200.0f, "%");
        AddUnitSlider("Shake", settings_content, Option("ocam_dyn_shake", 1.0f), 0.0f, 2.5f, 0.0f, 250.0f, "%");
        AddUnitSlider("Push in when idle", settings_content, Option("ocam_dyn_push", 1.0f), 0.0f, 2.5f, 0.0f, 250.0f, "%");
    } else {
        AddNote("A short cinematic shot of a knockout. Off in online games", settings_content);
        array<int> mode_values = {0, 1, 2, 3};
        array<string> mode_names = {"Off", "Last enemy", "Sometimes", "Every knockout"};
        AddDropDown("Finisher shots", settings_content, DropdownConfiguration(mode_values, mode_names, Option("ofin_mode", 2)));
        AddUnitSlider("How often", settings_content, Option("ofin_chance", 0.35f), 0.05f, 1.0f, 5.0f, 100.0f, "%");
        AddUnitSlider("Length", settings_content, Option("ofin_length", 2.2f), 1.0f, 4.0f, 45.0f, 182.0f, "%");
        AddUnitSlider("Slow motion", settings_content, Option("ofin_slowmo_amt", 0.85f), 0.0f, 1.0f, 0.0f, 100.0f, "%");
        AddCheckBox("Cinematic look", settings_content, Option("ofin_grade", true));
        AddCheckBox("Black bars", settings_content, Option("ofin_bars", true));
        AddCheckBox("When you go down too", settings_content, Option("ofin_death", true));
    }
    AddBasicButton("Reset to defaults", "reset_page", 400, settings_content);
}

void AddInsaneScreen(){
    current_screen = "Insane AI";

    array<string> pages = {"Fighting", "Thinking"};
    AddPages(pages);
    string difficulty = GetConfigValueString("difficulty_preset");
    AddNote(difficulty == "Insane" ? "How enemies fight on Insane, your difficulty now" : "How enemies fight on the Insane difficulty (now: " + difficulty + ")", settings_content);
    DualColumns dual_columns("insane_columns", 800);
    if(settings_page == "Fighting") {
        AddUnitSlider("Jump kicks", settings_content, Option("aio_jump_kicks", 1.0f), 0.0f, 2.0f, 0.0f, 200.0f, "%");
        AddUnitSlider("Air combat", settings_content, Option("aio_air_combat", 1.0f), 0.0f, 2.0f, 0.0f, 200.0f, "%");
        AddUnitSlider("Weapon throwing", settings_content, Option("aio_throwing", 1.0f), 0.0f, 2.0f, 0.0f, 200.0f, "%");
        AddUnitSlider("Feints", settings_content, Option("aio_feints", 1.0f), 0.0f, 2.0f, 0.0f, 200.0f, "%");
        AddUnitSlider("Skill differences", settings_content, Option("aio_skill_spread", 1.0f), 0.0f, 1.0f, 0.0f, 100.0f, "%");
        AddCheckBox("Standing kicks", dual_columns.left, Option("aio_standing_kicks", true), 0.0f);
        AddCheckBox("Knockback kicks", dual_columns.right, Option("aio_momentum", true), 0.0f);
        AddCheckBox("Fake retreats", dual_columns.left, Option("aio_bait", true), 0.0f);
        AddCheckBox("Kick a chaser", dual_columns.right, Option("aio_chaser_kick", true), 0.0f);
        AddCheckBox("Bunny hops", dual_columns.left, Option("aio_hop_pursuit", true), 0.0f);
        AddCheckBox("Dodge rolls", dual_columns.right, Option("aio_rolls", true), 0.0f);
        AddCheckBox("Fast get-ups", dual_columns.left, Option("aio_fast_getup", true), 0.0f);
        AddCheckBox("Escape jumps", dual_columns.right, Option("aio_escape_jumps", true), 0.0f);
        AddCheckBox("Duck high attacks", dual_columns.left, Option("aio_crouch", true), 0.0f);
        AddCheckBox("Wall kicks", dual_columns.right, Option("aio_wall_moves", true), 0.0f);
        AddCheckBox("Climb ledges", dual_columns.left, Option("aio_ledges", true), 0.0f);
        AddCheckBox("Use high ground", dual_columns.right, Option("aio_terrain", true), 0.0f);
    } else {
        AddCheckBox("Strike at openings", dual_columns.left, Option("aio_combat_sense", true), 0.0f);
        AddCheckBox("Weapon sense", dual_columns.right, Option("aio_weapon_sense", true), 0.0f);
        AddCheckBox("Attack in turns", dual_columns.left, Option("aio_group_tactics", true), 0.0f);
        AddCheckBox("Team tactics", dual_columns.right, Option("aio_team", true), 0.0f);
        AddCheckBox("Stick together", dual_columns.left, Option("aio_cohesion", true), 0.0f);
        AddCheckBox("Morale", dual_columns.right, Option("aio_morale", true), 0.0f);
        AddCheckBox("Hear allies fall", dual_columns.left, Option("aio_ally_cries", true), 0.0f);
        AddCheckBox("Personalities", dual_columns.right, Option("aio_personality", true), 0.0f);
        AddCheckBox("Learn your habits", dual_columns.left, Option("aio_adapt", true), 0.0f);
        AddCheckBox("Tricky footwork", dual_columns.right, Option("aio_footwork", true), 0.0f);
        AddCheckBox("Broken rhythm", dual_columns.left, Option("aio_tempo", true), 0.0f);
        AddCheckBox("Catch their breath", dual_columns.right, Option("aio_breath", true), 0.0f);
        AddCheckBox("Retreat to heal", dual_columns.left, Option("aio_condition", true), 0.0f);
        AddCheckBox("Judge their jumps", dual_columns.right, Option("aio_air_judgment", true), 0.0f);
        AddCheckBox("Judge each exchange", dual_columns.left, Option("aio_judge_exchange", true), 0.0f);
        AddCheckBox("Judge their weapons", dual_columns.right, Option("aio_weapon_judgment", true), 0.0f);
        AddCheckBox("Judge every dodge", dual_columns.left, Option("aio_exit_judgment", true), 0.0f);
        AddCheckBox("Learn what you do next", dual_columns.right, Option("aio_learn_habits", false), 0.0f);
        AddCheckBox("Team roles", dual_columns.left, Option("aio_team_roles", true), 0.0f);
        AddCheckBox("Know wolves", dual_columns.right, Option("aio_wolf_sense", true), 0.0f);
    }
    settings_content.append(dual_columns.main);
    AddBasicButton("Reset to defaults", "reset_page", 400, settings_content);
}

void AddInputScreen(){
    current_screen = "Controls";

    AddSlider("Mouse sensitivity", settings_content, "mouse_sensitivity", 2.5f, 200.0f, 0.01f, 1.0f, true);

    DualColumns dual_columns("input_columns", 800);

    AddCheckBox("Invert mouse X", dual_columns.left, "invert_x_mouse_look", 0.0f);
    AddCheckBox("Invert mouse Y", dual_columns.left, "invert_y_mouse_look", 0.0f);

    AddCheckBox("Raw mouse input", dual_columns.right, "use_raw_input", 0.0f);
    AddCheckBox("Automatic camera", dual_columns.right, "auto_camera", 0.0f);

    settings_content.append(dual_columns.main);

    @key_rebind_container = @IMContainer(0, 0);
    AddKeyBinds(key_rebind_container);
    settings_content.append(key_rebind_container);

    AddBasicButton("Reset to defaults", "reset_bindings", 400, settings_content);
}

const array<string> kGamepadPages = {"Feel", "Buttons"};
void AddControllerScreen(){
    current_screen = "Gamepad";
    AddPages(kGamepadPages);

    array<int> player_values = { 0, 1, 2, 3 };
    array<string> player_options = { "1", "2", "3", "4" };
    AddDropDown("Current player", settings_content, DropdownConfiguration(player_values, player_options, "menu_player_config"));

    if(settings_page == "Buttons") {
        AddButtonRow({"Classic buttons", "Modern buttons"}, "pad_layout", "");
        AddNote("Modern: " + ControllerIcon(0) + " jump   " + ControllerIcon(1) + " crouch   " + ControllerIcon(2) + " sheathe   " + ControllerIcon(3) + " throw", settings_content);
        @key_rebind_container = @IMContainer(0, 0);
        AddControllerBinds(key_rebind_container);
        settings_content.append(key_rebind_container);
        AddBasicButton("Reset to defaults", "reset_bindings", 400, settings_content);
        return;
    }

    AddSlider("Sensitivity", settings_content, "gamepad_" + GetConfigValueInt("menu_player_config") + "_look_sensitivity", 5.0f, 200.0f, 0.01f, 1.0f, false);
    AddSlider("Deadzone", settings_content, "gamepad_" + GetConfigValueInt("menu_player_config") + "_deadzone", 0.5f);
    AddCheckBox("Invert look up and down", settings_content, "gamepad_invert_look");
    AddSlider("Vibration", settings_content, "gamepad_vibration", 1.5f, 150.0f);
    AddCheckBox("Adaptive triggers (DualSense)", settings_content, "gamepad_triggers");
    AddCheckBox("Light bar shows your health (PlayStation)", settings_content, "gamepad_light");
    array<string> icon_values = {"auto", "xbox", "playstation"};
    array<string> icon_options = {"Automatic", "Xbox", "PlayStation"};
    AddDropDown("Buttons shown", settings_content, DropdownConfiguration(icon_values, icon_options, "gamepad_icons"));
    AddBasicButton("Try vibration and triggers", "pad_try", 560, settings_content);
}

// Who has the modern layout, has it for the player shown on the page
void UseLayout(bool modern) {
    string pad = "gamepad_" + GetConfigValueInt("menu_player_config");
    for(uint i = 0; i < controller_keybinds.size(); ++i) ResetBinding(pad, controller_keybinds[i]);
    if(modern) {
        SetControllerBindingValue(pad, "jump", ControllerInput::A);
        SetControllerBindingValue(pad, "crouch", ControllerInput::B);
        SetControllerBindingValue(pad, "item", ControllerInput::X);
        SetControllerBindingValue(pad, "drop", ControllerInput::Y);
    }
}

int pad_try = 0;  // updates left of trying the triggers out

const array<string> keyboard_bind_names = {
    "Forward",
    "Backwards",
    "Left",
    "Right",
    "Jump",
    "Crouch",
    "Slow Motion",
    "Equip/sheathe item",
    "Throw/pick-up item",
    "Skip dialogue",
    "Attack",
    "Grab",
    "Walk"
};
const array<string> keyboard_keybinds = {
    "up",
    "down",
    "left",
    "right",
    "jump",
    "crouch",
    "slow",
    "item",
    "drop",
    "skip_dialogue",
    "attack",
    "grab",
    "walk"
};
void AddKeyBinds(IMContainer@ parent) {
    // Left is keybinds, right is scrollbar
    IMDivider key_rebind_horizontal("hori", DOHorizontal);

    IMDivider key_rebind_vertical("vert", DOVertical);
    for(int i = 0; i < kMaxShownKeybinds; ++i) {
        AddKeyRebind(keyboard_bind_names[i + show_keybinds_offset], key_rebind_vertical, "key", keyboard_keybinds[i + show_keybinds_offset]);
    }
    key_rebind_horizontal.append(key_rebind_vertical);

    AddScrollBar(key_rebind_horizontal, 50.0f, 700.0f, keyboard_keybinds.size(), kMaxShownKeybinds, show_keybinds_offset);

    parent.setElement(key_rebind_horizontal);
}

const array<string> controller_bind_names = {
    "Forward",
    "Backwards",
    "Left",
    "Right",
    "Look Up",
    "Look Down",
    "Look Left",
    "Look Right",
    "Jump",
    "Crouch",
    "Equip/sheathe item",
    "Throw/pick-up item",
    "Skip dialogue",
    "Attack",
    "Grab",
    "Scoreboard",
    "Next camera view"
};
const array<string> controller_keybinds = {
    "up",
    "down",
    "left",
    "right",
    "look_up",
    "look_down",
    "look_left",
    "look_right",
    "jump",
    "crouch",
    "item",
    "drop",
    "skip_dialogue",
    "attack",
    "grab",
    "scoreboard",
    "view"
};
void AddControllerBinds(IMContainer@ parent) {
    // Left is keybinds, right is scrollbar
    IMDivider key_rebind_horizontal("hori", DOHorizontal);

    IMDivider key_rebind_vertical("vert", DOVertical);
    for(int i = 0; i < kMaxShownKeybinds; ++i) {
        AddKeyRebind(controller_bind_names[i + show_keybinds_offset], key_rebind_vertical, "gamepad_" + GetConfigValueInt("menu_player_config"), controller_keybinds[i + show_keybinds_offset]);
    }
    key_rebind_horizontal.append(key_rebind_vertical);

    AddScrollBar(key_rebind_horizontal, 50.0f, 700.0f, controller_keybinds.size(), kMaxShownKeybinds, show_keybinds_offset);

    parent.setElement(key_rebind_horizontal);

}

void SaveUnsavedChanges() {
    bool unsaved_values = false;
    for(uint i = 0; i < gui_elements.size(); i++){
        if(gui_elements[i].unsaved_values){
            unsaved_values = true;
            gui_elements[i].SaveValueToConfig();
        }
    }
    if(unsaved_values)
        ReloadStaticValues();
}

void DiscardUnsavedChanges() {
    for(uint i = 0; i < gui_elements.size(); i++){
        if(gui_elements[i].unsaved_values){
            gui_elements[i].PutCurrentValue();
        }
    }
}

void ProcessSettingsMessage(IMMessage@ message){
    if(active_rebind == -1){
        string was_open;
        for(uint i = 0; i < gui_elements.size(); i++) {
            if(gui_elements[i].element_open) was_open = gui_elements[i].name;
        }
        CloseAllOptionMenus();
        if(message.name == "ui_element_clicked" && was_open != "" && message.getString(0) == was_open) return;
        if( other_message !is null && other_message(message) ){
        }
        else if( message.name == "ui_element_clicked" ){
            DiscardUnsavedChanges();
            ToggleUIElement(message.getString(0));
        }
        else if( message.name == "option_changed" ){
            DiscardUnsavedChanges();
            for(uint i = 0; i < gui_elements.size(); i++){
                if(gui_elements[i].name == message.getString(0)){
                    gui_elements[i].SwitchOption(message.getString(1));
                }
            }
            SwitchSettingsScreen(current_screen); // Possible resolutions may have changed
        }
        else if( message.name == "close_all_open_menus" ){
            DiscardUnsavedChanges();
            CloseAllOptionMenus();
        }
        else if( message.name == "save_unsaved_changes" ){
            SaveUnsavedChanges();
            SwitchSettingsScreen(current_screen);
        }
        else if( message.name == "discard_unsaved_changes" ){
            DiscardUnsavedChanges();
        }
        else if( message.name == "switch_category" ){
            SwitchSettingsScreen(message.getString(0));
        }
        else if( message.name == "rebind_activate" && allow_rebind ){
            if(controller_active) {
                if(current_screen == "Controls")
                    EnterRebindMode(message.getInt(0), true);
                else
                    EnterRebindMode(message.getInt(0), false);
            } else {
                // Need to check the mouse. If not, rebinding LMB might trigger another rebind_active
                array<MousePress> mouse_inputs = GetRawMouseInputs();
                if(mouse_inputs.size() > 0 && int(mouse_inputs[mouse_inputs.size() - 1].s_id) != mouse_sequence_id) {
                    if(current_screen == "Controls")
                        EnterRebindMode(message.getInt(0), true);
                    else
                        EnterRebindMode(message.getInt(0), false);
                }
            }
        }
        else if( message.name == "settings_page" ){
            settings_page = message.getString(0);
            SwitchSettingsScreen(current_screen);
        }
        else if( message.name == "pad_layout" ){
            UseLayout(message.getString(0) == "Modern buttons");
            SwitchSettingsScreen(current_screen);
        }
        else if( message.name == "pad_try" ){
            ControllerVibrate(controller_player, 0.8f, 0.5f, 0.6f);
            ControllerVibrateTriggers(controller_player, 0.7f, 0.7f, 0.6f);
            pad_try = 1200;
        }
        else if( message.name == "camera_preset" ){
            UseCamera(message.getString(0));
            SwitchSettingsScreen(current_screen);
        }
        else if( message.name == "reset_page" ){
            ResetPage();
            SwitchSettingsScreen(current_screen);
        }
        else if( message.name == "reset_bindings" ){
            if(current_screen == "Controls") {
                for(uint i = 0; i < keyboard_keybinds.size(); ++i) {
                    ResetBinding("key", keyboard_keybinds[i]);
                }
            } else if(current_screen == "Gamepad") {
                for(uint i = 0; i < controller_keybinds.size(); ++i) {
                    ResetBinding("gamepad_" + GetConfigValueInt("menu_player_config"), controller_keybinds[i]);
                }
            }
            RefreshAllOptions();
        }
        else if( message.name == "back" ){
            //Log(info,"Received back message");
            if(OptionMenuOpen()){
                CloseAllOptionMenus();
            }else{
                imGUI.receiveMessage(IMMessage("Back"));
            }
        }
        else if(message.name == "enable_element"){
            if(message.numStrings() > 0) {
                string target_name = message.getString(0);

                for(uint i = 0; i < gui_elements.size(); ++i) {
                    if(gui_elements[i].name == target_name) {
                        gui_elements[i].EnableElement();
                        break;
                    }
                }
            }
        }
        else if(message.name == "shift_menu"){
            if(current_screen == "Controls" || (current_screen == "Gamepad" && settings_page == "Buttons")) {
                int offset = message.getInt(0);
                show_keybinds_offset += offset;
                show_keybinds_offset = max(0, show_keybinds_offset);
                if(current_screen == "Controls") {
                    show_keybinds_offset = min(show_keybinds_offset, keyboard_keybinds.size() - kMaxShownKeybinds);
                } else {
                    show_keybinds_offset = min(show_keybinds_offset, controller_keybinds.size() - kMaxShownKeybinds);
                }
                SwitchSettingsScreen(current_screen);
            }
        }
        else if(message.name.findFirst("menu_player") == 0) {
            int player = parseInt(message.name.substr(11));
            SetControllerPlayer(player);
            SetConfigValueInt("menu_player_config", player);
        }
        else{
            Log( info, "Unknown processMessage " + message.getString(0) );
        }
    } else {
        if(message.name == "apply_bind") {
            ApplyBind();
        }
        else if(message.name == "cancel_bind") {
            ExitRebindMode(false);
        }
        else if(message.name == "open_menu") {
            ExitRebindMode(false);
        }
        else if(message.name == "close_all_open_menus" || message.name == "back"){
            ExitRebindMode(false);
            DiscardUnsavedChanges();
            CloseAllOptionMenus();
        }
        else{
            Log( info, "Unknown processMessage " + message.getString(0) );
        }
    }
}

void ApplyBind() {
    KeyRebind@ element = cast<KeyRebind>(gui_elements[active_rebind]);
    if(potential_rebind_controller_button != kInvalidControllerButton) {
        SetControllerBindingValue(element.binding_category, element.binding, potential_rebind_controller_button);
    } else if(potential_rebind_scancode != kInvalidKeyboardButton) {
        SetKeyboardBindingValue(element.binding_category, element.binding, potential_rebind_scancode);
    } else if(potential_rebind_mouse_button != kInvalidMouseButton) {
        SetMouseBindingValue(element.binding_category, element.binding, potential_rebind_mouse_button);
    } else if(potential_rebind_scroll_dir != SCROLL_NONE) {
        if(potential_rebind_scroll_dir == SCROLL_UP) {
            SetMouseBindingValue(element.binding_category, element.binding, "mousescrollup");
        } else if(potential_rebind_scroll_dir == SCROLL_DOWN) {
            SetMouseBindingValue(element.binding_category, element.binding, "mousescrolldown");
        } else if(potential_rebind_scroll_dir == SCROLL_LEFT) {
            SetMouseBindingValue(element.binding_category, element.binding, "mousescrollleft");
        } else if(potential_rebind_scroll_dir == SCROLL_RIGHT) {
            SetMouseBindingValue(element.binding_category, element.binding, "mousescrollright");
        } else {
            Log(error, "Unknown scroll dir");
        }
    }
    element.PutCurrentValue();
    ExitRebindMode(true);
}

void UpdateSettings(bool auto_exit_rebind = false){
    if(pad_try > 0) {
        --pad_try;
        ControllerTrigger(controller_player, 0, 1, 0.2f, 1.0f, 0.6f, 0.0f);
        ControllerTrigger(controller_player, 1, 2, 0.25f, 0.5f, 0.8f, 0.0f);
    }
    if(!allow_rebind) {
        allow_rebind = !GetInputDown(controller_player, "menu_return");
        if(controller_active) {
            controller_paused = !allow_rebind;
        } else {
            controller_paused = false;
        }
    }
    if(active_rebind != -1) {
        ControllerTakesBack();
        if(current_screen == "Controls") {
            UpdateKeyRebinding(auto_exit_rebind);
        } else {
            UpdateControllerRebinding(auto_exit_rebind);
        }
    } else {
        if(GetInputDown(0, "mousescrollup")){
            imGUI.receiveMessage(IMMessage( "shift_menu", -1));
        } else if(GetInputDown(0, "mousescrolldown")){
            imGUI.receiveMessage(IMMessage( "shift_menu", 1));
        }
        if(category_elements.length() > 1 && !controller_paused) {
            int turn = (GetInputPressed(controller_player, "menu_next") ? 1 : 0) - (GetInputPressed(controller_player, "menu_prev") ? 1 : 0);
            if(turn != 0) TurnCategory(turn);
        }
        for(uint i = 0; i < gui_elements.size(); i++) {
            gui_elements[i].Update();
        }
    }
    if(controller_connected != IsControllerConnected()) {
        if(current_screen == "Gamepad") {
            landing_screen_override = "Controls";
        } else {
            landing_screen_override = current_screen;
        }
        imGUI.receiveMessage(IMMessage("rebuild_settings"));
    }
}

void EnterRebindMode(int rebind_index, bool keyboard) {
    potential_rebind_scancode = kInvalidKeyboardButton;
    potential_rebind_mouse_button = kInvalidMouseButton;
    potential_rebind_controller_button = kInvalidControllerButton;
    potential_rebind_scroll_dir = SCROLL_NONE;

    controller_paused = true;

    active_rebind = rebind_index;
    rebind_key = gui_elements[active_rebind].name;
    array<KeyboardPress> keyboard_inputs = GetRawKeyboardInputs();
    if(keyboard_inputs.size() > 0) {
        keyboard_sequence_id = keyboard_inputs[keyboard_inputs.size()-1].s_id;
    } else {
        keyboard_sequence_id = -1;
    }
    array<MousePress> mouse_inputs = GetRawMouseInputs();
    if(mouse_inputs.size() > 0) {
        mouse_sequence_id = mouse_inputs[mouse_inputs.size()-1].s_id;
    } else {
        mouse_sequence_id = -1;
    }
    array<ControllerPress> controller_inputs = GetRawControllerInputs(controller_player);
    if(controller_inputs.size() > 0) {
        controller_sequence_id = controller_inputs[controller_inputs.size()-1].s_id;
    } else {
        controller_sequence_id = -1;
    }

    const float POPUP_WIDTH = 1000;
    const float POPUP_HEIGHT = 500;

    IMDivider@ popup = OpenPopup(POPUP_WIDTH, POPUP_HEIGHT);

    popup.append(IMText("Rebinding " + rebind_key, button_font_large));

    @rebind_text = @IMText("", button_font);
    popup.append(rebind_text);
    if(keyboard)
        @hint_text = @IMText("Press key to bind, or escape to cancel", button_font);
    else
        @hint_text = @IMText("Press a button for it, " + ControllerIcon(ControllerInput::START) + " or Escape to cancel", button_font);
    popup.append(hint_text);

    if(keyboard) {
        @apply_label = @IMText("Apply", button_font);
        apply_label.setColor(vec4(1.0f, 1.0f, 1.0f, 0.5f));
        @cancel_label = @IMText("Cancel", button_font);
        cancel_label.addMouseOverBehavior(text_color_mouse_over, "");
        cancel_label.addLeftMouseClickBehavior(IMFixedMessageOnClick("cancel_bind"), "");

        IMDivider buttons("buttons", DOHorizontal);

        popup.appendSpacer(100.0f);
        popup.append(buttons);
        buttons.append(apply_label);
        buttons.appendSpacer(200.0f);
        buttons.append(cancel_label);
    }

    imGUI.receiveMessage(IMMessage("capture_input"));
}

void ExitRebindMode(bool key_rebound) {
    potential_rebind_scancode = kInvalidKeyboardButton;
    potential_rebind_mouse_button = kInvalidMouseButton;
    potential_rebind_controller_button = kInvalidControllerButton;
    potential_rebind_scroll_dir = SCROLL_NONE;
    active_rebind = -1;
    rebind_key = "";
    imGUI.receiveMessage(IMMessage("release_input"));
    ClosePopup();
    if(!key_rebound) {
        controller_paused = false;
    }
    allow_rebind = false;
}

void ChangeKeybindLabel() {
    if(potential_rebind_mouse_button == -1 && potential_rebind_scancode == -1 && potential_rebind_scroll_dir == SCROLL_NONE) {
        apply_label.addMouseOverBehavior(text_color_mouse_over, "");
        apply_label.addLeftMouseClickBehavior(IMFixedMessageOnClick(IMMessage("apply_bind")), "");
        apply_label.setColor(button_font.color);
        hint_text.setText("Press key again or apply");
    }
}

void UpdateKeyRebinding(bool auto_exit_rebind){
    array<KeyboardPress> keyboard_inputs = GetRawKeyboardInputs();
    if(keyboard_inputs.size() > 0){
        KeyboardPress last_pressed = keyboard_inputs[keyboard_inputs.size()-1];
        if( last_pressed.s_id != uint16(keyboard_sequence_id) ) {
            keyboard_sequence_id = last_pressed.s_id;
            if(!apply_label.isMouseOver() && !cancel_label.isMouseOver()) {
                // 27 == escape
                if(last_pressed.keycode == 27 && auto_exit_rebind){
                    ExitRebindMode(false);
                } else if(last_pressed.scancode == uint(potential_rebind_scancode)) {
                    ApplyBind();
                } else {
                    ChangeKeybindLabel();
                    rebind_text.setText("to " + GetLocaleStringForScancode(last_pressed.scancode));
                    potential_rebind_scancode = last_pressed.scancode;
                    potential_rebind_mouse_button = -1;
                    potential_rebind_scroll_dir = SCROLL_NONE;
                }
            }
        }
    }
    array<MousePress> mouse_inputs = GetRawMouseInputs();
    if(mouse_inputs.size() > 0){
        MousePress last_pressed = mouse_inputs[mouse_inputs.size()-1];
        if( last_pressed.s_id != uint16(mouse_sequence_id)) {
            mouse_sequence_id = uint16(last_pressed.s_id);
            if(!apply_label.isMouseOver() && !cancel_label.isMouseOver()) {
                if(last_pressed.button == potential_rebind_mouse_button) {
                    ApplyBind();
                } else {
                    ChangeKeybindLabel();
                    rebind_text.setText("to " + GetStringForMouseButton(last_pressed.button));
                    potential_rebind_scancode = -1;
                    potential_rebind_mouse_button = last_pressed.button;
                    potential_rebind_scroll_dir = SCROLL_NONE;
                }
            }
        }
    }
    if(GetInputDown(0, "mousescrollup")){
        if(potential_rebind_scroll_dir == SCROLL_UP) {
            ApplyBind();
        }
        ChangeKeybindLabel();
        rebind_text.setText("to scroll up");
        potential_rebind_scancode = -1;
        potential_rebind_mouse_button = -1;
        potential_rebind_scroll_dir = SCROLL_UP;
    } else if(GetInputDown(0, "mousescrolldown")){
        if(potential_rebind_scroll_dir == SCROLL_DOWN) {
            ApplyBind();
        }
        ChangeKeybindLabel();
        rebind_text.setText("to scroll down");
        potential_rebind_scancode = -1;
        potential_rebind_mouse_button = -1;
        potential_rebind_scroll_dir = SCROLL_DOWN;
    } else if(GetInputDown(0, "mousescrollleft")){
        if(potential_rebind_scroll_dir == SCROLL_LEFT) {
            ApplyBind();
        }
        ChangeKeybindLabel();
        rebind_text.setText("to scroll left");
        potential_rebind_scancode = -1;
        potential_rebind_mouse_button = -1;
        potential_rebind_scroll_dir = SCROLL_LEFT;
    } else if(GetInputDown(0, "mousescrollright")){
        if(potential_rebind_scroll_dir == SCROLL_RIGHT) {
            ApplyBind();
        }
        ChangeKeybindLabel();
        rebind_text.setText("to scroll right");
        potential_rebind_scancode = -1;
        potential_rebind_mouse_button = -1;
        potential_rebind_scroll_dir = SCROLL_RIGHT;
    }
}

// Overgrowth Online: the first press counts. The menu button cancels (and stays the menu's)
void UpdateControllerRebinding(bool auto_exit_rebind){
    if(GetInputPressed(0, "esc")) {
        ExitRebindMode(false);
        return;
    }
    array<ControllerPress> presses = GetRawControllerInputs(controller_player);
    for(uint i = 0; i < presses.size(); ++i) {
        if(int(presses[i].s_id) <= controller_sequence_id) continue;
        controller_sequence_id = int(presses[i].s_id);
        if(presses[i].depth <= 0.5f) continue;
        if(presses[i].input == ControllerInput::START) {
            ExitRebindMode(false);
        } else {
            potential_rebind_controller_button = presses[i].input;
            ApplyBind();
        }
        return;
    }
}
