// Outstanding damage in application order. Healing consumes the oldest
// wounds in the health pool that recovered.
class ScoreWound {
    int source;
    float amount, when;
    bool flesh, enemy;
}
array<ScoreWound> score_wounds;
float last_score_bone = 1, last_score_flesh = 1;

void ObserveScoreHealth(bool flesh, float health) {
    float healed = health - (flesh ? last_score_flesh : last_score_bone);
    if (flesh) last_score_flesh = health;
    else last_score_bone = health;
    for (uint i = 0; i < score_wounds.length() && healed > 0;) {
        if (score_wounds[i].flesh != flesh) {
            ++i;
            continue;
        }
        float restored = min(healed, score_wounds[i].amount);
        healed -= restored;
        score_wounds[i].amount -= restored;
        if (score_wounds[i].amount <= 0.000001f) score_wounds.removeAt(i);
        else ++i;
    }
}

void ScoreDamage(int source, bool flesh, float amount, float previous_health) {
    if (amount <= 0 || knocked_out != _awake) return;
    ObserveScoreHealth(flesh, previous_health);
    if (flesh) last_score_flesh -= amount;
    else last_score_bone -= amount;

    ScoreWound wound;
    wound.source = source;
    wound.flesh = flesh;
    wound.when = the_time;
    wound.amount = amount;
    wound.enemy = source >= 0 && MovementObjectExists(source) && !this_mo.OnSameTeam(ReadCharacterID(source));
    uint count = score_wounds.length();
    if (count > 0) {
        ScoreWound@ last = score_wounds[count - 1];
        if (last.source == source && last.flesh == flesh && last.enemy == wound.enemy) {
            last.amount += amount;
            last.when = the_time;
            return;
        }
    }
    score_wounds.insertLast(wound);
}

int RecordScoreDefeat() {
    int killer = -1, fallback = -1;
    bool found_fallback = false;
    array<int> assists;
    for (int i = int(score_wounds.length()) - 1; i >= 0; --i) {
        ScoreWound@ wound = score_wounds[i];
        if (wound.enemy && wound.source >= 0) {
            if (killer == -1 && the_time - wound.when <= 10) killer = wound.source;
            else if (wound.source != killer && assists.find(wound.source) < 0) assists.insertLast(wound.source);
        } else if (!found_fallback) {
            fallback = wound.source;
            found_fallback = true;
        }
    }
    int credited = killer == -1 ? fallback : killer;
    ReportMatchDefeat(this_mo.GetID(), credited, assists);
    score_wounds.resize(0);
    return credited;
}
