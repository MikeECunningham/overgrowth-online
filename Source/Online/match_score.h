// Combat scoring, competitive rounds and spawn selection. Apache-2.0.
#pragma once
#include <JSON/json.h>
#include <vector>
class SceneGraph;
class vec3;
namespace MatchScore {
Json::Value Inspect();
int CompetitiveRound();
bool CompetitiveRoundLive();
bool CompetitiveTeamsReady();
bool CompetitiveSeatAlive(int seat);
bool ConfirmedDefeat(int avatar);
void SetCTFSpawnBase(int team, const vec3& pos, float radius);
void CTFBasesReady();
void CreditCTFCapture(int team, int seat);
void CreditCTFReturn(int seat);
void EndCTFDefenseRound(int team);
Json::Value Save();
bool ValidSave(const Json::Value& snapshot);
bool Restore(const Json::Value& snapshot, const Json::Value& actors = Json::Value());
void SetObjective(const std::string& description);
void Reset();
void Recover(int victim);
void Defeat(int victim, int source, const std::vector<int>& assists);
void Receive(unsigned peer, const Json::Value& message);
void Update(SceneGraph* graph);
void Draw();
bool Results();
}  // namespace MatchScore
