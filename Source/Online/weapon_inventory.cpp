#include <Online/weapon_inventory.h>
#include <Editors/map_editor.h>
#include <Internal/filesystem.h>
#include <Main/scenegraph.h>
#include <Objects/itemobject.h>
#include <Objects/movementobject.h>
#include <Online/Message/attach_to_message.h>
#include <Online/Message/create_entity.h>
#include <Online/Message/set_object_enabled_message.h>
#include <Online/online.h>
#include <Online/friendly_progression.h>
#include <Online/weapon_categories.h>
#include <Online/online_utility.h>
#include <tinyxml.h>
#include <algorithm>
#include <cmath>
#include <map>

namespace {
int Socket(AttachmentType type, bool mirrored) {
    return type == _at_grip ? (mirrored ? 0 : 1) : (mirrored ? 3 : 2);
}
bool AuthoredWeapon(const ItemObject& item) {
    return !item.exclude_from_save && !item.created_on_the_fly;
}
Json::Value SaveItem(ItemObject& item) {
    Json::Value row;
    row["path"] = item.obj_file;
    if (AuthoredWeapon(item)) row["map_item"] = int(Online::Instance()->GetOriginalID(item.GetID()));
    auto* params = item.GetScriptParams();
    if (params->HasParam("Progression Issued To Slot")) row["purchase"] = params->ASGetInt("Progression Issued To Slot");
    if (params->HasParam("Survival Party Loot") || params->HasParam("Survival Recall Slot")) row["party_loot"] = true;
    if (params->HasParam("No Save")) row["round_item"] = true;
    if (params->HasParam("Survival Weapon")) row["wave_weapon"] = params->ASGetInt("Survival Weapon");
    if (params->HasParam("Survival Ground Battery")) row["ground_battery"] = params->ASGetInt("Survival Ground Battery");
    return row;
}
void RestoreTags(ItemObject& item, const Json::Value& row) {
    auto* params = item.GetScriptParams();
    if (row.isMember("recall") || row.get("party_loot",false).asBool()) params->ASSetInt("Survival Party Loot", 1);
    if (row.isMember("wave_weapon")) params->ASSetInt("Survival Weapon", row["wave_weapon"].asInt());
    if (row.isMember("ground_battery")) params->ASSetInt("Survival Ground Battery", row["ground_battery"].asInt());
    if (row.get("round_item", false).asBool()) params->ASAddIntCheckbox("No Save", true);
    if (row.isMember("purchase")) Online::Instance()->TrackRestoredPurchase(row["purchase"].asUInt(), item);
}
}

WeaponInventory::WeaponInventory(SceneGraph* scene, MovementObject* actor) {
    if (!scene || !actor) return;
    // Script sockets follow hand swaps. The rig also sees new attachments
    // before a remote owner's next inventory update reaches the host.
    if (actor->as_context && actor->ASHasVar("weapon_slots")) {
        for (int i = 0; i < 4; ++i) {
            const int id = actor->ASGetArrayIntVar("weapon_slots", i);
            Object* object = id >= 0 && scene->DoesObjectWithIdExist(id) ? scene->GetObjectFromID(id) : nullptr;
            if (!object || !object->enabled_ || object->GetType() != _item_object) continue;
            auto* item = static_cast<ItemObject*>(object);
            if (item->item_ref().valid() && item->HeldByWhom() == actor->GetID() &&
                std::find(slots.begin(), slots.end(), item) == slots.end()) slots[i] = item;
        }
    }
    if (!actor->rigged_object()) return;
    for (const auto& attached : actor->rigged_object()->attached_items.items) {
        const auto& reader = attached.item;
        auto* item = reader.GetAttached();
        if (!item || !item->enabled_ || !item->item_ref().valid() || item->HeldByWhom() != actor->GetID() ||
            (reader.attachment_type != _at_grip && reader.attachment_type != _at_sheathe)) continue;
        if (std::find(slots.begin(), slots.end(), item) != slots.end()) continue;
        int index = Socket(reader.attachment_type, reader.attachment_mirror);
        // A hand swap can leave two distinct rig items reporting the same
        // primary grip until the script catches up. Both still use a hand.
        if (slots[index] && reader.attachment_type == _at_grip) index = 1 - index;
        if (!slots[index]) slots[index] = item;
    }
}

int WeaponInventory::FreeHands() const {
    int free = 2;
    for (int i = 0; i < 2; ++i) if (slots[i]) free -= slots[i]->item_ref()->GetNumHands();
    return std::max(0, free);
}

ItemObject* WeaponInventory::SupportingGrip(int slot) const {
    if (slot < 0 || slot >= 2 || slots[slot]) return nullptr;
    auto* other = slots[1 - slot];
    return other && other->item_ref()->GetNumHands() == 2 ? other : nullptr;
}

bool WeaponInventory::CanPlace(int index, const ItemRef& item) const {
    return index >= 0 && index < 4 && !slots[index] && (index >= 2 || item->GetNumHands() <= FreeHands());
}

bool WeaponInventory::SocketFor(MovementObject& actor, const ItemRef& item, int index, AttachmentSlot& result) {
    AttachmentSlotList available;
    actor.rigged_object()->AvailableItemSlots(item, &available);
    for (const auto& slot : available) {
        if ((slot.type == _at_grip || slot.type == _at_sheathe) && Socket(slot.type, slot.mirrored) == index) {
            result = slot;
            return true;
        }
    }
    return false;
}

bool WeaponInventory::FindSlot(MovementObject& actor, const ItemRef& item, bool prefer_mirrored, AttachmentSlot& result) const {
    AttachmentSlotList available;
    actor.rigged_object()->AvailableItemSlots(item, &available);
    for (AttachmentType type : {_at_sheathe, _at_grip}) {
        if (type == _at_grip && item->GetNumHands() > FreeHands()) continue;
        for (bool mirrored : {prefer_mirrored, !prefer_mirrored}) {
            if (slots[Socket(type, mirrored)]) continue;
            for (const auto& slot : available) if (slot.type == type && slot.mirrored == mirrored) {
                result = slot;
                return true;
            }
        }
    }
    return false;
}

Json::Value WeaponInventory::Save() const {
    Json::Value saved(Json::arrayValue);
    for (auto* item : slots) {
        Json::Value row;
        if (item && item->item_ref()->GetItemType() == _weapon) row = SaveItem(*item);
        saved.append(row);
    }
    return saved;
}

namespace {
bool ValidItem(const Json::Value& row, std::set<std::string>& checked_paths) {
    if (!row.isObject() || !row["path"].isString()) return false;
    const std::string path = row["path"].asString();
    if (!OnlineUtility::IsSafeAssetPath(path) || path.size() < 5 || path.compare(path.size() - 4, 4, ".xml") != 0) return false;
    if (checked_paths.insert(path).second) {
        const Path file = FindFilePath(path, kAnyPath, false);
        TiXmlDocument xml;
        if (!file.isValid() || !xml.LoadFile(file.GetFullPath())) return false;
        auto* root = xml.FirstChildElement("item");
        auto* type = root ? root->FirstChildElement("type") : nullptr;
        if (!type || !type->GetText() || std::string(type->GetText()) != "weapon") return false;
    }
    for (const char* key : {"map_item", "purchase", "recall", "wave_weapon", "ground_battery"})
        if (row.isMember(key) && (!row[key].isInt() || row[key].asInt() < 0)) return false;
    if (row.isMember("round_item") && !row["round_item"].isBool()) return false;
    if (row.isMember("party_loot") && !row["party_loot"].isBool()) return false;
    return true;
}
}

bool WeaponInventory::ValidSave(const Json::Value& slots, std::set<std::string>& checked_paths) {
    if (!slots.isArray() || slots.size() != 4) return false;
    for (const auto& row : slots)
        if (!row.isNull() && !ValidItem(row, checked_paths)) return false;
    return true;
}

Json::Value WeaponInventory::SaveSurvivalFloor(SceneGraph& scene) {
    Json::Value rows(Json::arrayValue);
    for (auto* object : scene.item_objects_) {
        auto& item = *static_cast<ItemObject*>(object);
        const auto* params = item.GetScriptParams();
        if (!item.enabled_ || !item.item_ref().valid() || item.item_ref()->GetItemType() != _weapon ||
            item.HeldByWhom() >= 0 || item.StuckInWhom() >= 0 ||
            (!params->HasParam("Survival Party Loot") && !params->HasParam("Survival Recall Slot") &&
             !params->HasParam("Progression Issued To Slot"))) continue;
        auto row = SaveItem(item);
        const auto transform = item.GetPhysicsTransformIncludeOffset();
        const auto pos = transform.GetTranslationPart();
        const auto rotation = QuaternionFromMat4(transform);
        for (int i = 0; i < 3; ++i) row["position"].append(pos[i]);
        for (int i = 0; i < 4; ++i) row["rotation"].append(rotation[i]);
        rows.append(row);
    }
    return rows;
}

bool WeaponInventory::ValidFloor(const Json::Value& rows, std::set<std::string>& checked_paths, std::set<int>& map_items) {
    if (rows.isNull()) return true;
    if (!rows.isArray() || rows.size() > 8192) return false;
    for (const auto& row : rows) {
        if (!ValidItem(row, checked_paths) || (row.isMember("map_item") && !map_items.insert(row["map_item"].asInt()).second)) return false;
        for (auto key : {"position", "rotation"}) {
            const bool rotation = std::string(key) == "rotation";
            const auto& vector = row[key];
            if (!vector.isArray() || vector.size() != (rotation ? 4u : 3u)) return false;
            double norm = 0;
            for (const auto& v : vector) {
                if (!v.isNumeric() || !std::isfinite(v.asDouble()) || std::abs(v.asDouble()) > 1000000) return false;
                norm += v.asDouble() * v.asDouble();
            }
            if (rotation && std::abs(norm - 1) > .01) return false;
        }
    }
    return true;
}

void WeaponInventory::RestoreSurvivalFloor(SceneGraph& scene, const Json::Value& rows) {
    auto* net = Online::Instance();
    for (const auto& row : rows) {
        const std::string path = row["path"].asString();
        const auto& p = row["position"];
        const vec3 pos(p[0].asFloat(), p[1].asFloat(), p[2].asFloat());
        ItemObject* item = nullptr;
        if (row.isMember("map_item")) {
            auto id = net->GetObjectID(row["map_item"].asInt());
            auto* obj = scene.DoesObjectWithIdExist(id) ? scene.GetObjectFromID(id) : nullptr;
            if (obj && obj->GetType() == _item_object && obj->obj_file == path) item = static_cast<ItemObject*>(obj);
        }
        if (!item) {
            const int id = scene.map_editor->CreateObject(path);
            auto* obj = id >= 0 ? scene.GetObjectFromID(id) : nullptr;
            if (!obj || obj->GetType() != _item_object) continue;
            item = static_cast<ItemObject*>(obj);
            item->exclude_from_save = item->exclude_from_undo = true;
            net->Send<OnlineMessages::CreateEntity>(path, pos, id);
        }
        const int holder = item->HeldByWhom();
        if (holder >= 0 && scene.DoesObjectWithIdExist(holder)) {
            auto* actor = scene.GetObjectFromID(holder);
            if (actor->GetType() == _movement_object) {
                actor->Disconnect(*item, true, false);
                net->Send<OnlineMessages::AttachToMessage>(holder, item->GetID(), 0, false, false);
            }
        }
        RestoreTags(*item, row);
        const auto& r = row["rotation"];
        quaternion rot;
        for (int i = 0; i < 4; ++i) rot[i] = r[i].asFloat();
        item->SetTranslation(pos);
        item->SetRotation(rot);
        item->SetPhysicsTransform(item->GetTransform());
        item->ActivatePhysics();
    }
}



void WeaponInventory::Restore(SceneGraph& scene, const std::vector<std::pair<MovementObject*, Json::Value>>& inventories) {
    auto* online = Online::Instance();
    std::map<MovementObject*, WeaponInventory> starters;
    std::set<int> reserved, used;
    auto detach = [&](MovementObject& actor, ItemObject& item) {
        actor.NetworkDetachItem(item.GetID());
        actor.Execute("NotifyItemDetach(" + std::to_string(item.GetID()) + ");");
        item.SetParent(nullptr);
        if (online->IsHosting()) online->Send<OnlineMessages::AttachToMessage>(actor.GetID(), item.GetID(), 0, false, false, nullptr, vec3(1), 0, true);
    };
    // Release all starting hands first. An authored blade can belong to a
    // different seat on the card, even when two seats carry identical skins.
    for (const auto& entry : inventories) {
        MovementObject& actor = *entry.first;
        auto& initial = starters.emplace(&actor, WeaponInventory(&scene, &actor)).first->second;
        for (auto* item : initial.slots)
            if (item && item->item_ref()->GetItemType() == _weapon) detach(actor, *item);
        for (const auto& row : entry.second["inventory"]) {
            if (row.isMember("map_item")) reserved.insert(row["map_item"].asInt());
        }
        int pending = entry.second.get("pending_sockets", 0).asInt();
        PlayerState member;
        if (entry.second.isMember("pending_weapons") && !entry.second.isMember("pending_sockets") &&
            online->TryGetPlayerState(member, actor.GetID())) {
            const int legacy = entry.second["pending_weapons"].asInt();
            const auto build = FriendlyProgression::GetBuild(member.player_id);
            for (int slot = 0; slot < 4; ++slot) {
                const auto* weapon = WeaponCategories::Find(build.weapons[slot].category);
                if (weapon && (legacy & (weapon->offhand ? 2 : 1))) pending |= 1 << slot;
            }
        }
        online->RestoredWeaponLoadout(actor, pending);
    }
    for (const auto& entry : inventories) {
        MovementObject& actor = *entry.first;
        const auto& initial = starters.at(&actor);
        for (unsigned slot = 0; slot < 4; ++slot) {
            const auto& row = entry.second["inventory"][slot];
            if (row.isNull()) continue;
            const std::string path = row["path"].asString();
            ItemObject* item = nullptr;
            if (row.isMember("map_item")) {
                const int id = online->GetObjectID(row["map_item"].asInt());
                Object* obj = scene.DoesObjectWithIdExist(id) ? scene.GetObjectFromID(id) : nullptr;
                if (obj && obj->GetType() == _item_object && obj->obj_file == path && AuthoredWeapon(*static_cast<ItemObject*>(obj)))
                    item = static_cast<ItemObject*>(obj);
            } else {
                for (unsigned i = 0; i < 4; ++i) {
                    auto* candidate = initial.slots[(slot + i) % 4];
                    if (candidate && candidate->obj_file == path && !used.count(candidate->GetID()) &&
                        !reserved.count(online->GetOriginalID(candidate->GetID()))) {
                        item = candidate;
                        break;
                    }
                }
            }
            if (!item) {
                if (!FindFilePath(path, kAnyPath, false).isValid()) continue;
                const int id = scene.map_editor->CreateObject(path);
                Object* obj = id >= 0 ? scene.GetObjectFromID(id) : nullptr;
                if (!obj || obj->GetType() != _item_object) {
                    if (obj) scene.map_editor->DeleteID(id);
                    continue;
                }
                item = static_cast<ItemObject*>(obj);
                item->exclude_from_save = item->exclude_from_undo = true;
                if (online->IsHosting()) online->Send<OnlineMessages::CreateEntity>(path, actor.position, id);
            }
            if (!used.insert(item->GetID()).second) continue;
            const int holder = item->HeldByWhom();
            if (holder >= 0 && scene.DoesObjectWithIdExist(holder)) {
                Object* body = scene.GetObjectFromID(holder);
                if (body->GetType() == _movement_object) detach(*static_cast<MovementObject*>(body), *item);
            }
            RestoreTags(*item, row);
            item->SetTranslation(actor.position);
            if (!item->enabled_) {
                item->SetEnabled(true);
                if (online->IsHosting()) online->Send<OnlineMessages::SetObjectEnabledMessage>(item->GetID(), true);
            }
            // An edited lobby slot can load with a body that lacks the saved socket.
            AttachmentType type = slot < 2 ? _at_grip : _at_sheathe;
            bool mirror = slot == 0 || slot == 3;
            AttachmentSlotList sockets;
            actor.rigged_object()->AvailableItemSlots(item->item_ref(), &sockets);
            if (std::none_of(sockets.begin(), sockets.end(), [&](const AttachmentSlot& s) { return s.type == type && s.mirrored == mirror; })) {
                AttachmentSlot alternative;
                if (!WeaponInventory(&scene, &actor).FindSlot(actor, item->item_ref(), mirror, alternative)) continue;
                type = alternative.type;
                mirror = alternative.mirrored;
            }
            item->SetParent(&actor);
            actor.AttachItemToSlot(item->GetID(), type, mirror);
            actor.Execute("HandleEditorAttachment(" + std::to_string(item->GetID()) + "," + std::to_string(int(type)) + "," + (mirror ? "true" : "false") + ");");
            if (online->IsHosting()) online->Send<OnlineMessages::AttachToMessage>(actor.GetID(), item->GetID(), type, true, mirror, nullptr, vec3(1), 0, true);
        }
    }
    for (const auto& seat : starters) for (auto* item : seat.second.slots) {
        if (item && !used.count(item->GetID()) && !AuthoredWeapon(*item) && item->GetScriptParams()->HasParam("No Save"))
            scene.map_editor->DeleteID(item->GetID());
    }
}
