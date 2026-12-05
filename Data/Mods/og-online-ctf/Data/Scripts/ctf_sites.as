float SiteSetting(ScriptParams@ p, string key, float fallback, float minimum) {
    if (p is null || !p.HasParam(key) || p.GetFloat(key) < 0) return fallback;
    return min(200.0f, max(minimum, p.GetFloat(key)));
}
Site@ NewSite(int team, int kind, vec3 pos, ScriptParams@ p) {
    Site@ s = Site();
    s.team = team; s.kind = kind; s.pos = pos;
    s.reach = SiteSetting(p, "Flag radius (-1 inherits)", Option("flag_radius", reach_options), 0.15f);
    s.field = SiteSetting(p, "Base protection (-1 inherits)", Option("base_radius", field_options), 0);
    s.zone = SiteSetting(p, "Capture radius (-1 inherits)", Option("capture_radius", zone_options), 0.15f);
    s.pillar = SiteSetting(p, "Pillar height (-1 inherits)", Option("pillar", pillar_options), 0);
    return s;
}
vec3 FloorAt(vec3 actor) {
    vec3 end = actor - vec3(0, 4, 0), floor = col.GetRayCollision(actor + vec3(0, 0.15f, 0), end);
    return floor == end ? actor : floor;
}
// Reuse the geometry across rounds and late joins. Explicit pedestals always win.
array<vec3> perimeter;
vec3 map_center, map_extent;
bool perimeter_ready = false, perimeter_has_nav = false;
float MapAngle(vec3 point) {
    return atan2((point.z-map_center.z)/max(1.0f, map_extent.z),
                 (point.x-map_center.x)/max(1.0f, map_extent.x));
}
bool CompleteRoute(vec3 from, vec3 to) {
    NavPath route = GetPath(from, to);
    return route.success && route.NumPoints() > 0 && distance_squared(route.GetPoint(route.NumPoints()-1), to) < 4;
}
// The walkable mesh on Scrubby Hills ends at each jump. Survey landings at
// the start platform's altitude across the gaps, once per map.
bool FindSpireLandings() {
    array<vec3> landings;
    vec3 low, high;
    for (int x = -150; x <= 150; x += 5) for (int z = -150; z <= 150; z += 5) {
        vec3 top = home + vec3(x, 28, z), end = top - vec3(0, 54, 0);
        vec3 p = col.GetRayCollision(top, end);
        if (p == end) continue;
        bool broad = true;
        for (int side = 0; side < 4; ++side) {
            vec3 offset = side < 2 ? vec3(side == 0 ? 2 : -2,0,0) : vec3(0,0,side == 2 ? 2 : -2);
            vec3 bottom = p + offset - vec3(0,1,0);
            if (col.GetRayCollision(p + offset + vec3(0,1,0), bottom) == bottom) { broad = false; break; }
        }
        if (!broad) continue;
        if (landings.isEmpty()) { low = p; high = p; }
        low.x = min(low.x,p.x); low.z = min(low.z,p.z);
        high.x = max(high.x,p.x); high.z = max(high.z,p.z);
        landings.insertLast(p);
    }
    if (landings.length() < 2 || distance_squared(high, low) < 30*30) return false;
    perimeter = landings;
    map_center = (low + high) * 0.5f;
    map_extent = (high - low) * 0.5f;
    return true;
}
void FindPerimeter() {
    if (perimeter_ready) return;
    perimeter_ready = true;
    if (GetCurrLevelRelPath().findFirst("/scrubby_hills") >= 0 && FindSpireLandings()) return;
    perimeter = GetReachableNavPerimeter(home, map_center, map_extent);
    perimeter_has_nav = !perimeter.isEmpty();
    if (perimeter_has_nav) return;
    // Some Freeplay maps have no navmesh. Follow the ground outwards and stop
    // at gaps or large height discontinuities. Cap unbounded terrain at 120 m.
    map_center = home; map_extent = vec3(120, 0, 120);
    const array<float> radii = {5, 10, 16, 24, 32, 42, 54, 68, 84, 102, 120};
    for (int ray = 0; ray < 40; ++ray) {
        float angle = 6.2831853f * ray / 40.0f;
        vec3 dir(cos(angle),0,sin(angle)), last = FloorAt(home);
        for (uint j = 0; j < radii.length(); ++j) {
            float step = j == 0 ? radii[0] : radii[j]-radii[j-1];
            vec3 mid = home + dir * radii[j]; mid.y = last.y;
            vec3 end = mid - vec3(0, step+1, 0);
            vec3 point = col.GetRayCollision(mid + vec3(0,step+1,0), end);
            if (point == end || abs(point.y-last.y) > step) break;
            last = point;
        }
        if (distance_squared(last, home) > 9) perimeter.insertLast(last);
    }
}
vec3 FallbackLocation(int index, int count) {
    FindPerimeter();
    float slice = 6.2831853f/max(2,count);
    float bearing = map_extent.x >= map_extent.z ? 0.0f : 1.5707963f;
    array<vec3> occupied;
    // Include markers for teams built later so a fallback cannot take their spot.
    array<int>@ markers = GetObjectIDsType(_hotspot_object);
    bool anchored = false;
    for (uint i = 0; i < markers.length(); ++i) {
        Object@ o = ReadObjectFromID(markers[i]);
        if (!o.GetEnabled() || !cast<Hotspot@>(o).HasFunction("int CTFPointKind()")) continue;
        int owner = teams.find(o.GetScriptParams().GetInt("Team"));
        if (owner < 0 || owner == index) continue;
        vec3 pos = o.GetTranslation(); occupied.insertLast(pos);
        if (!anchored && distance_squared(map_center,pos)>4) {
            bearing = MapAngle(pos) - owner*slice;
            anchored = true;
        }
    }
    for (uint i=0; i<sites.length(); ++i) occupied.insertLast(sites[i].pos);
    float target = bearing + index*slice;
    array<float> scores(perimeter.length());
    for (uint i=0; i<perimeter.length(); ++i) {
        vec3 p = perimeter[i];
        float x = (p.x-map_center.x)/max(1.0f,map_extent.x);
        float z = (p.z-map_center.z)/max(1.0f,map_extent.z);
        float clearance = 2.0f;
        for (uint j=0; j<occupied.length(); ++j) {
            float dx = (p.x-occupied[j].x)/max(1.0f,map_extent.x);
            float dz = (p.z-occupied[j].z)/max(1.0f,map_extent.z);
            clearance = min(clearance,sqrt(dx*dx+dz*dz));
        }
        float separation = min(1.0f,1.2f*sin(3.14159265f/max(2,count)));
        scores[i] = 3.5f*cos(MapAngle(p)-target) + 0.24f*min(1.3f,clearance)
                  + 0.7f*min(1.0f,max(abs(x),abs(z))) - 3.5f*max(0.0f,separation-clearance);
    }
    vec3 start = GetNavPointPos(home);
    for (uint attempt=0; attempt<perimeter.length(); ++attempt) {
        int best = -1;
        for (uint i=0; i<scores.length(); ++i)
            if (scores[i] > -1e19f && (best < 0 || scores[i] > scores[best])) best = int(i);
        if (best < 0) break;
        scores[best] = -1e20f;
        vec3 p = perimeter[best], standing;
        if (!Online_FindSafeSpot(p+vec3(0,.9f,0),vec3(0,0,1),0,standing)) continue;
        if (abs(standing.y - p.y) > 3.0f) continue;
        p = FloorAt(standing);
        if (perimeter_has_nav) {
            NavPoint nav = GetNavPoint(p);
            if (!nav.IsSuccess() || distance_squared(nav.GetPoint(),p)>4 ||
                !CompleteRoute(start,nav.GetPoint()) || !CompleteRoute(nav.GetPoint(),start)) continue;
        }
        return p;
    }
    return FloorAt(home);
}
void RegisterSite(Site@ s) {
    if ((s.kind & 1) != 0) SetCTFSpawnBase(s.team, s.pos, s.field);
    else if (roles[teams.find(s.team)] == 1) SetCTFSpawnBase(s.team, s.pos, 0);
}
void BuildTeam(int index) {
    int team = teams[index], role = roles[index];
    int needed = role == 0 ? 1 : role == 1 ? 2 : 3;
    int first = int(sites.length()), present = 0;
    bool has_authored = false;
    vec3 anchor;
    array<int>@ markers = GetObjectIDsType(_hotspot_object);
    for (uint i = 0; i < markers.length(); ++i) {
        Object@ object = ReadObjectFromID(markers[i]);
        if (!object.GetEnabled()) continue;
        Hotspot@ marker = cast<Hotspot@>(object);
        if (!marker.HasFunction("int CTFPointKind()")) continue;
        ScriptParams@ p = object.GetScriptParams();
        if (p.GetInt("Team") != team) continue;
        vec3 pos = object.GetTranslation();
        if (!has_authored) { anchor = pos; has_authored = true; }
        int kind = marker.QueryIntFunction("int CTFPointKind()") & needed;
        if (kind == 0) continue;
        sites.insertLast(NewSite(team, kind, pos, p)); present |= kind;
    }
    if (present != needed) {
        // Role rotation can turn a previously defense-only marker into a capture
        // point without making level authors place a second invisible marker.
        if (sites.length() > uint(first)) sites[first].kind |= needed & ~present;
        else sites.insertLast(NewSite(team, needed & ~present, has_authored ? anchor : FallbackLocation(index, teams.length()), null));
    }
    for (uint i = first; i < sites.length(); ++i) if ((sites[i].kind & 1) != 0) {
        Standard@ flag = Standard(); flag.base = i;
        ResetFlag(flag); flags.insertLast(flag); break;
    }
}
void StartRound(const array<PlayerState> &in seats) {
    visuals_changed = true;
    current_round = CompetitiveRound();
    sites.resize(0); flags.resize(0); teams.resize(0); roles.resize(0);
    for (uint i = 0; i < seats.length(); ++i) {
        int team = Team(seats[i]);
        if (team > 0 && teams.find(team) < 0) teams.insertLast(team);
    }
    teams.sortAsc();
    for (uint i = 0; i < teams.length(); ++i)
        roles.insertLast(Setting("asymmetric") == 0 ? 2 : LobbyGetTeamSetting(mod_id + ".role", teams[i]));
    if (current_round > 1 && !roles.isEmpty() && Setting("asymmetric") != 0) {
        if (Setting("shuffle") != 0) {
            for (int i = int(roles.length())-1; i > 0; --i) {
                int j = rand() % (i+1), held = roles[i]; roles[i] = roles[j]; roles[j] = held;
            }
        } else for (int i = 0; i < (current_round-1) % int(roles.length()); ++i) {
            int first = roles[0]; roles.removeAt(0); roles.insertLast(first);
        }
    }
    for (uint i = 0; i < teams.length(); ++i) BuildTeam(i);
    remaining = Option("defense_time", time_options);
}
bool AddLateTeams(const array<PlayerState> &in seats) {
    bool changed = false;
    for (uint i = 0; i < seats.length(); ++i) {
        int team = Team(seats[i]);
        if (team <= 0 || teams.find(team) >= 0) continue;
        teams.insertLast(team);
        roles.insertLast(Setting("asymmetric") == 0 ? 2 : LobbyGetTeamSetting(mod_id + ".role", team));
        for (uint j = 0; j < flags.length(); ++j) flags[j].last_bearers.insertLast(-1);
        uint first = sites.length(); BuildTeam(teams.length()-1);
        for (uint j = first; j < sites.length(); ++j) RegisterSite(sites[j]);
        visuals_changed = true; changed = true;
    }
    return changed;
}
