//-----------------------------------------------------------------------------
//           Name: level.as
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

#include "dialogue.as"
#include "menu_common.as"
#include "settings.as"
#include "coop_revive.as"
#include "coop_story.as"
#include "pause_menu.as"
#include "cheats_menu.as"
int controller_id = 0;
bool has_gui = false;
bool toggle_gui = false;
bool draw_settings = false;
bool has_display_text = false;
string display_text = "";
uint32 display_text_id;
string hotspot_image_string;
bool menu_paused = false;
bool allow_retry = true;

// Overgrowth Online: the host's Retry loads the level again for everyone (the
// guests follow a level change; a reset here would leave their scripts, and
// an arena's score and bots, behind). A campaign level by its id: the
// campaign still knows what comes next
void OnlineRetry() {
    // (a level loaded by its path has no real id: "class LevelInfoAsset")
    string id = GetCurrLevelID();
    string campaign_id = GetCurrCampaignID();
    if(id != "" && campaign_id != "") {
        array<ModLevel>@ levels = GetCampaign(campaign_id).GetLevels();
        for(uint i = 0; i < levels.length(); ++i) {
            if(levels[i].GetID() == id) {
                LoadLevelID(id);
                return;
            }
        }
    }
    LoadLevel(GetCurrLevelRelPath());
}
bool non_tutorial_message = false;
string tutorial_message = "";
string tutorial_message_display = "";
float tutorial_opac = 0.0;
float reset_time = -999.0f;

array<string> dialogue_queue;

Dialogue dialogue;
IMGUI@ imGUI;

string font_path = "Data/Fonts/Lato-Regular.ttf";
string name_font_path = "Data/Fonts/edosz.ttf";



class DialogueTextCanvas {
    string text;
    int obj_id;
    int canvas_id;
};

array<DialogueTextCanvas> dialogue_text_canvases;

void SaveHistoryState(SavedChunk@ chunk) {
    dialogue.SaveHistoryState(chunk);
}

void ReadChunk(SavedChunk@ chunk) {
    dialogue.ReadChunk(chunk);
}

void DrawDialogueTextCanvas(int obj_id){
    Object @obj = ReadObjectFromID(obj_id);
    ScriptParams@ params = obj.GetScriptParams();
    if(!params.HasParam("DisplayName")){
        return;
    }
    string new_string = params.GetString("DisplayName");

    int num_canvases = int(dialogue_text_canvases.size());
    int assigned_canvas = -1;
    for(int i=0; i<num_canvases; ++i){
        if(dialogue_text_canvases[i].obj_id == obj_id){
            assigned_canvas = i;
        }
    }
    if(assigned_canvas == -1){
        dialogue_text_canvases.resize(num_canvases+1);
        dialogue_text_canvases[num_canvases].obj_id = obj_id;
        dialogue_text_canvases[num_canvases].text = "";
        dialogue_text_canvases[num_canvases].canvas_id = level.CreateTextElement();
        TextCanvasTexture @text = level.GetTextElement(dialogue_text_canvases[num_canvases].canvas_id);
        text.Create(256, 256);
        assigned_canvas = num_canvases;
    }
    DialogueTextCanvas @assigned = dialogue_text_canvases[assigned_canvas];
    TextCanvasTexture @text = level.GetTextElement(assigned.canvas_id);
    if(assigned.text != new_string){
        text.ClearTextCanvas();
        string font_str = "Data/Fonts/arial.ttf";
        TextStyle small_style;
        int font_size = 24;
        small_style.font_face_id = GetFontFaceID(font_str, font_size);
        text.SetPenColor(255,255,255,255);
        text.SetPenRotation(0.0f);
        TextMetrics metrics;
        text.GetTextMetrics(new_string, small_style, metrics, UINT32MAX);
        text.SetPenPosition(vec2(128-metrics.advance_x/64.0f*0.5f, 210));
        text.AddText(new_string, small_style,UINT32MAX);
        text.UploadTextCanvasToTexture();
        assigned.text = new_string;
    }
    text.DebugDrawBillboard(obj.GetTranslation(), obj.GetScale().x, _delete_on_update);
}

void Init(string p_level_name) {
    @imGUI = CreateIMGUI();
    dialogue.Init();
    imGUI.setup();
}

int HasCameraControl() {
    return (dialogue.HasCameraControl() || menu_paused)?1:0;
}

bool HasFocus(){
    return has_gui;
}

void CharactersNoticeEachOther() {
    int num_chars = GetNumCharacters();
    for(int i=0; i<num_chars; ++i){
         MovementObject@ char = ReadCharacter(i);
         char.ReceiveScriptMessage("set_omniscient true");
     }
}

int GetDialogueCamRotY(){
    return int(dialogue.cam_rot.y+0.5);
}

float fade_out_start;
float fade_out_end = -1.0f;

float fade_in_start;
float fade_in_end = -1.0f;


void ReceiveMessage(string msg) {
    MenuSpace(true);  // (the pause menu may be built here)
    LevelMessage(msg);
    MenuSpace(false);
}

void LevelMessage(const string &in msg) {
    TokenIterator token_iter;
    token_iter.Init();
    if(!token_iter.FindNextToken(msg)){
        return;
    }
    string token = token_iter.GetToken(msg);
    CoopStoryMessage(token);  // (online co-op: the guests' copies of the host's weapons)

    // Online co-op: reviving a teammate (coop_revive.as)
    if(CoopReviveMessage(msg)){
        return;
    }

    // Online co-op: talking to story characters (start_dialogue.as)
    if(token == "ohr" && Online_IsHosting()){
        // "ohr <player> coop_talk <hotspot>": a guest pressed attack there
        if(token_iter.FindNextToken(msg) && token_iter.FindNextToken(msg) && token_iter.GetToken(msg) == "coop_talk" &&
                token_iter.FindNextToken(msg)){
            int id = atoi(token_iter.GetToken(msg));
            if(ObjectExists(id) && ReadObjectFromID(id).GetType() == _hotspot_object &&
                    ReadObjectFromID(id).GetScriptParams().HasParam("Dialogue")){  // (a dialogue hotspot, nothing else)
                ReadObjectFromID(id).QueueScriptMessage("coop_request");
            }
        }
        return;
    }
    if(token == "ohl" && Online_IsClient()){
        if(token_iter.FindNextToken(msg) && token_iter.GetToken(msg) == "coop_talked" && token_iter.FindNextToken(msg)){
            int id = atoi(token_iter.GetToken(msg));
            if(ObjectExists(id) && ReadObjectFromID(id).GetType() == _hotspot_object){
                ReadObjectFromID(id).QueueScriptMessage("coop_played");
            }
        }
        return;
    }

    if(token == "cleartext"){
        has_display_text = false;
    } else if(token == "dispose_level"){
        has_gui = false;
    } else if(token == "disable_retry"){
        allow_retry = false;
    } else if(token == "go_to_main_menu"){
        if (Online_IsActive()) {
            LoadLevel("back_to_main_menu");
        } else {
            LoadLevel("back_to_menu");
        }
    } else if(token == "clearhud"){
        hotspot_image_string.resize(0);
    } else if(token == "manual_reset"){
        level.SendMessage("reset");
    } else if(token == "reset"){
        Log(warning,"Level script received \"reset\"");
        dialogue.Init();
        dialogue_queue.resize(0);
        tutorial_opac = 0.0;
        tutorial_message = "";
        tutorial_message_display = "";
        ResetLevel();
        fade_in_start = the_time;
        fade_in_end = the_time+0.4f;
        reset_time = the_time;
    } else if(token == "displaytext"){
        has_display_text = true;
        token_iter.FindNextToken(msg);
        display_text = token_iter.GetToken(msg);

    } else if(token == "tutorial"){
        non_tutorial_message = false;
        token_iter.FindNextToken(msg);
        string new_tutorial_message = msg.substr(9);
        if(tutorial_message != new_tutorial_message){
            tutorial_opac -= time_step;
            if(tutorial_opac <= 0.0f){
                tutorial_opac = 0.0f;
                tutorial_message = new_tutorial_message;
                AnalyzeForLineBreaks(tutorial_message, tutorial_message_display, int(GetScreenWidth() * 0.7));
            }
        } else {
            tutorial_opac = min(1.0, tutorial_opac+time_step);
        }
    }else if(token == "screen_message") {
        non_tutorial_message = true;
        token_iter.FindNextToken(msg);
        string new_tutorial_message = msg.substr(15);
        if(tutorial_message != new_tutorial_message){
            tutorial_opac -= time_step;
            if(tutorial_opac <= 0.0f){
                tutorial_opac = 0.0f;
                tutorial_message = new_tutorial_message;
                AnalyzeForLineBreaks(tutorial_message, tutorial_message_display, int(GetScreenWidth() * 0.7));
            }
        } else {
            tutorial_opac = min(1.0, tutorial_opac+time_step);
        }
    }else if(token == "displaygui"){
        /*token_iter.FindNextToken(msg);
        gui_id = gui.AddGUI("displaygui_call",token_iter.GetToken(msg),220,250,0);
        has_gui = true;*/
    } else if(token == "displayhud"){
        if(hotspot_image_string.length() == 0){
            token_iter.FindNextToken(msg);
            hotspot_image_string = token_iter.GetToken(msg);
        }
    } else if(token == "loadlevel"){
        token_iter.FindNextToken(msg);
        Log(info,"Received loadlevel message: "+token_iter.GetToken(msg));
        if(Online_IsClient()){
            Log(info, "(online the host loads it, we follow)");
        } else {
            LoadLevel(token_iter.GetToken(msg));
        }
    } else if(token == "make_all_aware"){
        CharactersNoticeEachOther();
    } else if(token == "start_dialogue"){
        token_iter.FindNextToken(msg);
        if(!Online_IsClient()){  // online the host starts it everywhere (a client's own waited for the host forever)
            dialogue_queue.push_back(token_iter.GetToken(msg));
        }
    } else if(token == "start_dialogue_fade"){
        token_iter.FindNextToken(msg);
        if(!Online_IsClient()){
            dialogue_queue.push_back(token_iter.GetToken(msg));
        }
        if(reset_time < the_time - 0.1){
            const float fade_time = 0.2f;
            fade_out_start = the_time;
            fade_out_end = the_time+fade_time;
            fade_in_start = the_time+fade_time;
            fade_in_end = the_time+fade_time*2.0f;
        }
    } else if(token == "open_menu") {
        if(!has_gui){
            toggle_gui = true;
            SetPaused(true);
            menu_paused = true;
        }else{
            if(cheat_menu_hidden){
                cheat_menu_hidden = false;  // (Esc: the menu is seen again)
            }else if(draw_settings){
                ProcessSettingsMessage(IMMessage("back"));
            }else if(pause_page != ""){
                PausePage("");  // (Esc on a question: no)
            }else{
                toggle_gui = true;
            }
        }
    } else if(token == "make_selected_character_saved_corpse") {
        int num_characters = GetNumCharacters();

        for(int i = 0; i < num_characters; ++i) {
            MovementObject@ current_char = ReadCharacter(i);
            Object@ current_char_obj = ReadObjectFromID(current_char.GetID());

            if(current_char_obj.IsSelected()) {
                current_char_obj.QueueScriptMessage("make_saved_corpse");
            }
        }
    } else if(token == "revive_selected_character_and_unsave_corpse") {
        int num_characters = GetNumCharacters();

        for(int i = 0; i < num_characters; ++i) {
            MovementObject@ current_char = ReadCharacter(i);
            Object@ current_char_obj = ReadObjectFromID(current_char.GetID());

            if(current_char_obj.IsSelected()) {
                current_char_obj.QueueScriptMessage("revive_and_unsave_corpse");
            }
        }
    } else if(token.findFirst("menu_player") == 0) {
        ProcessSettingsMessage(IMMessage(token));
    } else {
        dialogue.ReceiveMessage(msg);
    }
}

void DrawGUI() {
    EnterTelemetryZone("level.as DrawGUI()");
    if(hotspot_image_string.length() != 0){
        HUDImage@ image = hud.AddImage();
        image.SetImageFromPath(hotspot_image_string);
        image.position = vec3(700,200,0);
    }
    EnterTelemetryZone("dialogue.Display()");
    dialogue.Display();
    LeaveTelemetryZone();
    CoopReviveDraw();
    LeaveTelemetryZone();
}


void AnalyzeForLineBreaks(string &in input, string &out output, int space){
    int font_size = dialogue.GetFontSize();
    TextMetrics metrics = GetTextAtlasMetrics(font_path, font_size, 0, input);
    float threshold = GetScreenWidth() - kTextLeftMargin - font_size - kTextRightMargin;
    string final;
    string first_line = input;
    string second_line;
    while(first_line.length() > 0){
        while(metrics.bounds_x > threshold){
            int last_space = first_line.findLastOf(" ");
            second_line.insert(0, first_line.substr(last_space));
            first_line.resize(last_space);
            metrics = GetTextAtlasMetrics(font_path, font_size, 0, first_line);
        }
        final += first_line + "\n";
        first_line = second_line.substr(1);
        second_line = "";
        metrics = GetTextAtlasMetrics(font_path, font_size, 0, first_line);
    }
    output = final.substr(0, final.length()-1);
}

void DrawGUI2() {
    EnterTelemetryZone("dialogue.Display2()");
    dialogue.Display2();
    LeaveTelemetryZone();

    if(!MediaMode()){
        if(dialogue.has_cam_control){
            tutorial_opac = 0.0;
        }
        //DebugText("tutorial_opac","tutorial_opac: "+tutorial_opac, 0.5f);
        //DebugText("tutorial_message_display", "tutorial_message_display: "+tutorial_message_display, 0.5f);
        if( tutorial_message_display != "" && tutorial_opac > 0.0f && !dialogue.has_cam_control) {
            int font_size = dialogue.GetFontSize();

            vec2 pos(GetScreenWidth() *0.5, GetScreenHeight() *0.2);
            TextMetrics metrics = GetTextAtlasMetrics(font_path, font_size, 0, tutorial_message_display);
            pos.x -= metrics.bounds_x * 0.5;
            DrawTextAtlas(font_path, font_size, 0, tutorial_message_display,
                          int(pos.x+2), int(pos.y+2), vec4(vec3(0.0f), tutorial_opac * 0.5));
            DrawTextAtlas(font_path, font_size, 0, tutorial_message_display,
                          int(pos.x), int(pos.y), vec4(vec3(1.0f), tutorial_opac));
        }
    }

    if( has_display_text && !MediaMode() ) {
        int font_size = dialogue.GetFontSize();
        vec2 pos(GetScreenWidth() *0.5, GetScreenHeight() *0.2);
        TextMetrics metrics = GetTextAtlasMetrics(font_path, font_size, 0, display_text);
        pos.x -= metrics.bounds_x * 0.5;
        DrawTextAtlas(font_path, font_size, 0, display_text,
                      int(pos.x+2), int(pos.y+2), vec4(vec3(0.0f), 0.5));
        DrawTextAtlas(font_path, font_size, 0, display_text,
                      int(pos.x), int(pos.y), vec4(vec3(1.0f), 1.0));
    }

    if(level.WaitingForInput()){
        fade_in_start = the_time;
        fade_in_end = the_time + 0.2;
    }

    // Overgrowth Online: building (the game paused for everyone): no fade drawn. Its clock is the
    // game's, which stands still: a reset's fade-in stayed black for the whole build
    bool building = Online_BuildMode();
    if(fade_out_end != -1.0f && !building){
        float blackout_amount = min(1.0, 1.0 - ((fade_out_end - the_time) / (fade_out_end - fade_out_start)));
        HUDImage @blackout_image = hud.AddImage();
        blackout_image.SetImageFromPath("Data/Textures/diffuse.tga");
        blackout_image.position.y = (GetScreenWidth() + GetScreenHeight())*-1.0f;
        blackout_image.position.x = (GetScreenWidth() + GetScreenHeight())*-1.0f;
        blackout_image.position.z = -2.0f;
        blackout_image.scale = vec3(GetScreenWidth() + GetScreenHeight())*2.0f;
        blackout_image.color = vec4(0.0f,0.0f,0.0f,blackout_amount);
        if(fade_out_end <= the_time){
            dialogue.UpdatedQueue();
            fade_out_end = -1.0f;
        }
    } else if(fade_in_end != -1.0f && !building){
        float blackout_amount = min(1.0, ((fade_in_end - the_time) / (fade_in_end - fade_in_start)));
        HUDImage @blackout_image = hud.AddImage();
        blackout_image.SetImageFromPath("Data/Textures/diffuse.tga");
        blackout_image.position.y = (GetScreenWidth() + GetScreenHeight())*-1.0f;
        blackout_image.position.x = (GetScreenWidth() + GetScreenHeight())*-1.0f;
        blackout_image.position.z = -2.0f;
        blackout_image.scale = vec3(GetScreenWidth() + GetScreenHeight())*2.0f;
        blackout_image.color = vec4(0.0f,0.0f,0.0f,blackout_amount);
        if(fade_in_end <= the_time){
            fade_in_end = -1.0f;
        }
    }
}

void DrawGUI3() {
    if(has_gui && !cheat_menu_hidden){
        EnterTelemetryZone("imGUI.render()");
        MenuSpace(true);
        imGUI.render();
        MenuSpace(false);
        LeaveTelemetryZone();
    }
}


bool capture_input = false;
// Online co-op: a client's character stands still while a dialogue plays
// (the dialogue freezes the level's characters, not the joined ones)
bool coop_dialogue_frozen = false;

void CoopDialogueFreeze() {
    bool want = Online_IsClient() && level.DialogueCameraControl();
    if(want == coop_dialogue_frozen){
        return;
    }
    coop_dialogue_frozen = want;
    int num = GetNumCharacters();
    for(int i = 0; i < num; ++i){
        MovementObject@ char = ReadCharacter(i);
        if(char.controlled && !char.remote){
            if(want){
                // Dialogue control pins a character to its dialogue spot: here, where it stands
                char.Execute("dialogue_position = this_mo.position; vec3 f = this_mo.GetFacing(); "
                             "dialogue_rotation = atan2(-f.z, f.x) * 180.0f / 3.1415f;");
            }
            char.ReceiveScriptMessage(want ? "set_dialogue_control true" : "set_dialogue_control false");
        }
    }
}

// Network vitals include the last attacker in local object IDs. Count transitions
// once on the host, including NPCs, without accepting point claims over chat.
dictionary expedition_health;
void TallyExpedition() {
    if(!Online_LobbyIsHost() || Online_LobbyState() != "playing") return;
    for(int i = 0; i < GetNumCharacters(); ++i) {
        MovementObject@ mo = ReadCharacter(i);
        if(!mo.HasVar("knocked_out") || !mo.HasVar("attacked_by_id")) continue;
        int id = mo.GetID();
        int health = mo.GetIntVar("knocked_out");
        int last;
        bool seen = expedition_health.get("" + id, last);
        if(seen && last == health) continue;
        expedition_health.set("" + id, health);
        if(!seen || health == _awake) continue;
        int victim = Online_GetCharacterPlayer(id);
        int attacker = Online_GetCharacterPlayer(mo.GetIntVar("attacked_by_id"));
        if(last == _awake && victim >= 0) Online_LobbyStat(victim, "downs", 1);
        if(health == _dead && victim >= 0) Online_LobbyStat(victim, "deaths", 1);
        if(attacker >= 0 && attacker != victim) Online_LobbyStat(attacker, health == _dead ? "kills" : "kos", 1);
    }
}

float menu_drawn_size = 1.0f;

void Update(int paused) {
    MenuSpace(true);
    if(menu_drawn_size != MenuSize()) {  // (chosen just now, in its settings)
        menu_drawn_size = MenuSize();
        if(has_gui && draw_settings) {
            imGUI.clear();
            imGUI.setup();
            ResetController();
            BuildUI(current_screen);
        }
    }
    LevelUpdate(paused);
    MenuSpace(false);
}

void LevelUpdate(int paused) {
    TallyExpedition();
    CoopDialogueFreeze();
    CoopReviveUpdate();
    CoopStoryUpdate();
    if(Online_Spectating() != "" && GetInputPressed(controller_id, "attack")){
        Online_SpectateNext();  // (online, ours down: watch the next player who is up)
    }
    const bool kDialogueQueueDebug = false;
    if(kDialogueQueueDebug){
        string str;
        for(int i=0, len=dialogue_queue.size(); i<len; ++i){
            str += "\""+dialogue_queue[i] + "\" ";
        }
       DebugText("dialogue_queue", "Dialogue queue("+dialogue_queue.size()+"): " + str, 0.5f);
       DebugText("dialogue_obj_id", "id: " + dialogue.dialogue_obj_id, 0.5f);
    }
    UpdateCheatMenu();
    if(!has_gui && toggle_gui){
        AddPauseMenu();
        toggle_gui = false;
        has_gui = true;
    }
    else if(has_gui && toggle_gui){
        imGUI.clear();
        toggle_gui = false;
        has_gui = false;
        PauseClosed();
        ControllerSwallow();  // (what chose "Resume" does nothing in the game until it is let go)
    }

    if(level.HasFocus()){
        if(!MediaMode()){
            SetGrabMouse(false);
        }
    } else {
        if(menu_paused){
            SetPaused(false);
            menu_paused = false;
        }
    }

    // process any messages produced from the update
    while( imGUI.getMessageQueueSize() > 0 ) {
        IMMessage@ message = imGUI.getNextMessage();
        if( message.name == "" ){return;}
        //Log( info, "Got processMessage " + message.name );
        if(draw_settings){
            if( message.name == "Back" && cheat_menu != "" ){
                CheatMenuBack();
            }else if( message.name == "Back" ){
                draw_settings = false;
                category_elements.resize(0);
                AddPauseMenu();
            }else if( message.name == "rebuild_settings"){
                imGUI.clear();
                imGUI.setup();
                ResetController();
                BuildUI("Screen");
            }else{
                ProcessSettingsMessage(message);
            }
        }
        if( PauseMessage(message.name) )
        {
        }
        else if( message.name == "Settings_refresh" )
        {
            if(draw_settings)
            {
                checkCustomResolution();
                //ResetController();
                //BuildUI(current_screen);
                SwitchSettingsScreen(current_screen);
            }
        }
        else if ( message.name == "capture_input" ){
            capture_input = true;
        } else if( message.name == "release_input" ){
            capture_input = false;
        }
    }

    if( non_tutorial_message == false && tutorial_message.length() > 0 && GetConfigValueBool("tutorials") == false ) {
        level.SendMessage("tutorial");
    }

    if(paused == 0){
        if(DebugKeysEnabled() && !GetInputDown(controller_id, "lctrl") && GetInputPressed(controller_id, "l") && !dialogue.show_editor_info){
            Log(info,"Reset key pressed");
            level.SendMessage("manual_reset");
        }

        if(DebugKeysEnabled() && GetInputDown(controller_id, "x")){
            int num_items = GetNumItems();
            for(int i=0; i<num_items; i++){
                ItemObject@ item_obj = ReadItem(i);
                item_obj.CleanBlood();
            }
        }
        EnterTelemetryZone("Update dialogue");
        if(!cheat_running) dialogue.Update();  // (a click in the menu isn't for it)
        LeaveTelemetryZone();
        EnterTelemetryZone("SetAnimUpdateFreqs");
        SetAnimUpdateFreqs();
        LeaveTelemetryZone();
    }
    // (Overgrowth Online: the HUD isn't drawn behind a menu, gameplay/hud.as; hidden, the menu waits)
    StorageSetInt32("pause_menu", has_gui ? 1 : 0);
    if(has_gui && !cheat_menu_hidden){
        if(!draw_settings && !toggle_gui) UpdatePauseMenu();
        UpdateSettings(false);
        UpdateMenuGUI();
        if(!capture_input) {
            UpdateMovingSlider();
            UpdateController();
            // (Overgrowth Online: B: as Esc)
            if(GetInputPressed(controller_player, "menu_back") && !ControllerBackTaken()) ReceiveMessage("open_menu");
        }
    }
}

const float _max_anim_frames_per_second = 100.0f;

void SetAnimUpdateFreqs() {
    int num = GetNumCharacters();
    array<float> framerate_request(num);
    // (Overgrowth Online: each character's answer kept for the second loop: it was asked twice)
    array<int> needs_frames(num, 0);
    vec3 cam_pos = camera.GetPos();
    float total_framerate_request = 0.0f;
    for(int i=0; i<num; ++i){
        MovementObject@ char = ReadCharacter(i);
        if(char.controlled){
            continue;
        }
        needs_frames[i] = char.QueryIntFunction("int NeedsAnimFrames()");
        if(needs_frames[i] == 0){
            continue;
        }
        float dist = distance(char.position, cam_pos);
        framerate_request[i] = 120.0f/max(2.0f,min(dist*0.5f,32.0f));
        framerate_request[i] = max(15.0f,framerate_request[i]);
        total_framerate_request += framerate_request[i];
    }
    float scale = 1.0f;
    if(total_framerate_request != 0.0f){
        scale *= _max_anim_frames_per_second/total_framerate_request;
    }
    for(int i=0; i<num; ++i)
    {
        MovementObject@ char = ReadCharacter(i);
        //DebugText("update_script_period"+i, i+" script period: "+char.update_script_period, 0.5);
        //DebugText("update_script_counter"+i, i+" script counter: "+char.update_script_counter, 0.5);
        //DebugText("anim_update_period"+i, i+" anim_update_period: "+char.rigged_object().anim_update_period, 0.5);
        //DebugText("curr_anim_update_time"+i, i+" curr_anim_update_time: "+char.rigged_object().curr_anim_update_time, 0.5);
        int needs_anim_frames = needs_frames[i];
        if(char.controlled || needs_anim_frames==0){
            continue;
        }
        if(char.GetIntVar("tether_id") != -1){
            char.rigged_object().SetAnimUpdatePeriod(2);
            char.SetScriptUpdatePeriod(2);
        } else {
            int period = int(120.0f/(framerate_request[i]*scale));
            period = int(min(10,max(4, period)));
            if(needs_anim_frames == 2){
                period = min(period, 4);
            }
            float dist = distance(char.position, cam_pos);
            if(dist < 10.0f && period > 8) {
                period = 8;
            }
            char.rigged_object().SetAnimUpdatePeriod(period);
            char.SetScriptUpdatePeriod(4);
        }
    }
}

int GetPlayerCharacterID() {
    int num = GetNumCharacters();
    for(int i=0; i<num; ++i){
        MovementObject@ char = ReadCharacter(i);
        if(char.controlled){
            return i;
        }
    }
    return -1;
}

array<int> GetControlledCharacterIDs() {
    array<int> ids;
    int num = GetNumCharacters();
    for(int i=0; i<num; ++i){
        MovementObject@ char = ReadCharacter(i);
        if(char.controlled){
            ids.insertLast(i);
        }
    }
    return ids;
}

void HotspotEnter(string str, MovementObject @mo) {
    if(str == "Stop"){
        level.SendMessage("reset");
    }
}

void HotspotExit(string str, MovementObject @mo) {
}

JSON getArenaSpawns() {
    JSON testValue;

    Log(info,"Starting getArenaSpawns");

    JSONValue jsonArray( JSONarrayValue );

    // Go through and record all possible spawn locations, store them by name
    dictionary spawnLocations; // All the spawn locations map from name to object id
    array<int> @allObjectIds = GetObjectIDs();
    for( uint objectIndex = 0; objectIndex < allObjectIds.length(); objectIndex++ ) {
        Object @obj = ReadObjectFromID( allObjectIds[ objectIndex ] );
        ScriptParams@ params = obj.GetScriptParams();
        if(params.HasParam("Name") && params.GetString("Name") == "arena_spawn" ) {
            if(params.HasParam("LocName") ) {
                string LocName = params.GetString("LocName");
                if( LocName != "" ) {
                    if( spawnLocations.exists( LocName ) ) {
                        DisplayError("Error", "Duplicate spawn location " + LocName );
                    }
                    else {
                        spawnLocations[ LocName ] = allObjectIds[ objectIndex ];
                        jsonArray.append( JSONValue( LocName ) );
                    }
                }
            }
        }
    }

    testValue.getRoot() = jsonArray;

    Log(info,"Done getArenaSpawns");

    return testValue;

}

void SetWindowDimensions(int w, int h)
{
    dialogue.ResizeUpdate(w,h);
    MenuSpace(true);
    imGUI.doScreenResize();

    imGUI.receiveMessage( IMMessage("Settings_refresh") );
    MenuSpace(false);
}

bool DialogueCameraControl() {
    return dialogue.has_cam_control;
}
