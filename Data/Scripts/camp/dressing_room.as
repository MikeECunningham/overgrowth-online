//-----------------------------------------------------------------------------
//           Name: camp/dressing_room.as
//      Developer: Overgrowth Online (crxhvrd)
//    Description: "Your character" from the Multiplayer menu: the camp's level, offline,
//                 as a dressing room. Your character stands by the fire, the camera turning
//                 slowly round it; the name and the picker (camp/character_picker.as) on the
//                 right. Every choice shows on it at once; Save keeps them (the config: the
//                 engine puts them on your character online), Back forgets them. The menu
//                 asks for it with Online_DressingRoom(true) before it loads the level.
//        License: Apache-2.0, like the rest of the engine (see LICENSE)
//-----------------------------------------------------------------------------
#include "menu_common.as"
#include "camp/character_picker.as"
#include "camp/look_camera.as"

IMGUI@ imGUI;
TextBox player_name;
bool name_rejected = false;
bool ui_dirty = true;

const vec3 kFireTint = vec3(2.8f, 1.3f, 0.42f);
const float kStandHeight = 0.453f;  // (a pose's ground is the standing character's feet)
const string kPose = "Data/Animations/r_dialogue_handhips.anm";
const vec4 kPanel = vec4(0.06f, 0.06f, 0.07f, 0.84f);
FontSetup room_head_font("edosz", 70, HexColor("#E3B45A"), true);

vec3 fire_pos;
bool have_fire = false;
bool night = false;
vec3 cam_marker;
bool have_cam = false;
int fire_light = -1;
int fire_sound = -1;
float spark_delay = 0.0f;

int own = -1;
vec3 stand_at;
vec3 to_camera;            // from where it stands toward the camp's camera
string shown_model = "";   // what it wears now
string level_model = "";   // the level's own (Default)
array<vec3> model_palette; // the model's colours (Original)
float next_pose = 0.0f;

void Init(string level_name) {
    @imGUI = CreateIMGUI();
    BoardSpace(true);
    imGUI.clear();
    imGUI.setHeaderHeight(0);
    imGUI.setFooterHeight(0);
    imGUI.setup();
    BoardSpace(false);
    ReadMarkers();
    player_name.input_text = ConfigHasKey("playername") ? GetConfigValueString("playername") : "";
    player_name.default_text = "Steam name";
    player_name.max_length = 24;
    player_name.text_font = FontSetup("Lato-Regular", 36, HexColor("#E9E1D2"), true);
    player_name.on_enter_message = "save";
    character_picker.Load();
}

bool HasFocus() {
    return true;  // (the cursor is free; nobody walks)
}

bool DialogueCameraControl() {
    return true;  // (our camera, no HUD)
}

void ReceiveMessage(string msg) {
}

void SetWindowDimensions(int w, int h) {
    BoardSpace(true);
    imGUI.doScreenResize();
    BoardSpace(false);
    ui_dirty = true;
}

void ReadMarkers() {
    array<int> ids = GetObjectIDsType(_placeholder_object);
    for(uint i = 0; i < ids.length(); ++i) {
        Object@ obj = ReadObjectFromID(ids[i]);
        ScriptParams@ params = obj.GetScriptParams();
        if(!params.HasParam("Camp")) continue;
        array<string>@ words = params.GetString("Camp").split(" ");
        if(words.length() == 0) continue;
        if(words[0] == "fire") {
            have_fire = true;
            fire_pos = obj.GetTranslation();
            night = words.find("night") >= 0;
        } else if(words[0] == "camera") {
            have_cam = true;
            cam_marker = obj.GetTranslation();
        } else if(words[0] == "light" && words.length() >= 5) {
            int light = CreateObject("Data/Objects/default_light.xml", true);
            ReadObjectFromID(light).SetTranslation(obj.GetTranslation());
            ReadObjectFromID(light).SetTint(vec3(atof(words[1]), atof(words[2]), atof(words[3])));
            ReadObjectFromID(light).SetScale(vec3(atof(words[4])));
        }
    }
}

vec3 Ground(const vec3 &in at) {
    return col.GetRayCollision(at + vec3(0.0f, 3.0f, 0.0f), at - vec3(0.0f, 20.0f, 0.0f));
}

void ApplyNight() {
    level.SendMessage("oo_sky Data/Textures/skies/esostars2.tga");
    SetSunPosition(normalize(vec3(0.68f, 0.22f, -0.72f)));
    SetSunColor(vec3(0.10f, 0.13f, 0.20f));
    SetSunAmbient(GetSunAmbient() * 0.55f);
    SetSkyTint(GetSkyTint() * 0.70f);
}

// The scene once: the fire's light, the night, our character by the fire (the others gone)
bool scene_made = false;
void MakeScene() {
    if(scene_made) return;
    for(int i = 0; i < GetNumCharacters(); ++i) {
        MovementObject@ char = ReadCharacter(i);
        if(char.controlled && own < 0) own = char.GetID();
    }
    if(own < 0) return;  // (not there yet)
    scene_made = true;
    for(int i = GetNumCharacters() - 1; i >= 0; --i) {
        if(ReadCharacter(i).GetID() != own) QueueDeleteObjectID(ReadCharacter(i).GetID());
    }
    if(!have_fire) {
        fire_pos = ReadCharacterID(own).position;
    }
    vec3 cam = have_cam ? cam_marker : fire_pos + vec3(6.0f, 2.0f, 0.0f);
    to_camera = cam - fire_pos;
    to_camera.y = 0.0f;
    to_camera = length(to_camera) > 0.01f ? normalize(to_camera) : vec3(1.0f, 0.0f, 0.0f);
    // Between the fire and the camera, a little to the side: the fire glows behind and beside
    vec3 side = normalize(cross(to_camera, vec3(0.0f, 1.0f, 0.0f)));
    stand_at = Ground(fire_pos + to_camera * 1.6f + side * 0.6f);
    if(have_fire) {
        fire_light = CreateObject("Data/Objects/default_light.xml", true);
        ReadObjectFromID(fire_light).SetTranslation(fire_pos + vec3(0.0f, 0.8f, 0.0f));
        ReadObjectFromID(fire_light).SetTint(kFireTint);
        ReadObjectFromID(fire_light).SetScale(vec3(13.0f));
    }
    if(night) ApplyNight();
    level_model = ReadCharacterID(own).char_path;
    ShowLook();
}

// What the picker says, on our character now (nothing saved). A new model is built by its
// script (SwitchCharacter); its colours go on once it's there (UpdateLook)
bool colors_due = false;
void ShowLook() {
    if(own < 0 || !MovementObjectExists(own)) return;
    MovementObject@ char = ReadCharacterID(own);
    string model = character_picker.pick < 0 ? level_model : CharacterPath(character_picker.species, character_picker.pick);
    if(model != shown_model) {
        if(model != char.char_path) {
            char.Execute("SwitchCharacter(\"" + model + "\");");
        }
        shown_model = model;
        model_palette.resize(0);
        next_pose = 0.0f;  // (the switch rebuilds the rig: pose again)
    }
    colors_due = true;
}

void UpdateLook() {
    if(own < 0 || !MovementObjectExists(own)) return;
    MovementObject@ char = ReadCharacterID(own);
    Object@ obj = ReadObjectFromID(own);
    bool dyeable = obj.GetNumPaletteColors() > 0;
    if(dyeable != character_picker.dyeable) {
        character_picker.dyeable = dyeable;
        ui_dirty = true;
    }
    if(!colors_due || char.char_path != shown_model) return;
    colors_due = false;
    if(model_palette.length() == 0) {  // (the model's own colours: Original)
        for(int i = 0; i < obj.GetNumPaletteColors(); ++i) model_palette.insertLast(obj.GetPaletteColor(i));
    }
    for(uint i = 0; i < model_palette.length(); ++i) obj.SetPaletteColor(i, model_palette[i]);
    string code = "Object@ obj = ReadObjectFromID(this_mo.GetID()); for(int i = 0; i < 4; ++i) { string ch = character_getter.GetChannel(i);";
    if(character_picker.fur != "") code += " if(ch == \"fur\") obj.SetPaletteColor(i, vec3(" + Commas(character_picker.fur) + "));";
    if(character_picker.cloth != "") code += " if(ch == \"cloth\") obj.SetPaletteColor(i, vec3(" + Commas(character_picker.cloth) + "));";
    char.Execute(code + " }");
}

string Commas(const string &in rgb) {
    array<string>@ parts = rgb.split(" ");
    return parts.length() == 3 ? parts[0] + ", " + parts[1] + ", " + parts[2] : "1, 1, 1";
}

// Standing by the fire, facing the camera's side
void Pose() {
    if(own < 0 || !MovementObjectExists(own) || the_time < next_pose) return;
    next_pose = the_time + 0.5f;
    MovementObject@ char = ReadCharacterID(own);
    ScriptParams@ params = ReadObjectFromID(own).GetScriptParams();
    float scale = params.HasParam("Character Scale") ? params.GetFloat("Character Scale") : 1.0f;
    vec3 pos = stand_at + vec3(0.0f, kStandHeight * scale, 0.0f);
    if(!char.GetBoolVar("dialogue_control") || distance(char.position, pos) > 0.3f) {
        float rot = atan2(-to_camera.z, to_camera.x) * 180.0f / 3.14159265f;
        char.ReceiveScriptMessage("set_dialogue_control true");
        char.ReceiveScriptMessage("set_dialogue_position " + pos.x + " " + pos.y + " " + pos.z);
        char.ReceiveScriptMessage("set_rotation " + rot);
        char.ReceiveScriptMessage("set_animation \"" + kPose + "\"");
    }
    if(char.GetIntVar("knocked_out") != _awake) char.Execute("Recover();");
}

void UpdateFire() {
    if(!have_fire) return;
    if(fire_sound == -1 && !level.WaitingForInput()) {
        fire_sound = PlaySoundLoopAtLocation("Data/Sounds/fire/campfire_loop.wav", fire_pos, 0.6f);
    }
    if(fire_light != -1 && ObjectExists(fire_light)) {
        float f = 1.0f + 0.12f * sin(the_time * 13.0f) + 0.08f * sin(the_time * 7.3f + 1.0f);
        ReadObjectFromID(fire_light).SetTint(kFireTint * f);
    }
    spark_delay -= time_step;
    if(spark_delay <= 0.0f) {
        spark_delay = RangedRandomFloat(0.05f, 0.35f);
        MakeParticle("Data/Particles/firespark.xml", fire_pos + vec3(RangedRandomFloat(-0.25f, 0.25f), 0.3f, RangedRandomFloat(-0.25f, 0.25f)),
            vec3(RangedRandomFloat(-0.6f, 0.6f), RangedRandomFloat(2.0f, 4.0f), RangedRandomFloat(-0.6f, 0.6f)), vec3(1.0f));
    }
}

void UpdateCamera() {
    if(own < 0) return;
    // (a slow sway round the front: the sides of the look too)
    float swing = sin(the_time * 0.25f) * 0.55f;
    vec3 ahead = to_camera * cos(swing) + normalize(cross(to_camera, vec3(0.0f, 1.0f, 0.0f))) * sin(swing);
    LookCamera(stand_at, ahead, 2.7f, 1.25f, 0.95f);
}

void BuildUI() {
    imGUI.clear();
    imGUI.setHeaderHeight(0);
    imGUI.setFooterHeight(0);
    imGUI.setup();
    IMContainer container(screenMetrics.GUISpace.x, screenMetrics.GUISpace.y);
    @root = container;
    imGUI.getMain().setElement(container);
    controller_items.resize(0);
    float W = screenMetrics.GUISpace.x;
    vec2 at(W - 1560.0f, 95.0f);
    Panel(at, vec2(1520.0f, 1250.0f), kPanel);
    Text("Your character", room_head_font, at + vec2(60.0f, 30.0f));
    Text("Name", look_heading, at + vec2(65.0f, 150.0f));
    IMDivider field(DOHorizontal);
    AddTextInput(field, player_name, "focus_name", 980);
    root.addFloatingElement(field, "player_name", at + vec2(265.0f, 133.0f), 6);
    IMText@ hint = Text(name_rejected ? "Use 3 to 24 Latin letters, digits or spaces." :
                        "Leave blank to use your Steam name if valid.", look_hint, at + vec2(275.0f, 215.0f));
    if(name_rejected) hint.setColor(HexColor("#FF9F8C"));
    character_picker.Build(at + vec2(60.0f, 290.0f));
    Button("Save", "save", at + vec2(330.0f, 1110.0f), 400.0f);
    Button("Back", "back", at + vec2(790.0f, 1110.0f), 400.0f);
}

float board_space = 0.0f;

void Update() {
    BoardSpace(true);
    if(board_space != screenMetrics.GUISpace.x) {
        board_space = screenMetrics.GUISpace.x;
        ui_dirty = true;
    }
    RoomUpdate();
    BoardSpace(false);
}

void RoomUpdate() {
    MakeScene();
    UpdateLook();
    Pose();
    UpdateFire();
    UpdateCamera();
    if(GetMenuPaused()) return;  // (the pause menu is up)
    player_name.Update();
    if(ui_dirty) {
        ui_dirty = false;
        BuildUI();
    }
    while(imGUI.getMessageQueueSize() > 0) {
        string msg = imGUI.getNextMessage().name;
        if(msg == "focus_name") {
            player_name.Activate();
            continue;
        }
        player_name.Deactivate();
        if(msg == "back") {
            LoadLevel("back_to_menu");  // (nothing kept)
        } else if(msg == "save") {
            string name = player_name.GetText();
            name_rejected = name != "" && !Online_IsValidPlayerName(name);
            if(name_rejected) {
                ui_dirty = true;
            } else {
                SetConfigValueString("playername", name);
                character_picker.Save();
                LoadLevel("back_to_menu");
            }
        } else if(msg.findFirst("look ") == 0) {
            array<string>@ parts = msg.split(" ");
            if(character_picker.Choose(parts[1], atoi(parts[2]))) ShowLook();
            ui_dirty = true;
        }
    }
    UpdateMenuGUI();
    if(GetInputPressed(0, "menu_back")) imGUI.receiveMessage(IMMessage("back"));
    if(!player_name.active) UpdateController();
}

void DrawGUI() {
    if(GetMenuPaused()) return;
    BoardSpace(true);
    imGUI.render();
    BoardSpace(false);
}

void Draw() {
}
