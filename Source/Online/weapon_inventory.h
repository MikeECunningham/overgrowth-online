// The items in a character's hands and on their belt.
#pragma once
#include <Asset/Asset/item.h>
#include <JSON/json.h>
#include <array>
#include <set>
#include <utility>
#include <vector>

class SceneGraph;
class MovementObject;
class ItemObject;
struct AttachmentSlot;

struct WeaponInventory {
    std::array<ItemObject*, 4> slots{};
    WeaponInventory(SceneGraph* scene, MovementObject* actor);
    int FreeHands() const;
    ItemObject* SupportingGrip(int slot) const;
    bool CanPlace(int index, const ItemRef& item) const;
    static bool SocketFor(MovementObject& actor, const ItemRef& item, int index, AttachmentSlot& result);
    bool FindSlot(MovementObject& actor, const ItemRef& item, bool prefer_mirrored, AttachmentSlot& result) const;
    Json::Value Save() const;
    static bool ValidSave(const Json::Value& slots, std::set<std::string>& checked_paths);
    static Json::Value SaveSurvivalFloor(SceneGraph& scene);
    static bool ValidFloor(const Json::Value& items, std::set<std::string>& checked_paths, std::set<int>& map_items);
    static void RestoreSurvivalFloor(SceneGraph& scene, const Json::Value& items);
    static void Restore(SceneGraph& scene, const std::vector<std::pair<MovementObject*, Json::Value>>& inventories);
};
