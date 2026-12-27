//-----------------------------------------------------------------------------
//           Name: camp/camp_level.as
//    Script Type: Level (in place of the camp level's own script, while a
//                 lobby uses this level as its camp: Level::Initialize)
//    Description: Overgrowth Online lobbies, "the camp" (docs_lobby_plan.md).
//                 Everyone sits round a fire as their own character (no
//                 walking: each machine seats its own, on the seat the host
//                 gave it; a joiner appears sitting), the camera holds the
//                 scene and the board over it shows who is here and ready, and
//                 the next expedition. The host picks it, starts it (a 5 s
//                 countdown, un-ready cancels) and the host's machine loads it
//                 for everyone. The lobby itself lives in the engine
//                 (Online_Lobby*); this script draws it and runs the camp.
//        License: Apache-2.0
//-----------------------------------------------------------------------------

#include "menu_common.as"
#include "camp/character_picker.as"
#include "camp/look_camera.as"
#include "camp/variants.as"
#include "arena/side_colors.as"
#include "arena/weapons.as"

IMGUI@ imGUI;

// ---- the camp ------------------------------------------------------------------------

const int kSeats = 8;
const float kSeatRadius = 2.0f;
const float kSeatArc = 220.0f;     // degrees: the seats on the far side of the fire, facing the camera
// Poses that sit on the ground (the others in Data/Animations sit on a ledge or a seat:
// on open ground they hover). A pose is authored for the character's standing position,
// which is above the ground: kStandHeight (a rabbit at scale 1; measured)
const array<string> kSitAnims = {
    "Data/Animations/r_sit_cross_legged.anm",
    "Data/Animations/interestingsit.anm",
    "Data/Animations/trailersit.anm",
    "Data/Animations/dialogue_sitting_sad.anm",
    "Data/Animations/woundedsit2.anm"};
const float kStandHeight = 0.453f;

// A dressed camp (a site preset, below) has furniture at some seats: a log bench behind
// the fire, two stumps; those seats sit on it (poses made for a seat ~0.45 m high)
const array<string> kSeatFurniture = {"log", "rug", "hide", "stump", "stump", "", "bedroll", ""};
const array<string> kSeatPose = {
    "Data/Animations/dialogue_sitting_handstogether.anm",
    "Data/Animations/r_sit_cross_legged.anm",
    "Data/Animations/interestingsit.anm",
    "Data/Animations/dialogue_sitting_armsapart.anm",
    "Data/Animations/sitinterested.anm",
    "Data/Animations/trailersit.anm",
    "Data/Animations/dialogue_sitting_sad.anm",
    "Data/Animations/woundedsit2.anm"};
bool dressed = false;   // this camp has its props (a site preset, or an authored camp level)

// ---- an authored camp level: the props are the level's own (edit them in the editor); the
// camp's places are placeholders with the script parameter "Camp":
//   "fire" or "fire night"         the fire (night: the starry sky and moonlight)
//   "seat <0-7> <log|stump|ground>" where a rabbit sits (facing the fire; log/stump: on it)
//   "camera"                        the lobby's camera (it looks at the fire)
bool authored = false;
vec3 mk_fire;
array<vec3> mk_seat(8);
array<bool> mk_seat_has(8, false);
array<string> mk_seat_kind(8, "");
bool mk_cam_has = false;
vec3 mk_cam;
bool export_mode = false;   // test/tool (config oo_camp_export): the preset's props saved with the level, plus markers
bool egg_gone = false;
bool night = false;

bool fire_made = false;
vec3 fire_pos;
int fire_light = -1;
const vec3 kFireTint = vec3(2.8f, 1.3f, 0.42f);
int fire_sound = -1;
float spark_delay = 0.0f;
float flame_delay = 0.0f;
float smoke_delay = 0.0f;
float sweep_until = 6.0f;   // host: NPCs removed in the first seconds
float next_sweep = 0.5f;
float next_seats = 0.5f;    // host: seats handed out
float next_sit = 0.2f;      // ours: sat down (again: anything can stand a character up)
int seated_char = -1;
int seated_seat = -1;
float facing_deg = 0.0f;    // the camp's view: from the fire away from the camera (the host's spawn facing)

// ---- the board ---------------------------------------------------------------------

string shown;               // the lobby JSON the board was built from
bool ui_dirty = true;
string picker = "";         // "" closed; "sources": choosing; else a campaign id
int picker_page = 0;
string notice = "";
float notice_until = 0.0f;
IMText@ countdown_text;
bool launched = false;

FontSetup board_title_font("edosz", 70, HexColor("#E9E1D2"), true);
FontSetup board_head_font("edosz", 48, HexColor("#E3B45A"), true);
FontSetup board_name_font("edosz", 44, HexColor("#E9E1D2"), true);
FontSetup board_text_font("Lato-Regular", 32, HexColor("#CFC5B3"), true);
FontSetup board_dim_font("Lato-Regular", 28, HexColor("#B9AD98"), true);
FontSetup board_button_font("edosz", 50, HexColor("#E9E1D2"), true);
FontSetup board_count_font("edosz", 110, HexColor("#E3B45A"), true);

const vec4 kPanel = vec4(0.06f, 0.06f, 0.07f, 0.82f);
const vec4 kGood = vec4(0.45f, 0.9f, 0.45f, 1.0f);
const vec4 kWarn = vec4(1.0f, 0.55f, 0.45f, 1.0f);
const vec4 kGold = vec4(0.95f, 0.78f, 0.35f, 1.0f);

// ---- level script entry points ------------------------------------------------------

void Init(string level_name) {
    @imGUI = CreateIMGUI();
    BoardSpace(true);
    SetUpGui();
    BoardSpace(false);
    export_mode = ConfigHasKey("oo_camp_export") && GetConfigValueBool("oo_camp_export");
    ReadMarkers();
    vec3 unused_fire;
    float unused_facing;
    if(!authored && SitePreset(unused_fire, unused_facing, night)) {
        dressed = true;
    }
}

void ReadMarkers() {
    array<int> ids = GetObjectIDsType(_placeholder_object);
    for(uint i = 0; i < ids.length(); ++i) {
        Object@ obj = ReadObjectFromID(ids[i]);
        ScriptParams@ params = obj.GetScriptParams();
        if(!params.HasParam("Camp")) {
            continue;
        }
        array<string>@ words = params.GetString("Camp").split(" ");
        if(words.length() == 0) {
            continue;
        }
        if(words[0] == "fire") {
            authored = true;
            dressed = true;
            mk_fire = obj.GetTranslation();
            night = words.find("night") >= 0;
        } else if(words[0] == "seat" && words.length() > 1) {
            int k = atoi(words[1]);
            if(k >= 0 && k < kSeats) {
                mk_seat_has[k] = true;
                mk_seat[k] = obj.GetTranslation();
                mk_seat_kind[k] = words.length() > 2 ? words[2] : "ground";
            }
        } else if(words[0] == "camera") {
            mk_cam_has = true;
            mk_cam = obj.GetTranslation();
        } else if(words[0] == "light" && words.length() >= 5) {
            int light = CreateObject("Data/Objects/default_light.xml", true);
            ReadObjectFromID(light).SetTranslation(obj.GetTranslation());
            ReadObjectFromID(light).SetTint(vec3(atof(words[1]), atof(words[2]), atof(words[3])));
            ReadObjectFromID(light).SetScale(vec3(atof(words[4])));
        }
    }
    if(authored) {
        Log(info, "Camp: an authored camp (" + (mk_cam_has ? "camera, " : "") + "night " + night + ")");
    }
}

// ---- site presets: a designed camp in a level we know -------------------------------------------
// Scrubby Hills (night): among the ruins, the fallen stones and a tower behind the seats
bool SitePreset(vec3 &out fire, float &out facing, bool &out at_night) {
    string path = GetCurrLevelRelPath();
    if(path.findFirst("scrubby_hills.xml") >= 0) {
        fire = vec3(-124.0f, 6.4f, -120.0f);
        facing = 135.0f;
        at_night = true;
        return true;
    }
    return false;
}

bool night_applied = false;

// The night: the starry dome, moonlight, a darker sky and ambient (every machine)
void ApplyNight() {
    if(night_applied) {
        return;
    }
    night_applied = true;
    level.SendMessage("oo_sky Data/Textures/skies/esostars2.tga");
    SetSunPosition(normalize(vec3(0.68f, 0.22f, -0.72f)));
    SetSunColor(vec3(0.10f, 0.13f, 0.20f));
    SetSunAmbient(GetSunAmbient() * 0.55f);
    SetSkyTint(GetSkyTint() * 0.70f);
}

bool HasFocus() {
    return true;  // (the board is always up: the cursor is free, nobody walks)
}

// The camera is the camp's (the engine: no HUD; online, the camp is no cutscene)
bool DialogueCameraControl() {
    return true;
}

void ReceiveMessage(string msg) {
}

void SetWindowDimensions(int w, int h) {
    BoardSpace(true);
    imGUI.doScreenResize();
    BoardSpace(false);
    ui_dirty = true;
}

int camp_key = -1;
int camp_pad = -1;
bool keys_initialized = false;
void ReadyShortcut() {
    bool flip = false;
    array<KeyboardPress> keys = GetRawKeyboardInputs();
    if(keys.size() > 0) {
        KeyboardPress k = keys[keys.size()-1];
        flip = int(k.s_id) != camp_key && k.keycode == 114;
        camp_key = k.s_id;
    }
    if(IsControllerConnected()) {
        array<ControllerPress> pads = GetRawControllerInputs(0);
        if(pads.size() > 0) {
            ControllerPress p = pads[pads.size()-1];
            if(int(p.s_id) != camp_pad && p.input == Y && p.depth > 0.5f) flip = true;
            camp_pad = p.s_id;
        }
    }
    if(keys_initialized && flip && !GetMenuPaused() && picker == "" && Online_CampAction("typing",0,"") == "") {
        JSONValue snapshot = Lobby();
        Online_LobbyRequest("ready", OwnReady(snapshot) ? "0" : "1");
    }
    keys_initialized = true;
}

float board_space = 0.0f;
int board_kind = 0;  // the device its row of keys is for

void Update() {
    BoardSpace(true);
    if(board_space != screenMetrics.GUISpace.x) {
        board_space = screenMetrics.GUISpace.x;
        ui_dirty = true;
    }
    CampUpdate();
    BoardSpace(false);
}

string local_status;

void CampUpdate() {
    if(picker == "people") {
        string status = Online_CampAction("locals", 0, "status");
        if(status != local_status) {
            local_status = status;
            ui_dirty = true;
        }
    }
    ReadyShortcut();
    UpdateFire();
    if(picker == "presets" && confirm_op == "") preset_name.Update();
    if(picker == "access" || picker == "people") camp_field.Update();

    if(Online_LobbyIsHost()) {
        HostUpdate();
    }

    if(picker == "character") {  // (some models' colours are fixed: the panel says so)
        int me = Online_GetPlayerCharacter(Online_GetOwnPlayerID());
        bool dyeable = me < 0 || !ObjectExists(me) || ReadObjectFromID(me).GetNumPaletteColors() > 0;
        if(dyeable != character_picker.dyeable) {
            character_picker.dyeable = dyeable;
            ui_dirty = true;
        }
    }
    if(fire_made && the_time > next_sit) {
        next_sit = the_time + 1.0f;
        SitOwn();
    }
    UpdateCamera();

    string json = Online_LobbyJson();
    if(json != shown || ui_dirty || board_kind != PadShownKind()) {
        shown = json;
        ui_dirty = false;
        Online_CampAction("panel", picker != "" || Online_LobbyState() == "results" ? 1 : 0, "");
        BuildBoard();
    }
    UpdateCountdownText();

    if(GetMenuPaused()) return;  // (the pause menu is up: no click goes through it to the board)
    while(imGUI.getMessageQueueSize() > 0) {
        HandleMessage(imGUI.getNextMessage());
    }
    UpdateMenuGUI();
    if(picker != "" && GetInputPressed(0, "menu_back")) HandleMessage(IMMessage("pick_close"));
    if(Online_CampAction("typing", 0, "") == "") UpdateController();
}

void DrawGUI() {
    if(GetMenuPaused()) return;
    BoardSpace(true);
    imGUI.render();
    BoardSpace(false);
}

void Draw() {
}

// ---- the camp itself ---------------------------------------------------------------------

JSONValue Lobby() {
    JSON j;
    string text = Online_LobbyJson();
    if(text == "" || !j.parseString(text)) {
        return JSONValue();
    }
    return j.getRoot();
}

vec3 Ground(const vec3 &in at) {
    vec3 hit = col.GetRayCollision(at + vec3(0.0f, 3.0f, 0.0f), at - vec3(0.0f, 20.0f, 0.0f));
    return hit;
}

// The host's own spawn, 2.5 m ahead of where it faces: the fire. Told to everyone
// through the lobby ("site"), so every machine lays the same fire
void HostChooseFire() {
    int own = Online_GetPlayerCharacter(Online_GetOwnPlayerID());
    if(own < 0 || !MovementObjectExists(own)) {
        return;
    }
    Object@ obj = ReadObjectFromID(own);
    vec3 facing = obj.GetRotation() * vec3(0.0f, 0.0f, 1.0f);
    facing.y = 0.0f;
    facing = length(facing) > 0.01f ? normalize(facing) : vec3(0.0f, 0.0f, 1.0f);
    vec3 spot = Ground(ReadCharacterID(own).position + facing * 2.5f);
    Online_LobbySetSite("fire", spot.x + " " + spot.y + " " + spot.z);
    Online_LobbySetSite("facing", "" + (atan2(facing.z, facing.x) * 180.0f / 3.14159265f));
}

bool SiteFire(vec3 &out pos) {
    JSONValue lobby = Lobby();
    if(!lobby.isObject() || !lobby["site"].isObject() || !lobby["site"].isMember("fire")) {
        return false;
    }
    array<string>@ parts = lobby["site"]["fire"].asString().split(" ");
    if(parts.length() != 3) {
        return false;
    }
    pos = vec3(atof(parts[0]), atof(parts[1]), atof(parts[2]));
    facing_deg = atof(lobby["site"]["facing"].asString());
    return true;
}

// Each machine lays its own fire (script-made objects stay on the machine that made them)
void UpdateFire() {
    if(!fire_made) {
        vec3 pos;
        if(!SiteFire(pos)) {
            return;
        }
        fire_pos = pos;
        fire_made = true;
        if(!authored) {
            int pit = CreateObject("Data/Objects/Environment/camp/fire_pit.xml", !export_mode);
            ReadObjectFromID(pit).SetTranslation(fire_pos);
            int wood = CreateObject("Data/Objects/Environment/camp/fire_wood_hot.xml", !export_mode);
            ReadObjectFromID(wood).SetTranslation(fire_pos + vec3(0.0f, 0.05f, 0.0f));
            ExportLog(pit, "EnvObject", "Data/Objects/Environment/camp/fire_pit.xml", "");
            ExportLog(wood, "EnvObject", "Data/Objects/Environment/camp/fire_wood_hot.xml", "");
        }
        fire_light = CreateObject("Data/Objects/default_light.xml", true);
        Object@ light = ReadObjectFromID(fire_light);
        light.SetTranslation(fire_pos + vec3(0.0f, 0.8f, 0.0f));
        light.SetTint(kFireTint);
        light.SetScale(vec3(dressed ? 13.0f : 9.0f));
        if(night) {
            ApplyNight();
        }
        if(dressed && !authored) {
            Dress();
        }
        return;
    }

    if(fire_sound == -1 && !level.WaitingForInput()) {
        fire_sound = PlaySoundLoopAtLocation("Data/Sounds/fire/campfire_loop.wav", fire_pos, 0.6f);
    }
    if(fire_light != -1 && ObjectExists(fire_light)) {  // (a flicker)
        float f = 1.0f + 0.12f * sin(the_time * 13.0f) + 0.08f * sin(the_time * 7.3f + 1.0f);
        ReadObjectFromID(fire_light).SetTint(kFireTint * f);
    }
    spark_delay -= time_step;
    if(spark_delay <= 0.0f) {
        spark_delay = RangedRandomFloat(0.05f, 0.35f);
        MakeParticle("Data/Particles/firespark.xml", fire_pos + vec3(RangedRandomFloat(-0.25f, 0.25f), 0.3f, RangedRandomFloat(-0.25f, 0.25f)),
            vec3(RangedRandomFloat(-0.6f, 0.6f), RangedRandomFloat(2.0f, 4.0f), RangedRandomFloat(-0.6f, 0.6f)), vec3(1.0f));
    }
    smoke_delay -= time_step;
    if(smoke_delay <= 0.0f) {
        smoke_delay = RangedRandomFloat(1.0f, 1.8f);
        MakeParticle("Data/Particles/fire_smoke.xml", fire_pos + vec3(0.0f, 1.1f, 0.0f),
            vec3(RangedRandomFloat(-0.15f, 0.15f), RangedRandomFloat(0.9f, 1.4f), RangedRandomFloat(-0.15f, 0.15f)), vec3(0.6f));
    }
}

// ---- the camp's props (a dressed camp) ------------------------------------------------------------
// Placed in the fire's frame: f forward (from the camera over the fire toward the seats), r to the
// right (as the camera sees it), up from the ground there; yaw in degrees from f (the model's +x
// along it); every machine lays the same, its own (script-made objects stay on their machine)
vec3 cf;   // forward
vec3 cr;   // right

vec3 CampPoint(float r, float f) {
    return fire_pos + cr * r + cf * f;
}

float DirDeg(const vec3 &in d) {
    return atan2(d.z, d.x) * 180.0f / 3.14159265f;
}

int Prop(const string &in path, float r, float f, float up, float yaw_deg, const vec3 &in scale, float pitch_deg = 0.0f, bool ground = true) {
    vec3 at = CampPoint(r, f);
    if(ground) {
        at = Ground(at);
    }
    at.y += up;
    if(at.y - fire_pos.y > 2.0f || at.y - fire_pos.y < -2.0f) {
        Log(warning, "camp: " + path + " lands at " + at.x + " " + at.y + " " + at.z + " (the ground there is uneven or covered)");
    }
    int id = CreateObject(path, !export_mode);
    Object@ obj = ReadObjectFromID(id);
    obj.SetTranslation(at);
    float a = (DirDeg(cf) + yaw_deg) * 3.14159265f / 180.0f;
    quaternion q = quaternion(vec4(0.0f, 1.0f, 0.0f, -a));
    if(pitch_deg != 0.0f) {
        q = q * quaternion(vec4(0.0f, 0.0f, 1.0f, pitch_deg * 3.14159265f / 180.0f));
    }
    obj.SetRotation(q);
    obj.SetScale(scale);
    ExportLog(id, ExportTag(path), path, "");
    return id;
}

// A seat's place on the ground and its radial direction (yaw from f)
vec3 SeatGround(int seat, float &out radial_yaw) {
    // (the seat's place on the arc itself: a rabbit by a log or stump sits before it, SeatPos)
    int side = (seat % 2 == 1) ? 1 : -1;
    int step = (seat + 1) / 2;
    float angle = (facing_deg + side * step * kSeatArc / float(kSeats - 1)) * 3.14159265f / 180.0f;
    vec3 p = Ground(fire_pos + vec3(cos(angle), 0.0f, sin(angle)) * kSeatRadius);
    vec3 d = p - fire_pos;
    d.y = 0.0f;
    radial_yaw = DirDeg(d) - DirDeg(cf);
    return p;
}

void SeatProp(const string &in path, int seat, float out_m, float up, float yaw_rel, const vec3 &in scale) {
    float radial;
    vec3 p = SeatGround(seat, radial);
    vec3 d = normalize(vec3(p.x - fire_pos.x, 0.0f, p.z - fire_pos.z));
    vec3 at = Ground(p + d * out_m);
    at.y += up;
    int id = CreateObject(path, !export_mode);
    Object@ obj = ReadObjectFromID(id);
    obj.SetTranslation(at);
    float a = (DirDeg(cf) + radial + yaw_rel) * 3.14159265f / 180.0f;
    obj.SetRotation(quaternion(vec4(0.0f, 1.0f, 0.0f, -a)));
    obj.SetScale(scale);
    ExportLog(id, ExportTag(path), path, "");
}

void Light(float r, float f, float up, const vec3 &in tint, float size) {
    int id = CreateObject("Data/Objects/default_light.xml", !export_mode);
    Object@ light = ReadObjectFromID(id);
    light.SetTranslation(Ground(CampPoint(r, f)) + vec3(0.0f, up, 0.0f));
    light.SetTint(tint);
    light.SetScale(vec3(size));
}

void Dress() {
    float a = facing_deg * 3.14159265f / 180.0f;
    cf = vec3(cos(a), 0.0f, sin(a));
    cr = vec3(-cf.z, 0.0f, cf.x);
    const string C = "Data/Objects/Environment/camp/";
    const string T = "Data/Objects/Plants/Trees/temperate/";

    // The fire: ash under it, the tripod over it with a pot, meat on sticks, a roast on a stone
    // The game's own campfire flames (the fire hotspot of the story levels' camps; its box is
    // the size of the logs: nobody sits in it, and nobody walks here)
    int flames = CreateObject("Data/Objects/Hotspots/fire_test.xml", !export_mode);
    // (its flames start at twice its height scale above it: down by that, into the logs)
    ReadObjectFromID(flames).SetTranslation(fire_pos + vec3(0.0f, -0.32f, 0.0f));
    ReadObjectFromID(flames).SetScale(vec3(0.28f, 0.2f, 0.26f));
    ExportLog(flames, "Hotspot", "Data/Objects/Hotspots/fire_test.xml", "");
    Prop(C + "cook_tripod.xml", 0.0f, 0.0f, 0.0f, 20.0f, vec3(1.25f));
    Prop("Data/Objects/Environment/LitterLoads/StoneBlock.xml", 0.95f, 0.55f, 0.0f, 25.0f, vec3(1.6f, 1.0f, 1.6f));
    Prop(C + "ribcage_meat.xml", 0.95f, 0.55f, 0.15f, 60.0f, vec3(0.9f));

    // Seats: the log bench behind the fire (along the arc there), two stumps, rugs, a hide, a bedroll
    for(int seat = 0; seat < kSeats; ++seat) {
        string what = kSeatFurniture[seat];
        if(what == "log") {
            SeatProp(T + "small_evergreen_log_mossy.xml", seat, 0.05f, -0.06f, 90.0f, vec3(0.2f, 0.33f, 0.33f));
        } else if(what == "stump") {
            SeatProp(T + "evergreen_stump_bleached.xml", seat, 0.08f, -0.1f, 0.0f, vec3(0.085f, 0.075f, 0.085f));
        } else if(what == "rug") {
            SeatProp("Data/Objects/Decals/rugs/thick_tan_rug.xml", seat, 0.0f, 0.0f, 90.0f, vec3(1.5f, 0.3f, 1.0f));
        } else if(what == "hide") {
            SeatProp("Data/Objects/Decals/rugs/bloody_furry_skin.xml", seat, 0.0f, 0.0f, 0.0f, vec3(1.3f, 0.3f, 1.0f));
        } else if(what == "bedroll") {
            SeatProp(C + "bed_roll.xml", seat, 0.5f, 0.0f, 90.0f, vec3(1.6f));
        }
    }

    // Sleeping places behind the seats
    Prop(C + "bed_roll.xml", -1.6f, 3.4f, 0.0f, 20.0f, vec3(1.6f));
    Prop(C + "bed_roll.xml", 1.4f, 3.6f, 0.0f, -15.0f, vec3(1.6f));
    Prop("Data/Objects/Decals/rugs/red_trim_rug.xml", 0.0f, 3.6f, 0.0f, 0.0f, vec3(2.4f, 0.3f, 1.4f));

    // Firewood on the left: two piles, spare logs, a stick, a skull
    Prop(C + "wood_pile.xml", -3.1f, 0.2f, 0.0f, 80.0f, vec3(1.8f));
    Prop(C + "wood_pile.xml", -3.4f, 0.9f, 0.0f, 60.0f, vec3(1.6f));
    Prop(T + "small_evergreen_log_bleached.xml", -3.6f, -0.6f, -0.05f, 75.0f, vec3(0.12f, 0.14f, 0.14f));
    Prop(C + "stick.xml", -2.7f, -0.9f, 0.0f, 10.0f, vec3(1.0f), 80.0f);
    Prop("Data/Objects/Environment/Bones/rat_skull.xml", -2.6f, 1.4f, 0.0f, -40.0f, vec3(1.4f));

    // Supplies on the right: baskets, pots, gourds, a sack, a barrel with rope
    Prop("Data/Objects/Environment/baskets/basket_tall.xml", 3.2f, 0.7f, 0.0f, 10.0f, vec3(1.0f));
    Prop("Data/Objects/Environment/baskets/basket_covered.xml", 3.7f, 1.3f, 0.0f, -20.0f, vec3(0.9f));
    Prop("Data/Objects/Environment/baskets/basket_bowl.xml", 2.8f, 1.5f, 0.0f, 40.0f, vec3(1.0f));
    Prop("Data/Objects/Environment/pots/large_pot.xml", 3.5f, 0.1f, 0.0f, 0.0f, vec3(0.9f));
    Prop("Data/Objects/Environment/LitterLoads/LargeGourd.xml", 3.0f, -0.2f, 0.0f, 0.0f, vec3(1.0f));
    Prop("Data/Objects/Environment/LitterLoads/SmallGourd.xml", 2.75f, 0.15f, 0.0f, 0.0f, vec3(1.0f));
    Prop("Data/Objects/Gear/RatJunk/RatJunkSack.xml", 3.9f, 0.5f, 0.0f, 30.0f, vec3(2.4f));
    Prop("Data/Objects/therium/barrel.xml", 4.1f, 2.3f, 0.29f, 0.0f, vec3(0.9f));
    Prop("Data/Objects/Environment/SmallProps/Rope/Rope_Ball_01.xml", 4.1f, 2.3f, 0.93f, 0.0f, vec3(2.2f));

    // A lamp on the left, its own small warm light; a banner behind the camp
    Prop("Data/Objects/therium/lantern.xml", -3.4f, 2.8f, 0.0f, 0.0f, vec3(1.0f));
    Light(-3.4f, 2.8f, 1.5f, vec3(1.6f, 0.9f, 0.4f), 5.0f);
    if(export_mode) {
        Marker("Data/Objects/placeholder/empty_placeholder.xml", Ground(CampPoint(-3.4f, 2.8f)) + vec3(0.0f, 1.5f, 0.0f), "light 1.6 0.9 0.4 5");
    }
    Prop("Data/Objects/Environment/cat_props/banner.xml", 2.6f, 5.2f, 0.0f, 90.0f, vec3(0.3f));

    if(export_mode) {
        Marker("Data/Objects/placeholder/empty_placeholder.xml", fire_pos, night ? "fire night" : "fire");
        for(int seat = 0; seat < kSeats; ++seat) {
            float rot;
            string kind = kSeatFurniture[seat] == "log" || kSeatFurniture[seat] == "stump" ? kSeatFurniture[seat] : "ground";
            Marker("Data/Objects/placeholder/empty_placeholder.xml", SeatPos(seat, rot), "seat " + seat + " " + kind);
        }
        Marker("Data/Objects/placeholder/camera_placeholder.xml", CameraSpot(0.0f), "camera");
        Log(info, "Camp: exported props and markers (saved with the level)");
    }
}

void Marker(const string &in path, const vec3 &in at, const string &in what) {
    int id = CreateObject(path, true);
    Object@ obj = ReadObjectFromID(id);
    obj.SetTranslation(at);
    obj.SetScale(vec3(0.3f));
    obj.GetScriptParams().AddString("Camp", what);
    ExportLog(id, "PlaceholderObject", path, what);
}

// Export (oo_camp_export): one line per object, the camp level's file is made from them
// (Tools: camp_export.py): CAMPOBJ <tag>|<type file>|t x y z|s x y z|q x y z w|<Camp param>
void ExportLog(int id, const string &in tag, const string &in path, const string &in camp) {
    if(!export_mode) {
        return;
    }
    Object@ obj = ReadObjectFromID(id);
    vec3 t = obj.GetTranslation();
    vec3 sc = obj.GetScale();
    vec4 q = obj.GetRotationVec4();
    Log(info, "CAMPOBJ " + tag + "|" + path + "|" + t.x + " " + t.y + " " + t.z + "|" + sc.x + " " + sc.y + " " + sc.z + "|" +
        q.x + " " + q.y + " " + q.z + " " + q.a + "|" + camp);
}

string ExportTag(const string &in path) {
    if(path.findFirst("/Decals/") >= 0) return "Decal";
    if(path.findFirst("/Hotspots/") >= 0) return "Hotspot";
    if(path.findFirst("/placeholder/") >= 0) return "PlaceholderObject";
    return "EnvObject";
}

// The players' characters, in join order
array<int> Players() {
    array<int> ids;
    array<PlayerState>@ states = GetPlayerStates();
    for(uint k = 0; k < states.length(); ++k) {
        int id = states[k].avatar_id;
        if(id >= 0 && MovementObjectExists(id) && ids.find(id) < 0) {
            ids.insertLast(id);
        }
    }
    return ids;
}

void HostUpdate() {
    vec3 unused;
    if(!SiteFire(unused) && the_time > 0.5f) {
        vec3 preset_fire;
        float preset_facing;
        bool preset_night;
        if(authored) {
            vec3 g = Ground(mk_fire);
            float facing = 0.0f;
            if(mk_cam_has) {
                vec3 d = g - mk_cam;
                facing = atan2(d.z, d.x) * 180.0f / 3.14159265f;
            }
            Online_LobbySetSite("fire", g.x + " " + g.y + " " + g.z);
            Online_LobbySetSite("facing", "" + facing);
        } else if(SitePreset(preset_fire, preset_facing, preset_night)) {
            vec3 g = Ground(preset_fire);
            Online_LobbySetSite("fire", g.x + " " + g.y + " " + g.z);
            Online_LobbySetSite("facing", "" + preset_facing);
        } else {
            HostChooseFire();
        }
    }
    if(fire_made && the_time > next_sit) {
        SeatDummies();
    }
    if(dressed && !egg_gone && the_time > 1.0f && GetCurrLevelRelPath().findFirst("scrubby_hills.xml") >= 0) {
        egg_gone = true;
        // (the level's decorative egg hangs in the camp's sky, 178 m up: by its place, ids vary)
        array<int> envs = GetObjectIDsType(_env_object);
        for(uint i = 0; i < envs.length(); ++i) {
            if(distance(ReadObjectFromID(envs[i]).GetTranslation(), vec3(-76.79f, 178.44f, -125.22f)) < 3.0f) {
                QueueDeleteObjectID(envs[i]);
            }
        }
    }

    // The level's own NPCs go: the camp is for the players
    if(the_time < sweep_until && the_time > next_sweep) {
        next_sweep = the_time + 1.0f;
        for(int i = GetNumCharacters() - 1; i >= 0; --i) {
            MovementObject@ char = ReadCharacter(i);
            if(!char.controlled) {
                QueueDeleteObjectID(char.GetID());
            }
        }
    }

    // Seats: each player keeps theirs (the lowest free one for a newcomer); everyone on one team
    if(the_time > next_seats) {
        next_seats = the_time + 0.5f;
        HostSeats();
    }

    // The countdown ran out: off we go (the host's load takes everyone)
    if(!launched && Online_LobbyState() == "countdown" && Online_LobbyCountdown() <= 0.0f) {
        Launch();
    }
}

// The seats, "player:seat,player:seat" in the lobby's site (the host's word)
dictionary SeatMap() {
    dictionary seats;
    JSONValue lobby = Lobby();
    if(!lobby.isObject() || !lobby["site"].isObject() || !lobby["site"].isMember("seats")) {
        return seats;
    }
    array<string>@ pairs = lobby["site"]["seats"].asString().split(",");
    for(uint i = 0; i < pairs.length(); ++i) {
        array<string>@ kv = pairs[i].split(":");
        if(kv.length() == 2) {
            seats.set(kv[0], atoi(kv[1]));
        }
    }
    return seats;
}

void HostSeats() {
    dictionary seats = SeatMap();
    array<int>@ players = Online_GetPlayerIDs();
    array<bool> taken(kSeats + 4, false);
    string text = "";
    // keep those who stay
    for(uint i = 0; i < players.length(); ++i) {
        int seat;
        if(seats.get("" + players[i], seat) && seat >= 0 && seat < kSeats + 4 && !taken[seat]) {
            taken[seat] = true;
            text += (text == "" ? "" : ",") + players[i] + ":" + seat;
        }
    }
    // newcomers: the lowest free seat (seat 0 is the middle of the arc)
    for(uint i = 0; i < players.length(); ++i) {
        int seat;
        if(seats.get("" + players[i], seat) && text.findFirst(players[i] + ":" + seat) >= 0) {
            continue;
        }
        for(int k = 0; k < kSeats + 4; ++k) {
            if(!taken[k]) {
                taken[k] = true;
                text += (text == "" ? "" : ",") + players[i] + ":" + k;
                break;
            }
        }
    }
    Online_LobbySetSite("seats", text);

    array<int> chars = Players();
    for(uint k = 0; k < chars.length(); ++k) {
        Object@ obj = ReadObjectFromID(chars[k]);
        ScriptParams@ params = obj.GetScriptParams();
        if(params.GetString("Teams") != "camp") {
            params.SetString("Teams", "camp");
            obj.UpdateScriptParams();
        }
    }
}

// Seat k: on an arc beyond the fire (seen from the camera), the middle first, then
// alternately right and left
vec3 SeatPos(int seat, float &out facing_deg_out) {
    if(seat >= kSeats) {
        // Four extra ground seats beyond the authored ring, without moving any marker.
        float angle = (facing_deg + (float(seat-kSeats)-1.5f)*32.0f)*0.0174532925f;
        vec3 dir(cos(angle), 0, sin(angle));
        facing_deg_out = atan2(dir.z, -dir.x)*57.29578f;
        return Ground(fire_pos + dir*3.5f);
    }
    if(authored && mk_seat_has[seat]) {
        vec3 at = Ground(mk_seat[seat]);
        vec3 to_fire = fire_pos - at;
        to_fire.y = 0.0f;
        to_fire = length(to_fire) > 0.01f ? normalize(to_fire) : vec3(1.0f, 0.0f, 0.0f);
        if(mk_seat_kind[seat] == "log" || mk_seat_kind[seat] == "stump") {
            at = Ground(at + to_fire * kInFrontOfSeat);
        }
        facing_deg_out = atan2(-to_fire.z, to_fire.x) * 180.0f / 3.14159265f;
        return at;
    }
    int side = (seat % 2 == 1) ? 1 : -1;
    int step = (seat + 1) / 2;
    float spread = kSeatArc / float(kSeats - 1);
    float angle = (facing_deg + side * step * spread) * 3.14159265f / 180.0f;
    vec3 dir(cos(angle), 0.0f, sin(angle));
    float radius = kSeatRadius;
    if(dressed && !authored && (kSeatFurniture[seat] == "log" || kSeatFurniture[seat] == "stump")) {
        radius -= kInFrontOfSeat;
    }
    vec3 pos = Ground(fire_pos + dir * radius);
    vec3 to_fire = dir * -1.0f;
    facing_deg_out = atan2(-to_fire.z, to_fire.x) * 180.0f / 3.14159265f;  // (aschar set_rotation: (1,0,0) turned about y)
    return pos;
}

// Everyone sits on the ground (user: no chair poses). By a log or a stump the rabbit sits in
// front of it, leaning back on it (SeatPos), the leaning pose first there
string SeatAnim(int seat) {
    if(seat >= kSeats) return kSitAnims[seat % kSitAnims.length()];
    string kind = authored ? mk_seat_kind[seat] : (dressed ? kSeatFurniture[seat] : "");
    if(kind == "log" || kind == "stump") {
        array<string> by_seat = {"Data/Animations/woundedsit2.anm", "Data/Animations/r_sit_cross_legged.anm",
                                 "Data/Animations/dialogue_sitting_sad.anm"};
        return by_seat[seat % by_seat.length()];
    }
    return kSitAnims[seat % kSitAnims.length()];
}

const float kInFrontOfSeat = 0.5f;  // (m toward the fire from a log or stump: on the ground before it)

array<int> seated_ids;
array<int> seated_at;

// A character sits on a seat: under dialogue control, on the seat, facing the fire.
// Online each machine does it for the characters it runs (its player; the host its NPCs)
void SitChar(int id, int seat) {
    MovementObject@ char = ReadCharacterID(id);
    float rot;
    vec3 pos = SeatPos(seat, rot);
    ScriptParams@ params = ReadObjectFromID(id).GetScriptParams();
    float scale = params.HasParam("Character Scale") ? params.GetFloat("Character Scale") : 1.0f;
    pos.y += kStandHeight * scale;  // (the pose's ground is the standing character's feet)
    int k = seated_ids.find(id);
    bool fresh = k < 0 || seated_at[k] != seat || !char.GetBoolVar("dialogue_control");
    if(fresh || distance(char.position, pos) > 0.3f) {
        char.ReceiveScriptMessage("set_dialogue_control true");
        char.ReceiveScriptMessage("set_dialogue_position " + pos.x + " " + pos.y + " " + pos.z);
        char.ReceiveScriptMessage("set_rotation " + rot);
        char.ReceiveScriptMessage("set_animation \"" + SeatAnim(seat) + "\"");
        if(k < 0) {
            seated_ids.insertLast(id);
            seated_at.insertLast(seat);
        } else {
            seated_at[k] = seat;
        }
    }
    if(char.GetIntVar("knocked_out") != _awake) {
        char.Execute("Recover();");
    }
}

void SitOwn() {
    // Run the pose only on the machine that simulates that character.
    // Remote poses arrive in the same stream as ordinary movement.
    int leader = OwnID();
    dictionary seats = SeatMap();
    JSONValue lobby = Lobby();
    JSONValue list = lobby["roster"];
    for(uint i = 0; i < list.size(); ++i) {
        int player = list[i]["id"].asInt();
        if(player != leader && (!lobby["local_players"].asBool() || list[i]["leader"].asInt() != leader)) continue;
        int seat = -1;
        if(!seats.get("" + player, seat) || seat < 0) continue;
        int id = Online_GetPlayerCharacter(player);
        if(id >= 0 && MovementObjectExists(id)) SitChar(id, seat);
    }
}

// Test (config oo_camp_dummies N): the host seats N stand-ins on the last free seats
// (screenshots of a full camp; they are NPCs: the host runs them)
void SeatDummies() {
    int want = ConfigHasKey("oo_camp_dummies") ? GetConfigValueInt("oo_camp_dummies") : 0;
    if(want <= 0 || the_time < sweep_until + 1.0f) {
        return;
    }
    array<int> npcs;
    for(int i = 0; i < GetNumCharacters(); ++i) {
        if(!ReadCharacter(i).controlled) {
            npcs.insertLast(ReadCharacter(i).GetID());
        }
    }
    vec3 at = fire_pos + vec3(0.0f, 1.0f, 0.0f);
    while(int(npcs.length()) < want) {
        int id = CreateObject("Data/Objects/IGF_Characters/IGF_TurnerActor.xml", false);
        ReadObjectFromID(id).SetTranslation(at);
        npcs.insertLast(id);
    }
    dictionary seats = SeatMap();
    array<bool> taken(kSeats, false);
    array<string>@ keys = seats.getKeys();
    for(uint i = 0; i < keys.length(); ++i) {
        int seat;
        seats.get(keys[i], seat);
        if(seat >= 0 && seat < kSeats) {
            taken[seat] = true;
        }
    }
    int next = kSeats - 1;
    for(uint i = 0; i < npcs.length(); ++i) {
        while(next >= 0 && taken[next]) {
            --next;
        }
        if(next < 0) {
            break;
        }
        if(MovementObjectExists(npcs[i])) {
            SitChar(npcs[i], next);
        }
        --next;
    }
}

// The camera: across the fire toward the seats, a little above, drifting slowly
vec3 CameraSpot(float drift_deg) {
    float angle = (facing_deg + 180.0f + drift_deg) * 3.14159265f / 180.0f;
    vec3 back(cos(angle), 0.0f, sin(angle));
    vec3 cam = fire_pos + back * 6.2f + vec3(0.0f, 2.1f, 0.0f);
    vec3 ground = Ground(cam);
    cam.y = max(cam.y, ground.y + 1.2f);
    return cam;
}

void UpdateCamera() {
    if(!fire_made) {
        return;
    }
    // The Character panel: the camera on your own rabbit, from the fire's side, so every
    // choice shows on it (the panel is on the right)
    int me = Online_GetPlayerCharacter(Online_GetOwnPlayerID());
    if(picker == "character" && me >= 0 && MovementObjectExists(me)) {
        vec3 feet = Ground(ReadCharacterID(me).position);
        vec3 to_fire = fire_pos - feet;
        to_fire.y = 0.0f;
        to_fire = length(to_fire) > 0.01f ? normalize(to_fire) : vec3(1.0f, 0.0f, 0.0f);
        vec3 side = normalize(cross(to_fire, vec3(0.0f, 1.0f, 0.0f)));
        float swing = 0.6f + sin(the_time * 0.25f) * 0.25f;
        LookCamera(feet, to_fire * cos(swing) + side * sin(swing), 2.2f, 1.0f, 0.55f);
        return;
    }
    vec3 cam;
    if(authored && mk_cam_has) {
        vec3 side = normalize(cross(fire_pos - mk_cam, vec3(0.0f, 1.0f, 0.0f)));
        cam = mk_cam + side * (sin(the_time * 0.07f) * 0.35f);  // (a slow sway)
    } else {
        cam = CameraSpot(sin(the_time * 0.07f) * 6.0f);
    }
    vec3 back = cam - fire_pos;
    back.y = 0.0f;
    back = length(back) > 0.01f ? normalize(back) : vec3(1.0f, 0.0f, 0.0f);
    vec3 target = fire_pos + vec3(0.0f, 0.75f, 0.0f) - back * 0.8f;
    camera.SetPos(cam);
    camera.LookAt(target);
    camera.SetDistance(0.0f);
    camera.SetFOV(52.0f);
    UpdateListener(cam, vec3(0.0f), camera.GetFacing(), camera.GetUpVector());
}

void Launch() {
    JSONValue lobby = Lobby();
    if(!lobby.isObject()) {
        return;
    }
    JSONValue card = lobby["card"];
    string level_path = card["level"].asString();
    if(level_path == "") {
        Online_LobbyCancel();
        return;
    }
    if(IsGenerated(card)) {
        // (the guests' machines make the same one from its recipe: Online::SendLevelFile)
        level_path = card["level"].asString() == kGenLand ? Online_GenerateLandscape() :
            Online_GenerateArena(max(2, max(card["bots"].asInt(), int(lobby["roster"].size()))), card["teams"].asInt(), card["ladder"].asBool());
        if(level_path == "") {
            Notice("The map could not be made");
            Online_LobbyCancel();
            return;
        }
    }
    if(card["variant_of"].asString() != "" && !FileExists(level_path)) {
        Online_LobbyCancel();
        Notice("This build is missing. Choose another build.");
        return;
    }
    launched = true;
    Online_LobbyLaunched();
    string campaign = card["campaign"].asString();
    string level_id = card["level_id"].asString();
    if(campaign != "") {
        SetCampaignID(campaign);
    }
    if(campaign != "" && level_id != "" && card["variant_of"].asString() == "") {
        LoadLevelID(level_id);
    } else {
        LoadLevel(level_path);
    }
}

// ---- the card ------------------------------------------------------------------------------

// The story campaigns co-op knows (multiplayer_menu.as CoopCampaign) and the arena
bool CoopCampaign(Campaign &in camp) {
    if(camp.GetID() == "com-wolfire-drika" || camp.GetID() == "com-wolfire-timbles-therium") {
        return true;
    }
    return camp.GetMainScript().findFirst("linear_campaign") >= 0 && camp.GetMenuScript().findFirst("arena") < 0;
}

array<Campaign>@ Sources() {
    array<Campaign> found;
    array<Campaign>@ all = GetCampaigns();
    for(uint i = 0; i < all.length(); ++i) {
        if(all[i].GetID() == "com-wolfire-arena") {
            found.insertAt(0, all[i]);
        } else if(CoopCampaign(all[i])) {
            found.insertLast(all[i]);
        }
    }
    return found;
}

string Thumb(const string &in path) {
    return path != "" && FileExists("Data/" + path) ? path : "";
}

// A map pick replaces the identity only. Leave missing rules to Lobby's defaults
// on a mode change. Built-in presets supply a fresh card of their own.
JSONValue MapCard(JSONValue current, string mode) {
    if(current["mode"].asString() == mode) {
        current["variant_of"] = JSONValue("");
        current["variant_name"] = JSONValue("");
        return current;
    }
    JSONValue card(JSONobjectValue);
    card["mode"] = JSONValue(mode);
    return card;
}

void SetCardFromLevel(Campaign &in camp, ModLevel &in lvl, JSONValue current) {
    JSONValue card = MapCard(current, camp.GetID() == "com-wolfire-arena" ? "arena" : "story");
    string thumb = Thumb(lvl.GetThumbnail());
    if(thumb == "") {
        thumb = Thumb(camp.GetThumbnail());
    }
    card["campaign"] = JSONValue(camp.GetID());
    card["level"] = JSONValue("Data/Levels/" + lvl.GetPath());
    card["level_id"] = JSONValue(lvl.GetID());
    card["title"] = JSONValue(camp.GetTitle() + ": " + lvl.GetTitle());
    card["thumb"] = JSONValue(thumb);
    CommitCard(card);
}

void CommitCard(JSONValue card) {
    JSON j;
    j.getRoot() = card;
    Online_LobbySetCard(j.writeString());
    ui_dirty = true;
}

TextBox preset_name;
array<string> build_files;
array<string> build_titles;
array<string> mod_files;
array<string> mod_titles;
const uint kSourcesShown = 5;

// (some mods name their levels from Data/Levels/ on, the game's campaigns from inside it)
string LevelFile(ModLevel &in lvl) {
    string path = lvl.GetPath();
    return path.findFirst("Data/Levels/") == 0 ? path : "Data/Levels/" + path;
}

// The levels of the mods that are on (a guest has the same mods), played as co-op: the
// single ones, and those of campaigns that the picker has no place for or can't run
void ModFiles() {
    mod_files.resize(0);
    mod_titles.resize(0);
    array<ModID>@ mods = GetActiveModSids();
    for(uint i = 0; i < mods.length(); ++i) {
        if(ModIsCore(mods[i])) {
            continue;
        }
        array<ModLevel>@ levels = ModGetSingleLevels(mods[i]);
        for(uint j = 0; j < levels.length(); ++j) {
            mod_files.insertLast(LevelFile(levels[j]));
            mod_titles.insertLast(levels[j].GetTitle());
        }
        array<Campaign>@ camps = ModGetCampaigns(mods[i]);
        array<Campaign>@ sources = Sources();
        for(uint k = 0; k < camps.length(); ++k) {
            bool shown = false;
            for(uint s = 0; s < sources.length() && s < kSourcesShown; ++s) {
                if(sources[s].GetID() == camps[k].GetID()) shown = true;
            }
            array<ModLevel>@ stages = camps[k].GetLevels();
            for(uint j = 0; j < stages.length() && !shown; ++j) {
                mod_files.insertLast(LevelFile(stages[j]));
                mod_titles.insertLast(stages[j].GetTitle());
            }
        }
    }
}

void ModCard(int index, JSONValue current) {
    if(mod_files.length() == 0) ModFiles();
    if(index < 0 || index >= int(mod_files.length())) return;
    JSONValue card = MapCard(current, "story");
    card["campaign"] = JSONValue("");
    card["level_id"] = JSONValue("");
    card["level"] = JSONValue(mod_files[index]);
    card["title"] = JSONValue("Mod: " + mod_titles[index]);
    card["thumb"] = JSONValue("Textures/ui/menus/main/custom_level_thumbnail.jpg");
    CommitCard(card);
}

// "Data/Levels/autosave/red_hills_autosave.xml" -> "red_hills_autosave"
string LevelFileTitle(const string &in path) {
    int slash = path.findLast("/");
    string name = slash >= 0 ? path.substr(slash + 1) : path;
    int dot = name.findLast(".");
    return dot > 0 ? name.substr(0, dot) : name;
}

// What can be built: as the old Build a level menu had it. An empty level, the camp
// itself, your own levels and the autosaves, the mods' levels, the campaigns' levels
void BuildFiles() {
    build_files = {"Data/Levels/nothing.xml", "Data/Levels/OvergrowthOnline/camp_lake.xml"};
    build_titles = {"Empty level", "The camp"};
    array<string>@ saved = Online_SavedLevels();
    for(uint i = 0; i < saved.length(); ++i) {
        build_files.insertLast(saved[i]);
        build_titles.insertLast(LevelFileTitle(saved[i]) + (saved[i].findFirst("/autosave/") >= 0 ? " (autosave)" : " (yours)"));
    }
    array<ModID>@ mods = GetActiveModSids();
    for(uint i = 0; i < mods.length(); ++i) {
        array<ModLevel>@ levels = ModGetSingleLevels(mods[i]);
        for(uint j = 0; j < levels.length(); ++j) {
            build_files.insertLast(LevelFile(levels[j]));
            build_titles.insertLast(levels[j].GetTitle());
        }
    }
    array<Campaign>@ all = GetCampaigns();
    for(uint i = 0; i < all.length(); ++i) {
        array<ModLevel>@ levels = all[i].GetLevels();
        for(uint j = 0; j < levels.length(); ++j) {
            build_files.insertLast(LevelFile(levels[j]));
            build_titles.insertLast(levels[j].GetTitle());
        }
    }
}

// The generated arena: this path stands for "a new map for this match" (Launch has it made;
// online_arena.as for the next match); there is no such file
const string kGenArena = "Data/Levels/_gen/new.xml";
const string kGenLand = "Data/Levels/_gen/land.xml";  // the same, a landscape: nothing in it yet but the walk

bool IsGenerated(JSONValue card) {
    return card["level"].asString().findFirst("Data/Levels/_gen/") == 0;
}

void GenCard(JSONValue current, bool land) {
    JSONValue card = MapCard(current, land ? "story" : "arena");
    card["campaign"] = JSONValue("");
    card["level_id"] = JSONValue("");
    card["level"] = JSONValue(land ? kGenLand : kGenArena);
    card["title"] = JSONValue(land ? "Explore: Generated landscape" : "Arena: Generated");
    card["thumb"] = JSONValue("Textures/ui/menus/main/custom_level_thumbnail.jpg");
    CommitCard(card);
}

void BuildCard(int index, JSONValue current) {
    if(build_files.length() == 0) BuildFiles();
    if(index < 0 || index >= int(build_files.length())) return;
    JSONValue card = MapCard(current, "build");
    card["campaign"] = JSONValue("");
    card["level_id"] = JSONValue("");
    card["level"] = JSONValue(build_files[index]);
    card["title"] = JSONValue("Build: " + build_titles[index]);
    card["thumb"] = JSONValue("Textures/ui/menus/main/custom_level_thumbnail.jpg");
    CommitCard(card);
}

void CampBuiltin(int index) {
    JSONValue preset(JSONobjectValue);
    if(index == 2) { BuildCard(0, preset); return; }
    string campaign = index == 0 ? "com-wolfire-lugaru-campaign" : "com-wolfire-arena";
    Campaign source = GetCampaign(campaign);
    array<ModLevel>@ levels = source.GetLevels();
    if(levels.length() == 0) return;
    int n = 0;
    string last = GetLastLevelPlayed(campaign);
    for(uint k = 0; k < levels.length(); ++k) if(last != "" && levels[k].GetID() == last) n = k;
    preset["mode"] = JSONValue(index == 1 ? "arena" : "story");
    preset["bots"] = JSONValue(index == 1 ? 6 : 0);
    preset["random"] = JSONValue(index == 1);
    SetCardFromLevel(source, levels[n], preset);
}

bool RuleEnabled(JSONValue card, string key) {
    if(!Online_LobbyIsHost()) return false;
    if(key == "skill") return card["bots"].asInt() > 0;
    if(key == "locked" || key == "shuffle" || key == "look") return card["teams"].asInt() > 1;
    return true;
}

void CycleRule(JSONValue card, string key) {
    if(!RuleEnabled(card, key)) return;
    int n = card[key].isInt() ? card[key].asInt() : 0;
    if(key == "teams") {
        bool ladder = n == 0 && !card["ladder"].asBool();
        card["ladder"] = JSONValue(ladder);
        n = ladder || n == 4 ? 0 : n == 0 ? 2 : n+1;
    }
    else if(key == "auto" || key == "bots") n = n == 0 ? 2 : n == 8 ? 0 : n+1;
    else if(key == "limit") n = n == 3 ? 5 : n == 5 ? 10 : 3;
    else if(key == "skill" || key == "difficulty") n = (n+1)%4;
    else if(key == "shields") n = (n+1)%6;
    else if(key == "hero") card[key] = JSONValue(card[key].asString() == "game" ? "own" : "game");
    else if(card[key].isString()) {
        array<string> values = {"player","spectator","closed"};
        if(key == "match") values = {"points","rounds","minutes"};
        if(key == "look") values = {"both","clothes","off"};
        card[key] = JSONValue(values[(values.find(card[key].asString())+1)%values.length()]);
    } else card[key] = JSONValue(!card[key].asBool());
    if(card[key].isInt()) card[key] = JSONValue(n);
    CommitCard(card);
}

string RuleValue(JSONValue card, string key) {
    string text = card[key].asString();
    if(key == "limit") {
        string match = card["match"].asString();
        if(match == "rounds") return text + " rounds";
        if(match == "minutes") return text + " min";
        return "First to " + text;
    }
    if(key == "weapons") return WeaponRuleName(text);
    if(key == "continue" && card["mode"].asString() == "arena")
        return card[key].asBool() ? "Next match" : "Back to camp";
    if(card[key].isBool()) return card[key].asBool() ? "On" : "Off";
    if(key == "auto" && text == "0") return "Off";
    if(key == "bots") return text == "0" ? "Off" : text + " fighters";
    if(key == "teams") return card["ladder"].asBool() ? "Duel ladder" : text == "0" ? "Free for all" : text + " sides";
    if(key == "look") return text == "both" ? "Clothes and glow" : text == "clothes" ? "Clothes" : "Off";
    if(key == "hero") return text == "game" ? "Game default" : "Your character";
    if(key == "difficulty" || key == "skill") {
        array<string> names = {"Casual", "Hardcore", "Expert", "Insane"};
        return names[card[key].asInt()];
    }
    return text;
}

float rule_step = 100.0f;  // (the arena has eight rows, above the sides' preview)

vec2 RulePosition(vec2 at, int i) {
    return at + vec2(55 + (i%2)*780, 104 + (i/2)*rule_step);
}

void RuleButton(JSONValue card, string key, string label, vec2 at, int i) {
    Button(label + "   " + RuleValue(card, key), "rule " + key, RulePosition(at, i), 700, RuleEnabled(card, key));
}

string FighterCount(int players, int bots) {
    return players + (players == 1 ? " player + " : " players + ") + bots + (bots == 1 ? " bot" : " bots");
}

FontSetup SideFont(int side) {
    return FontSetup("Lato-Regular", 28, side > 0 && side < int(side_ink.length()) ? side_ink[side] : HexColor("#B9AD98"), true);
}

array<string> SidePreview(JSONValue card, JSONValue roster) {
    int sides = card["teams"].asInt();
    array<int> players(sides+1, 0), bots(sides+1, 0);
    int total = 0;
    for(uint i = 0; i < roster.size(); ++i) {
        if(roster[i]["spectator"].asBool()) continue;
        ++total;
        int side = roster[i]["team"].asInt();
        if(side >= 1 && side <= sides) ++players[side];
    }
    int fill = max(0, card["bots"].asInt() - total);
    array<string> preview;
    if(sides < 2) {
        preview.insertLast(FighterCount(total, fill));
        return preview;
    }
    // Mirror ArenaSides: fill the smallest side first, breaking ties by side number.
    for(int b = 0; b < fill; ++b) {
        int least = 1;
        for(int s = 2; s <= sides; ++s)
            if(players[s] + bots[s] < players[least] + bots[least]) least = s;
        ++bots[least];
    }
    for(int s = 1; s <= sides; ++s)
        preview.insertLast(FighterCount(players[s], bots[s]));
    return preview;
}

void RulesPanel(float W, JSONValue lobby) {
    JSONValue card = lobby["card"];
    vec2 at(W*0.5f - 800, 205);
    Panel(at, vec2(1600, 990), kPanel);
    Text("Expedition rules", board_head_font, at + vec2(60, 32));
    rule_step = card["mode"].asString() == "arena" ? 92.0f : 100.0f;
    RuleButton(card, "late", "Late join", at, 0);
    RuleButton(card, "auto", "Auto start", at, 1);
    string mode = card["mode"].asString();
    if(mode == "arena") {
        RuleButton(card, "teams", "Sides", at, 2);
        RuleButton(card, "locked", "Lock sides", at, 3);
        RuleButton(card, "match", "Match", at, 4);
        RuleButton(card, "limit", "Limit", at, 5);
        RuleButton(card, "bots", "Fill to", at, 6);
        RuleButton(card, "skill", "Bot skill", at, 7);
        RuleButton(card, "weapons", "Weapons", at, 8);
        RuleButton(card, "shields", "Shields", at, 9);
        RuleButton(card, "random", "Randomizer", at, 10);
        Button("Shuffle sides", "shuffle", RulePosition(at, 11), 700, RuleEnabled(card, "shuffle"));
        RuleButton(card, "continue", "After match:", at, 12);
        RuleButton(card, "hero", "Hero", at, 13);
        RuleButton(card, "look", "Team look", at, 14);
        array<string> preview = SidePreview(card, lobby["roster"]);
        FontSetup heading("edosz", 36, kGold, true);
        FontSetup count("Lato-Regular", 26, board_text_font.color, true);
        for(uint i = 0; i < preview.length(); ++i) {
            vec2 block = at + vec2(65 + i*1480/preview.length(), 846);
            if(preview.length() > 1) heading.color = side_ink[i+1];
            Text(preview.length() == 1 ? "At start" : "Side " + (i+1) + ": " + kSideNames[i+1], heading, block);
            Text(preview[i], count, block + vec2(0, 39));
        }
        if(card["random"].asBool() && card["weapons"].asString() == "map")
            Text("Randomizer replaces starting weapons.", board_dim_font, at + vec2(65, 936));
    } else if(mode == "story") {
        RuleButton(card, "difficulty", "Difficulty", at, 2);
        RuleButton(card, "hero", "Hero", at, 3);
        Text("Drag to revive   /   Checkpoint revive   /   Regroup after a fall", board_text_font, at + vec2(70, 400));
        RuleButton(card, "continue", "Continue", at, 12);
    } else {
        RuleButton(card, "chosen", "Chosen builders", at, 2);
        RuleButton(card, "frozen", "Freeze time", at, 3);
    }
    Button("Close", "pick_close", at + vec2(1030, 880), 470);
}

// The arena's weapons: a rule, or one weapon of the game for everybody, a column to each kind
void WeaponsPanel(float W, JSONValue card) {
    vec2 at(W*0.5f - 1000, 170);
    Panel(at, vec2(2000, 1130), kPanel);
    Text("Weapons", board_head_font, at + vec2(60, 32));
    Button("Back", "rules", at + vec2(1590, 20), 350);
    string gear = card["weapons"].asString();
    int picked = ArenaWeaponIndex(gear);
    for(uint i = 0; i < kWeaponRules.length(); ++i)
        Button(kWeaponRules[i][1], "weapon " + kWeaponRules[i][0], at + vec2(50 + i*382, 118), 365, true, picked < 0 && gear == kWeaponRules[i][0]);
    array<int> rows(kWeaponKinds.length(), 0);
    for(uint i = 0; i < kWeaponKinds.length(); ++i) Text(kWeaponKinds[i], board_text_font, at + vec2(70 + i*382, 240));
    for(uint i = 0; i < kArenaWeapons.length(); ++i) {
        int kind = atoi(kArenaWeapons[i][3]);
        Button(kArenaWeapons[i][1], "weapon one:" + kArenaWeapons[i][0], at + vec2(50 + kind*382, 288 + rows[kind]*90), 365, true, int(i) == picked);
        ++rows[kind];
    }
}

void ChoiceList(float W) {
    vec2 at(W*0.5f - 800, 205);
    Panel(at, vec2(1600, 970), kPanel);
    array<string> names = picker == "mod_levels" ? mod_titles : build_titles;
    Text(picker == "mod_levels" ? "Mods' levels" : "Build a level", board_head_font, at + vec2(60,35));
    int pages = max(1, (int(names.size())+11)/12);
    picker_page = max(0, min(picker_page, pages - 1));
    for(int i = 0; i < 12; ++i) {
        int k = picker_page*12 + i;
        if(k >= int(names.size())) break;
        Button(CampShort(names[k], 23), (picker == "mod_levels" ? "mod_level " : "build_file ") + k, at + vec2(55 + (i%2)*775, 150 + (i/2)*110), 700);
    }
    Button("Prev", "pick_page -1", at + vec2(55, 835), 150, picker_page > 0);
    Text((picker_page+1) + " / " + pages, board_text_font, at + vec2(240, 850));
    Button("Next", "pick_page 1", at + vec2(420, 835), 150, picker_page+1 < pages);
    Button("Close", "pick_close", at + vec2(1050, 835), 420);
}

// ---- the board -------------------------------------------------------------------------------

void SetUpGui() {
    imGUI.clear();
    imGUI.setHeaderHeight(0);
    imGUI.setFooterHeight(0);
    imGUI.setup();
    IMContainer container(screenMetrics.GUISpace.x, screenMetrics.GUISpace.y);
    @root = container;
    imGUI.getMain().setElement(container);
    @countdown_text = null;
    controller_items.resize(0);
}

int OwnID() {
    return Online_GetOwnPlayerID();
}

bool OwnReady(JSONValue &in lobby) {
    for(uint i = 0; i < lobby["roster"].size(); ++i) {
        if(lobby["roster"][i]["id"].asInt() == OwnID()) {
            return lobby["roster"][i]["ready"].asBool();
        }
    }
    return false;
}

string CampShort(const string &in s, int limit) {
    int count = 0;
    for(uint i = 0; i < s.length(); ++i) {
        if((s[i] & 192) != 128 && ++count > limit) return s.substr(0, i) + "..";
    }
    return s;
}

TextBox camp_field;

void CampField(vec2 at, bool secret) {
    IMDivider field(DOHorizontal);
    camp_field.text_font = board_text_font;
    camp_field.masked = secret;
    camp_field.max_length = 18;
    camp_field.default_text = secret ? "New password" : "Kick reason";
    AddTextInput(field, camp_field, "focus_field");
    root.addFloatingElement(field, "camp_field", at, 6);
}

int LocalPartySize(JSONValue &in lobby) {
    if(!lobby["local_players"].asBool()) return 1;
    int seats = 0;
    JSONValue list = lobby["roster"];
    for(uint i = 0; i < list.size(); ++i)
        if(list[i]["leader"].asInt() == OwnID()) ++seats;
    return seats;
}

void PeoplePanel(float W, JSONValue lobby) {
    vec2 at(W*0.5f - 840, 195);
    Panel(at, vec2(1680, 1020), kPanel);
    bool host = Online_LobbyIsHost();
    JSONValue list = lobby["roster"];
    bool waiting = picker == "queue";
    if(waiting) {
        JSON requests;
        requests.parseString(Online_CampAction("queue", 0, ""));
        list = requests.getRoot();
    }
    Text(waiting ? "Waiting for entry" : "Camp members", board_head_font, at + vec2(55, 45));
    if(!waiting && host) CampField(at + vec2(650, 36), false);
    bool local_players = !waiting && lobby["local_players"].asBool();
    bool watching = false;
    int pages = max(1, (int(list.size())+6)/7);
    picker_page = min(max(0,picker_page),pages-1);
    for(int i = 0; i < 7; ++i) {
        int k = i + picker_page*7;
        if(k >= int(list.size())) break;
        JSONValue m = list[k];
        int id = m["id"].asInt();
        vec2 row = at + vec2(55, 135 + i*104);
        Text(CampShort(m["name"].asString(), 15), board_text_font, row + vec2(0, 23));
        if(!waiting && id == OwnID()) watching = m["spectator"].asBool();
        if(waiting) {
            Text(m["ping"].asInt() + " ms   Mods OK", board_dim_font, row + vec2(465, 25));
            Button("Let in", "accept " + id, row + vec2(895, 0), 300);
            Button("Decline", "decline " + id, row + vec2(1225, 0), 330);
        } else if(local_players && id != m["leader"].asInt()) {
            bool mine = m["leader"].asInt() == OwnID();
            string label = mine ? "Your party" : "Local player";
            if(m["team"].asInt() > 0) label += "   /   Team " + m["team"].asInt();
            Text(label, board_dim_font, row + vec2(540, 26));
            JSONValue card = lobby["card"];
            if(mine && card["mode"].asString() == "arena" && card["teams"].asInt() > 1)
                Button("Switch side", "local_team " + id, row + vec2(1200, 0), 360, !card["locked"].asBool());
        } else if(id != OwnID()) {
            Button(Online_CampAction("muted", id, "") == "" ? "Mute" : "Unmute", "mute " + id, row + vec2(520, 0), 235);
            if(host) {
                Button("Kick", "kick " + id, row + vec2(785, 0), 205);
                Button("Ban", "ban " + id, row + vec2(1020, 0), 185);
                // (host transfer: only from the gathering, when nobody is on the way out)
                Button("Make host", "make_host " + id, row + vec2(1235, 0), 340, lobby["state"].asString() == "camp");
            }
        } else Text("You", board_dim_font, row + vec2(540, 26));
    }
    if(pages > 1) {
        Button("Prev", "pick_page -1", at + vec2(60, 890), 210, picker_page > 0);
        Button("Next", "pick_page 1", at + vec2(300, 890), 210, picker_page+1 < pages);
    }
    if(local_players && !watching) {
        int seats = LocalPartySize(lobby);
        bool pairing = local_status.findFirst("Press") == 0;
        bool free = int(list.size()) - lobby["spectators"].asInt() < lobby["limit"].asInt();
        bool busy = local_status == "Waiting for the host";
        if(local_status != "") Text(local_status, board_dim_font, at + vec2(550, 836));
        Button(pairing ? "Cancel" : "Add pad", pairing ? "local_cancel" : "local_add", at + vec2(550, 890), 280, pairing || (free && !busy && seats < 4));
        Button("Remove pad", "local_remove", at + vec2(860, 890), 310, seats > 1 && !busy && !pairing);
    }
    Button("Close", "pick_close", at + vec2(1200, 890), 395);
}

void AccessPanel(float W, JSONValue lobby) {
    vec2 at(W*0.5f - 800, 215);
    Panel(at, vec2(1600, 920), kPanel);
    Text("Camp access", board_head_font, at + vec2(60, 40));
    Button("Access   " + lobby["visibility"].asString(), "visibility", at + vec2(60, 140), 675);
    Button("Ask to join   " + (lobby["ask"].asBool() ? "On" : "Off"), "ask", at + vec2(830, 140), 690);
    Button("Players   " + lobby["limit"].asInt(), "limit", at + vec2(60, 260), 675);
    Button("Spectators   " + lobby["spectator_limit"].asInt(), "spectators", at + vec2(830, 260), 690);
    Text(lobby["password"].asBool() ? "Password required" : "No password", board_text_font, at + vec2(70, 415));
    CampField(at + vec2(60, 495), true);
    Button("Set password", "password", at + vec2(605, 490), 440);
    Button("Clear", "clear_password", at + vec2(1100, 490), 410, lobby["password"].asBool());
    Text("Invite only allows Steam invitations and direct IP.", board_dim_font, at + vec2(70, 650));
    Button("Close", "pick_close", at + vec2(1040, 760), 470);
}

int result_page = 0;

void ResultsBoard(JSONValue &in result, float W) {
    vec2 at(W * 0.5f - 800, 210);
    Panel(at, vec2(1600, 930), kPanel);
    JSONValue rows = result["rows"];
    string mode = result["card"]["mode"].asString();
    Text("Results", board_head_font, at + vec2(55, 34));
    Text(CampShort(result["card"]["title"].asString(), 32), board_text_font, at + vec2(400, 44));
    int seconds = result["seconds"].asInt();
    string detail = (seconds / 60) + " min " + (seconds % 60) + " sec";
    array<string> fields = {"points", "kos", "kills", "deaths"};
    array<string> labels = {"Points", "KOs", "Kills", "Deaths"};
    if(mode == "story") {
        detail += "    Chapters cleared  " + result["chapters"].asInt();
        fields = {"kos", "kills", "revives", "downs"};
        labels = {"KOs", "Kills", "Revives", "Downs"};
    } else if(mode == "build") {
        detail += "    Saved  " + (result.isMember("file") ? CampShort(result["file"].asString(), 30) : "No save");
        fields = {"edits"};
        labels = {"Edits"};
    }
    // The arena: its own result, places (shared on equal points), sides, and the tally of
    // Continue's matches; no MVP
    JSONValue arena = result["arena"];
    bool fight = mode == "arena" && arena.isObject();
    bool duel = fight && result["card"]["ladder"].asBool();
    if(fight) {
        string outcome = arena["outcome"].asString();
        if(duel && outcome == "win") detail += "    Winner  " + arena["winner"].asString();
        else detail += "    " + (outcome == "aborted" ? "Not finished" : CampShort(arena["text"].asString(), 34));
        string extra = "";
        JSONValue sides = arena["sides"];
        for(uint k = 0; k < sides.size(); ++k) extra += (k > 0 ? "    " : "") + "Team " + (k + 1) + "  " + sides[k].asInt();
        int matches = result["matches"].asInt();
        if(matches > 1) {
            JSONValue series = result["series"];
            array<string> names = series.getMemberNames();
            string wins = "";
            for(uint k = 0; k < names.length(); ++k) wins += (k > 0 ? ", " : "") + CampShort(names[k], 14) + " " + series[names[k]].asInt();
            extra += (extra == "" ? "" : "    ") + matches + " matches" + (wins == "" ? "" : ",  wins:  " + wins);
        }
        if(extra != "") Text(CampShort(extra, 70), board_dim_font, at + vec2(55, 152));
    }
    Text(detail, board_text_font, at + vec2(55, 111));
    for(uint j = 0; j < fields.length(); ++j)
        Text(labels[j], board_text_font, at + vec2(720 + 205*j, 190));
    // A full ladder can still admit late players. Its bots retain their
    // scores and leavers keep rows too, so eight places may not suffice.
    int pages = duel ? (int(rows.size()) + 7) / 8 : 1;
    result_page = pages > 1 ? result_page % pages : 0;
    uint first = result_page * 8;
    for(uint i = first; i < rows.size() && i < first+8; ++i) {
        vec2 row = at + vec2(0, 248 + 65*(i-first));
        JSONValue entry = rows[i];
        string place = "" + (i+1);
        string name = CampShort(entry["name"].asString(), duel && !entry["left"].asBool() ? 24 : 16);
        if(fight) {
            place = entry["left"].asBool() ? "-" : "" + entry["place"].asInt();
            if(entry["bot"].asBool()) name += " (bot)";
            if(entry["left"].asBool()) name += " (left)";
            if(entry["side"].asInt() > 0) Text("Team " + entry["side"].asInt(), SideFont(entry["side"].asInt()), row + vec2(545, 5));
        }
        Text(place, board_dim_font, row + vec2(55, 5));
        Text(name, board_text_font, row + vec2(135, 0));
        for(uint j = 0; j < fields.length(); ++j)
            Text(fight && entry["left"].asBool() && fields[j] == "points" ? "-" : "" + entry[fields[j]].asInt(),
                 board_name_font, row + vec2(735 + 205*j, -9));
    }
    if(Online_LobbyIsHost()) {
        Button("Back to camp", "gather", at + vec2(55, 795), 455);
        Button("Play again", "again", at + vec2(555, 795), 455);
        if(result["next"].isObject()) Button("Next chapter", "next", at + vec2(1055, 795), 455);
    } else Text("Waiting for the host", board_dim_font, at + vec2(55, 820));
    if(pages > 1)
        Button("Places   " + (result_page+1) + " / " + pages + "   >", "more_places", at + vec2(1055, 795), 455);
}

void BuildBoard() {
    SetUpGui();
    if(ConfigHasKey("oo_camp_board_hidden") && GetConfigValueBool("oo_camp_board_hidden")) {
        return;  // (test: the scene alone)
    }
    JSONValue lobby = Lobby();
    if(!lobby.isObject()) {
        return;
    }
    float W = screenMetrics.GUISpace.x;
    float H = screenMetrics.GUISpace.y;
    string state = lobby["state"].asString();
    pad_first = "ready";
    array<string> keys = {"R", "Ready", "Enter", "Chat", "Esc", "Menu"};
    array<string> pad_buttons = {"Enter", "Select", "R", "Ready", "Menu", "Menu"};
    if(picker != "") pad_buttons = {"Enter", "Select", "Esc", "Close", "Menu", "Menu"};
    InkKeys(root, UsingController() ? pad_buttons : keys);
    board_kind = PadShownKind();
    JSONValue roster = lobby["roster"];
    int ready_count = 0;
    int playing = 0;
    bool watching = false;
    bool party = LocalPartySize(lobby) > 1;
    bool can_watch = !party && lobby["spectators"].asInt() < lobby["spectator_limit"].asInt();
    string host_name = "";
    for(uint i = 0; i < roster.size(); ++i) {
        if(roster[i]["id"].asInt() == OwnID()) watching = roster[i]["spectator"].asBool();
        if(!roster[i]["spectator"].asBool() && !roster[i]["away"].asBool()) ++playing;
        if(roster[i]["ready"].asBool()) {
            ++ready_count;
        }
        if(roster[i]["host"].asBool()) {
            host_name = roster[i]["name"].asString();
        }
    }

    // The title
    string title = (host_name == "" ? "The" : host_name + "'s") + " camp";
    Brush(vec2(W * 0.5f - 640.0f, 20.0f), vec2(1280.0f, 150.0f), 0.9f);
    Text(CampShort(title, 26), board_title_font, vec2(W * 0.5f - 15.0f * float(title.length()), 40.0f));
    Text(roster.size() + (roster.size() == 1 ? " here" : " here") + ", " + ready_count + " ready", board_dim_font,
         vec2(W * 0.5f - 120.0f, 125.0f));

    if(state == "results") {
        ResultsBoard(lobby["results"], W);
        return;
    }
    // (the host's picker alone under the title: the board's panels, texts and buttons came
    // through it, user 12-16)
    if(picker == "character" && state == "camp") {
        vec2 at(W - 1560.0f, 195);  // (on the right: the camera shows your rabbit on the left)
        Panel(at, vec2(1520, 1000), kPanel);
        Text("Your character", board_head_font, at + vec2(65, 30));
        Text("Changes save automatically.", board_text_font, at + vec2(820, 39));
        character_picker.Build(at + vec2(65, 120));
        Button("Close", "pick_close", at + vec2(555, 875), 410);
        return;
    }
    if(picker == "access" && state == "camp") { AccessPanel(W, lobby); return; }
    if((picker == "people" || picker == "queue") && state == "camp") { PeoplePanel(W, lobby); return; }
    if(picker == "builders" && state == "camp") {
        vec2 at(W*0.5f - 700, 210);
        Panel(at, vec2(1400, 940), kPanel);
        Text("Choose builders", board_head_font, at + vec2(60, 35));
        for(uint i = 0; i < roster.size(); ++i) {
            JSONValue m = roster[i];
            Button(CampShort(m["name"].asString(), 15) + (m["builder"].asBool() ? "   Yes" : "   No"),
                   "builder " + m["id"].asInt(), at + vec2(60 + (i%2)*660, 145 + (i/2)*112), 600, !m["host"].asBool() && !m["spectator"].asBool());
        }
        Button("Close", "pick_close", at + vec2(470, 800), 460);
        return;
    }
    if(picker == "rules" && state == "camp") { RulesPanel(W, lobby); return; }
    if(picker == "weapons" && Online_LobbyIsHost() && state == "camp") { WeaponsPanel(W, lobby["card"]); return; }
    if((picker == "build" || picker == "mod_levels") && state == "camp") { ChoiceList(W); return; }
    if(picker == "presets" && state == "camp") { PresetPanel(W, lobby["card"]); return; }
    if(picker == "map_builds" && state == "camp") { MapBuildPanel(W, lobby["card"]); return; }
    if(picker != "" && Online_LobbyIsHost() && state == "camp") {
        BuildPicker(W, H);
        return;
    }

    // Left: who is here
    vec2 left(70.0f, 220.0f);
    vec2 panel_size(680.0f, 820.0f);
    Panel(left, panel_size, kPanel);
    Text("In the camp", board_head_font, left + vec2(40.0f, 30.0f));
    for(uint i = 0; i < roster.size() && i < 12; ++i) {
        JSONValue m = roster[i];
        vec2 row = left + vec2(40.0f, 103.0f + (roster.size() > 8 ? 49.0f : 68.0f) * float(i));
        IMImage box(checkbox);
        box.setSize(vec2(44.0f));
        box.setClip(false);
        root.addFloatingElement(box, "box" + i, row, 2);
        if(m["ready"].asBool()) {
            IMImage tick(checkmark);
            tick.scaleToSizeX(44.0f);
            tick.setColor(kGood);
            tick.setClip(false);
            root.addFloatingElement(tick, "tick" + i, row, 3);
        }
        string name = m["name"].asString();
        name = CampShort(name, 11);
        IMText@ name_text = Text(name, board_name_font, row + vec2(66.0f, -4.0f));
        if(m["id"].asInt() == OwnID() || (lobby["local_players"].asBool() && m["leader"].asInt() == OwnID())) {
            name_text.setColor(kGold);
        }
        string side = m["host"].asBool() ? "host" : (m["ping"].asInt() >= 0 ? m["ping"].asInt() + " ms" : "");
        if(m["team"].asInt() > 0) side = "Team " + m["team"].asInt();
        if(lobby["card"]["mode"].asString() == "build" && m["builder"].asBool()) side = "Builder";
        if(m["away"].asBool()) side = "Away";
        if(m["spectator"].asBool()) side = "Watching";
        Text(side, side.findFirst("Team ") == 0 ? SideFont(m["team"].asInt()) : board_dim_font, row + vec2(465, 6));
    }

    // Right: the next expedition
    vec2 right(W - 70.0f - panel_size.x, 220.0f);
    Panel(right, panel_size, kPanel);
    JSONValue card = lobby["card"];
    if(Online_LobbyIsHost() && state == "camp" && card["level"].asString() != "" && !IsGenerated(card)) {
        Text("Next up", board_head_font, right + vec2(40, 30));
        Button("Builds", "map_builds", right + vec2(430, 14), 215);
    } else Text("Next expedition", board_head_font, right + vec2(40, 30));
    vec2 thumb_at = right + vec2(40.0f, 110.0f);
    vec2 thumb_size(600.0f, 338.0f);
    Panel(thumb_at - vec2(8.0f), thumb_size + vec2(16.0f), vec4(0.2f, 0.2f, 0.2f, 1.0f));
    string thumb = card["thumb"].asString();
    if(thumb != "") {
        IMImage image(thumb);
        image.setSize(thumb_size);
        image.setClip(false);
        root.addFloatingElement(image, "thumb", thumb_at, 2);
    }
    string card_title = card["title"].asString();
    if(card_title == "") {
        card_title = "Not chosen yet";
    }
    array<string>@ title_parts = card_title.split(": ");
    string parent_title = title_parts.length() > 1 ? title_parts[0] : "";
    string map_name = title_parts[title_parts.length() - 1];
    if(card["variant_name"].asString() != "") {
        parent_title = map_name;
        map_name = card["variant_name"].asString();
    }
    Text(CampShort(parent_title, 24), board_dim_font, thumb_at + vec2(0.0f, 360.0f));
    Text(CampShort(map_name, 16), board_name_font, thumb_at + vec2(0.0f, 398.0f));
    string mode = card["mode"].asString();
    bool host = Online_LobbyIsHost();
    string detail = "";
    if(mode == "arena") {
        detail = RuleValue(card, "teams") +
                 "   /   " + card["limit"].asInt() + " " + card["match"].asString();
    } else if(mode == "story") {
        array<string> names = {"Casual","Hardcore","Expert","Insane"};
        detail = IsGenerated(card) ? "A walk, no enemies yet" : "Story   /   " + names[card["difficulty"].asInt()];
    } else if(mode == "build") detail = card["chosen"].asBool() ? "Chosen builders" : "Everyone builds";
    Text(detail, board_text_font, thumb_at + vec2(0, 471));
    if(state == "camp") {
        if(host) {
            Button("Change", "pick_open", right + vec2(25, 695), 200);
            Button("Presets", "presets", right + vec2(445, 695), 210);
        }
        if(mode != "") Button("Rules", "rules", right + vec2(235, 695), 200);
        if(!watching && mode == "arena" && card["teams"].asInt() > 1)
            Button("Switch side", "side", left + vec2(30, 702), 320, !card["locked"].asBool());
        if(host && mode == "build" && card["chosen"].asBool())
            Button("Builders", "builders", left + vec2(30, 702), 320);
    }

    if(state == "camp") {
        Button("People", "people", left + vec2(365, 702), 285);
        Button("Character", "character", vec2(right.x, H-325), panel_size.x);
        if(host) {
            Button("Access", "access", vec2(70, H-325), 300);
            Button("Waiting  " + lobby["waiting"].asInt(), "queue", vec2(400, H-325), 350);
            // (Steam's overlay; without Steam: greyed, direct IP still works)
            Button("Invite friends", "invite", vec2(70, H-220), 680, Online_SteamFriendsAvailable());
        }
    }
    // Bottom: ready, start, cancel
    bool own_ready = OwnReady(lobby);
    vec2 bottom(W * 0.5f, H - 210.0f);
    if(state == "camp") {
        if(!host) {
            bool free = int(roster.size()) - lobby["spectators"].asInt() < lobby["limit"].asInt();
            Button(watching ? "Join players" : "Spectate", "role", vec2(70,H-325), 420, watching ? free : can_watch);
        }
        if(!watching) Button(own_ready ? "Not ready" : (party ? "Ready party" : "Ready"), own_ready ? "unready" : "ready", bottom - vec2(host ? 470.0f : 230.0f, 0.0f), 460.0f);
        if(host) {
            bool all = ready_count == playing && card_title != "Not chosen yet";
            Button(all ? "Start" : "Force start", all ? "start" : "force_start", bottom + vec2(20.0f, 0.0f), 460.0f,
                   card_title != "Not chosen yet");
        }
    } else if(state == "countdown") {
        if(!watching) Button(host ? "Cancel" : "Not ready", host ? "cancel" : "unready", bottom - vec2(230.0f, 0.0f), 460.0f);
    }
    if(notice != "" && the_time < notice_until) {
        Text(notice, board_text_font, bottom + vec2(-300.0f, 110.0f));
    }

    AddCountdown(state, W, H);
}

void AddCountdown(const string &in state, float W, float H) {
    if(state != "countdown") {
        @countdown_text = null;
        return;
    }
    Brush(vec2(W * 0.5f - 420.0f, H * 0.5f - 130.0f), vec2(840.0f, 200.0f), 0.9f);
    @countdown_text = Text("Leaving in 5", board_count_font, vec2(W * 0.5f - 330.0f, H * 0.5f - 110.0f), 6);
}

void UpdateCountdownText() {
    if(countdown_text !is null) {
        countdown_text.setText("Leaving in " + int(ceil(Online_LobbyCountdown())));
    }
}

// The host's picker: the sources (the arena, the co-op campaigns), then a source's levels
void BuildPicker(float W, float H) {
    vec2 size(1700.0f, min(1060.0f, H - 230.0f));
    vec2 at((W - size.x) * 0.5f, 190.0f);
    Panel(at, size, vec4(0.03f, 0.03f, 0.04f, 0.96f));
    array<Campaign>@ sources = Sources();
    Text("Choose the expedition", board_head_font, at + vec2(50.0f, 30.0f), 7);
    for(uint i = 0; i < sources.length() && i < kSourcesShown; ++i) {
        string label = sources[i].GetID() == "com-wolfire-arena" ? "Arena (PvP)" : sources[i].GetTitle();
        Button(label, "pick_source " + sources[i].GetID(), at + vec2(40.0f, 120.0f + 95.0f * float(i)), 470.0f);
    }
    Button("Build a level", "build_files", at + vec2(40, size.y - 100), 470);
    ModFiles();
    if(mod_files.length() > 0) Button("Mods' levels", "mod_levels", at + vec2(40, size.y - 385), 470);
    Button("Generated arena", "pick_generated", at + vec2(40, size.y - 195), 470);
    Button("Generated landscape", "pick_landscape", at + vec2(40, size.y - 290), 470);
    if(picker != "sources") {
        Campaign camp = GetCampaign(picker);
        array<ModLevel>@ levels = camp.GetLevels();
        const int kPerPage = 9;
        int pages = (int(levels.length()) + kPerPage - 1) / kPerPage;
        picker_page = max(0, min(picker_page, pages - 1));
        for(int k = 0; k < kPerPage; ++k) {
            int i = picker_page * kPerPage + k;
            if(i >= int(levels.length())) {
                break;
            }
            vec2 cell = at + vec2(560.0f + 370.0f * float(k % 3), 110.0f + 280.0f * float(k / 3));
            string thumb = Thumb(levels[i].GetThumbnail());
            IMContainer card(340.0f, 270.0f);
            card.sendMouseOverToChildren(true);
            IMImage frame(kInkPlate);
            frame.setSize(vec2(340.0f, 270.0f));
            frame.setColor(vec4(0.15f, 0.15f, 0.15f, 1.0f));
            frame.setClip(false);
            frame.addMouseOverBehavior(ink_plate_solid, "");
            card.addFloatingElement(frame, "frame", vec2(0.0f), 7);
            if(thumb != "") {
                IMImage image(thumb);
                image.setSize(vec2(320.0f, 180.0f));
                image.setClip(false);
                card.addFloatingElement(image, "image", vec2(10.0f), 8);
            }
            string t = levels[i].GetTitle();
            if(t.length() > 14) {  // (what fits the card at this size)
                t = t.substr(0, 12) + "..";
            }
            IMText text(t, NameFont(t, board_text_font));
            card.addFloatingElement(text, "title", vec2(14.0f, 205.0f), 9);
            bool unlocked = i == 0 || picker == "com-wolfire-arena";
            SavedLevel@ progress = GetCampaignSave(picker);
            for(uint j = 0; j < progress.GetArraySize("unlocked_levels"); ++j)
                if(progress.GetArrayValue("unlocked_levels", j) == levels[i].GetID()) unlocked = true;
            if(unlocked) {
                card.addLeftMouseClickBehavior(IMFixedMessageOnClick("pick_level " + i), "");
                AddControllerItem(card, IMMessage("pick_level " + i));
            }
            else { frame.setColor(vec4(0.08f,0.08f,0.08f,1)); text.setText("Locked"); }
            card.addLeftMouseClickBehavior(button_press_sound, "");
            root.addFloatingElement(card, "level" + k, cell, 7);
        }
        if(pages > 1) {
            Button("Prev", "pick_page -1", at + vec2(560.0f, size.y - 100.0f), 160.0f, picker_page > 0);
            Text((picker_page + 1) + " / " + pages, board_text_font, at + vec2(760.0f, size.y - 75.0f), 8);
            Button("Next", "pick_page 1", at + vec2(900.0f, size.y - 100.0f), 160.0f, picker_page < pages - 1);
        }
    }
    Button("Close", "pick_close", at + vec2(size.x - 330.0f, size.y - 100.0f), 290.0f);
}

void Notice(const string &in text) {
    notice = text;
    notice_until = the_time + 4.0f;
    ui_dirty = true;
}

void HandleMessage(IMMessage@ message) {
    array<string>@ parts = message.name.split(" ");
    string name = parts[0];
    JSONValue card = Lobby()["card"];

    JSONValue info = Lobby();
    if(name == "character") {
        character_picker.Load();
        picker = name;
        ui_dirty = true;
    } else if(name == "look" && picker == "character" && info["state"].asString() == "camp") {
        if(character_picker.Choose(parts[1], atoi(parts[2]))) {
            character_picker.Save();
            Online_RestoreOwnCharacter();
            // SwitchCharacter rebuilds the rig even when dialogue_control survives.
            int k = seated_ids.find(Online_GetPlayerCharacter(Online_GetOwnPlayerID()));
            if(k >= 0) seated_at[k] = -1;
            next_sit = the_time + 0.2f;
        }
        ui_dirty = true;
    } else if(name == "local_add" || name == "local_remove" || name == "local_cancel") {
        Online_CampAction("locals", 0, name.substr(6));
        ui_dirty = true;
    } else if(name == "local_team" && parts.length() == 2 && card["teams"].asInt() > 1) {
        JSONValue members = info["roster"];
        for(uint k = 0; k < members.size(); ++k) {
            if(members[k]["id"].asInt() != atoi(parts[1])) continue;
            Online_LobbyRequest("local_team", parts[1] + ":" + (members[k]["team"].asInt()%card["teams"].asInt()+1));
        }
    } else if(name == "access" || name == "people" || name == "queue") {
        camp_field.ClearText();
        picker = name;
        picker_page = 0;
        ui_dirty = true;
    } else if(name == "focus_field") {
        camp_field.Activate();
    } else if(name == "password" || name == "clear_password") {
        Online_CampAction("password", 0, name == "password" ? camp_field.GetText() : "");
        camp_field.ClearText();
        ui_dirty = true;
    } else if(name == "visibility") {
        string v = info["visibility"].asString();
        Online_CampAction("access", 0, v == "public" ? "friends" : v == "friends" ? "invite" : "public");
    } else if(name == "ask") {
        Online_CampAction("ask", 0, info["ask"].asBool() ? "0" : "1");
    } else if(name == "role") {
        JSONValue members = info["roster"];
        for(uint k = 0; k < members.size(); ++k) if(members[k]["id"].asInt() == OwnID())
            Online_LobbyRequest("role", members[k]["spectator"].asBool() ? "player" : "spectator");
    } else if(name == "spectators") {
        int n = info["spectator_limit"].asInt();
        Online_CampAction("spectators", n >= 4 ? info["spectators"].asInt() : n+1, "");
    } else if(name == "limit") {
        int n = info["limit"].asInt();
        Online_CampAction("limit", n >= 8 ? max(2,int(info["roster"].size()) - info["spectators"].asInt()) : n+1, "");
    } else if(name == "invite") {
        Online_ActivateInviteDialog();
    } else if(name == "make_host" && parts.length() > 1) {
        if(Online_CampAction("make_host", atoi(parts[1]), "") == "ok") {
            picker = "";
            Notice("Handing the camp over...");
        }
        ui_dirty = true;
    } else if(name == "accept" || name == "decline" || name == "mute" || name == "kick" || name == "ban") {
        Online_CampAction(name, atoi(parts[1]), name == "kick" ? camp_field.GetText() : "");
        if(name == "kick") camp_field.ClearText();
        ui_dirty = true;
    } else if(name == "more_places") {
        ++result_page;
        ui_dirty = true;
    } else if(name == "gather" || name == "again" || name == "next" || name == "shuffle") {
        string no = name == "again" ? Online_LobbyOpposition() : "";  // (an arena nobody would face anybody in)
        if(no != "") Notice("Can't start: " + no + ".");
        else Online_LobbyRequest(name, "");
    } else if(name == "rules" || name == "builders") {
        picker = name;
        picker_page = 0;
        ui_dirty = true;
    } else if(name == "rule") {
        if(parts[1] == "weapons") {
            if(RuleEnabled(card, "weapons")) picker = "weapons";
            ui_dirty = true;
        } else CycleRule(card, parts[1]);
    } else if(name == "weapon" && parts.length() > 1 && RuleEnabled(card, "weapons")) {
        card["weapons"] = JSONValue(parts[1]);
        CommitCard(card);
        ui_dirty = true;
    } else if(name == "side") {
        JSONValue here = Lobby()["roster"];
        for(uint k = 0; k < here.size(); ++k)
            if(here[k]["id"].asInt() == OwnID() && card["teams"].asInt() > 1)
                Online_LobbyRequest("team", "" + (here[k]["team"].asInt()%card["teams"].asInt()+1));
    } else if(name == "builder") {
        Online_LobbyRequest("builder", parts[1]);
    } else if(name == "pick_generated" || name == "pick_landscape") {
        GenCard(card, name == "pick_landscape");
        picker = "";
    } else if(name == "build_files") {
        BuildFiles();
        picker = "build";
        picker_page = 0;
        ui_dirty = true;
    } else if(name == "mod_levels") {
        ModFiles();
        picker = "mod_levels";
        picker_page = 0;
        ui_dirty = true;
    } else if(name == "mod_level") {
        ModCard(atoi(parts[1]), card);
        picker = "";
    } else if(name == "build_file") {
        BuildCard(atoi(parts[1]), card);
        picker = "";
    } else if(Online_LobbyIsHost() && (name == "presets" || name == "rule_sets")) {
        ShowPresets(name == "rule_sets");
    } else if(Online_LobbyIsHost() && name == "map_builds") {
        ShowMapBuilds(card);
    } else if(Online_LobbyIsHost() && name == "use_build" && parts.length() > 1 && picker == "map_builds") {
        UseBuild(card, atoi(parts[1]));
    } else if(Online_LobbyIsHost() && name == "edit_build" && picker == "map_builds") {
        card["mode"] = JSONValue("build");
        card["campaign"] = JSONValue("");
        card["level_id"] = JSONValue("");
        card["chosen"] = JSONValue(false);
        card["frozen"] = JSONValue(true);
        CommitCard(card);
        picker = "";
    } else if(picker == "presets" && name == "preset_name") {
        preset_name.Activate();
    } else if(picker == "presets" && name == "preset_save" && confirm_op == "") {
        string file = preset_name.GetText();
        preset_name.Deactivate();
        if(Online_LobbyPreset(PresetOp("exists"), file) != "") {
            confirm_file = file;
            confirm_op = "replace";
            ui_dirty = true;
        } else SavePreset(file, "save");
    } else if(picker == "presets" && name == "preset_delete" && parts.length() > 1) {
        int i = atoi(parts[1]);
        if(i >= 0 && i < int(preset_files.length())) {
            preset_name.Deactivate();
            confirm_file = preset_files[i];
            confirm_op = "delete";
            ui_dirty = true;
        }
    } else if(picker == "presets" && name == "preset_cancel") {
        confirm_op = "";
        ui_dirty = true;
    } else if(picker == "presets" && name == "preset_confirm") {
        string file = confirm_file;
        if(confirm_op == "replace") SavePreset(file, "replace");
        else if(confirm_op == "delete") {
            if(Online_LobbyPreset(PresetOp("delete"), file) == "") Notice("Could not delete " + file);
            ShowPresets(rules_only);
        }
    } else if(picker == "presets" && name == "preset_load" && parts.length() > 1 && confirm_op == "") {
        LoadPreset(atoi(parts[1]));
    } else if(name == "ready") {
        Online_LobbyRequest("ready", "1");
    } else if(name == "unready") {
        Online_LobbyRequest("ready", "0");
    } else if(name == "start" || name == "force_start") {
        string why = Online_LobbyStart(name == "force_start");
        if(why != "") {
            Notice("Can't start: " + why + ".");
        }
        launched = false;
    } else if(name == "cancel") {
        Online_LobbyCancel();
    } else if(name == "pick_open") {
        picker = card["campaign"].asString() != "" ? card["campaign"].asString() : "sources";
        picker_page = 0;
        ui_dirty = true;
    } else if(name == "pick_close") {
        if(picker == "presets" && confirm_op != "") {
            confirm_op = "";
            ui_dirty = true;
            return;
        }
        if(picker == "people") Online_CampAction("locals", 0, "cancel");
        preset_name.Deactivate();
        picker = "";
        ui_dirty = true;
    } else if(name == "pick_source" && parts.length() > 1) {
        picker = parts[1];
        picker_page = 0;
        ui_dirty = true;
    } else if(name == "pick_page" && parts.length() > 1) {
        picker_page += atoi(parts[1]);
        ui_dirty = true;
    } else if(name == "pick_level" && parts.length() > 1 && picker != "" && picker != "sources") {
        array<ModLevel>@ levels = GetCampaign(picker).GetLevels();
        int i = atoi(parts[1]);
        if(i >= 0 && i < int(levels.length())) {
            SetCardFromLevel(GetCampaign(picker), levels[i], card);
        }
        picker = "";
        ui_dirty = true;
    }
}
