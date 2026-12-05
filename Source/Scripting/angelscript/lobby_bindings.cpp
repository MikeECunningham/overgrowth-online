// Local lobby forms and device ownership. Apache-2.0.
#include <Online/local_profiles.h>
#include <Online/host_directory.h>
#include "lobby_bindings.h"
#include <Scripting/angelscript/ascontext.h>
#include <Scripting/angelscript/add_on/scriptarray/scriptarray.h>
#include <Online/online.h>
#include <Online/friendly_progression.h>
#include <Online/session_saves.h>
#include <Online/session_mods.h>
#include <Online/online_utility.h>
#include <Main/engine.h>
#include <GUI/player_menu_context.h>
#include <Internal/config.h>
#include <Internal/modloading.h>
#include <UserInput/input.h>
#include <JSON/json.h>
#include <SDL.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <cstdlib>

namespace {
struct LobbyPlayer {
    unsigned id = 0;
    std::string name;
    int local_index = 0;
    bool local = false;
    bool host = false;
    bool leader = false;
    bool bot = false;
    int bot_ai = 0;
    int bot_difficulty = 0;
    int team = 1;
    int lobby_team = 1;
    int next_team = 0;
    int screen = 0;
    bool connected = true;
    bool placeholder = false;
    bool team_reserved = false;
    std::string slot_uid;
    int slot_index = 0;
};
void ConstructPlayer(void* memory) { new (memory) LobbyPlayer(); }
void CopyPlayer(const LobbyPlayer& source, void* memory) { new (memory) LobbyPlayer(source); }
void DestroyPlayer(void* memory) { static_cast<LobbyPlayer*>(memory)->~LobbyPlayer(); }

using LobbyOption = ModInstance::LobbySetting;
void ConstructOption(void* memory) { new (memory) LobbyOption(); }
void CopyOption(const LobbyOption& option, void* memory) { new (memory) LobbyOption(option); }
void DestroyOption(void* memory) { static_cast<LobbyOption*>(memory)->~LobbyOption(); }

CScriptArray* LobbyOptionsFor(const std::string& placement) {
    auto* engine = asGetActiveContext()->GetEngine();
    auto* options = CScriptArray::Create(engine->GetTypeInfoByDecl("array<LobbyOption>"), asUINT(0));
    const auto* online = Online::Instance();
    for (const auto* mod : ModLoading::Instance().GetMods()) {
        if (!mod->IsActive()) continue;
        for (const auto& option : mod->session.lobby_settings) {
            if (option.placement != placement || !online->ModeSettingAvailable(option.modes)) continue;
            const auto* parent = &option;
            size_t depth = 0;
            while (parent && !parent->depends_on.empty()) {
                const auto& settings = mod->session.lobby_settings;
                auto found = std::find_if(settings.begin(), settings.end(), [&](const LobbyOption& candidate) {
                    return candidate.key == parent->depends_on;
                });
                parent = ++depth <= settings.size() && found != settings.end() && online->ModeSetting(found->key) ? &*found : nullptr;
            }
            if (!parent) continue;
            // InsertLast copies the value. Scripts only see a copy of the manifest.
            options->InsertLast(const_cast<LobbyOption*>(&option));
        }
    }
    return options;
}
CScriptArray* LobbyOptions() { return LobbyOptionsFor(""); }
CScriptArray* TeamOptions() { return LobbyOptionsFor("team"); }
CScriptArray* OptionChoices(const LobbyOption& option) {
    auto* engine = asGetActiveContext()->GetEngine();
    auto* choices = CScriptArray::Create(engine->GetTypeInfoByDecl("array<string>"), asUINT(option.ChoiceCount(Online::Instance()->IsSurvivalMode())));
    for (asUINT i = 0; i < choices->GetSize(); ++i)
        *static_cast<std::string*>(choices->At(i)) = option.choices[i];
    return choices;
}

unsigned MenuLocalPlayer();
unsigned MenuPlayerID() { return Online::Instance()->LobbyPlayerIDForLocalIndex(MenuLocalPlayer()); }
std::string ProfileSeatView(unsigned id) { return LocalProfiles::LobbyView(id, MenuPlayerID()); }
bool ProfileSeatEdit(unsigned id, const std::string& op, const std::string& key, const std::string& value) {
    return Online::Instance()->EditLobbyProfile(id, MenuPlayerID(), op, key, value);
}
int CurrentLocalPlayerIndex() { return static_cast<int>(MenuLocalPlayer()); }
int LeaderInputID() {
    Online* online = Online::Instance();
    const PlayerID leader = online->LocalLobbyLeaderPlayerID();
    for (const auto& player : online->GetLocalPlayerStates())
        if (player.player_id == leader) return Input::Instance()->GetLocalPlayerInputID(player.local_index);
    return Input::Instance()->GetLocalPlayerInputID(0);
}
int HostInputID() {
    Online* online = Online::Instance();
    for (const auto& player : online->GetLocalPlayerStates())
        if (online->IsLobbyHost(player.player_id)) return Input::Instance()->GetLocalPlayerInputID(player.local_index);
    return -1;
}
bool CanManageLocal() { return Online::Instance()->IsLobbyLeader(MenuPlayerID()); }
bool Active() {
    Online* online = Online::Instance();
    return online->IsActive() && online->LobbyWaiting() &&
        (!online->IsClient() || online->LobbyPlayerIDForLocalIndex(0) != LobbyAuthority::InvalidPlayer);
}
bool LocalOnly() { return Online::Instance()->IsLocalOnlySession(); }
bool OpenToNetwork() { return Online::Instance()->OpenLobbyToNetwork(MenuPlayerID()); }
bool IsHost() { return Online::Instance()->IsLobbyHost(MenuPlayerID()); }
unsigned LocalCount() { return std::max(1u, Input::Instance()->GetNumLocalPlayers()); }
int LocalIndex(int actual) { return Input::Instance()->LocalPlayerIndexForInputID(actual); }
bool BeginHost(bool local_only) {
    if (!CanManageLocal() || !Online::Instance()->BeginLobby(local_only)) return false;
    config.GetRef("controller_menu_owner") = 0;
    return true;
}
bool ManageSaves() { return !Online::Instance()->IsActive() || (Online::Instance()->IsHosting() && IsHost()); }
bool SaveCard(int slot) { return ManageSaves() && SessionSaves::Save(slot); }
bool DeleteCard(int slot, const std::string& image) { return ManageSaves() && SessionSaves::Delete(slot, image); }
bool LoadCard(int slot) { return ManageSaves() && SessionSaves::Load(slot); }
bool AddLocal() {
    if (!CanManageLocal()) return false;
    return Online::Instance()->AddLocalLobbyPlayer("") != static_cast<PlayerID>(-1);
}
bool AddBot() { return Online::Instance()->AddLobbyBot("", MenuPlayerID()) != LobbyAuthority::InvalidPlayer; }
bool OpenSlot() { return Online::Instance()->OpenLobbySlot(MenuPlayerID()); }
bool AllowLatecomers() { return Online::Instance()->LobbyAllowLatecomers(); }
bool SetLatecomers(bool allow) { return Online::Instance()->SetLobbyAllowLatecomers(allow, MenuPlayerID()); }
void CloseHostBrowser() { Online::Instance()->CloseHostBrowser(); }
bool AutoAdmission() { return Online::Instance()->LobbyAutoAdmission(); }
bool SetAutoAdmission(bool automatic) { return Online::Instance()->SetLobbyAutoAdmission(automatic, MenuPlayerID()); }
bool SetSlotPlayer(unsigned slot, bool player) { return Online::Instance()->SetLobbySlotPlayer(slot, player, MenuPlayerID()); }
bool SwapSlots(unsigned first, unsigned second) { return Online::Instance()->SwapLobbySlots(first, second, MenuPlayerID()); }
bool CanRename(unsigned id) { return Online::Instance()->CanRenameLobbyPlayer(id, MenuPlayerID()); }
bool CanStart() {
    Online* online = Online::Instance();
    if (!IsHost() || !online->LobbyWaiting() || online->LobbyMap().empty() || online->LobbyMigrationBusy()) return false;
    const auto players = online->GetPlayerStates();
    for (const auto& peer : online->GetPeers()) {
        bool found = false;
        for (const auto& player : players) found = found || player.peer_id == peer.peer_id;
        if (!found) return false;
    }
    return true;
}
bool Start() { return CanStart() && Online::Instance()->StartLobbyGame("", "", false, MenuPlayerID()); }
bool StartRandomMap(const std::string& path) {
    Online* online = Online::Instance();
    return CanStart() && online->LobbyMap().compare(0, 8, "@random:") == 0 && !path.empty() &&
           online->StartLobbyGame(path, online->LobbyCampaign(), online->LobbyBuild(), MenuPlayerID());
}
bool CanLeave() {
    Online* online = Online::Instance();
    // Admission has not assigned a leader yet. The person trying to connect
    // must still be able to cancel instead of waiting for transport timeout.
    return !online->IsActive() || IsHost() || CanManageLocal() ||
        (online->IsClient() && online->LobbyPlayerIDForLocalIndex(0) == LobbyAuthority::InvalidPlayer);
}
bool TryLeave() {
    if (!CanLeave()) return false;
    // Explicit Leave must also cancel a handoff while it is between sessions.
    Online::Instance()->QueueStopMultiplayer();
    return true;
}
void Leave() { TryLeave(); }
std::string Mode() { return Online::Instance()->LobbyMode(); }
std::string Campaign() { return Online::Instance()->LobbyCampaign(); }
std::string Map() { return Online::Instance()->LobbyMap(); }
int LobbySaveSlot() { return Online::Instance()->LobbySaveSlot(); }
int ModeSetting(const std::string& key) { return Online::Instance()->ModeSetting(key); }
int TeamModeSetting(const std::string& key, int team) {
    return Online::Instance()->ModeSetting(key + "@" + std::to_string(team));
}
bool SetTeamModeSetting(const std::string& key, int team, int value) {
    return Online::Instance()->SetModeSetting(key + "@" + std::to_string(team), value, MenuPlayerID());
}
bool SetModeSetting(const std::string& key, int value) { return Online::Instance()->SetModeSetting(key, value, MenuPlayerID()); }
bool Build() { return Online::Instance()->LobbyBuild(); }
bool HonourMode() { return Online::Instance()->LobbyHonourMode(); }
bool SetHonourMode(bool enabled) { return Online::Instance()->SetLobbyHonourMode(enabled, MenuPlayerID()); }
bool AllowAllPause() { return Online::Instance()->LobbyAllowAllPause(); }
bool ForceTeams() { return Online::Instance()->LobbyForceTeams(); }
std::string CampaignTeamAffiliation(int team) { return Online::Instance()->CampaignTeamAffiliation(team); }
bool SetForceTeams(bool force) { return Online::Instance()->SetLobbyForceTeams(force, MenuPlayerID()); }
bool HostControlsTeams() { return Online::Instance()->LobbyHostControlsTeams(); }
bool SetHostControlsTeams(bool controls) { return Online::Instance()->SetLobbyHostControlsTeams(controls, MenuPlayerID()); }
bool CanSetTeam(unsigned id) { return Online::Instance()->CanSetLobbyTeam(id, MenuPlayerID()); }
bool CanSetHandicap(unsigned id) { return FriendlyProgression::CanSetHandicap(MenuPlayerID(), id); }
bool SetHandicap(unsigned id, bool enabled) { return FriendlyProgression::SetHandicap(MenuPlayerID(), id, enabled); }
bool CanPromoteHost(unsigned id) { return Online::Instance()->CanPromoteLobbyHost(id, MenuPlayerID()); }
bool PromoteHost(unsigned id) { return Online::Instance()->PromoteLobbyHost(id, MenuPlayerID()); }
bool CanPromoteLeader(unsigned id) { return Online::Instance()->CanPromoteLobbyLeader(id, MenuPlayerID()); }
bool PromoteLeader(unsigned id) { return Online::Instance()->PromoteLobbyLeader(id, MenuPlayerID()); }
std::string MigrationStatus() { return Online::Instance()->LobbyMigrationStatus(); }
bool MigrationBusy() { return Online::Instance()->LobbyMigrationBusy(); }
int AssignedTeam(int avatar) { return Online::Instance()->AssignedModeTeam(avatar); }
int ApplyRespawnTeam(int avatar) {
    Online* online = Online::Instance();
    PlayerState seat;
    if (avatar >= 0 && online->IsHosting() && online->TryGetPlayerState(seat, avatar))
        online->CommitRespawnTeam(seat.player_id);
    return online->AssignedModeTeam(avatar);
}
bool AssignTeams(const CScriptArray& avatars, const CScriptArray& teams) {
    if (!Online::Instance()->IsHosting() || avatars.GetSize() != teams.GetSize()) return false;
    std::vector<std::pair<ObjectID, int>> assignments;
    for (asUINT i = 0; i < avatars.GetSize(); ++i)
        assignments.emplace_back(*static_cast<const int*>(avatars.At(i)), *static_cast<const int*>(teams.At(i)));
    return Online::Instance()->AssignModeTeams(assignments);
}
bool SetSelection(const std::string& mode, const std::string& campaign, const std::string& map, bool build) {
    return Online::Instance()->SetLobbySelection(mode, campaign, map, build, MenuPlayerID());
}
bool SetName(unsigned id, const std::string& name) {
    if (!Online::Instance()->RenameLobbyPlayer(id, name, MenuPlayerID())) return false;
    for (const auto& p : Online::Instance()->GetLocalPlayerStates()) {
        if (p.player_id == id && p.local_index == 0) config.GetRef("playername") = name;
    }
    return true;
}
bool SetRespawnTeam(unsigned id, int team) { return Online::Instance()->SetLobbyTeam(id, team, MenuPlayerID(), true); }
bool SetTeam(unsigned id, int team) { return Online::Instance()->SetLobbyTeam(id, team, MenuPlayerID()); }
int AIStyle() { return Online::Instance()->LobbyAIStyle(); }
bool SetAIStyle(int choice) { return Online::Instance()->SetLobbyAIStyle(LobbyAuthority::InvalidPlayer, choice, MenuPlayerID()); }
bool SetBotAIStyle(unsigned id, int choice) { return id != LobbyAuthority::InvalidPlayer && Online::Instance()->SetLobbyAIStyle(id, choice, MenuPlayerID()); }
bool BotUsesPvP(unsigned id) { return Online::Instance()->LobbyBotUsesPvP(id); }
bool SetBotDifficulty(unsigned id, int choice) { return Online::Instance()->SetLobbyBotDifficulty(id, choice, MenuPlayerID()); }
bool SetScreen(unsigned id, int screen) { return CanManageLocal() && Online::Instance()->SetLobbyScreen(id, screen, MenuPlayerID()); }
bool SetAllowAllPause(bool allowed) { return Online::Instance()->SetLobbyAllowAllPause(allowed, MenuPlayerID()); }
bool CanRemove(unsigned id) { return Online::Instance()->CanRemoveLobbyPlayer(id, MenuPlayerID()); }
bool Remove(unsigned id) { return CanRemove(id) && Online::Instance()->RemoveLobbyPlayer(id, MenuPlayerID()); }
bool EndGame() { return Online::Instance()->EndLobbyGame(MenuPlayerID()); }
bool join_input_enabled = true;
void SetJoinInputEnabled(bool enabled) { join_input_enabled = enabled; }

unsigned MenuLocalPlayer() {
    if (const auto* menu = PlayerMenuUI::Current()) return static_cast<unsigned>(std::max(0, menu->local_index));
    Engine* engine = Engine::Instance();
    if (engine->current_engine_state_.type != kEngineScriptableUIState && engine->current_menu_player >= 0) {
        const int logical = Input::Instance()->LocalPlayerIndexForInputID(engine->current_menu_player);
        if (logical >= 0) return static_cast<unsigned>(logical);
    }
    // controller.as stores the logical owner, unlike the engine's actual
    // input ID. These differ after removing a seat or allocating remote slots.
    const int count = std::max(1u, Input::Instance()->GetNumLocalPlayers());
    return static_cast<unsigned>(std::max(0, std::min(count - 1, config["controller_menu_owner"].toNumber<int>())));
}
int CurrentInputID() { return Input::Instance()->GetLocalPlayerInputID(MenuLocalPlayer()); }
bool MultipleHumans() { return Online::Instance()->HasMultipleLobbyHumans(); }
bool CanPause() {
    const unsigned local = MenuLocalPlayer();
    Online* online = Online::Instance();
    return online->IsActive() ? (online->LobbyAllowAllPause() || online->IsLobbyHost(online->LobbyPlayerIDForLocalIndex(local))) : local == 0;
}
bool SetPaused(bool paused) {
    if (!CanPause()) return false;
    if (Online::Instance()->IsActive()) return Online::Instance()->RequestPause(MenuLocalPlayer(), paused);
    Engine::Instance()->user_paused = paused;
    Engine::Instance()->CommitPause();
    return true;
}

std::vector<PlayerState> Players() {
    auto players = Online::Instance()->IsActive() ? Online::Instance()->GetPlayerStates() : Online::Instance()->GetLocalPlayerStates();
    std::sort(players.begin(), players.end(), [](const PlayerState& a, const PlayerState& b) {
        if (a.is_bot != b.is_bot) return !a.is_bot;
        if (a.is_bot) return a.player_id < b.player_id;
        if (a.peer_id != b.peer_id) return a.peer_id == 255 || (b.peer_id != 255 && a.peer_id < b.peer_id);
        return a.local_index < b.local_index;
    });
    return players;
}
CScriptArray* PlayerArray() {
    asIScriptEngine* engine = asGetActiveContext()->GetEngine();
    CScriptArray* array = CScriptArray::Create(engine->GetTypeInfoByDecl("array<LobbyPlayer>"), static_cast<asUINT>(0));
    Online* online = Online::Instance();
    const auto players = Players();
    auto slots = online->IsActive() ? online->GetLobbySlots() : std::vector<LobbySlot>{};
    if (slots.empty()) for (const auto& player : players) {
        LobbySlot slot; slot.id = player.player_id; slot.name = player.playername; slot.team = player.team;
        slot.is_bot = player.is_bot; slot.order = static_cast<uint32_t>(slots.size() + 1); slots.push_back(slot);
    }
    for (const auto& slot : slots) {
        LobbyPlayer row;
        row.id = slot.id; row.slot_uid = slot.uid; row.slot_index = static_cast<int>(slot.order);
        row.team_reserved = slot.team_reserved;
        row.name = slot.name; row.team = row.lobby_team = slot.team; row.bot = slot.is_bot;
        row.bot_ai = int(slot.bot_ai);
        row.bot_difficulty = int(slot.bot_difficulty);
        row.next_team = slot.next_team;
        const auto occupied = std::find_if(players.begin(), players.end(), [&slot](const PlayerState& p) { return p.player_id == slot.id; });
        row.placeholder = occupied == players.end();
        row.connected = !row.placeholder && occupied->connected;
        row.local_index = -1;
        if (!row.placeholder) {
            const auto& player = *occupied;
            row.name = player.playername; row.local_index = player.is_bot ? -1 : static_cast<int>(player.local_index);
            row.local = !player.is_bot && player.peer_id == online->LocalPeerID();
            row.host = !player.is_bot && online->IsLobbyHost(player.player_id);
            row.leader = !player.is_bot && online->IsLobbyLeader(player.player_id);
            const int assigned = online->AssignedModeTeam(player.object_id);
            row.team = !online->LobbyWaiting() ? (assigned > 0 ? assigned : online->UsesLobbyTeams() ? player.team : 1) : player.team;
            row.screen = row.local ? player.screen : 0;
        }
        array->InsertLast(&row);
    }
    return array;
}
unsigned Revision() {
    std::ostringstream state;
    state << Mode() << '|' << Campaign() << '|' << Map() << '|' << Build() << '|' << AllowAllPause() << '|' << HonourMode() << '|' << AIStyle() << '|' << ForceTeams()
          << '|' << HostControlsTeams() << '|' << MigrationStatus() << '|' << MigrationBusy() << '|' << Online::Instance()->LobbySaveSlot();
    for (const auto& player : Players()) {
        state << '|' << player.player_id << ':' << player.peer_id << ':' << player.local_index << ':' << player.playername
              << ':' << player.team << ':' << player.screen << ':' << player.connected << ':' << Online::Instance()->IsLobbyHost(player.player_id)
              << ':' << Online::Instance()->IsLobbyLeader(player.player_id) << ':' << Online::Instance()->AssignedModeTeam(player.object_id) << ':' << player.is_bot;
    }
    state << '|' << Online::Instance()->LobbyAutoAdmission() << '|' << AllowLatecomers();
    for (const auto& slot : Online::Instance()->GetLobbySlots()) state << '|' << slot.id << ':' << slot.uid << ':' << slot.name << ':' << slot.team << ':' << slot.is_bot << ':' << int(slot.bot_difficulty) << ':' << int(slot.bot_ai) << ':' << slot.next_team;
    return static_cast<unsigned>(std::hash<std::string>()(state.str()));
}

std::string DeviceIdentity(SDL_Joystick* joystick) {
    char guid[64] = {};
    SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(joystick), guid, sizeof(guid));
    std::string key = guid;
    const char* name = SDL_JoystickName(joystick);
    if (name) key += std::string("|") + name;
#if SDL_VERSION_ATLEAST(2, 0, 14)
    const char* serial = SDL_JoystickGetSerial(joystick);
    if (serial && *serial) return key + "|serial:" + serial;
#endif
#if SDL_VERSION_ATLEAST(2, 24, 0)
    const char* path = SDL_JoystickPath(joystick);
    if (path && *path) {
#if defined(__linux__)
        // /dev/input/eventN changes on a reconnect. The USB topology behind it
        // stays stable; discard the kernel's input/inputNN instance suffix.
        const std::string device(path);
        const size_t slash = device.find_last_of('/');
        if (device.compare(0, 11, "/dev/input/") == 0 && slash != std::string::npos) {
            const std::string sysfs = "/sys/class/input/" + device.substr(slash + 1) + "/device";
            char* resolved = realpath(sysfs.c_str(), nullptr);
            if (resolved) {
                std::string physical(resolved); free(resolved);
                const size_t input_node = physical.find("/input/input");
                if (input_node != std::string::npos) physical.resize(input_node);
                // HID's .000N device-instance suffix also changes on replug.
                const size_t usb_hid = physical.rfind("/0003:");
                if (usb_hid != std::string::npos) physical.resize(usb_hid);
                key += "|port:" + physical;
            }
        }
        // If the platform has no stable identity, GUID/name plus an unclaimed
        // remembered slot still restores a lone reconnected pad reliably.
#else
        key += std::string("|path:") + path;
#endif
    }
#endif
    return key;
}
struct JoinedDevice { std::string identity; int local = -1; };
std::map<int, JoinedDevice> joined_devices;
std::map<std::string, std::vector<int>> remembered_slots;
// Captured at button activation, before network connection or text-entry delays.
int role_controller = -1;
std::string role_controller_identity;
bool role_device_pending = false;
void CaptureRoleDevice(bool keep_choice, bool keyboard_submit) {
    if (Online::Instance()->IsActive() || (keep_choice && role_device_pending)) return;
    auto* input = Input::Instance();
    ImGuiContext* gui = ImGui::GetCurrentContext();
    const bool pad = !keyboard_submit && gui && gui->NavActivateId != 0 &&
        gui->NavActivateId == gui->LastItemData.ID && gui->NavInputSource == ImGuiInputSource_Gamepad;
    role_controller = -1;
    role_controller_identity.clear();
    if (pad) {
        uint64_t newest = 0;
        for (const auto& entry : input->GetOpenJoysticks()) {
            const auto& joystick = entry.second.GetConst().joystick;
            if (joystick.GetButtonDown("menu_return") > 0.5f && joystick.LastMenuPress() >= newest) {
                newest = joystick.LastMenuPress();
                role_controller = entry.first;
                role_controller_identity = DeviceIdentity(entry.second.GetConst().sdl_joystick);
            }
        }
    }
    role_device_pending = true;
    Online::Instance()->ResetLocalPartyForRole();
    config.GetRef("controller_menu_owner") = 0;
}
std::set<int> joining_buttons_held;
struct DeviceProfile { std::string name; std::map<std::string, std::string> settings; };
std::map<std::string, DeviceProfile> removed_device_profiles;
bool was_world = false;
int world_primary_device = -1;
int previous_button_instance = -1;
float previous_button_time = 0.0f;
bool used_lobby_context = false;
void NotifyDevice(unsigned local_index, bool connected) {
    Online* online = Online::Instance();
    if (!online->IsActive()) return;
    for (const auto& player : online->GetLocalPlayerStates()) {
        if (player.local_index != local_index || player.connected == connected) continue;
        Json::Value request;
        request["action"] = "device"; request["id"] = player.player_id; request["connected"] = connected;
        const std::string payload = Json::FastWriter().write(request);
        if (online->IsHosting()) online->ReceiveLobbyControl(255, payload);
        else online->Send<OnlineMessages::LobbyControl>(payload);
    }
}
DeviceProfile SaveDeviceProfile(unsigned index) {
    DeviceProfile profile;
    for (const auto& player : Online::Instance()->GetLocalPlayerStates()) if (player.local_index == index) profile.name = player.playername;
    const std::string prefix = "gamepad_" + std::to_string(index);
    for (const auto& entry : config.map_) {
        if (entry.first.compare(0, prefix.size(), prefix) == 0 && entry.first.size() > prefix.size() &&
            (entry.first[prefix.size()] == '_' || entry.first[prefix.size()] == '['))
            profile.settings[entry.first.substr(prefix.size())] = entry.second.data.str();
    }
    return profile;
}
void RestoreDeviceProfile(const std::string& identity, unsigned index) {
    const auto saved = removed_device_profiles.find(identity);
    if (saved == removed_device_profiles.end()) return;
    const std::string prefix = "gamepad_" + std::to_string(index);
    for (auto it = config.map_.begin(); it != config.map_.end();) {
        if (it->first.compare(0, prefix.size(), prefix) == 0 && it->first.size() > prefix.size() &&
            (it->first[prefix.size()] == '_' || it->first[prefix.size()] == '[')) it = config.map_.erase(it);
        else ++it;
    }
    for (const auto& setting : saved->second.settings) config.GetRef(prefix + setting.first) = setting.second;
    Input::Instance()->SetFromConfig(config);
    Input::Instance()->UpdateGamepadLookSensitivity();
    Input::Instance()->UpdateGamepadDeadzone();
}
}

void LocalLobbyPlayerRemoving(unsigned index) {
    const DeviceProfile profile = SaveDeviceProfile(index);
    for (auto& memory : remembered_slots) {
        bool removed = false;
        for (auto it = memory.second.begin(); it != memory.second.end();) {
            if (*it == static_cast<int>(index)) { removed = true; it = memory.second.erase(it); }
            else { if (*it > static_cast<int>(index)) --*it; ++it; }
        }
        if (removed) removed_device_profiles[memory.first] = profile;
    }
    for (auto it = joined_devices.begin(); it != joined_devices.end();) {
        if (it->second.local == static_cast<int>(index)) {
            removed_device_profiles[it->second.identity] = profile;
            Input::Instance()->BindLocalJoystick(it->first, -1);
            joining_buttons_held.erase(it->first);
            it = joined_devices.erase(it);
        } else { if (it->second.local > static_cast<int>(index)) --it->second.local; ++it; }
    }
}

void UpdateLocalLobbyInput() {
    Online* online = Online::Instance();
    Input* input = Input::Instance();
    const bool lobby = online->IsActive() && online->LobbyWaiting();
    Engine* engine = Engine::Instance();
    const bool world = engine->IsLevelLoaded() || engine->current_engine_state_.type == kEngineLevelState ||
        engine->current_engine_state_.type == kEngineEditorLevelState;
    static bool scaling_adoption_blocked = false;
    static bool had_session = false;
    if (!engine->IsLevelLoaded()) scaling_adoption_blocked = false;
    else if ((had_session && !online->IsActive()) || online->IsAwaitingShutdown()) scaling_adoption_blocked = true;
    if (!scaling_adoption_blocked && online->CanAdoptLocalSession() && engine->IsLevelLoaded() && (online->DifficultyScalingEnabled() || LocalProfiles::HasPrimary())) {
        online->EnsureLocalSession();  // Solo scaling and a chosen profile use the private simulation.
    }
    // Explicit Leave must finish its transition out of this world before the
    // automatic solo fallback is allowed to create another private session.
    if ((had_session || used_lobby_context) && !online->online_session && !world && !online->LobbyMigrationBusy()) {
        used_lobby_context = false;
        joined_devices.clear();
        remembered_slots.clear();
        joining_buttons_held.clear();
        online->ResetLocalPartyForRole();
        input->SetUpForXPlayers(0);
        config.GetRef("controller_menu_owner") = 0;
    }
    had_session = online->online_session != nullptr;
    if (world && !was_world) {
        world_primary_device = previous_button_time > input->last_keyboard_event_time &&
            previous_button_time > input->last_mouse_event_time ? previous_button_instance : -1;
    }
    was_world = world;
    previous_button_instance = input->LastControllerButtonInstance();
    previous_button_time = input->LastControllerButtonTime();
    const auto pad_presses = input->TakeControllerJoinPresses();
    const bool keyboard_join = input->KeyboardJoinPressed();  // consume stale menu presses too
    if (!online->IsActive() && !world) return;
    const unsigned local_count = online->IsActive() ? online->LocalLobbyPlayerCount() : std::max(1u, input->GetNumLocalPlayers());
    auto& joysticks = input->GetOpenJoysticks();
    const bool claim_role = role_device_pending && lobby;
    if (claim_role) {
        role_device_pending = false;
        joined_devices.clear();
        remembered_slots.clear();
        joining_buttons_held.clear();
        // A pad may reconnect with a new SDL instance while the address form
        // is open. Reserve its seat even if it is still unplugged here.
        if (role_controller >= 0 && !joysticks.count(role_controller))
            remembered_slots[role_controller_identity].push_back(0);
        input->BindLocalKeyboard(role_controller >= 0 ? -1 : 0);
    }
    used_lobby_context = used_lobby_context || online->IsActive();
    std::set<int> present, occupied;
    for (const auto& entry : joysticks) present.insert(entry.first);
    for (auto it = joined_devices.begin(); it != joined_devices.end();) {
        if (!present.count(it->first) || it->second.local < 0 || static_cast<unsigned>(it->second.local) >= local_count) {
            if (!present.count(it->first) && it->second.local >= 0) NotifyDevice(static_cast<unsigned>(it->second.local), false);
            joining_buttons_held.erase(it->first);
            it = joined_devices.erase(it);
        }
        else { occupied.insert(it->second.local); ++it; }
    }
    for (auto& entry : joysticks) {
        SDL_Joystick* joystick = entry.second->sdl_joystick;
        if (!joystick || !SDL_JoystickGetAttached(joystick)) continue;
        const int instance = entry.first;
        bool down = false;
        for (int button = 0; button < SDL_JoystickNumButtons(joystick); ++button) down = down || SDL_JoystickGetButton(joystick, button) != 0;
        for (int hat = 0; hat < SDL_JoystickNumHats(joystick); ++hat) down = down || SDL_JoystickGetHat(joystick, hat) != SDL_HAT_CENTERED;
        const bool rising = !claim_role && pad_presses.count(instance) != 0;
        auto joined = joined_devices.find(instance);
        if (joined == joined_devices.end()) {
            const std::string identity = DeviceIdentity(joystick);
            int slot = claim_role && instance == role_controller ? 0 : -1;
            // Reconnect already joined seats on the same device. Never steal the keyboard seat.
            if (slot < 0) {
                for (int remembered : remembered_slots[identity]) {
                    if (!occupied.count(remembered) && remembered != input->LocalKeyboardPlayerIndex() &&
                        static_cast<unsigned>(remembered) < local_count) { slot = remembered; break; }
                }
            }
            if (slot < 0 && !online->IsActive() && instance == world_primary_device) {
                const int assigned = input->LocalPlayerIndexForInputID(entry.second->player_input);
                if (assigned >= 0 && !occupied.count(assigned)) slot = assigned;
            }
            if (slot < 0 && (lobby || world) && rising) {
                slot = static_cast<int>(online->LocalLobbyPlayerCount());
                const auto saved = removed_device_profiles.find(identity);
                const std::string name = saved != removed_device_profiles.end() ? saved->second.name : "";
                if (online->AddLocalLobbyPlayer(name) == static_cast<PlayerID>(-1)) slot = -1;
                else RestoreDeviceProfile(identity, static_cast<unsigned>(slot));
            }
            if (slot >= 0) {
                joined_devices[instance] = {identity, slot};
                if (down || rising) joining_buttons_held.insert(instance);
                auto& memory = remembered_slots[identity];
                if (std::find(memory.begin(), memory.end(), slot) == memory.end()) memory.push_back(slot);
                occupied.insert(slot);
                NotifyDevice(static_cast<unsigned>(slot), true);
            } else if (lobby || world || (online->IsActive() && used_lobby_context)) input->BindLocalJoystick(instance, -1);
        }
        joined = joined_devices.find(instance);
        if (joined != joined_devices.end()) input->BindLocalJoystick(instance, joined->second.local);
        // The press that claims/reconnects a controller joins only. A pad
        // which was already auto-assigned its slot can otherwise also activate
        // the lobby's focused Rename/Close button. Consume it until release.
        if (joining_buttons_held.count(instance)) {
            entry.second->joystick.buttons_down_.clear();
            if (!down) joining_buttons_held.erase(instance);
        }
    }
    const bool text_input = ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput;
    if ((lobby || world) && keyboard_join && (!lobby || join_input_enabled) && !text_input && input->LocalKeyboardPlayerIndex() < 0) {
        const unsigned index = online->LocalLobbyPlayerCount();
        if (online->AddLocalLobbyPlayer("Keyboard player") != static_cast<PlayerID>(-1)) {
            input->BindLocalKeyboard(static_cast<int>(index));
            if (ImGui::GetCurrentContext()) {
                ImGui::GetIO().KeysDown[SDLK_RETURN] = false;
                ImGui::GetIO().KeysDown[SDLK_z + 1 + SDLK_KP_ENTER - SDLK_CAPSLOCK] = false;
            }
            SDL_Keysym key = {};
            key.sym = SDLK_RETURN; key.scancode = SDL_SCANCODE_RETURN;
            input->getKeyboard().handleKeyUp(key);
            key.sym = SDLK_KP_ENTER; key.scancode = SDL_SCANCODE_KP_ENTER;
            input->getKeyboard().handleKeyUp(key);
        }
    }
}

void AttachLobby(ASContext* context) {
    context->RegisterObjectType("LobbyOption", sizeof(LobbyOption), asOBJ_VALUE | asGetTypeTraits<LobbyOption>());
    context->RegisterObjectBehaviour("LobbyOption", asBEHAVE_CONSTRUCT, "void f()", asFUNCTION(ConstructOption), asCALL_CDECL_OBJLAST);
    context->RegisterObjectBehaviour("LobbyOption", asBEHAVE_CONSTRUCT, "void f(const LobbyOption &in)", asFUNCTION(CopyOption), asCALL_CDECL_OBJLAST);
    context->RegisterObjectBehaviour("LobbyOption", asBEHAVE_DESTRUCT, "void f()", asFUNCTION(DestroyOption), asCALL_CDECL_OBJLAST);
    context->RegisterObjectMethod("LobbyOption", "LobbyOption &opAssign(const LobbyOption &in)", asMETHODPR(LobbyOption, operator=, (const LobbyOption&), LobbyOption&), asCALL_THISCALL);
    context->RegisterObjectProperty("LobbyOption", "string key", asOFFSET(LobbyOption, key));
    context->RegisterObjectProperty("LobbyOption", "string label", asOFFSET(LobbyOption, label));
    context->RegisterObjectProperty("LobbyOption", "string description", asOFFSET(LobbyOption, description));
    context->RegisterObjectMethod("LobbyOption", "array<string>@ Choices() const", asFUNCTION(OptionChoices), asCALL_CDECL_OBJLAST);
    context->RegisterGlobalFunction("array<LobbyOption>@ LobbyModOptions()", asFUNCTION(LobbyOptions), asCALL_CDECL);
    context->RegisterObjectType("LobbyPlayer", sizeof(LobbyPlayer), asOBJ_VALUE | asGetTypeTraits<LobbyPlayer>());
    context->RegisterObjectBehaviour("LobbyPlayer", asBEHAVE_CONSTRUCT, "void f()", asFUNCTION(ConstructPlayer), asCALL_CDECL_OBJLAST);
    context->RegisterObjectBehaviour("LobbyPlayer", asBEHAVE_CONSTRUCT, "void f(const LobbyPlayer &in)", asFUNCTION(CopyPlayer), asCALL_CDECL_OBJLAST);
    context->RegisterObjectBehaviour("LobbyPlayer", asBEHAVE_DESTRUCT, "void f()", asFUNCTION(DestroyPlayer), asCALL_CDECL_OBJLAST);
    context->RegisterObjectMethod("LobbyPlayer", "LobbyPlayer &opAssign(const LobbyPlayer &in)", asMETHODPR(LobbyPlayer, operator=, (const LobbyPlayer&), LobbyPlayer&), asCALL_THISCALL);
    context->RegisterObjectProperty("LobbyPlayer", "uint id", asOFFSET(LobbyPlayer, id));
    context->RegisterObjectProperty("LobbyPlayer", "string name", asOFFSET(LobbyPlayer, name));
    context->RegisterObjectProperty("LobbyPlayer", "int local_index", asOFFSET(LobbyPlayer, local_index));
    context->RegisterObjectProperty("LobbyPlayer", "bool local", asOFFSET(LobbyPlayer, local));
    context->RegisterObjectProperty("LobbyPlayer", "bool host", asOFFSET(LobbyPlayer, host));
    context->RegisterObjectProperty("LobbyPlayer", "bool leader", asOFFSET(LobbyPlayer, leader));
    context->RegisterObjectProperty("LobbyPlayer", "bool bot", asOFFSET(LobbyPlayer, bot));
    context->RegisterObjectProperty("LobbyPlayer", "int team", asOFFSET(LobbyPlayer, team));
    context->RegisterObjectProperty("LobbyPlayer", "int lobby_team", asOFFSET(LobbyPlayer, lobby_team));
    context->RegisterObjectProperty("LobbyPlayer", "int screen", asOFFSET(LobbyPlayer, screen));
    context->RegisterObjectProperty("LobbyPlayer", "bool connected", asOFFSET(LobbyPlayer, connected));
    context->RegisterObjectProperty("LobbyPlayer", "bool placeholder", asOFFSET(LobbyPlayer, placeholder));
    context->RegisterObjectProperty("LobbyPlayer", "string slot_uid", asOFFSET(LobbyPlayer, slot_uid));
    context->RegisterObjectProperty("LobbyPlayer", "bool team_reserved", asOFFSET(LobbyPlayer, team_reserved));
    context->RegisterObjectProperty("LobbyPlayer", "int slot_index", asOFFSET(LobbyPlayer, slot_index));
    context->RegisterObjectProperty("LobbyPlayer", "int next_team", asOFFSET(LobbyPlayer, next_team));
    context->RegisterObjectProperty("LobbyPlayer", "int bot_ai", asOFFSET(LobbyPlayer, bot_ai));
    context->RegisterObjectProperty("LobbyPlayer", "int bot_difficulty", asOFFSET(LobbyPlayer, bot_difficulty));
#define LOBBY_FN(declaration, function) context->RegisterGlobalFunction(declaration, asFUNCTION(function), asCALL_CDECL)
    LOBBY_FN("void LobbyCaptureRoleDevice(bool keep_choice = false, bool keyboard_submit = false)", CaptureRoleDevice);
    LOBBY_FN("uint ProfileRevision()", LocalProfiles::Revision);
    LOBBY_FN("string ProfileSettingsView()", LocalProfiles::SettingsView);
    LOBBY_FN("string ProfileView(const string &in)", LocalProfiles::View);
    LOBBY_FN("bool ProfileEdit(const string &in,const string &in,const string &in,const string &in)", LocalProfiles::Edit);
    LOBBY_FN("bool ProfileSetModSetting(const string &in,const string &in,int)", LocalProfiles::SetModSetting);
    LOBBY_FN("int ProfileGetModSetting(const string &in,const string &in)", LocalProfiles::GetModSetting);
    LOBBY_FN("string ProfileGetModData(const string &in,const string &in,const string &in)", LocalProfiles::GetData);
    LOBBY_FN("bool ProfileSetModData(const string &in,const string &in,const string &in,const string &in)", LocalProfiles::SetData);
    LOBBY_FN("string LobbyProfileView(uint)", ProfileSeatView);
    LOBBY_FN("bool LobbyProfileEdit(uint,const string &in,const string &in,const string &in)", ProfileSeatEdit);
    LOBBY_FN("string SessionGetModData(const string &in)", SessionMods::GetData);
    LOBBY_FN("bool SessionSetModData(const string &in, const string &in)", SessionMods::SetData);
    LOBBY_FN("bool SessionCanManageSaves()", ManageSaves);
    LOBBY_FN("bool SessionCanSave()", SessionSaves::CanWrite);
    LOBBY_FN("bool SessionSaveExists(int)", SessionSaves::Exists);
    LOBBY_FN("string SessionSaveCard(int,const string &in)", SessionSaves::Card);
    LOBBY_FN("bool SessionDelete(int,const string &in)", DeleteCard);
    LOBBY_FN("bool SessionSave(int)", SaveCard);
    LOBBY_FN("bool SessionLoad(int)", LoadCard);
    LOBBY_FN("string SessionSaveStatus()", SessionSaves::Status);
    LOBBY_FN("bool LobbyActive()", Active); LOBBY_FN("bool LobbyIsHost()", IsHost);
    LOBBY_FN("bool LobbyIsLocalOnly()", LocalOnly); LOBBY_FN("bool LobbyOpenToNetwork()", OpenToNetwork);
    LOBBY_FN("bool LobbyCanManageLocal()", CanManageLocal); LOBBY_FN("bool LobbyBeginHost(bool local_only = false)", BeginHost);
    LOBBY_FN("bool LobbyAddLocalPlayer()", AddLocal); LOBBY_FN("bool LobbyCanStart()", CanStart);
    LOBBY_FN("bool LobbyAddBot()", AddBot); LOBBY_FN("bool LobbyCanRenamePlayer(uint)", CanRename);
    LOBBY_FN("bool LobbyAddSlot()", OpenSlot);
    LOBBY_FN("bool LobbyGetAllowLatecomers()", AllowLatecomers);
    LOBBY_FN("bool LobbySetAllowLatecomers(bool)", SetLatecomers);
    LOBBY_FN("bool LobbySetRespawnTeam(uint,int)", SetRespawnTeam);
    LOBBY_FN("string SavedHostList()", HostDirectory::View);
    LOBBY_FN("string SaveHost(const string &in,const string &in,const string &in)", HostDirectory::Save);
    LOBBY_FN("bool RemoveSavedHost(const string &in)", HostDirectory::Remove);
    LOBBY_FN("void RefreshSavedHosts()", HostDirectory::Refresh);
    LOBBY_FN("void CloseSavedHosts()", CloseHostBrowser);
    LOBBY_FN("bool LobbyGetAutoAdmission()", AutoAdmission); LOBBY_FN("bool LobbySetAutoAdmission(bool)", SetAutoAdmission);
    LOBBY_FN("bool LobbySetSlotPlayer(uint, bool)", SetSlotPlayer); LOBBY_FN("bool LobbySwapSlots(uint, uint)", SwapSlots);
    LOBBY_FN("bool LobbyStartRandomMap(const string &in)", StartRandomMap); LOBBY_FN("bool LobbyStart()", Start); LOBBY_FN("void LobbyLeave()", Leave);
    LOBBY_FN("bool LobbyCanLeave()", CanLeave); LOBBY_FN("bool LobbyTryLeave()", TryLeave);
    LOBBY_FN("int LobbyGetCurrentInputID()", CurrentInputID);
    LOBBY_FN("void LobbyUpdate()", UpdateLocalLobbyInput); LOBBY_FN("uint LobbySnapshotRevision()", Revision);
    LOBBY_FN("array<LobbyPlayer>@ LobbyPlayers()", PlayerArray);
    LOBBY_FN("string LobbyGetMode()", Mode); LOBBY_FN("string LobbyGetCampaign()", Campaign); LOBBY_FN("string LobbyGetMap()", Map);
    LOBBY_FN("int LobbyGetSaveSlot()", LobbySaveSlot);
    LOBBY_FN("array<LobbyOption>@ LobbyTeamOptions()", TeamOptions);
    LOBBY_FN("int LobbyGetTeamSetting(const string &in, int)", TeamModeSetting);
    LOBBY_FN("bool LobbySetTeamSetting(const string &in, int, int)", SetTeamModeSetting);
    LOBBY_FN("int LobbyGetModeSetting(const string &in)", ModeSetting);
    LOBBY_FN("bool LobbySetModeSetting(const string &in, int)", SetModeSetting);
    LOBBY_FN("int LobbyNewSeed(int previous)", Online::NewLobbySeed);
    LOBBY_FN("bool LobbyGetBuildMode()", Build); LOBBY_FN("bool LobbyGetAllowAllPause()", AllowAllPause);
    LOBBY_FN("bool LobbyGetForceTeams()", ForceTeams); LOBBY_FN("bool LobbySetForceTeams(bool)", SetForceTeams);
    LOBBY_FN("string LobbyCampaignTeamAffiliation(int)", CampaignTeamAffiliation);
    LOBBY_FN("bool LobbyGetHostControlsTeams()", HostControlsTeams); LOBBY_FN("bool LobbySetHostControlsTeams(bool)", SetHostControlsTeams);
    LOBBY_FN("bool LobbyCanSetPlayerTeam(uint)", CanSetTeam);
    LOBBY_FN("bool LobbyGetPlayerHandicap(uint)", FriendlyProgression::HasHandicap);
    LOBBY_FN("bool LobbyCanSetPlayerHandicap(uint)", CanSetHandicap);
    LOBBY_FN("bool LobbySetPlayerHandicap(uint, bool)", SetHandicap);
    LOBBY_FN("bool LobbyCanPromoteHost(uint)", CanPromoteHost); LOBBY_FN("bool LobbyPromoteHost(uint)", PromoteHost);
    LOBBY_FN("bool LobbyCanPromoteLeader(uint)", CanPromoteLeader); LOBBY_FN("bool LobbyPromoteLeader(uint)", PromoteLeader);
    LOBBY_FN("uint LobbyCurrentPlayerID()", MenuPlayerID); LOBBY_FN("int LobbyCurrentLocalPlayerIndex()", CurrentLocalPlayerIndex);
    LOBBY_FN("int LobbyGetLocalLeaderInputID()", LeaderInputID);
    LOBBY_FN("int LobbyGetHostInputID()", HostInputID);
    LOBBY_FN("bool LobbyCurrentPlayerIsLeader()", CanManageLocal);
    LOBBY_FN("string LobbyGetMigrationStatus()", MigrationStatus); LOBBY_FN("bool LobbyMigrationBusy()", MigrationBusy);
    LOBBY_FN("int LobbyGetAssignedTeam(int)", AssignedTeam);
    LOBBY_FN("int LobbyApplyRespawnTeam(int)", ApplyRespawnTeam);
    LOBBY_FN("bool LobbyAssignModeTeams(const array<int> &in, const array<int> &in)", AssignTeams);
    LOBBY_FN("bool LobbySetSelection(const string &in, const string &in, const string &in, bool)", SetSelection);
    LOBBY_FN("bool LobbySetPlayerName(uint, const string &in)", SetName);
    LOBBY_FN("bool LobbySetPlayerTeam(uint, int)", SetTeam); LOBBY_FN("bool LobbySetPlayerScreen(uint, int)", SetScreen);
    LOBBY_FN("int LobbyGetAIStyle()", AIStyle);
    LOBBY_FN("bool LobbySetAIStyle(int)", SetAIStyle);
    LOBBY_FN("bool LobbySetBotAIStyle(uint, int)", SetBotAIStyle);
    LOBBY_FN("bool LobbyBotUsesPvP(uint)", BotUsesPvP);
    LOBBY_FN("bool LobbySetBotDifficulty(uint, int)", SetBotDifficulty);
    LOBBY_FN("bool LobbyGetHonourMode()", HonourMode); LOBBY_FN("bool LobbySetHonourMode(bool)", SetHonourMode);
    LOBBY_FN("bool LobbySetAllowAllPause(bool)", SetAllowAllPause);
    LOBBY_FN("bool LobbyCanRemovePlayer(uint)", CanRemove); LOBBY_FN("bool LobbyRemovePlayer(uint)", Remove);
    LOBBY_FN("bool LobbyEndGame()", EndGame); LOBBY_FN("void LobbySetJoinInputEnabled(bool)", SetJoinInputEnabled);
    LOBBY_FN("vec3 LobbyTeamColor(int)", Online::LobbyTeamColor);
    LOBBY_FN("uint GetLocalPlayerCount()", LocalCount); LOBBY_FN("int GetLocalPlayerIndexForInputID(int)", LocalIndex);
    LOBBY_FN("bool LobbyHasMultipleHumans()", MultipleHumans);
    LOBBY_FN("bool LobbyCanPause()", CanPause); LOBBY_FN("bool LobbySetPaused(bool)", SetPaused);
#undef LOBBY_FN
}
