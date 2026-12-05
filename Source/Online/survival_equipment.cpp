// Physical weapons of defeated Survival fighters. Apache-2.0.
#include <Online/survival_equipment.h>
#include <Online/weapon_inventory.h>
#include <Online/online.h>
#include <Main/engine.h>
#include <Main/scenegraph.h>
#include <Objects/itemobject.h>
#include <Objects/movementobject.h>

namespace SurvivalEquipment {
void DropWeapons(int character) {
    auto* net = Online::Instance();
    auto* graph = Engine::Instance()->GetSceneGraph();
    if (!net->IsSurvivalMode() || !graph || !net->IsLocalAvatar(character) || !graph->DoesObjectWithIdExist(character)) return;
    auto* object = graph->GetObjectFromID(character);
    if (object->GetType() != _movement_object) return;
    auto* actor = static_cast<MovementObject*>(object);
    const WeaponInventory inventory(graph, actor);
    for (auto* item : inventory.slots) {
        if (!item || item->item_ref()->GetItemType() != _weapon) continue;
        const int id = item->GetID();
        actor->Disconnect(*item, true, false);
        item->ActivatePhysics();
        item->SetLinearVelocity(actor->velocity);
        net->Send<OnlineMessages::AttachToMessage>(character, id, 0, false, false);
    }
}
void RecallDroppedWeapons() { Online::Instance()->RecallPurchasedWeapons(); }
}  // namespace SurvivalEquipment
