// The same geometry previews the objective in Build and marks it during play.
int Beam(vec3 pos, vec3 top, vec3 color, float opacity, float width, int lifetime) {
    int beam = DebugDrawColorRibbon(lifetime);
    AddDebugDrawRibbonPoint(beam, pos, vec4(color, opacity), width);
    AddDebugDrawRibbonPoint(beam, top, vec4(color, 0), width * 0.55f);
    return beam;
}
void FlagPillar(vec3 pos, float height, vec3 color, int lifetime, array<int>@ retained = null) {
    if (height <= 0.0f) return;
    vec3 top = pos + vec3(0, height, 0);
    int halo = Beam(pos, top, color, 0.22f, 0.24f, lifetime);
    int core = Beam(pos, top, color * 0.55f + vec3(0.45f), 0.60f, 0.030f, lifetime);
    if (retained !is null) { retained.insertLast(halo); retained.insertLast(core); }
}
