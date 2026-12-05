// The host sends transitions, never snapshots: loading or joining a game is silent.
enum FlagAlert { took_flag, lost_flag, scored_flag, conceded_flag, dropped_flag, returned_flag }
const array<string> flag_sounds = {
    "Data/Sounds/lugaru/consolesuccess.ogg", "Data/Sounds/lugaru/consolefail.ogg",
    "Data/Sounds/versus/fight_win2.xml", "Data/Sounds/versus/fight_lose2.xml",
    "Data/Sounds/lugaru/consolefail.ogg", "Data/Sounds/lugaru/consolesuccess.ogg"
};
array<int> flag_alerts;
float next_alert = 0;
void FlagEvent(const string &in event, int owner, int other = -1) {
    level.SendMessage("ohl ctf_flag " + event + " " + owner + " " + other);
}
int TeamAlert(const string &in event, int viewer, int owner, int other) {
    if (event == "take") return viewer == owner ? int(lost_flag) : viewer == other ? int(took_flag) : -1;
    if (event == "score") return viewer == owner ? int(conceded_flag) : viewer == other ? int(scored_flag) : -1;
    if (event == "drop" && viewer == owner) return dropped_flag;
    if (event == "return" && viewer == owner) return returned_flag;
    return -1;
}
void QueueFlagAlerts(const string &in msg) {
    array<string>@ parts = msg.split(" ");
    if (parts.length() != 5 || parts[0] != "ohl" || parts[1] != "ctf_flag") return;
    array<PlayerState>@ seats = GetPlayerStates();
    array<LobbyPlayer>@ locals = LobbyPlayers();
    array<int> cues;
    for (uint i=0; i<locals.length(); ++i) {
        if (!locals[i].local || locals[i].bot) continue;
        int seat = SeatIndex(seats,locals[i].id);
        if (seat < 0) continue;
        int cue = TeamAlert(parts[2],Team(seats[seat]),atoi(parts[3]),atoi(parts[4]));
        if (cue >= 0 && cues.find(cue) < 0) cues.insertLast(cue);
    }
    // Different teams sharing one set of speakers hear both perspectives once.
    for (uint i=0; i<cues.length(); ++i) flag_alerts.insertLast(cues[i]);
}
void PlayFlagAlerts() {
    if (flag_alerts.isEmpty() || the_time < next_alert) return;
    int cue = flag_alerts[0]; flag_alerts.removeAt(0);
    if (cue == scored_flag || cue == conceded_flag) PlaySoundGroup(flag_sounds[cue],0.55f);
    else {
        int handle = PlaySound(flag_sounds[cue]);
        SetSoundGain(handle,0.50f);
        SetSoundPitch(handle, cue == dropped_flag ? 0.68f : cue == returned_flag ? 1.55f : 1.0f);
    }
    next_alert = the_time + 0.32f;
}
