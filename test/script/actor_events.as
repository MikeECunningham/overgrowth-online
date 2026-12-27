// Included only by Tools/test_actor_events.py in a temporary script tree.
// A declined callback records both its visit and the single text fallback.
int actor_test_count = 0;
void TestAction() { actor_test_count += 16; }
void TestAction(int a) { actor_test_count += a; }
void TestAction(int a,int b) { actor_test_count += a-3*b; }
bool CheckEvent(MovementObject@ target, bool enabled) {
    int before = target.GetIntVar("actor_test_count");
    vec3 pos(1.25f, -2.5f, 0.0625f);
    target.ReceiveActorEvent("test_typed",pos,6.125f,145,-732,"test_fallback");
    target.ReceiveActorEvent("test_declined",pos,6.125f,145,-732,"test_fallback");
    target.ReceiveMessage("test_fallback");
    if(target.GetIntVar("actor_test_count") - before != (enabled ? 23 : 24)) {
        Log(info, "ACTOR-FAIL event count " + target.GetIntVar("actor_test_count") + " enabled " + enabled);
        return false;
    }
    if(!target.TryActorAction("TestAction") || !target.TryActorAction("TestAction", 27) || !target.TryActorAction("TestAction", -8, 5)) return false;
    if(target.TryActorAction("UnknownTestAction") || target.TryActorAction("TestAction();") || target.TryActorAction("SetTethered", 1)) return false;
    return target.GetIntVar("actor_test_count") - before == (enabled ? 43 : 44);
}
bool CheckIndex() {
    Situation local_index;
    KnownChar kc;
    for(int j=0;j<8;++j) {
        kc.id = 7+j*256;
        local_index.known_chars.push_back(kc);
    }
    for(int j=7;j>=0;--j) {
        if(local_index.KnownID(7+256*j)!=j || local_index.KnowsAbout(5)) return false;
    }
    local_index.MovementObjectDeleted(7);
    if(local_index.KnownID(263)!=0 || local_index.KnowsAbout(7)) return false;
    kc.id = 7;
    local_index.known_chars.push_back(kc);
    if(local_index.KnownID(7)!=7) return false;
    local_index.clear();
    return local_index.KnownID(7)==-1;
}

// Compare typed hearing with text at the same decimal precision, including
// borderline radii. A test-only sender ID keeps unrelated sounds out.
int actor_test_heard = 0;
bool CheckHearing(MovementObject@ target) {
    vec3 p = target.position + vec3(2.12345672f, -0.01f, 0.0f);
    float threshold = distance(target.position, p) * 0.5f;
    array<float> radii = {0.001f, threshold - 0.00001f, threshold, threshold + 0.00001f, 10000.0f};
    for(uint i = 0; i < radii.size(); i++) {
        int before = target.GetIntVar("actor_test_heard");
        string message = "nearby_sound " + p.x + " " + p.y + " " + p.z + " " + radii[i] + " -202 0";
        target.ReceiveMessage(message);
        int text_hits = target.GetIntVar("actor_test_heard") - before;
        if((i == 0 && text_hits != 0) || (i == 4 && text_hits != 1)) return false;
        vec3 heard(atof("" + p.x), atof("" + p.y), atof("" + p.z));
        target.ReceiveActorEvent("nearby_sound", heard, atof("" + radii[i]), -202, 0, message);
        if(target.GetIntVar("actor_test_heard") != before + 2 * text_hits) return false;
    }
    return true;
}

// Use the real emitter, including its spatial query and decimal conversion.
// Do not sort the two lists. Both repeated recipients and order matter here.
string ActorPayload(vec3 p, float range, int sender, int kind) {
    return " typed " + fpToIEEE(p.x) + " " + fpToIEEE(p.y) + " " + fpToIEEE(p.z)
        + " " + fpToIEEE(range) + " " + sender + " " + kind;
}

void CheckBroadcast(bool body, bool mind) {
    vec3 p = this_mo.position + vec3(0.9876543f, 0.01234567f, -0.7654321f);
    float radius = 123.45678f;
    float range = radius;
    array<int> recipients;
    GetCharactersInSphere(p, range * 2.0f, recipients);
    int sender = this_mo.GetID();
    SoundType kind = _sound_type_foley;
    string text = " text nearby_sound " + p.x + " " + p.y + " " + p.z + " " + range + " " + sender + " " + kind;
    vec3 heard(atof("" + p.x), atof("" + p.y), atof("" + p.z));
    string typed = ActorPayload(heard, atof("" + range), sender, int(kind));
    Log(info, "BROADCAST BEGIN");
    for(uint j = 0; j < recipients.size(); ++j) {
        int id = recipients[j];
        bool accepts = body && (mind || ReadCharacterID(id).controlled);
        Log(info, "BROADCAST EXPECT " + id + (accepts ? typed : text));
    }
    AISound(p, radius, kind);
    Log(info, "BROADCAST END");
}

// Rebuild this same actor twice. A cached lookup must not retain either
// the previous module's address or the absence of an optional method.
bool CheckReload(MovementObject@ target, bool body, bool mind) {
    if(target.TryActorAction("AfterTestSwap")) return false;
    string original = target.GetNPCScript();
    target.ChangeControlScript("actor_test_switch.as");
    int before = target.GetIntVar("actor_test_count");
    if(!target.TryActorAction("AfterTestSwap")) return false;
    if(target.GetIntVar("actor_test_count") != before + 100) return false;
    if(!CheckEvent(target, body && !mind)) return false;
    target.ChangeControlScript(original);
    return !target.TryActorAction("AfterTestSwap") && CheckEvent(target, body && mind);
}

bool actor_test_ran = false;
void RunActorTest(bool body, bool mind) {
    if(actor_test_ran || !this_mo.controlled) return;
    for(int i = 0; i < GetNumCharacters(); i++) {
        MovementObject@ other = ReadCharacter(i);
        if(other.controlled || other.static_char) continue;
        actor_test_ran = true;
        CheckBroadcast(body, mind);
        if(!CheckEvent(this_mo, body)) Log(info, "ACTOR-FAIL self");
        else if(!CheckEvent(other, body && mind)) Log(info, "ACTOR-FAIL peer");
        else if(!CheckIndex()) Log(info, "ACTOR-FAIL index");
        else if(!CheckHearing(other)) Log(info, "ACTOR-FAIL hearing");
        else if(!CheckReload(other, body, mind)) Log(info, "ACTOR-FAIL reload");
        else Log(info, "ACTOR-PASS");
        return;
    }
}
