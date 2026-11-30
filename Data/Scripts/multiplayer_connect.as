// Connection methods share one form; role selection lives one step above it.
// License: Apache-2.0.
#include "menu_common.as"
#include "multiplayer_menu_style.as"
#include "music_load.as"

MusicLoad ml("Data/Music/menu.xml");
IMGUI@ imGUI;
string address;
string notice;
bool focus_connect = true;
bool editing_host = false, confirm_remove = false;
string previous_host, host_label;
JSONValue host_rows;
float host_read_timer = 0.0f;

void ReadSavedHosts() {
    JSON list; list.parseString(SavedHostList()); host_rows = list.getRoot();
    host_read_timer = 0.0f;
}
void CloseHostEditor() {
    editing_host = confirm_remove = false;
    previous_host = host_label = notice = "";
}

bool HasFocus() { return false; }
bool CanGoBack() {
    if(HasPopup()) {
        RemovePopup();
        return false;
    }
    if(editing_host) { CloseHostEditor(); return false; }
    return true;
}

void Initialize() {
    ClearControllerItems();
    focus_connect = true;
    SetControllerPlayer(0);
    @imGUI = CreateIMGUI();
    imGUI.setup();
    setBackGround();
    PlaySong("overgrowth_main");
    address = GetConfigValueString("last_ip");
    CloseHostEditor();
    RefreshSavedHosts();
    ReadSavedHosts();
}

void Dispose() { CloseSavedHosts(); ClearControllerItems(); imGUI.clear(); }
void Update() {
    if(HasPopup()) {
        UpdateController();
        imGUI.update();
        return;
    }
    host_read_timer += time_step;
    if(host_read_timer >= 0.3f) ReadSavedHosts();
    UpdateKeyboardMouse();
    imGUI.update();
    if(GetInputPressed(0, "menu_cancel") && !ImGui_IsAnyItemActive()) {
        if(editing_host) CloseHostEditor(); else this_ui.SendCallback("back");
    }
}
void Resize() { imGUI.doScreenResize(); setBackGround(); }
void ScriptReloaded() { Dispose(); Initialize(); }
void Draw() {}
void Init(string str) {}

void Connect(bool keyboard_submit) {
    if(address == "") {
        notice = "Enter the host's address first.";
        return;
    }
    SetConfigValueString("last_ip", address);
    SaveConfig();
    LobbyCaptureRoleDevice(true, keyboard_submit);
    Online_Connect(address);
    this_ui.SendCallback("multiplayer_menu_connecting.as");
}

void DrawSavedHosts(float scale) {
    ImGui_Text("Saved hosts");
    ImGui_SameLine();
    if(ImGui_Button("Refresh")) { RefreshSavedHosts(); ReadSavedHosts(); }
    if(host_rows.size() == 0) {
        ImGui_TextWrapped("Hosts you join appear here. You can also save an address before connecting.");
        return;
    }
    for(uint i = 0; i < host_rows.size(); ++i) {
        JSONValue host = host_rows[i];
        string endpoint = host["address"].asString(), label = host["name"].asString(), state = host["state"].asString();
        ImGui_PushID(endpoint);
        ImGui_Separator();
        float w = ImGui_GetContentRegionAvailWidth();
        if(MPButton(label + "###join", vec2(max(100.0f, w - 80.0f * scale), 32.0f * scale))) {
            address = endpoint;
            Connect(false);
        }
        ImGui_SameLine();
        if(ImGui_Button("Edit")) {
            editing_host = true; previous_host = endpoint; host_label = label; address = endpoint;
            notice = ""; confirm_remove = false;
        }
        if(label != endpoint) ImGui_TextWrapped(endpoint);
        string detail;
        if(state == "online") {
            int count = host["players"].asInt(), open = host["open"].asInt();
            detail = (host["waiting"].asBool() ? "In lobby" : "In game") + "  |  " + count + (count == 1 ? " player" : " players");
            if(!host["automatic"].asBool()) detail += "  |  " + open + (open == 1 ? " open slot" : " open slots");
            else if(host["waiting"].asBool() || host["late"].asBool()) detail += "  |  Drop-ins open";
            if(!host["late"].asBool()) detail += host["waiting"].asBool() ? "  |  Closes at start" : "  |  Late joining closed";
        } else if(state == "unknown") detail = "Online  |  Status unavailable";
        else detail = state == "offline" ? "No response" : "Checking...";
        if(host.isMember("ping")) detail += (host["estimated_ping"].asBool() ? "  |  ~" : "  |  ") + host["ping"].asInt() + " ms";
        ImGui_PushStyleColor(ImGuiCol_Text, state == "online" ? vec4(0.67f, 0.86f, 0.69f, 1) : vec4(0.82f, 0.77f, 0.69f, 1));
        ImGui_TextWrapped(detail);
        ImGui_PopStyleColor();
        ImGui_PopID();
    }
}

void DrawGUI() {
    imGUI.render();
    if(HasPopup()) {
        return;
    }
    MPStyleBegin();
    float sw = float(GetScreenWidth());
    float sh = float(GetScreenHeight());
    float width = min(760.0f, sw - 48.0f);
    float scale = sh >= 1000.0f ? 1.2f : 1.0f;
    ImGui_SetNextWindowPos(vec2((sw - width) * 0.5f, sh * 0.05f), ImGuiSetCond_Always);
    ImGui_SetNextWindowSize(vec2(width, sh * 0.90f), ImGuiSetCond_Always);
    ImGui_PushStyleVar(ImGuiStyleVar_WindowPadding, sh < 650.0f ? vec2(14, 10) : vec2(24, 20));
    ImGui_PushStyleVar(ImGuiStyleVar_ItemSpacing, sh < 650.0f ? vec2(8, 6) : vec2(12, 10));
    ImGui_Begin("Connect to a host", ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar);
    if(focus_connect) ImGui_SetWindowFocus();
    MPWindowScale(scale);
    MPPanelBackground();
    MPHeading("Connect to a host", 50.0f);
    if(editing_host) {
        ImGui_Text("Host name");
        ImGui_PushItemWidth(-1.0f);
        ImGui_InputText("##host_name", host_label, 96);
        ImGui_PopItemWidth();
    }
    ImGui_Text("Hostname or IP address");
    ImGui_PushItemWidth(-1.0f);
    bool enter = ImGui_InputText("##host_address", address, 260, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui_PopItemWidth();
    if(editing_host) {
        if(ImGui_Button("Save host") || enter) {
            notice = SaveHost(previous_host, host_label, address);
            if(notice == "") { CloseHostEditor(); ReadSavedHosts(); }
        }
        ImGui_SameLine();
        if(ImGui_Button("Cancel")) CloseHostEditor();
        if(previous_host != "") {
            ImGui_SameLine();
            if(ImGui_Button(confirm_remove ? "Confirm remove" : "Remove host")) {
                if(!confirm_remove) confirm_remove = true;
                else if(RemoveSavedHost(previous_host)) { CloseHostEditor(); ReadSavedHosts(); }
                else notice = "Could not remove this host.";
            }
        }
    } else {
        if(MPButton("Connect", vec2(ImGui_GetContentRegionAvailWidth() * 0.62f, 40.0f * scale)) || enter) Connect(enter);
        if(focus_connect) {
            ImGui_SetItemDefaultFocus();
            ImGui_SetKeyboardFocusHere(-1);
            focus_connect = false;
        }
        ImGui_SameLine();
        if(MPButton("Save address", vec2(-1.0f, 40.0f * scale))) {
            editing_host = true; previous_host = host_label = notice = ""; confirm_remove = false;
        }
    }
    if(notice != "") {
        ImGui_TextColored(vec4(1.0f, 0.65f, 0.4f, 1.0f), notice);
    }
    ImGui_Separator();
    if(!editing_host) {
        ImGui_BeginChild("host_list", vec2(0.0f, -52.0f * scale), true, ImGuiWindowFlags_NavFlattened);
        DrawSavedHosts(scale);
        ImGui_EndChild();
    }
    float button_w = (ImGui_GetContentRegionAvailWidth() - 24.0f) / 3;
    if(MPButton("Back", vec2(button_w, 40.0f * scale))) this_ui.SendCallback("back");
    ImGui_SameLine();
    if(MPButton("Browse games", vec2(button_w, 40.0f * scale))) this_ui.SendCallback("multiplayer_browser.as");
    ImGui_SameLine();
    if(MPButton("Steam friends", vec2(-1.0f, 40.0f * scale))) this_ui.SendCallback("multiplayer_join_friend.as");
    ImGui_End();
    ImGui_PopStyleVar(2);
    MPStyleEnd();
}
