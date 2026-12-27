// Your online character. Changes here are committed together on Save.
// License: Apache-2.0, like the rest of the engine (see LICENSE)
#include "menu_common.as"
#include "music_load.as"
#include "camp/character_picker.as"

MusicLoad ml("Data/Music/menu.xml");
IMGUI@ imGUI;
const bool menu_fits = MenuFits(1.1f);  // (its page, down to Save)
TextBox player_name;
bool name_rejected = false;

bool HasFocus() {
    return player_name.active;
}

void Initialize() {
    @imGUI = CreateIMGUI();
    PlaySong("overgrowth_main");
    imGUI.setHeaderHeight(200);
    imGUI.setFooterHeight(200);
    imGUI.setup();
    setBackGround(0.5f);
    player_name.input_text = ConfigHasKey("playername") ? GetConfigValueString("playername") : "";
    player_name.default_text = "Steam name";
    player_name.max_length = 24;
    player_name.text_font = FontSetup("Lato-Regular", 36, HexColor("#E9E1D2"), true);
    player_name.on_enter_message = "Save";
    character_picker.Load();
    BuildUI();
}

void BuildUI() {
    ClearControllerItems();
    IMDivider header(DOHorizontal);
    AddTitleHeader("Your character", header);
    imGUI.getHeader().setElement(header);
    IMContainer body(1520, 1040);
    @root = body;
    imGUI.getMain().setElement(body);
    Panel(vec2(0), vec2(1520, 1030), vec4(0.06f, 0.06f, 0.07f, 0.82f));
    Text("Name", look_heading, vec2(65, 45));
    IMDivider field(DOHorizontal);
    AddTextInput(field, player_name, "focus_name", 980);
    root.addFloatingElement(field, "player_name", vec2(265, 28), 6);
    IMText@ hint = Text(name_rejected ? "Use 3 to 24 Latin letters, digits or spaces." :
                        "Leave blank to use your Steam name if valid.", look_hint, vec2(275, 110));
    if(name_rejected) hint.setColor(HexColor("#FF9F8C"));
    character_picker.Build(vec2(65, 175));
    Button("Save", "Save", vec2(555, 912), 410);
    AddBackButton();
}

void Dispose() {
    imGUI.clear();
}

bool CanGoBack() {
    return true;
}

void Update() {
    player_name.Update();
    UpdateKeyboardMouse();
    while(imGUI.getMessageQueueSize() > 0) {
        string msg = imGUI.getNextMessage().name;
        if(msg == "focus_name") {
            player_name.Activate();
            continue;
        }
        player_name.Deactivate();
        if(msg == "Back") {
            this_ui.SendCallback("back");
        } else if(msg == "Save") {
            string name = player_name.GetText();
            name_rejected = name != "" && !Online_IsValidPlayerName(name);
            if(name_rejected) {
                BuildUI();
                player_name.Activate();
            } else {
                SetConfigValueString("playername", name);
                character_picker.Save();
                this_ui.SendCallback("back");
            }
        } else if(msg.findFirst("look ") == 0) {
            array<string>@ parts = msg.split(" ");
            character_picker.Choose(parts[1], atoi(parts[2]));
            BuildUI();
        }
    }
    UpdateMenuGUI();
    if(!player_name.active) UpdateController();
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

void Draw() {}
void Init(string str) {}
