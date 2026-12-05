// Host-owned per-mode settings declared by active mods. Apache-2.0.
#include <Online/online.h>
#include <Internal/modloading.h>
#include <JSON/json.h>
#include <random>

namespace {
const ModInstance::LobbySetting* FindModeSetting(const std::string& stored_key, int* team_id = nullptr) {
    const size_t separator = stored_key.find('@');
    int team = 0;
    if (separator != std::string::npos) {
        const std::string suffix = stored_key.substr(separator + 1);
        if (suffix.empty() || suffix.size() > 4 || suffix[0] == '0' ||
            suffix.find_first_not_of("0123456789") != std::string::npos) return nullptr;
        team = std::stoi(suffix);
        if (team > static_cast<int>(LobbyAuthority::kMaxSlots)) return nullptr;
    }
    if (team_id) *team_id = team;
    for (const auto* mod : ModLoading::Instance().GetMods()) {
        if (!mod->IsActive()) continue;
        for (const auto& option : mod->session.lobby_settings)
            if (stored_key.compare(0, separator, option.key) == 0 && (option.placement == "team") == (team != 0)) return &option;
    }
    return nullptr;
}
bool ValidChoice(const ModInstance::LobbySetting* setting, int value, const std::string& mode) {
    return setting && value >= 0 && (setting->IsSeed() || static_cast<size_t>(value) < setting->ChoiceCount(mode == "survival"));
}
}

int Online::NewLobbySeed(int previous) {
    static std::mt19937 generator(std::random_device{}());
    const int seed = std::uniform_int_distribution<int>()(generator);
    return seed == previous ? seed ^ 1 : seed;
}

void Online::RollSurvivalRetrySeed() {
    if (!IsHosting() || !IsSurvivalMode() || !ModeSetting("og-online-survival.randomize_retries")) return;
    mode_settings_[ModeSettingsKey()]["survival_seed"] = NewLobbySeed(ModeSetting("survival_seed"));
    BroadcastLobby();
}

void Online::InitializeLobbySeeds() {
    for (const auto* mod : ModLoading::Instance().GetMods()) {
        if (!mod->IsActive()) continue;
        for (const auto& option : mod->session.lobby_settings) {
            if (!option.IsSeed() || !ModeSettingAvailable(option.modes)) continue;
            auto& settings = mode_settings_[ModeSettingsKey()];
            if (!settings.count(option.key)) settings.emplace(option.key, NewLobbySeed(-1));
        }
    }
}

bool Online::IsCampaignPlayMode() const {
    return !LobbyCampaign().empty() && LobbyMode() != "com-wolfire-arena" &&
        LobbyMode() != "sandbox" && LobbyCampaign() != "com-wolfire-sandbox-levels" && !LobbyBuild();
}

std::string Online::ModeSettingsKey() const { return lobby_build_ ? "build" : lobby_mode_; }
bool Online::ModeSettingAvailable(const std::string& modes) const {
    if (lobby_build_ || lobby_mode_.empty()) return false;
    if (modes.empty()) return true;
    const char* type = IsCTF() ? "ctf" : IsDeathmatch() ? "deathmatch" : IsSurvivalMode() ? "survival" : lobby_mode_ == "com-wolfire-arena" ? "arena" :
                       IsCampaignPlayMode() ? "campaign" : "sandbox";
    // Compare whole comma-separated tokens, also for custom campaign IDs.
    return ("," + modes + ",").find("," + std::string(type) + ",") != std::string::npos;
}
Json::Value Online::LobbyModeSettings() const {
    Json::Value modes(Json::objectValue);
    for (const auto& mode : mode_settings_)
        for (const auto& entry : mode.second)
            if (ValidChoice(FindModeSetting(entry.first), entry.second, mode.first)) modes[mode.first][entry.first] = entry.second;
    return modes;
}
bool Online::ReceiveLobbyModeSettings(const Json::Value& modes, bool validate_only) {
    if (!modes.isObject() || modes.size() > 128) return false;
    decltype(mode_settings_) incoming;
    for (const auto& mode : modes.getMemberNames()) {
        const auto& prefs = modes[mode];
        if (mode.empty() || mode.size() > 256 || !prefs.isObject() || prefs.size() > 1024) return false;
        for (const auto& key : prefs.getMemberNames()) {
            const auto* option = FindModeSetting(key);
            const auto& value = prefs[key];
            if (!value.isInt() || !ValidChoice(option, value.asInt(), mode)) return false;
            incoming[mode][key] = value.asInt();
        }
    }
    if (!validate_only) mode_settings_.swap(incoming);
    return true;
}
int Online::ModeSetting(const std::string& key) const {
    int team;
    const auto* option = FindModeSetting(key, &team);
    if (!option) return 0;
    const int fallback = team && !(team % 2) && option->even_team_default >= 0 ? option->even_team_default : option->default_value;
    const auto mode = mode_settings_.find(ModeSettingsKey());
    if (mode == mode_settings_.end()) return fallback;
    const auto setting = mode->second.find(key);
    if (setting == mode->second.end() || !ValidChoice(option, setting->second, mode->first)) return fallback;
    return setting->second;
}
bool Online::SetModeSetting(const std::string& key, int value, PlayerID actor) {
    actor = ResolveLobbyActor(actor);
    const auto* option = FindModeSetting(key);
    if (!IsActive() || LobbyMigrationBusy() || !IsLobbyHost(actor) || !ValidChoice(option, value, ModeSettingsKey()) ||
        !ModeSettingAvailable(option->modes) || (!LobbyWaiting() && !option->live)) return false;
    if (IsClient()) {
        Json::Value request; request["action"] = "mode_setting"; request["actor"] = actor;
        request["key"] = key; request["value"] = value;
        SubmitLobbyRequest(Json::FastWriter().write(request)); return true;
    }
    if (option->placement == "difficulty") BeforeChallengeRateChange();
    auto& settings = mode_settings_[ModeSettingsKey()];
    settings[key] = value;
    BroadcastLobby(); return true;
}
