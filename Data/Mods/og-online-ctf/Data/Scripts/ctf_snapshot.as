JSONValue PackVec(vec3 v) {
    JSONValue a(JSONarrayValue); a.append(JSONValue(v.x)); a.append(JSONValue(v.y)); a.append(JSONValue(v.z)); return a;
}
vec3 UnpackVec(JSONValue a) { return vec3(a[0].asFloat(), a[1].asFloat(), a[2].asFloat()); }
JSONValue PackInts(const array<int> &in values) {
    JSONValue a(JSONarrayValue); for (uint i = 0; i < values.length(); ++i) a.append(JSONValue(values[i])); return a;
}
void Publish(bool saving = false) {
    JSON json; JSONValue s;
    s["map"] = JSONValue(GetCurrLevelRelPath()); s["round"] = JSONValue(current_round);
    s["teams"] = PackInts(teams); s["roles"] = PackInts(roles); s["remaining"] = JSONValue(max(0.0f, remaining));
    s["advancing"] = JSONValue(objectives_advancing && CompetitiveRoundLive());
    if (saving) s["director"] = DirectorMemory();
    s["sites"] = JSONValue(JSONarrayValue);
    for (uint i = 0; i < sites.length(); ++i) {
        Site@ site = sites[i]; JSONValue row;
        row["team"] = JSONValue(site.team); row["kind"] = JSONValue(site.kind); row["pos"] = PackVec(site.pos);
        row["reach"] = JSONValue(site.reach); row["zone"] = JSONValue(site.zone); row["field"] = JSONValue(site.field); row["pillar"] = JSONValue(site.pillar);
        s["sites"].append(row);
    }
    // Lobby seat IDs can change when the host reassigns slots on the load screen.
    s["slots"] = JSONValue(JSONarrayValue);
    array<LobbyPlayer>@ roster = LobbyPlayers();
    for (uint i = 0; i < roster.length(); ++i) {
        JSONValue slot; slot["id"] = JSONValue(int(roster[i].id)); slot["uid"] = JSONValue(roster[i].slot_uid);
        s["slots"].append(slot);
    }
    s["flags"] = JSONValue(JSONarrayValue);
    for (uint i = 0; i < flags.length(); ++i) {
        Standard@ f = flags[i]; JSONValue row;
        row["base"] = JSONValue(f.base); row["state"] = JSONValue(int(f.state)); row["seat"] = JSONValue(f.seat);
        row["last_team"] = JSONValue(f.last_team); row["last_bearers"] = PackInts(f.last_bearers);
        row["pos"] = PackVec(f.pos); row["velocity"] = PackVec(f.velocity); row["losses"] = JSONValue(f.losses);
        if (f.returners > 0) {
            row["returners"] = JSONValue(f.returners);
            row["return_progress"] = JSONValue(f.return_progress);
        }
        s["flags"].append(row);
    }
    json.getRoot() = s; snapshot = json.writeString();
    SessionSetModData(mod_id, snapshot); next_publish = the_time + 4;
}
int RestoreSeat(int id, JSONValue saved_slots, const array<LobbyPlayer> &in slots) {
    if (id < 0) return -1;
    for (uint i = 0; i < saved_slots.size(); ++i) {
        JSONValue old = saved_slots[int(i)];
        if (old["id"].asInt() != id) continue;
        for (uint j = 0; j < slots.length(); ++j)
            if (slots[j].slot_uid == old["uid"].asString()) return int(slots[j].id);
    }
    return -1;
}
bool InRange(JSONValue v, double low, double high) {
    return v.isNumeric() && v.asDouble() >= low && v.asDouble() <= high;
}
bool ValidVector(JSONValue v) {
    if (!v.isArray() || v.size() != 3) return false;
    for (int i = 0; i < 3; ++i) if (!InRange(v[i], -1000000, 1000000)) return false;
    return true;
}
bool ValidSavedSlots(JSONValue slots) {
    if (slots.isNull()) return true; // Early objective snapshots predate slot UIDs.
    if (!slots.isArray() || slots.size() > 4096) return false;
    array<int> ids; array<string> uids;
    for (uint i = 0; i < slots.size(); ++i) {
        JSONValue slot = slots[int(i)];
        if (!slot.isObject() || !slot["id"].isInt() || !slot["uid"].isString()) return false;
        int id = slot["id"].asInt(); string uid = slot["uid"].asString();
        if (id < 0 || uid == "" || uid.length() > 96 || ids.find(id) >= 0 || uids.find(uid) >= 0) return false;
        ids.insertLast(id); uids.insertLast(uid);
    }
    return true;
}
bool Restore(const string &in payload, bool remap_slots = false, int expected_round = 0) {
    if (payload == "") return false;
    JSON json; if (!json.parseString(payload)) return false;
    JSONValue s = json.getRoot();
    if (!s.isObject() || !s["map"].isString() || s["map"].asString() != GetCurrLevelRelPath() ||
        !s["round"].isInt() || s["round"].asInt() < 1 || s["round"].asInt() > 7 ||
        (expected_round > 0 && s["round"].asInt() != expected_round) ||
        (!s["advancing"].isNull() && !s["advancing"].isBool()) ||
        !InRange(s["remaining"], 0, time_options[time_options.length()-1]) || !ValidSavedSlots(s["slots"]) ||
        !s["teams"].isArray() || s["teams"].size() == 0 || s["teams"].size() > 255 ||
        !s["roles"].isArray() || s["roles"].size() != s["teams"].size() || !s["sites"].isArray() ||
        s["sites"].size() > 4096 || !s["flags"].isArray() || s["flags"].size() > s["teams"].size()) return false;
    array<int> ids, saved_roles;
    for (uint i = 0; i < s["teams"].size(); ++i) {
        JSONValue team = s["teams"][int(i)], role = s["roles"][int(i)];
        if (!team.isInt() || !role.isInt() || !InRange(team, 1, 4096) || !InRange(role, 0, 2) ||
            ids.find(team.asInt()) >= 0) return false;
        ids.insertLast(team.asInt()); saved_roles.insertLast(role.asInt());
    }
    array<Site@> points; array<Standard@> standards;
    array<int> kinds(ids.length(), 0);
    for (uint i = 0; i < s["sites"].size(); ++i) {
        JSONValue row = s["sites"][int(i)];
        if (!row.isObject() || !row["team"].isInt() || !row["kind"].isInt() || !ValidVector(row["pos"]) ||
            !InRange(row["reach"], 0.15f, 200) || !InRange(row["zone"], 0.15f, 200) ||
            !InRange(row["field"], 0, 200) || !InRange(row["pillar"], 0, 200)) return false;
        Site@ site = Site();
        site.team = row["team"].asInt(); site.kind = row["kind"].asInt();
        int team = ids.find(site.team);
        if (team < 0 || site.kind < 1 || site.kind > 3) return false;
        kinds[team] |= site.kind;
        site.pos = UnpackVec(row["pos"]); site.reach = row["reach"].asFloat(); site.zone = row["zone"].asFloat();
        site.field = row["field"].asFloat(); site.pillar = row["pillar"].asFloat(); points.insertLast(site);
    }
    array<int> owners, carriers;
    for (uint i = 0; i < s["flags"].size(); ++i) {
        JSONValue row = s["flags"][int(i)];
        if (!row.isObject() || !row["base"].isInt() || !row["state"].isInt() ||
            !row["seat"].isInt() || !row["last_team"].isInt() || !row["losses"].isInt() || row["losses"].asInt() < 0 ||
            !row["last_bearers"].isArray() || row["last_bearers"].size() != ids.length() ||
            !ValidVector(row["pos"]) || !ValidVector(row["velocity"])) return false;
        Standard@ f = Standard();
        f.base = row["base"].asInt(); int state = row["state"].asInt();
        if (f.base < 0 || f.base >= int(points.length()) || (points[f.base].kind & 1) == 0 ||
            state < at_base || state > on_ground) return false;
        int owner = points[f.base].team;
        if (owners.find(owner) >= 0) return false;
        owners.insertLast(owner);
        f.state = FlagState(state); f.seat = row["seat"].asInt(); f.last_team = row["last_team"].asInt();
        if (!row["returners"].isNull() || !row["return_progress"].isNull()) {
            if ((state != airborne && state != on_ground) || !row["returners"].isInt() ||
                !InRange(row["returners"],1,4096) || !InRange(row["return_progress"],0,1)) return false;
            f.returners = row["returners"].asInt(); f.return_progress = row["return_progress"].asFloat();
        }
        if (f.last_team != -1 && (f.last_team == owner || ids.find(f.last_team) < 0)) return false;
        for (uint j = 0; j < ids.length(); ++j) {
            JSONValue last = row["last_bearers"][int(j)];
            if (!last.isInt() || last.asInt() < -1) return false;
            f.last_bearers.insertLast(last.asInt());
        }
        if (state == carried) {
            int team = ids.find(f.last_team);
            if (team < 0 || f.seat < 0 || f.last_bearers[team] != f.seat || carriers.find(f.seat) >= 0) return false;
            carriers.insertLast(f.seat);
        } else if (f.seat != -1 || (state == at_base && f.last_team != -1)) return false;
        f.pos = UnpackVec(row["pos"]); f.velocity = UnpackVec(row["velocity"]);
        f.losses = row["losses"].asInt(); standards.insertLast(f);
    }
    for (uint i = 0; i < ids.length(); ++i) {
        int required = saved_roles[i] + 1;
        if (kinds[i] != required || (((required & 1) != 0) != (owners.find(ids[i]) >= 0))) return false;
    }
    if (!ValidDirectorMemory(s["director"], ids.length())) return false;
    if (remap_slots) {
        array<LobbyPlayer>@ roster = LobbyPlayers();
        for (uint i = 0; i < standards.length(); ++i) {
            Standard@ f = standards[i];
            f.seat = RestoreSeat(f.seat, s["slots"], roster);
            if (f.state == carried && f.seat < 0) f.state = airborne;
            for (uint j = 0; j < f.last_bearers.length(); ++j)
                f.last_bearers[j] = RestoreSeat(f.last_bearers[j], s["slots"], roster);
        }
    }
    // Static site geometry survives ordinary flag/timer snapshots on guests.
    if (current_round != s["round"].asInt() || points.length() != sites.length()) visuals_changed = true;
    teams = ids; roles = saved_roles; sites = points; flags = standards;
    objectives_advancing = !remap_slots && (s["advancing"].isNull() || s["advancing"].asBool());
    current_round = s["round"].asInt(); remaining = s["remaining"].asFloat();
    if (remap_slots) RestoreDirectorMemory(s["director"]);
    return true;
}
