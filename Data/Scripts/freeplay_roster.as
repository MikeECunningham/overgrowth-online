// Prepare the roster on a freeplay map before seat assignment. Apache-2.0.
bool FloorBelow(vec3 anchor, float height, vec3 &out spot) {
    vec3 floor = col.GetRayCollision(anchor + vec3(0, height, 0), anchor - vec3(0, 200, 0));
    return Online_FindSafeSpot(floor + vec3(0, 0.9f, 0), vec3(0, 0, 1), 0, spot);
}

void PrepareFreeplayRoster(vec3 &out home, const string &in preserved_enemy_tag) {
    // Authored opponents and mission goals belong to the source map's game mode.
    // Keep its geometry, weapons, spawn locations, and environmental hazards.
    array<int>@ hotspots = GetObjectIDsType(_hotspot_object);
    for (uint i = 0; i < hotspots.length(); ++i) {
        Object@ o = ReadObjectFromID(hotspots[i]);
        if (o.GetScriptParams().HasParam("goal_0") ||
            cast<Hotspot@>(o).HasFunction("string SessionCheckpointState()"))
            o.SetEnabled(false);
    }

    bool has_player = false;
    for (int i = 0; i < GetNumCharacters(); ++i) {
        MovementObject@ mo = ReadCharacter(i);
        Object@ o = ReadObjectFromID(mo.GetID());
        if (mo.is_player) {
            if (!has_player) home = o.GetTranslation();
            has_player = true;
        } else if ((preserved_enemy_tag == "" || !o.GetScriptParams().HasParam(preserved_enemy_tag)) && !Online_IsPlayerCharacter(mo.GetID())) {
            if (!has_player) home = o.GetTranslation();
            if (Online_IsHosting()) o.SetEnabled(false);
        }
    }
    if (!Online_IsHosting()) return;
    if (!has_player) {
        // A custom freeplay map may only have a camera or a plain spawn point.
        if (GetNumCharacters() == 0) {
            array<int>@ anchors = GetObjectIDsType(_spawn_point);
            if (anchors.length() == 0) @anchors = GetObjectIDsType(_camera_type);
            if (anchors.length() > 0) home = ReadObjectFromID(anchors[0]).GetTranslation();
        }
        array<int>@ markers = GetObjectIDsType(_placeholder_object);
        for (uint i = 0; i < markers.length(); ++i) {
            Object@ marker = ReadObjectFromID(markers[i]);
            ScriptParams@ p = marker.GetScriptParams();
            if (!p.HasParam("Name")) continue;
            string name = p.GetString("Name");
            if (name == "arena_spawn" || name == "player_spawn" || name == "character_spawn") {
                home = marker.GetTranslation();
                break;
            }
        }
        vec3 spot;
        // Prefer the marker's own floor in covered arenas. Suspended cameras
        // or an empty starter's origin below its terrain need a longer ray.
        if (Online_FindSafeSpot(home, vec3(0, 0, 1), 0, spot) ||
            FloorBelow(home, 0.5f, spot) || FloorBelow(home, 500.0f, spot)) {
            home = spot;
        }
        string path = "Data/Objects/IGF_Characters/IGF_TurnerActor.xml";
        int id = CreateObject(path, true);
        if (MovementObjectExists(id)) {
            ReadObjectFromID(id).SetTranslation(home);
            ReadObjectFromID(id).SetPlayer(true);
            Online_AnnounceObject(id, path);
        }
    }
}
