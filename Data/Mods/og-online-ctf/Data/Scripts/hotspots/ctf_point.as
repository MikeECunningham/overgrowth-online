#include "ctf_pillar.as"

int CTFPointKind() { return point_kind; }
string GetTypeString() { return "ctf_point"; }
void Init() { hotspot.SetCollisionEnabled(false); }
void SetParameters() {
    params.AddInt("Team", 1);
    if ((point_kind & 1) != 0) {
        params.AddFloat("Flag radius (-1 inherits)", -1);
        params.AddFloat("Base protection (-1 inherits)", -1);
    }
    if ((point_kind & 2) != 0) params.AddFloat("Capture radius (-1 inherits)", -1);
    params.AddFloat("Pillar height (-1 inherits)", -1);
}
void DrawEditor() {
    vec3 pos = ReadObjectFromID(hotspot.GetID()).GetTranslation();
    int team = max(1, params.GetInt("Team"));
    vec3 color = LobbyTeamColor(team);
    float height = params.GetFloat("Pillar height (-1 inherits)");
    FlagPillar(pos, height < 0 ? 6.0f : height, color, _delete_on_draw);
    float radius = (point_kind & 2) != 0 ? params.GetFloat("Capture radius (-1 inherits)") : params.GetFloat("Flag radius (-1 inherits)");
    if (radius <= 0) radius = (point_kind & 2) != 0 ? 3.0f : 2.0f;
    DebugDrawWireCylinder(pos + vec3(0, 0.12f, 0), radius, 0.24f, color, _delete_on_draw);
    DebugDrawText(pos + vec3(0, 1, 0), "Team " + team + (point_kind == 1 ? " flag base" : point_kind == 2 ? " capture" : " flag base / capture"), 0.7f, false, _delete_on_draw);
}

int editor_disk = -1;
void Dispose() {
    if (editor_disk >= 0 && ObjectExists(editor_disk)) QueueDeleteObjectID(editor_disk);
    editor_disk = -1;
}
void Update() {
    if (!EditorModeActive()) {
        if (editor_disk >= 0) Dispose();
        return;
    }
    if (editor_disk < 0 || !ObjectExists(editor_disk)) editor_disk = CreateObject("Data/Objects/ctf/pedestal.xml", true);
    if (editor_disk >= 0) {
        Object@ disk = ReadObjectFromID(editor_disk);
        vec3 pos = ReadObjectFromID(hotspot.GetID()).GetTranslation();
        disk.SetTranslation(pos + vec3(0, 0.065f, 0));
        float size = (point_kind & 2) != 0 ? 1.35f : 0.9f;
        disk.SetScale(vec3(size, 0.65f, size));
        disk.SetTint(LobbyTeamColor(max(1, params.GetInt("Team"))) * 0.65f + vec3(0.3f));
    }
}
