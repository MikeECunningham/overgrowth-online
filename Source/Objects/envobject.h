//-----------------------------------------------------------------------------
//           Name: envobject.h
//      Developer: Wolfire Games LLC
//    Description:
//        License: Read below
//-----------------------------------------------------------------------------
//
//   Copyright 2022 Wolfire Games LLC
//
//   Licensed under the Apache License, Version 2.0 (the "License");
//   you may not use this file except in compliance with the License.
//   You may obtain a copy of the License at
//
//       http://www.apache.org/licenses/LICENSE-2.0
//
//   Unless required by applicable law or agreed to in writing, software
//   distributed under the License is distributed on an "AS IS" BASIS,
//   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
//   See the License for the specific language governing permissions and
//   limitations under the License.
//
//-----------------------------------------------------------------------------
#pragma once

#include <Online/online_datastructures.h>
#include <Online/time_interpolator.h>

#include <Asset/Asset/objectfile.h>
#include <Asset/Asset/averagecolorasset.h>

#include <Editors/editor_types.h>
#include <Editors/editor_utilities.h>

#include <Objects/object.h>
#include <Graphics/textureref.h>

#include <Math/overgrowth_geometry.h>
#include <Game/color_tint_component.h>

#include <cmath>
#include <memory>
#include <list>

class DetailObjectSurface;
struct EnvInstanceData;
class ObjectEditor;
class ObjectsEditor;
class DecalObject;
class Collision;
class BulletObject;
class BulletWorld;
class quaternion;

using std::list;

const char _hull_cache_version = 2;
struct HullCache {
    std::vector<vec3> point_cloud;
    std::vector<vec3> verts;
    std::vector<int> faces;
};
typedef std::map<std::string, HullCache> HullCacheMap;

class PlantComponent {
    float plant_shake;
    vec3 angle;
    vec3 ang_vel;
    vec3 pivot;
    bool was_active;
    bool needs_set_inactive;
    HullCache *hull_cache;

   public:
    PlantComponent();
    bool IsPivotCalculated() const;
    mat4 GetTransform(float scale) const;
    quaternion GetQuaternion(float scale) const;
    float GetPlantShake(float scale) const;
    vec3 GetPivot() const;

    bool IsActive();
    bool NeedsSetInactive();
    void SetPivot(BulletWorld &bw, const vec3 &pos, float radius);
    void Update(float timestep);
    void HandleCollision(const vec3 &position, const vec3 &velocity);
    void ClearPivot();
    HullCache *GetHullCache();
    void SetHullCache(HullCache *hc);
};

class Model;
class MovementObject;
struct MaterialEvent;
struct MaterialParticle;

class EnvObject : public Object {
   public:
    uint64_t scene_order = 0;  // link order, independent of ID reuse and draw sorting
    bool NeedsOnlineUpdate() const;
    float timestamp_for_sendoff = 0.0f;
    std::unique_ptr<PlantComponent> plant_component_;
    ObjectFileRef ofr;

    BulletObject *bullet_object_;

    float sphere_radius_;
    vec3 sphere_center_;

    TextureAssetRef ambient_cube_ref_[6];

    bool no_navmesh;

    ModID modsource_;

    std::vector<TextureAssetRef> texture_ref_;
    std::vector<TextureAssetRef> normal_texture_ref_;
    std::vector<TextureAssetRef> translucency_texture_ref_;

    TextureAssetRef weight_map_ref_;
    std::vector<unsigned int> detail_texture_color_indices_;
    std::vector<unsigned int> detail_texture_normal_indices_;
    // Overgrowth Online (Graphics/pbr_material.h); maps: the slice, -1 none
    vec4 pbr_material_, pbr_layer_roughness_, pbr_layer_reflectance_, pbr_layer_maps_;
    std::vector<vec4> detail_texture_color_;
    std::vector<vec4> detail_texture_color_srgb_;

    std::vector<vec3> normal_override;
    std::vector<vec4> normal_override_custom;
    std::vector<int> ledge_lines;

    TextureRef normal_override_buffer;
    bool normal_override_buffer_dirty;

    bool csg_modified_;

    int model_id_;
    int gi_model_id_ = -1;  // (ObjectFile::gi_model's)
    int card_model_id_ = -1;  // (ObjectFile::card's, and its pictures)
    TextureAssetRef card_color_, card_normals_, card_shape_;
    bool added_to_physics_scene_;
    bool winding_flip;
    MovementObject *attached_;
    bool placeholder_;

    list<OnlineMessageRef> incoming_online_env_update;

    EnvObject();
    ~EnvObject() override;

    bool Initialize() override;
    void GetShaderNames(std::map<std::string, int> &shaders) override;
    void Update(float timestep) override;
    void UpdateBoundingSphere();
    bool InDrawRange(const vec3& eye, bool rays = false) const {
        float near_m, far_m;
        DrawLimits(&near_m, &far_m, rays);
        const float d = distance_squared(sphere_center_, eye + lod_shift);
        return d >= near_m * near_m && (far_m <= 0.0f || d < far_m * far_m);
    }
    // The distances it is drawn between, the stretch over which it dissolves included (envobject.frag, LOD_FADE: the
    // version that comes takes the pixels the one that goes leaves). Far 0: no limit
    // Rays: what they meet knows nothing of cards, a far tree has its triangles there
    void DrawLimits(float* near_m, float* far_m, bool rays = false) const {
        const float card = rays ? -1.0f : CardAt();
        if (card >= 0.0f && IsCard()) {
            *near_m = card * (1.0f - lod_band);
            *far_m = 0.0f;
            return;
        }
        const float band = ofr->crown_clusters > 0 ? 0.0f : lod_band;  // (a crown's versions are one and the same where they meet, envobject.vert's CrownPoint, and count from one point,
                                                                       // UpdateBoundingSphere: with both there, a leaf passes its own crown's nearest leaves for its light and the other's shaded it)
        *near_m = ofr->draw_near * (1.0f - band);
        *far_m = ofr->draw_far;
        if (*far_m <= 0.0f && ofr->draw_near <= 0.0f && hide_small) {
            *far_m = sphere_radius_ * kHideSmall;  // (a generated landscape has tens of thousands of small things: none is drawn once it is some 5 pixels)
        }
        *far_m *= 1.0f + band;
        if (card > 0.0f) {
            const float gone = card * (1.0f + lod_band);
            *far_m = *far_m <= 0.0f || *far_m > gone || ofr->draw_far >= card || ofr->card_until ? gone : *far_m;
            *near_m = *near_m < gone ? *near_m : gone;
        }
    }
    // Where one card takes over from all of a tree's parts (ObjectFile::card); below 0: nowhere
    float CardAt() const {
        return !cards || !hide_small || ofr->card_at < 0.0f ? -1.0f : ofr->card_at > 0.0f && card_from > 0.0f ? card_from : ofr->card_at;
    }
    bool IsCard() const { return card_model_id_ != -1 && card_color_.valid() && card_normals_.valid() && card_shape_.valid(); }
    static bool cards;       // (config tree_cards)
    static float card_from;  // (config tree_card_from: other metres than the files say, 0: theirs)
    static constexpr float kHideSmall = 230.0f;
    // Generated levels: models centred for certain. The engine keeps one copy of a model, centred or not as whoever loaded it first wanted (a grass
    // layer: not), and the caches shipped with the game are either. Levels made by hand were made round that; a generator counts on the centre.
    static bool own_centred_models;
    static bool crown_thins;  // a baked crown's clusters leave one by one with the distance (envobject.vert's CrownPoint); set as hide_small is
    static vec3 lod_shift;  // tests only (the bridge's "view"): the distances counted from beside the eye, so what is seen to change is the switching alone
    static float lod_band;  // the dissolving stretch, a share of the distance to each side (0: they switch at once); set as hide_small is

    // What the rays meet: of a landscape's small things only those near enough to shade or light what is seen
    bool InRayRange(const vec3& eye) const {
        return InDrawRange(eye, true) && (!hide_small || distance_squared(sphere_center_, eye) < sphere_radius_ * sphere_radius_ * (kRaySmall * kRaySmall));
    }
    // (gone all at once, a fern's or a stone's shade was seen to go, user 12-23: there it is smaller and smaller first)
    static constexpr float kRaySmall = 70.0f, kRayWhole = 48.0f;  // times its radius
    float RayShare(const vec3& eye) const {
        const float d2 = distance_squared(sphere_center_, eye), whole = sphere_radius_ * kRayWhole;
        if (!hide_small || d2 <= whole * whole) return 1.0f;
        return std::max(0.02f, 1.0f - (std::sqrt(d2) / sphere_radius_ - kRayWhole) / (kRaySmall - kRayWhole));
    }

    static int water_part;   // Overgrowth Online: 1 while the water is drawn once more, finely, about the camera (Source/Water)
    static bool hide_small;  // set with each level's sky (Sky::BakeFirstPass)

    std::string GetLabel();

    // Drawing
    void Draw() override;
    const vec4 &WindFoot();  // Overgrowth Online: where the plant it is, or is of, stands in its model's space; w how tall that is (Weather::Foot)
    void DrawInstances(EnvObject **instance_array, int num_instances, const mat4 &proj_view_matrix, const mat4 &prev_proj_view_matrix, const std::vector<mat4> *shadow_matrix, const vec3 &cam_pos, Object::DrawType type, EnvInstanceData *shared = nullptr, bool prepared = false);
    static void AfterDrawInstances();
    bool HasDetailObjectSurfaces() const { return !detail_object_surfaces.empty(); }
    // Overgrowth Online (RT): its grass and other detail objects, for the ray-traced scene
    const std::vector<DetailObjectSurface *> &DetailObjectSurfaces() const { return detail_object_surfaces; }
    void DrawDetailObjectInstances(EnvObject **instance_array, int num_instances, Object::DrawType type);
    void PreDrawCamera(float curr_game_time) override;
    void DrawDepthMap(const mat4 &proj_view_matrix, const vec4 *cull_planes, int num_cull_planes, Object::DrawType draw_type) override;
    void SetEnabled(bool val) override;
    void SetCollisionEnabled(bool val) override;
    void ReceiveObjectMessageVAList(OBJECT_MSG::Type type, va_list args) override;

    void GetObj2World(float *obj2world);

    void EnvInterpolate(uint16_t pending_updates);

    // Line hits
    int lineCheck(const vec3 &start, const vec3 &end, vec3 *point, vec3 *normal = 0) override;

    bool UpdatePhysicsTransform();
    void GetDisplayName(char *buf, int buf_size) override;

    void CreatePhysicsShape();

    void Moved(Object::MoveType type) override;
    void RemovePhysicsShape();
    const Model *GetModel() const;
    vec3 GetBoundingBoxSize();
    void HandleMaterialEvent(const std::string &the_event, const vec3 &event_pos, int *tri) override;
    const MaterialEvent &GetMaterialEvent(const std::string &the_event, const vec3 &event_pos, int *tri) override;
    const MaterialEvent &GetMaterialEvent(const std::string &the_event, const vec3 &event_pos, const std::string &mod, int *tri) override;
    const MaterialDecal &GetMaterialDecal(const std::string &type, const vec3 &pos, int* tri = NULL) override;
    const MaterialParticle &GetMaterialParticle(const std::string &type, const vec3 &pos, int* tri = NULL) override;
    MaterialRef GetMaterial(const vec3 &pos, int *tri = NULL) override;
    void UpdateDetailScale();
    bool Load(const std::string &type_file);
    void Reload() override;
    const vec3 &GetColorTint();
    const float &GetOverbright();
    void LoadModel();
    BulletWorld *GetBulletWorld();
    int GetCollisionModelID();
    void CreateBushPhysicsShape();
    void ReceiveASVec3Message(int type, const vec3 &vec_a, const vec3 &vec_b) override;
    void CreateLeaf(vec3 pos, vec3 vel, int iterations);
    bool SetFromDesc(const EntityDescription &desc) override;
    void GetDesc(EntityDescription &desc) const override;
    void UpdateParentHierarchy() override;
    void SetCSGModified();
    typedef std::vector<DetailObjectSurface *> DOSList;
    // Overgrowth Online (RT): the colour tint its draw gives it (reflections see it)
    vec3 RtDisplayTint() { return GetDisplayTint(); }
    vec3 GetDisplayTint() const;

   protected:
    EntityType GetType() const override { return _env_object; }
    DOSList detail_object_surfaces;

    ColorTintComponent color_tint_component_;
    vec3 base_color_tint;
    vec3 cached_combined_tint_;

    vec3 m_transform_starting_sphere_center;
    float m_transform_starting_sphere_radius;

    std::set<AverageColorRef> average_color_refs;
    MaterialRef ofr_material;

    TimeInterpolator network_time_interpolator;

   private:
    void CalculateDisplayTint_();
};

void DefineEnvObjectTypePublic(ASContext *as_context);
