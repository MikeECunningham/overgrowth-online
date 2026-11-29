// Combat scoring and deathmatch director. Apache-2.0.
#pragma once
#include <JSON/json.h>
#include <vector>
class SceneGraph;
namespace MatchScore {
Json::Value Inspect();
void SetObjective(const std::string& description);
void Reset();
void Recover(int victim);
void Defeat(int victim, int source, const std::vector<int>& assists);
void Receive(unsigned peer, const Json::Value& message);
void Update(SceneGraph* graph);
void Draw();
bool Results();
}  // namespace MatchScore
