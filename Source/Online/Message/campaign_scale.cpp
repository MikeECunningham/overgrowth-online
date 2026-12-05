#include "campaign_scale.h"
#include <Online/online.h>

namespace OnlineMessages {
CampaignScale::CampaignScale() : OnlineMessageBase(OnlineMessageCategory::LEVEL_PERSISTENT) {}
CampaignScale::CampaignScale(CommonObjectID character, float vitality, float damage, float armor, float ai, int armor_regions, float base, uint8_t throw_ranks)
    : OnlineMessageBase(OnlineMessageCategory::LEVEL_PERSISTENT), character(character), vitality(vitality), damage(damage), armor(armor), ai(ai), base(base), armor_regions(armor_regions), throw_ranks(throw_ranks) {}
binn* CampaignScale::Serialize(void* object) {
    auto* m = static_cast<CampaignScale*>(object);
    binn* data = binn_object();
    binn_object_set_int32(data, "c", m->character);
    binn_object_set_float(data, "v", m->vitality);
    binn_object_set_float(data, "d", m->damage);
    binn_object_set_float(data, "r", m->armor);
    binn_object_set_float(data, "a", m->ai);
    binn_object_set_int32(data, "m", m->armor_regions);
    binn_object_set_float(data, "b", m->base);
    if (m->throw_ranks) binn_object_set_uint8(data, "t", m->throw_ranks);
    return data;
}
void CampaignScale::Deserialize(void* object, binn* data) {
    auto* m = static_cast<CampaignScale*>(object);
    binn_object_get_int32(data, "c", &m->character);
    binn_object_get_float(data, "v", &m->vitality);
    binn_object_get_float(data, "d", &m->damage);
    binn_object_get_float(data, "r", &m->armor);
    binn_object_get_float(data, "a", &m->ai);
    m->throw_ranks = 0;
    binn_object_get_uint8(data, "t", &m->throw_ranks);
    m->base = -1;
    binn_object_get_float(data, "b", &m->base);
    m->armor_regions = -1;
    binn_object_get_int32(data, "m", &m->armor_regions);
}
void CampaignScale::Execute(const OnlineMessageRef&, void* object, PeerID) {
    auto* m = static_cast<CampaignScale*>(object);
    if (Online::Instance()->IsHosting()) return;
    Online::Instance()->ReceiveCampaignScale(m->character, m->vitality, m->damage, m->armor, m->ai, m->armor_regions, m->base, m->throw_ranks);
}
void* CampaignScale::Construct(void* memory) { return new (memory) CampaignScale(); }
void CampaignScale::Destroy(void* object) { static_cast<CampaignScale*>(object)->~CampaignScale(); }
}
