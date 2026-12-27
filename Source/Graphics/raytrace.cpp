//-----------------------------------------------------------------------------
//           Name: raytrace.cpp
//      Developer: Overgrowth Online (crxhvrd)
//    Description: See raytrace.h
//        License: Apache-2.0, like the rest of the engine (see LICENSE)
//-----------------------------------------------------------------------------
#include "raytrace.h"

#include <Graphics/pbr_material.h>
#include <Graphics/camera.h>
#include <Graphics/detailobjectsurface.h>
#include <Graphics/graphics.h>
#include <Graphics/models.h>
#include <Graphics/textures.h>
#include <Graphics/render_backend.h>
#include <Graphics/sky.h>
#include <Graphics/temporal.h>
#include <Graphics/Vulkan/vk_backend.h>
#include <Graphics/Vulkan/vk_gl.h>
#include <Graphics/Vulkan/vk_rt.h>
#include <Editors/entity_type.h>
#include <Internal/config.h>
#include <Internal/profiler.h>
#include <Graphics/frame_timers.h>
#include <Internal/timer.h>
#include <Logging/logdata.h>
#include <Main/scenegraph.h>
#include <Math/quaternions.h>
#include <Objects/dynamiclightobject.h>
#include <Objects/decalobject.h>
#include <Objects/envobject.h>
#undef near  // (windows.h's, through decalobject.h: a name below)
#undef far
#include <Objects/itemobject.h>
#include <Objects/movementobject.h>
#include <Objects/riggedobject.h>
#include <Objects/terrainobject.h>

#include <Threading/job_system.h>
#include <Weather/meadow.h>
#include <Weather/air.h>
#include <Weather/sway.h>
#include <Weather/winter.h>
#include <cstdlib>
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <unordered_map>
#include <map>
#include <memory>
#include <tuple>
#include <cmath>
#include <cstring>
#include <string>

extern Config config;
extern Timer game_timer;

namespace Raytrace {
namespace {

bool GatherJobs() {
    static const bool enabled = [] {
        const char* value = std::getenv("OGMP_RT_GATHER");
        return !value || strcmp(value, "0") != 0;
    }();
    return enabled && Jobs::WorkerCount() > 0;
}

struct State {
    // At the scene's size (VkRt::LightingPass): the raw result and the denoiser's history,
    // this frame's [current] and last frame's; the mask the colour pass reads; what sizes
    // the penumbras
    TextureRef raw[2], history[2], mask, extra;
    TextureRef full_depth;    // (last frame's as its colour pass left it: with the plants the prepass leaves out, for their shade)
    bool full_there = false;  // (... kept)
    // GI's (rt_gi): its raw result and directions (NRD's input), what the colour pass reads
    // (REBLUR's SH0 and SH1)
    TextureRef gi_raw, gi_dir, gi_sh0, gi_sh1;
    TextureRef half_raw;      // (AO's raw result where it and GI are traced at half size)
    bool gi_half = false;     // (gi_raw and gi_dir are half size)
    bool gi_ready = false;
    bool gi_wanted = false;  // (rt_gi: the crowns' stand-ins are gathered)
    bool reflections_wanted = false;  // (rt_reflections: what they shade things by is gathered)
    bool gi_rr = false;  // (this scene's GI is raw, for DLSS Ray Reconstruction: gi_raw and gi_dir)
    std::string gi_level;  // (the level the radiance cache holds: another empties it)
    std::vector<float> lights;  // (the scene's point lights in view, LightingPass::lights)
    std::vector<float> grass;   // (a grass surface's instances' transforms, this frame's)
    size_t grass_count = 0;
    // What glows (lava, #GLOW, #EMISSIVE), this scene's: its box (its model's, in its own
    // space) and where it is, for the lights by it (GatherLights: a lamp's, not a fill's)
    struct alignas(16) Emitter {
        alignas(16) mat4 transform, inverse;
        vec3 min, max;
    };
    static_assert(alignof(Emitter) >= 16 && sizeof(Emitter) % 16 == 0, "RT emitter matrix stride");
    std::vector<Emitter> emitters;
    int current = 0;
    int width = 0, height = 0;
    bool ready = false;
    uint32_t frame = 0;
    // Last frame's trace, if there was one: where its history goes on from
    bool have_prev = false;
    uint64_t prev_presented = 0;
    mat4 prev_proj_view;
    vec3 prev_camera;
    // NRD's: last frame's unjittered world-to-clip, view and (NRD's, rows flipped)
    // projection; whether NRD denoised it
    mat4 prev_unjittered, prev_view, prev_nrd_proj;
    bool nrd_last = false;
    // The level's light probes as a regular grid for GI's hits (VkRt::LightingPass::
    // probe_grid): the colour pass's ambient light at any point, as LightProbeCollection
    // interpolates it, sampled at the grid's corners. Built a slice of points a frame once
    // the probes are done baking, again when they change
    struct ProbeGrid {
        std::vector<uint32_t> data;      // (the finished one's points, 12 words each)
        uint64_t version = 0;
        int data_dims[3] = {0, 0, 0};
        float data_min[3] = {}, data_inv[3] = {};
        std::vector<uint32_t> building;  // (the next one, part done)
        uint64_t source = 0;             // (what the probes were when it was started)
        int dims[3] = {0, 0, 0};
        vec3 min, cell;
        int next = 0, guess = -1;
        bool active = false;
    } probes;
    // What GI's hits read of the game's ambient light (VkRt::LightingPass::probe_grid): a
    // header of 16 words (the grid's points a side and 1 if there is one; its first point;
    // 1 / its step; the shadow decals' count and first word), the grid's points, then the
    // level's shadow decals (16 words: world to the decal's box (3 rows of 4), its kind,
    // its tint's first channel). A new version when either changes
    std::vector<uint32_t> ambient;
    uint64_t ambient_version = 0;
    uint64_t ambient_grid = ~0ull, ambient_decals = 0;
};
State s;

TextureRef MakeTarget(int width, int height, GLint format, GLenum channels, const char* name) {
    vkgl::NextTextureWritable();  // (the passes write it)
    TextureRef t = Textures::Instance()->makeRectangularTexture(width, height, format, channels);
    Textures::Instance()->SetTextureName(t, name);
    return t;
}

// An object's colour texture (an alpha-tested one's alpha cuts it out; reflections see it), 0: none
GLuint ColorTexture(EnvObject* eo) {
    if (eo->texture_ref_.empty() || !eo->texture_ref_[0].valid()) {
        return 0;
    }
    return Textures::Instance()->returnTexture(eo->texture_ref_[0]);  // (VkRt leaves an alpha-tested one out until it's loaded)
}

// How far an object's texture moves down a second (envobject.vert #SCROLL_*: water)
float Scroll(const std::string& shader) {
    if (shader.find("#SCROLL_VERY_SLOW") != std::string::npos) {
        return 0.2f;
    }
    if (shader.find("#SCROLL_SLOW") != std::string::npos) {
        return 0.3f;
    }
    if (shader.find("#SCROLL_FAST") != std::string::npos) {
        return 3.0f;
    }
    if (shader.find("#SCROLL_MEDIUM") != std::string::npos) {
        return 1.0f;
    }
    return 0.0f;
}

// A plant as its draw places and moves it (EnvObject's batch: the bend a push gives it in
// its rotation, its shake in the colour tint's alpha; envobject.vert #PLANT the wind)
struct alignas(16) PlantInput {
    alignas(16) quaternion rotation;
    vec3 translation, scale, center;
    float radius, shake, time;
    vec4 foot;  // (Weather::Foot)
    float share;  // (EnvObject::RayShare)
};

PlantInput ReadPlant(EnvObject* eo, const vec3& eye) {
    PlantComponent* plant = eo->plant_component_.get();
    quaternion rotation = eo->GetRotation();
    float shake = 0.0f;
    if (plant && plant->IsActive()) {
        rotation = plant->GetQuaternion(eo->sphere_radius_) * eo->GetRotation();
    }
    if (plant) {
        shake = plant->GetPlantShake(eo->sphere_radius_);
    }
    if (eo->attached_ != NULL) {
        shake = 0.0f;  // (its draw's tint alpha -1: no shake)
    }
    return {rotation, eo->GetTranslation(), eo->GetScale(), eo->sphere_center_,
            eo->sphere_radius_, shake, game_timer.GetRenderTime(), eo->WindFoot(), eo->RayShare(eye)};
}

// Smaller about `foot`: a small thing far off leaves the rays' scene this way (EnvObject::RayShare)
void Dwindle(float* t, float share, const vec3& foot) {
    for (int k = 0; k < 12; ++k) t[k] *= share;
    for (int k = 0; k < 3; ++k) t[12 + k] = foot[k] + (t[12 + k] - foot[k]) * share;
}

bool PreparePlant(const PlantInput& input, const VkRt::Surface& surface, const vec3& camera_pos,
                  float plant_range, VkRt::PlantPose& pose) {
    const quaternion& rotation = input.rotation;
    const vec3& scale = input.scale;
    const vec3& translation = input.translation;
    alignas(16) mat4 translation_mat;
    translation_mat.SetTranslation(translation);
    alignas(16) mat4 scale_mat;
    scale_mat.SetScale(scale);
    alignas(16) const mat4 transform = translation_mat * Mat4FromQuaternion(rotation) * scale_mat;
    memcpy(pose.transform, transform.entries, sizeof(pose.transform));
    if (!surface.waterfall) {  // (the wind leans it: envobject.vert, WindLean)
        const vec3 foot = transform * vec3(input.foot[0], input.foot[1], input.foot[2]);
        const vec2 lean = Weather::Lean(foot, input.foot[3] * std::fabs(scale[1]), input.time, camera_pos);
        Weather::LeanTransform(pose.transform, lean, foot[1]);
        pose.lean[0] = lean[0];
        pose.lean[1] = lean[1];
        pose.lean[2] = foot[1];
    }
    for (int i = 0; i < 3; ++i) {
        pose.scale[i] = scale[i];
        pose.translation[i] = translation[i];
    }
    for (int i = 0; i < 4; ++i) {
        pose.rotation[i] = rotation.entries[i];
    }
    pose.time = input.time;
    pose.shake = input.shake;
    for (int i = 0; i < 3; ++i) {
        pose.eye[i] = camera_pos[i];
    }
    pose.scroll = surface.scroll;
    pose.waterfall = surface.waterfall;
    if (input.share < 1.0f) {
        Dwindle(pose.transform, input.share, transform * vec3(input.foot[0], input.foot[1], input.foot[2]));
    }
    // (moved where the camera is near: farther, the wind's flutter is under a pixel)
    return distance(camera_pos, input.center) - input.radius < plant_range;
}

// What the colour pass draws: static meshes that aren't transparent or invisible, the
// terrain, items, characters (skinned as their draw does)
// A model's box in its own space (its vertices'), worked out once
void ModelBox(int model_id, const Model& model, vec3* min, vec3* max) {
    static std::unordered_map<int, std::pair<vec3, vec3> > boxes;
    auto it = boxes.find(model_id);
    if (it == boxes.end()) {
        vec3 lo(FLT_MAX), hi(-FLT_MAX);
        for (size_t i = 0; i + 2 < model.vertices.size(); i += 3) {
            for (int k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], model.vertices[i + k]);
                hi[k] = std::max(hi[k], model.vertices[i + k]);
            }
        }
        it = boxes.emplace(model_id, std::make_pair(lo, hi)).first;
    }
    *min = it->second.first;
    *max = it->second.second;
}

// What an object file's shader name says about its surface, read once per object file
// (the gather walks every static mesh each frame: no string searches there)
struct ShaderTraits {
    std::string shader;  // (the name it was read from: one that changed is read again)
    bool invisible = false, alpha = false, metalness_pbr = false, plant = false, waterfall = false, layered = false;
    VkRt::Surface::NormalMap normals = VkRt::Surface::kObjectNormals;
    float scroll = 0.0f, emission = 0.0f;
    int season_of = -1;  // (the gather its leaves' season was asked for: string searches, once a frame for all trees of a kind)
    vec4 season;
};
int g_gathers = 0;
const ShaderTraits& Traits(const ObjectFile* file) {
    static std::unordered_map<const ObjectFile*, ShaderTraits> cache;
    ShaderTraits& t = cache[file];
    if (t.shader.empty() || t.shader != file->shader_name) {
        const std::string& shader = file->shader_name;
        t.shader = shader;
        t.invisible = shader.find("#INVISIBLE") != std::string::npos;
        t.alpha = shader.find("#ALPHA") != std::string::npos;
        t.metalness_pbr = shader.find("#METALNESS_PBR") != std::string::npos;
        t.plant = shader.find("#PLANT") != std::string::npos;
        t.waterfall = shader.find("#WATERFALL") != std::string::npos;
        t.layered = shader.find("#DETAILMAP4") != std::string::npos;
        // (envobject.frag: a layered one's normal map is its model's unless #BASE_TANGENT; one that was turned as it was joined shows its corners')
        const bool tangent = shader.find(t.layered ? "#BASE_TANGENT" : "#TANGENT") != std::string::npos;
        t.normals = t.plant || shader.find("#TURNED") != std::string::npos ? VkRt::Surface::kNoNormals : tangent ? VkRt::Surface::kTangentNormals : VkRt::Surface::kObjectNormals;
        t.scroll = Scroll(shader);
        // (what glows: its colour is its emission, the point lights around it its light; as
        // bright as envobject.frag draws it: #MAGMA_FLOOR its colour * 16 by a mask and a
        // noise about a quarter on average, #MAGMA_FLOW * 2 by a mask about 0.4, #GLOW * 5,
        // #EMISSIVE * 1)
        t.emission = shader.find("#MAGMA_FLOOR") != std::string::npos ? 4.0f
                     : shader.find("#MAGMA_FLOW") != std::string::npos ? 0.8f
                     : shader.find("#GLOW") != std::string::npos       ? 5.0f
                     : shader.find("#EMISSIVE") != std::string::npos   ? 1.0f
                                                                       : 0.0f;
    }
    if (t.plant && t.season_of != g_gathers) {
        t.season_of = g_gathers;
        t.season = Weather::WinterLeaf(file->color_map);
    }
    return t;
}

// ... and the rest of what it is drawn by, for reflections (rt_hit.glsl)
void Shading(EnvObject* eo, const ShaderTraits& traits, VkRt::Surface& surface) {
    Textures* textures = Textures::Instance();
    const auto of = [textures](const std::vector<TextureAssetRef>& refs) {
        return refs.empty() || !refs[0].valid() ? 0 : textures->returnTexture(refs[0]);
    };
    if (traits.plant) {
        surface.kind = VkRt::Surface::kLeaves;
        const vec3 tint = eo->RtDisplayTint();
        const vec4& season = traits.season;
        for (int i = 0; i < 4; ++i) {
            surface.material[i] = i == 3 ? 1.0f : 0.0f;  // (no turn: AddPlant)
            surface.more[i] = season[i];
        }
        for (int i = 0; i < 3; ++i) {
            surface.tint[i] = tint[i];
        }
        surface.weights = of(eo->translucency_texture_ref_);
        return;
    }
    surface.normals = traits.normals;
    surface.normal_map = of(eo->normal_texture_ref_);
    for (int i = 0; i < 3; ++i) {
        surface.material[i] = eo->pbr_material_[i];
    }
    if (g_natural_level && g_pbr_level && eo->ofr->rock) {
        surface.scan = RockScanColor();
    }
    if (traits.layered && eo->weight_map_ref_.valid()) {
        surface.kind = VkRt::Surface::kLayered;
        surface.weights = textures->returnTexture(eo->weight_map_ref_);
        const GLuint array = textures->returnTexture(textures->getDetailColorArray());
        const vec3 scale = eo->GetScale();
        const float density = Models::Instance()->GetModel(eo->model_id_).texel_density;
        const float size = std::max(scale[0], std::max(scale[1], scale[2])) / std::max(density, 1e-6f) * 0.15f;
        float rough = 0.0f, reflects = 0.0f;
        for (int i = 0; i < 4; ++i) {
            surface.more[i] = i < (int)eo->ofr->m_detail_map_scale.size() ? size * eo->ofr->m_detail_map_scale[i] : 1.0f;  // (EnvObject::DrawInstances' detail scale)
            if (i < (int)eo->detail_texture_color_indices_.size()) {
                surface.layers[i].array = array;
                surface.layers[i].slice = (int)eo->detail_texture_color_indices_[i];
            }
            rough += 0.25f * eo->pbr_layer_roughness_[i];
            reflects += 0.25f * eo->pbr_layer_reflectance_[i];
        }
        surface.material[0] = rough;
        surface.material[1] = 0.0f;
        surface.material[2] = reflects;
        return;
    }
    surface.kind = traits.metalness_pbr ? VkRt::Surface::kMade : VkRt::Surface::kThing;
    if (eo->pbr_material_[3] > 0.0f && eo->ofr->pbr_map_texture.valid()) {
        surface.weights = textures->returnTexture(eo->ofr->pbr_map_texture);
    }
}

bool MeshSurface(EnvObject* eo, const ShaderTraits& traits, VkRt::Surface& surface) {
    PROFILER_RANGE(material_timer, "RT material resolution", 64);
    if (traits.invisible) {
        return false;
    }
    surface.texture = ColorTexture(eo);
    surface.alpha_tested = traits.alpha;
    if (surface.alpha_tested && surface.texture == 0) {
        return false;  // (an alpha-tested one whose texture isn't there yet: later)
    }
    surface.scroll = traits.scroll;
    surface.double_sided = eo->ofr->double_sided;
    surface.waterfall = traits.waterfall;
    // (its tint as its draw tints it: by its normal map's alpha, the whole of it for
    // #METALNESS_PBR, none for an alpha-tested one)
    if (!surface.alpha_tested) {
        const vec3 tint = eo->RtDisplayTint();
        surface.tint[0] = tint[0];
        surface.tint[1] = tint[1];
        surface.tint[2] = tint[2];
        if (!traits.metalness_pbr && !eo->normal_texture_ref_.empty() && eo->normal_texture_ref_[0].valid()) {
            surface.tint_mask = Textures::Instance()->returnTexture(eo->normal_texture_ref_[0]);
        }
    }
    surface.emission = traits.emission;
    surface.emitter = surface.emission > 0.0f;
    if (s.reflections_wanted) {
        Shading(eo, traits, surface);
    }
    return true;
}

// A tree's wood leans with its leaves (envobject.vert #SWAYS): is this piece near enough to? (Of its middle: its foot is within 25 m)
bool WoodSways(const vec3& at, const vec3& eye) {
    const float within = Weather::kSwaysWithin + 25.0f;
    return Weather::Blows() && distance_squared(at, eye) < within * within;
}

// Where a thing that isn't a plant stands for the rays: smaller far off, leaning if it is a tree's wood (any thread; lo, hi: its model's box)
mat4 Leaning(EnvObject* eo, const vec3& lo, const vec3& hi, const vec3& eye, float time) {
    mat4 transform = eo->GetTransform();
    const float share = eo->RayShare(eye);
    if (share < 1.0f) {
        const vec3 middle = transform * ((lo + hi) * 0.5f), half = (hi - lo) * 0.5f;
        const float down = std::fabs(transform.entries[1]) * half[0] + std::fabs(transform.entries[5]) * half[1] + std::fabs(transform.entries[9]) * half[2];
        Dwindle(transform.entries, share, middle - vec3(0.0f, down, 0.0f));
    }
    if (eo->ofr->sways) {
        const vec4& at = eo->WindFoot();
        const vec3 foot = transform * vec3(at[0], at[1], at[2]);
        Weather::LeanTransform(transform.entries, Weather::Lean(foot, at[3] * std::fabs(eo->GetScale()[1]), time, eye), foot[1]);
    }
    return transform;
}

void AddLeaning(EnvObject* eo, const Model& model, const vec3& eye, const VkRt::Surface& surface) {
    vec3 lo, hi;
    ModelBox(eo->model_id_, model, &lo, &hi);
    VkRt::AddMesh(model, Leaning(eo, lo, hi, eye, game_timer.GetRenderTime()).entries, surface);
}

struct StaticScene {
    struct Group {
        std::atomic<uint32_t> sample{0};  // (one of them)
        std::atomic<bool> active{false};
        bool valid = false;
    };
    using Key = std::tuple<int, const void*, const void*, const void*>;
    std::map<Key, Group> groups;
    struct Row {
        uint32_t index;
        Group* group;
        bool sways;  // (a tree's wood: near the eye it moves with the wind)
        vec3 at;
    };
    std::vector<Row> rows;
    std::vector<int> slot;
    std::vector<std::vector<uint32_t>> leaving;

    void Remove(size_t i) {
        slot[rows[i].index] = -1;
        if (i + 1 != rows.size()) {
            rows[i] = rows.back();
            slot[rows[i].index] = (int)i;
        }
        rows.pop_back();
        VkRt::RemoveStaticMesh(i);
    }

    void Begin(const std::vector<EnvObject*>& objects, RayVisibility& rays, const vec3& eye) {
        PROFILER_ZONE(g_profiler_ctx, "RT retain static meshes");
        if (!VkRt::BeginScene(rays.generation)) {
            rows.clear();
            groups.clear();
            slot.assign(objects.size(), -1);
        }
        for (uint32_t i : rays.changes) {
            if (slot[i] >= 0) Remove(slot[i]);
        }
        rays.changes.clear();
        for (auto& g : groups) g.second.active = false;
        // (which go: by several threads; they are taken out one by one, the last first)
        const size_t grain = 2048;
        const bool blows = Weather::Blows();
        leaving.resize((rows.size() + grain - 1) / grain);
        Jobs::ParallelFor(Jobs::JobCategory::RayTracing, (int)leaving.size(), 1, [&](int begin, int end) {
            for (int n = begin; n < end; ++n) {
                leaving[n].clear();
                const size_t last = std::min(rows.size(), (n + 1) * grain);
                for (size_t i = n * grain; i < last; ++i) {
                    const Row& row = rows[i];
                    if (rays.visible[row.index] != 1 || (row.sways && blows && WoodSways(row.at, eye))) {
                        leaving[n].push_back((uint32_t)i);
                    } else if (!row.group->active.load(std::memory_order_relaxed)) {
                        row.group->sample.store(row.index, std::memory_order_relaxed);
                        row.group->active.store(true, std::memory_order_relaxed);
                    }
                }
            }
        });
        for (size_t n = leaving.size(); n-- > 0;) {
            for (size_t i = leaving[n].size(); i-- > 0;) Remove(leaving[n][i]);
        }
        bool changed = false;
        for (auto& g : groups) {
            Group& group = g.second;
            if (!group.active) continue;
            EnvObject* obj = objects[group.sample];
            const auto& traits = Traits(obj->ofr.operator->());
            VkRt::Surface surface;
            group.valid = !traits.plant && !traits.waterfall && MeshSurface(obj, traits, surface) &&
                          VkRt::StaticMeshCurrent(slot[group.sample], Models::Instance()->GetModel(obj->model_id_), surface);
            if (!group.valid) changed = true;
        }
        if (changed) {
            for (size_t i = rows.size(); i-- > 0;) {
                if (!rows[i].group->valid) Remove(i);
            }
        }
    }

    void Add(uint32_t index, EnvObject* obj, const Model& model, const VkRt::Surface& surface) {
        VkRt::AddMesh(model, obj->GetTransform().entries, surface);
        if ((size_t)VkRt::SceneInstances() == rows.size()) return;
        const auto texture = [](const std::vector<TextureAssetRef>& refs) -> const void* {
            return refs.empty() || !refs.front().valid() ? nullptr : refs.front().operator->();
        };
        Key key(obj->model_id_, obj->ofr.operator->(), texture(obj->texture_ref_), texture(obj->normal_texture_ref_));
        slot[index] = (int)rows.size();
        rows.push_back({index, &groups[key], obj->ofr->sways, obj->GetTranslation()});
    }
};

// CullRays and Begin have finished. Nothing changes the generation, slots or
// objects until the join. Each range retains source order, including loose meshes.
struct MeshRange {
    std::vector<uint32_t> indices;
};

void SelectMeshes(const std::vector<EnvObject*>& meshes, const RayVisibility* rays,
                  const StaticScene& cache, const vec3& eye, std::vector<MeshRange>& ranges) {
    PROFILER_ZONE(g_profiler_ctx, "RT classify meshes");
    const size_t grain = rays ? 2048 : 256;
    ranges.resize((meshes.size() + grain - 1) / grain);
    Jobs::ParallelFor(Jobs::JobCategory::RayTracing, (int)ranges.size(), 1, [&](int begin, int end) {
        for (int r = begin; r < end; ++r) {
            auto& indices = ranges[r].indices;
            indices.clear();
            const size_t last = std::min(meshes.size(), (r + 1) * grain);
            for (size_t i = r * grain; i < last; ++i) {
                if (rays) {
                    if (!rays->visible[i] || cache.slot[i] >= 0) continue;
                } else {
                    const EnvObject* eo = meshes[i];
                    if (!eo->enabled_ || eo->transparent || !eo->ofr.valid() || !eo->InRayRange(eye)) continue;
                }
                indices.push_back((uint32_t)i);
            }
        }
    });
}

// A plant into the scene; one with a stand-in for GI's rays (ObjectFile::gi_model), that right
// after it: rt_gi.comp finds a leaf's own stand-in as the instance after the leaf's
void SubmitPlant(EnvObject* eo, const Model& model, const VkRt::PlantPose& pose, const VkRt::Surface& surface, bool deform) {
    const bool stand_in = s.gi_wanted && surface.alpha_tested && eo->gi_model_id_ != -1;
    if (!stand_in) {
        VkRt::AddPlant(eo, model, pose, surface, deform);
        return;
    }
    VkRt::Surface own = surface;
    own.no_gi = true;
    const int before = VkRt::SceneInstances();
    VkRt::AddPlant(eo, model, pose, own, deform);
    if (VkRt::SceneInstances() == before) {
        return;
    }
    const Model& other = Models::Instance()->GetModel(eo->gi_model_id_);
    const vec3 at = eo->ofr->gi_offset + other.old_center - Models::Instance()->GetModel(eo->model_id_).old_center;  // (`model` may be a crown's shape, CrownAt)
    float t[16];
    memcpy(t, pose.transform, sizeof(t));
    for (int i = 0; i < 3; ++i) {
        t[12 + i] += t[i] * at[0] + t[4 + i] * at[1] + t[8 + i] * at[2];
    }
    VkRt::Surface solid = surface;
    solid.gi_only = true;
    solid.weights = 0;  // (no reflection meets it)
    solid.double_sided = true;
    for (int i = 0; i < 3; ++i) {
        solid.tint[i] = eo->ofr->gi_tint[i];
    }
    VkRt::AddMesh(other, t, solid);
}

// A generated tree's crown as its draw has it at this distance (envobject.vert, CrownPoint): its clusters of leaves go one by one while the
// rest grow. The rays met every leaf up to where the next version takes over, and then that version's: the crown's own shade stepped there, and
// lay beside its leaves before (user 12-23). A shape for each 15 % fewer clusters, shared by all trees of the kind: with the eye they change
// every 8 % of the distance, each tree in its own time
constexpr float kCrownStep = 1.15f;
constexpr int kCrownShapes = 26;

std::unique_ptr<Model> CrownShape(const Model& model, const ObjectFile& file, float share) {
    std::unique_ptr<Model> out(new Model);
    share = std::min(file.crown_share / 1.3f, share);
    const float leaf = share < 0.769f ? 1.111f * share : 0.8545f + (1.0f - 0.8545f) * (share - 0.769f) / 0.231f;
    float pulled[2], grown[2];
    for (int i = 0; i < 2; ++i) {
        const float spread = file.crown_spread[i], in = std::max(0.25f, 1.0f - (1.0f / leaf - 1.0f) * spread);
        const float all = std::sqrt((1.0f + spread) / (in + spread / leaf));
        pulled[i] = std::sqrt(in) * all / file.crown_by[2 + i];
        grown[i] = all / (file.crown_by[i] * std::sqrt(leaf));
    }
    const size_t count = model.vertices.size() / 3;
    const bool normals = model.normals.size() >= count * 3, uvs = model.tex_coords.size() >= count * 2;
    std::vector<uint32_t> now(count, ~0u);
    for (size_t f = 0; f + 2 < model.faces.size(); f += 3) {
        float there[3];
        bool seen = false;
        for (int k = 0; k < 3; ++k) {
            const float order = std::floor(model.aux[model.faces[f + k] * 3 + 2] / 4096.0f);
            const float t = std::max(0.0f, std::min(1.0f, (1.3f * share - (order + 0.5f) / file.crown_clusters) / (0.3f * share)));
            there[k] = t * t * (3.0f - 2.0f * t);
            seen = seen || there[k] > 0.05f;
        }
        if (!seen) continue;
        for (int k = 0; k < 3; ++k) {
            const uint32_t v = model.faces[f + k];
            if (now[v] == ~0u) {
                now[v] = (uint32_t)(out->vertices.size() / 3);
                const float x = model.aux[v * 3 + 1], y = model.aux[v * 3 + 2], row = std::floor(x / 4096.0f), order = std::floor(y / 4096.0f);
                const float cell[3] = {x - 4096.0f * row, row, y - 4096.0f * order};
                for (int i = 0; i < 3; ++i) {
                    const int up = i == 1 ? 1 : 0;
                    const float middle = model.crown_box[i] + model.crown_box[3] * cell[i];
                    out->vertices.push_back(file.crown_heart[i] + (middle - file.crown_heart[i]) * pulled[up] + (model.vertices[v * 3 + i] - middle) * there[k] * grown[up]);
                    out->aux.push_back(i == 0 ? model.aux[v * 3] : 0.0f);
                    if (normals) out->normals.push_back(model.normals[v * 3 + i]);
                    if (uvs && i < 2) out->tex_coords.push_back(model.tex_coords[v * 2 + i]);
                }
            }
            out->faces.push_back(now[v]);
        }
    }
    return out;
}

// Which of them it has from there (any thread once it was asked on the main one), 0: the whole crown
int CrownShapeFrom(const EnvObject* eo, const Model& model, const vec3& eye) {
    const ObjectFile& file = *eo->ofr;
    if (file.crown_clusters <= 0 || !EnvObject::crown_thins || !EnvObject::hide_small || model.crown_box[3] <= 0.0f || model.aux.size() < model.vertices.size()) {
        return 0;
    }
    struct From {
        float at[kCrownShapes] = {};  // (squared, the distance each takes over at)
        From() {
            for (int i = 1; i < kCrownShapes; ++i) {
                const float d = 50.0f * std::pow(kCrownStep, (i - 0.5f) / 1.85f);
                at[i] = d * d;
            }
        }
    };
    static const From from;
    const float d = distance_squared(eo->sphere_center_, eye + EnvObject::lod_shift);
    const int shape = (int)(std::upper_bound(from.at + 1, from.at + kCrownShapes, d) - from.at) - 1;
    return std::max(0, std::min(std::min(shape, kCrownShapes - 1), (int)std::ceil(std::log(1.0f / std::max(0.03f, file.crown_least)) / std::log(kCrownStep))));
}

const Model& CrownModel(const EnvObject* eo, const Model& model, int shape) {
    const ObjectFile& file = *eo->ofr;
    if (shape <= 0) {
        return model;
    }
    struct Kind {
        std::string path;
        size_t vertices = 0;
        std::unique_ptr<Model> shapes[kCrownShapes];
    };
    static std::unordered_map<int, Kind> kinds;
    Kind& kind = kinds[eo->model_id_];
    if (kind.path != model.path || kind.vertices != model.vertices.size()) {  // (another model has its number now)
        for (auto& s : kind.shapes) s.reset();
        kind.path = model.path;
        kind.vertices = model.vertices.size();
    }
    std::unique_ptr<Model>& made = kind.shapes[shape];
    if (!made) {
        PROFILER_ZONE(g_profiler_ctx, "RT crown shape");
        made = CrownShape(model, file, std::max(file.crown_least, std::pow(kCrownStep, -(float)shape)));
        made->path = model.path + "@" + std::to_string(shape);
    }
    return made->faces.empty() ? model : *made;
}

const Model& CrownAt(const EnvObject* eo, const Model& model, const vec3& eye) {
    return CrownModel(eo, model, CrownShapeFrom(eo, model, eye));
}

// Keep the submission list small for ordinary props. Only deformed meshes
// need pose storage. Emitter bounds and resource lookups stay with the owner.
struct MovingMesh {
    EnvObject* object;
    const Model* model;
    VkRt::Surface surface;
    int plant, emitter;
};
struct alignas(16) PlantWork {
    PlantInput input;
    alignas(16) VkRt::PlantPose pose;
    bool deform;
};

void GatherMoving(const std::vector<EnvObject*>& meshes, Models* models, const vec3& eye, float plant_range) {
    static_assert(alignof(PlantWork) >= 16 && sizeof(PlantWork) % 16 == 0, "RT plant pose stride");
    static std::vector<MovingMesh> draws;
    static std::vector<PlantWork> plants;
    draws.clear();
    size_t count = 0;
    for (EnvObject* eo : meshes) {
        const ShaderTraits& traits = Traits(eo->ofr.operator->());
        VkRt::Surface surface;
        if (!MeshSurface(eo, traits, surface)) continue;
        const Model& model = models->GetModel(eo->model_id_);
        MovingMesh draw{eo, &model, surface, -1, -1};
        if (surface.emitter) {
            draw.emitter = (int)s.emitters.size();
            s.emitters.emplace_back();
            State::Emitter& e = s.emitters.back();
            e.transform = eo->GetTransform();
            ModelBox(eo->model_id_, model, &e.min, &e.max);
        }
        if (traits.plant || traits.waterfall) {
            if (count == plants.size()) plants.emplace_back();
            draw.plant = (int)count;
            plants[count++].input = ReadPlant(eo, eye);
            draw.model = &CrownAt(eo, model, eye);
        }
        draws.push_back(draw);
    }
    if (count || !s.emitters.empty()) {
        PROFILER_ZONE(g_profiler_ctx, "RT prepare poses and emitters");
        auto prepare = [&](int begin, int end) {
            for (int i = begin; i < end; ++i) {
                const MovingMesh& draw = draws[i];
                if (draw.emitter >= 0) {
                    State::Emitter& e = s.emitters[draw.emitter];
                    e.inverse = invert(e.transform);
                }
                if (draw.plant >= 0) {
                    PlantWork& p = plants[draw.plant];
                    p.deform = PreparePlant(p.input, draw.surface, eye, plant_range, p.pose);
                }
            }
        };
        if (count + s.emitters.size() >= 128)
            Jobs::ParallelFor(Jobs::JobCategory::RayTracing, (int)draws.size(), 32, prepare);
        else
            prepare(0, (int)draws.size());
    }
    for (const MovingMesh& draw : draws) {
        if (draw.plant >= 0) {
            const PlantWork& p = plants[draw.plant];
            SubmitPlant(draw.object, *draw.model, p.pose, draw.surface, p.deform);
        } else {
            AddLeaning(draw.object, *draw.model, eye, draw.surface);
        }
    }
}

// What moves (leaning trees, plants past the reach of their flutter, small things on their way out) by several threads: thousands of things of
// a few dozen kinds, each of which was looked up anew (4 ms of a landscape's 12 on the main thread, 12-23). A kind is what they share: it is
// made ready on the main thread once a scene, then every thread places its own things
struct RayKind {
    // (what tells one from another)
    const ObjectFile* file;
    int model_id, gi_model_id;
    const TextureAsset *texture, *normals, *through, *weights;
    // (as of this scene)
    EnvObject* sample;
    const Model* model;
    vec3 lo, hi, gi_offset;
    float layer_size[4];  // (a layered one's detail scales for each metre of its own scale)
    bool plant, slow, moves, tinted, layered, stands;
    uint32_t wanted = 0;  // (crown shapes in this scene, a bit each)
    bool ready = false;   // (made ready for this scene)
    VkRt::Prepared shapes[kCrownShapes], stand_in;

    static const TextureAsset* First(const std::vector<TextureAssetRef>& refs) {
        return refs.empty() || !refs.front().valid() ? nullptr : refs.front().operator->();
    }
    bool Is(const EnvObject* eo) const {
        return file == eo->ofr.operator->() && model_id == eo->model_id_ && gi_model_id == eo->gi_model_id_ && texture == First(eo->texture_ref_) &&
               normals == First(eo->normal_texture_ref_) && through == First(eo->translucency_texture_ref_) &&
               weights == (eo->weight_map_ref_.valid() ? eo->weight_map_ref_.operator->() : nullptr);
    }
};
static_assert(kCrownShapes <= 32, "RayKind::wanted");

struct RayKinds {
    uint64_t generation = 0;
    std::vector<std::unique_ptr<RayKind>> kinds;
    std::map<std::tuple<const void*, int, int, const void*, const void*, const void*, const void*>, int> known;
    std::vector<int> of;  // (each mesh's)

    void Read(RayKind& k) {  // (its traits; they change when a shader is loaded anew)
        const ShaderTraits& traits = Traits(k.file);
        k.plant = traits.plant;
        k.slow = traits.waterfall || traits.emission > 0.0f || traits.invisible;
        k.moves = traits.plant || k.slow;
        k.tinted = traits.plant ? s.reflections_wanted : !traits.alpha;
        k.layered = s.reflections_wanted && traits.layered && !traits.plant && k.weights;
        k.ready = false;
        k.wanted = 0;
    }

    void Begin(uint64_t scene_generation, size_t count) {
        if (generation != scene_generation || of.size() != count) {
            generation = scene_generation;
            kinds.clear();
            known.clear();
            of.assign(count, -1);
        }
        for (auto& k : kinds) Read(*k);
    }

    int Find(EnvObject* eo) {
        const auto weights = eo->weight_map_ref_.valid() ? eo->weight_map_ref_.operator->() : nullptr;
        const auto key = std::make_tuple((const void*)eo->ofr.operator->(), eo->model_id_, eo->gi_model_id_, (const void*)RayKind::First(eo->texture_ref_),
                                         (const void*)RayKind::First(eo->normal_texture_ref_), (const void*)RayKind::First(eo->translucency_texture_ref_), (const void*)weights);
        auto it = known.find(key);
        if (it != known.end()) return it->second;
        std::unique_ptr<RayKind> k(new RayKind());
        k->file = eo->ofr.operator->();
        k->model_id = eo->model_id_;
        k->gi_model_id = eo->gi_model_id_;
        k->texture = RayKind::First(eo->texture_ref_);
        k->normals = RayKind::First(eo->normal_texture_ref_);
        k->through = RayKind::First(eo->translucency_texture_ref_);
        k->weights = weights;
        k->sample = eo;
        k->model = &Models::Instance()->GetModel(eo->model_id_);
        ModelBox(eo->model_id_, *k->model, &k->lo, &k->hi);
        eo->WindFoot();
        Read(*k);
        kinds.push_back(std::move(k));
        return known[key] = (int)kinds.size() - 1;
    }

    void Ready(RayKind& k) {
        EnvObject* eo = k.sample;
        const ShaderTraits& traits = Traits(k.file);
        Models* models = Models::Instance();
        k.model = &models->GetModel(k.model_id);
        VkRt::Surface surface;
        k.stands = false;
        for (auto& p : k.shapes) p.ok = false;
        k.stand_in.ok = false;
        k.ready = true;
        if (!MeshSurface(eo, traits, surface)) return;
        const vec3 scale = eo->GetScale();
        const float most = std::max(scale[0], std::max(scale[1], scale[2]));
        for (int i = 0; i < 4; ++i) k.layer_size[i] = surface.more[i] / std::max(most, 1e-6f);
        k.layered = k.layered && surface.kind == VkRt::Surface::kLayered;
        if (k.plant) {  // (AddPlant)
            surface.double_sided = true;
            if (s.gi_wanted && surface.alpha_tested && k.gi_model_id != -1) {  // (SubmitPlant's stand-in)
                const Model& other = models->GetModel(k.gi_model_id);
                VkRt::Surface solid = surface;
                solid.gi_only = true;
                solid.weights = 0;
                for (int i = 0; i < 3; ++i) solid.tint[i] = k.file->gi_tint[i];
                VkRt::Prepare(other, solid, &k.stand_in);
                k.stands = k.stand_in.ok;
                surface.no_gi = k.stands;
                k.gi_offset = k.file->gi_offset + other.old_center - k.model->old_center;
            }
        }
        for (int i = 0; i < kCrownShapes; ++i) {
            if (k.wanted >> i & 1u) VkRt::Prepare(CrownModel(eo, *k.model, i), surface, &k.shapes[i]);
        }
    }
};

struct RayRange {
    struct Thing {
        EnvObject* object;
        const RayKind* kind;
        int shape;
    };
    std::vector<uint32_t> unknown;    // (of a kind not met yet)
    std::vector<uint32_t> entering;   // (stands still: into the retained scene)
    std::vector<EnvObject*> slow;     // (GatherMoving's: what glows, what flutters near the eye)
    std::vector<Thing> things;
    std::vector<uint32_t> wanted;     // (by kind: crown shapes)
    size_t rows = 0, first = 0;
};

// Everything the rays meet of the meshes that isn't in the retained scene yet
void GatherRest(const std::vector<EnvObject*>& meshes, const RayVisibility& rays, StaticScene& cache, const vec3& eye, float plant_range, Models* models) {
    static RayKinds kinds;
    static std::vector<RayRange> ranges;
    static std::vector<EnvObject*> slow;
    kinds.Begin(rays.generation, meshes.size());
    slow.clear();
    const size_t grain = 1024;
    ranges.resize((meshes.size() + grain - 1) / grain);
    const bool blows = Weather::Blows();
    auto sort = [&](RayRange& r, uint32_t i) {
        EnvObject* eo = meshes[i];
        const int id = kinds.of[i];
        const RayKind& k = *kinds.kinds[id];
        if (k.slow) {
            r.slow.push_back(eo);
        } else if (!k.moves && rays.visible[i] != 2 && !(blows && k.file->sways && WoodSways(eo->GetTranslation(), eye))) {
            r.entering.push_back(i);
        } else if (k.plant && distance(eye, eo->sphere_center_) - eo->sphere_radius_ < plant_range) {
            r.slow.push_back(eo);
        } else {
            const int shape = k.plant ? CrownShapeFrom(eo, *k.model, eye) : 0;
            r.things.push_back({eo, &k, shape});
            if (r.wanted.size() <= (size_t)id) r.wanted.resize(id + 1);
            r.wanted[id] |= 1u << shape;
        }
    };
    {
        PROFILER_ZONE(g_profiler_ctx, "RT entering meshes");
        Jobs::ParallelFor(Jobs::JobCategory::RayTracing, (int)ranges.size(), 1, [&](int begin, int end) {
            for (int n = begin; n < end; ++n) {
                RayRange& r = ranges[n];
                r.unknown.clear();
                r.entering.clear();
                r.slow.clear();
                r.things.clear();
                r.wanted.clear();
                const size_t last = std::min(meshes.size(), (n + 1) * grain);
                for (size_t i = n * grain; i < last; ++i) {
                    if (!rays.visible[i] || cache.slot[i] >= 0) continue;
                    if (kinds.of[i] < 0 || !kinds.kinds[kinds.of[i]]->Is(meshes[i])) {
                        r.unknown.push_back((uint32_t)i);
                    } else {
                        sort(r, (uint32_t)i);
                    }
                }
            }
        });
        for (RayRange& r : ranges) {
            for (uint32_t i : r.unknown) {
                kinds.of[i] = kinds.Find(meshes[i]);
                sort(r, i);
            }
            for (uint32_t i : r.entering) {
                EnvObject* eo = meshes[i];
                VkRt::Surface surface;
                if (MeshSurface(eo, Traits(eo->ofr.operator->()), surface)) cache.Add(i, eo, models->GetModel(eo->model_id_), surface);
            }
            slow.insert(slow.end(), r.slow.begin(), r.slow.end());
        }
        VkRt::FinishStaticMeshes();
    }
    PROFILER_ZONE(g_profiler_ctx, "RT moving meshes and emitters");
    GatherMoving(slow, models, eye, plant_range);
    for (RayRange& r : ranges) {
        for (size_t k = 0; k < r.wanted.size(); ++k) kinds.kinds[k]->wanted |= r.wanted[k];
        for (const RayRange::Thing& t : r.things) const_cast<RayKind*>(t.kind)->sample = t.object;
    }
    {
        PROFILER_ZONE(g_profiler_ctx, "RT prepare kinds");
        for (auto& k : kinds.kinds) {
            if (k->wanted) kinds.Ready(*k);
        }
    }
    size_t rows = 0;
    for (RayRange& r : ranges) {
        r.rows = 0;
        for (const RayRange::Thing& t : r.things) r.rows += t.kind->stands ? 2 : 1;
        r.first = rows;
        rows += r.rows;
    }
    if (!rows) return;
    const size_t first = VkRt::Reserve(rows);
    const float now = game_timer.GetRenderTime();
    {
        PROFILER_ZONE(g_profiler_ctx, "RT place meshes");
        Jobs::ParallelFor(Jobs::JobCategory::RayTracing, (int)ranges.size(), 1, [&](int begin, int end) {
            for (int n = begin; n < end; ++n) {
                size_t row = first + ranges[n].first;
                for (const RayRange::Thing& t : ranges[n].things) {
                    const RayKind& k = *t.kind;
                    EnvObject* eo = t.object;
                    const vec3 tint = eo->GetDisplayTint();
                    const float* own_tint = k.tinted ? &tint[0] : nullptr;
                    if (!k.plant) {
                        const vec3 scale = eo->GetScale();
                        const float most = std::max(scale[0], std::max(scale[1], scale[2]));
                        const float more[4] = {k.layer_size[0] * most, k.layer_size[1] * most, k.layer_size[2] * most, k.layer_size[3] * most};
                        VkRt::Put(row++, k.shapes[0], Leaning(eo, k.lo, k.hi, eye, now).entries, own_tint, k.layered ? more : nullptr);
                        continue;
                    }
                    alignas(16) VkRt::PlantPose pose;
                    PreparePlant(ReadPlant(eo, eye), VkRt::Surface(), eye, plant_range, pose);
                    VkRt::Put(row++, k.shapes[t.shape], pose.transform, own_tint, nullptr);
                    if (k.stands) {
                        float at[16];
                        memcpy(at, pose.transform, sizeof(at));
                        for (int i = 0; i < 3; ++i) {
                            at[12 + i] += at[i] * k.gi_offset[0] + at[4 + i] * k.gi_offset[1] + at[8 + i] * k.gi_offset[2];
                        }
                        VkRt::Put(row++, k.stand_in, at, nullptr, nullptr);
                    }
                }
            }
        });
    }
    static const bool check = std::getenv("OGMP_RT_CHECK") != nullptr;  // (each made the old way too, one after another, and compared)
    if (check) {
        static std::vector<EnvObject*> all;
        all.clear();
        for (const RayRange& r : ranges) {
            for (const RayRange::Thing& t : r.things) all.push_back(t.object);
        }
        const size_t second = VkRt::SceneInstances();
        GatherMoving(all, models, eye, plant_range);
        const int wrong = VkRt::CompareRows(first, rows, second);
        static int told = 0, scenes = 0;
        if ((wrong && told++ < 20) || ++scenes % 300 == 1) LOGI << "RT check: " << rows << " rows, " << wrong << " not as the old way" << std::endl;
    }
}

// Pack bounded windows directly into the destination. Each chunk writes at
// most its input length. Slide the surviving prefixes left in source order.
// No atomic budget: a later chunk can never displace an earlier blade.
// How much of a thin plant is still drawn (envobject.vert, `going`): its rays' one is as much smaller, or the shade of blades that are gone
// lay on the grass as black specks where the cards take over (user 12-23). `gone`: where the last of them ends, 0: not such a plant
static float GrassThere(float embed, float d, float gone) {
    if (gone <= 0.0f) return 1.0f;
    const float x = std::max(0.0f, std::min(1.0f, (d / gone - 0.8f) * 5.0f));
    return std::max(0.0f, 1.0f - std::max(x * x * (3.0f - 2.0f * x), -std::min(embed, 0.0f)));
}

// The draw has a model's lowest point at its place, BatchModel::Create moves it there: the rays' copy as well (strewn stones lay up to 6 cm
// off theirs, their light traced from inside them: black, 12-24)
static void StandOn(float* m, float floor) {
    for (int k = 0; k < 3; ++k) m[12 + k] -= m[4 + k] * floor;
}

size_t PackGrass(const std::vector<mat4>& transforms, const std::vector<DetailInstance>& instances,
                 const vec3& camera_pos, float from, float range, float height, float floor, float limit, float gone, bool bends, float stands, const SnowGround& snow, size_t budget,
                 std::vector<float>& packed) {
    constexpr size_t grain = 512, window = 65536;
    const float now = game_timer.GetRenderTime();
    size_t counts[window / grain];
    size_t used = 0;
    for (size_t first = 0; first < transforms.size() && used < budget;) {
        const size_t n = std::min({transforms.size() - first, window, std::max(grain * 4, budget - used)});
        const int chunks = (int)((n + grain - 1) / grain);
        // Keep the high-water size to avoid zeroing a multi-MB buffer every frame.
        if (packed.size() < (used + n) * 16) packed.resize((used + n) * 16);
        float* dst = packed.data() + used * 16;
        auto pack = [&](int begin, int end) {
            for (int r = begin; r < end; ++r) {
                const size_t start = r * grain;
                const size_t last = first + std::min(n, start + grain);
                size_t count = 0;
                for (size_t i = first + start; i < last; ++i) {
                    const mat4& t = transforms[i];
                    const vec3 origin(t.entries[12], t.entries[13], t.entries[14]);
                    const float d = distance(origin, camera_pos);
                    if (d > range || d <= from) continue;
                    const float left = GrassThere(instances[i].embed, d, gone) * (bends ? Weather::BladeLeft(snow, origin[0], origin[2], stands) : 1.0f);
                    if (left <= 0.05f) continue;
                    const float sink = std::max(instances[i].embed, limit ? DetailObjectSurface::SinkAt(d / limit) : 0.0f) * height * instances[i].height_scale;
                    float* out = dst + (start + count++) * 16;
                    memcpy(out, t.entries, sizeof(float) * 16);
                    for (int k = 0; left < 1.0f && k < 12; ++k) out[k] *= left;
                    if (bends) Weather::LeanBlade(out, Weather::BladeLean(origin, now));
                    StandOn(out, floor);
                    out[13] -= sink;
                }
                counts[r] = count;
            }
        };
        if (chunks >= 4)
            Jobs::ParallelFor(Jobs::JobCategory::RayTracing, chunks, 1, pack);
        else
            pack(0, chunks);
        size_t kept = 0;
        for (int r = 0; r < chunks && used + kept < budget; ++r) {
            const size_t take = std::min(counts[r], budget - used - kept);
            if (take && kept != r * grain)
                memmove(dst + kept * 16, dst + r * grain * 16, take * 16 * sizeof(float));
            kept += take;
        }
        used += kept;
        first += n;
    }
    return used;
}

void GatherScene(SceneGraph* scenegraph, const vec3& camera_pos) {
    PROFILER_ZONE(g_profiler_ctx, "RT gather scene");
    const float plant_range = std::max(0.0f, config["rt_plant_range"].toNumber<float>());
    s.emitters.clear();
    ++g_gathers;
    s.gi_wanted = config["rt_gi"].toNumber<bool>();
    s.reflections_wanted = config["rt_reflections"].toNumber<bool>();
    Models* models = Models::Instance();
    const auto& meshes = scenegraph->visible_static_meshes_;
    RayVisibility* rays = scenegraph->CullRays(camera_pos);
    static StaticScene cache;
    static std::vector<EnvObject*> moving;
    moving.clear();
    const bool jobs = GatherJobs();
    const bool classify = jobs && meshes.size() >= (rays ? 8192u : 1024u);
    static std::vector<MeshRange> ranges;
    if (rays) {
        cache.Begin(meshes, *rays, camera_pos);
    } else {
        VkRt::BeginScene();
    }
    const bool together = rays && jobs;
    if (together) {
        GatherRest(meshes, *rays, cache, camera_pos, plant_range, models);
    } else if (rays || classify) {
        PROFILER_ZONE(g_profiler_ctx, "RT entering meshes");
        if (classify) SelectMeshes(meshes, rays, cache, camera_pos, ranges);
        auto enter = [&](uint32_t i) {
            EnvObject* eo = meshes[i];
            const ShaderTraits& traits = Traits(eo->ofr.operator->());
            if (rays->visible[i] == 2 || traits.plant || traits.waterfall || traits.emission > 0 || (eo->ofr->sways && WoodSways(eo->GetTranslation(), camera_pos))) {
                moving.push_back(eo);
            } else {
                VkRt::Surface surface;
                if (MeshSurface(eo, traits, surface)) cache.Add(i, eo, models->GetModel(eo->model_id_), surface);
            }
        };
        if (classify) {
            for (const auto& range : ranges) {
                for (uint32_t i : range.indices) {
                    if (rays) enter(i);
                    else moving.push_back(meshes[i]);
                }
            }
        } else {
            for (uint32_t i = 0; i < meshes.size(); ++i) {
                if (rays->visible[i] && cache.slot[i] < 0) enter(i);
            }
        }
        if (rays) VkRt::FinishStaticMeshes();
    }
    if (!together) {
        PROFILER_ZONE(g_profiler_ctx, "RT moving meshes and emitters");
        const bool selected = rays || classify;
        if (jobs && selected && moving.size() >= 128) {
            GatherMoving(moving, models, camera_pos, plant_range);
        } else {
            for (EnvObject* eo : selected ? moving : meshes) {
                if (!selected && (!eo->enabled_ || eo->transparent || !eo->ofr.valid() || !eo->InRayRange(camera_pos))) continue;
                const ShaderTraits& traits = Traits(eo->ofr.operator->());
                VkRt::Surface surface;
                if (!MeshSurface(eo, traits, surface)) continue;
                const Model& model = models->GetModel(eo->model_id_);
                if (surface.emitter) {
                    State::Emitter e;
                    e.transform = eo->GetTransform();
                    e.inverse = invert(e.transform);
                    ModelBox(eo->model_id_, model, &e.min, &e.max);
                    s.emitters.push_back(e);
                }
                if (traits.plant || traits.waterfall) {
                    alignas(16) VkRt::PlantPose pose;
                    const bool deform = PreparePlant(ReadPlant(eo, camera_pos), surface, camera_pos, plant_range, pose);
                    SubmitPlant(eo, CrownAt(eo, model, camera_pos), pose, surface, deform);
                } else {
                    AddLeaning(eo, model, camera_pos, surface);
                }
            }
        }
    }
    const mat4 identity;
    for (Object* obj : scenegraph->non_env_objects_) {
        if (!obj->enabled_) {
            continue;
        }
        if (obj->GetType() == _terrain_type) {
            TerrainObject* to = static_cast<TerrainObject*>(obj);
            const Model* model = to->GetModel();
            if (model) {
                VkRt::Surface surface;
                if (to->terrain_.color_texture_ref.valid()) {
                    surface.texture = Textures::Instance()->returnTexture(to->terrain_.color_texture_ref);
                }
                if (s.reflections_wanted) {
                    Textures* textures = Textures::Instance();
                    const Terrain& land = to->terrain_;
                    surface.kind = VkRt::Surface::kLand;
                    if (land.normal_map_ref.valid()) {
                        surface.normals = VkRt::Surface::kWorldNormals;
                        surface.normal_map = textures->returnTexture(land.normal_map_ref);
                    }
                    if (land.detail_texture_weights.valid() && land.detail_texture_ref.valid()) {
                        surface.weights = textures->returnTexture(land.detail_texture_weights);
                        for (int i = 0; i < 4; ++i) {
                            surface.layers[i].array = textures->returnTexture(land.detail_texture_ref);
                            surface.layers[i].slice = i;
                        }
                    }
                    surface.material[0] = 0.25f * (land.pbr_layer_roughness[0] + land.pbr_layer_roughness[1] + land.pbr_layer_roughness[2] + land.pbr_layer_roughness[3]);
                    surface.material[2] = 0.25f * (land.pbr_layer_reflectance[0] + land.pbr_layer_reflectance[1] + land.pbr_layer_reflectance[2] + land.pbr_layer_reflectance[3]);
                }
                VkRt::AddMesh(*model, identity.entries, surface);  // (in world space already)
            }
        } else if (obj->GetType() == _item_object) {
            ItemObject* io = static_cast<ItemObject*>(obj);
            const mat4 transform = io->GetTransform();  // (where it was last drawn: the prepass, if it's in view)
            VkRt::Surface surface;
            if (io->ColorTextureRef().valid()) {
                surface.texture = Textures::Instance()->returnTexture(io->ColorTextureRef());
            }
            surface.kind = VkRt::Surface::kMade;
            surface.material[0] = 0.45f;
            VkRt::AddMesh(models->GetModel(io->model_id()), transform.entries, surface);
        }
    }
    // Grass and the other detail objects (rt_grass): the instances this frame draws, within
    // rt_grass_range, as alpha-tested cards that shadow, occlude and bounce light. Each sunk
    // into the ground as its draw sinks it (envobject.vert: by its embedding, or more as it
    // fades out with the distance) and leant as the wind bends it
    if (config["rt_grass"].toNumber<bool>()) {
        PROFILER_ZONE(g_profiler_ctx, "RT gather grass");
        const float range = std::max(0.0f, config["rt_grass_range"].toNumber<float>());
        const size_t most = (size_t)std::max(0, config["rt_grass_max"].toNumber<int>());
        // (farther than its shadows go, for reflections: a shore's grass stood on the other side of the water and not in it)
        const float seen_range = s.reflections_wanted ? std::max(range, config["rt_grass_seen"].toNumber<float>()) : range;
        size_t added = 0;
        const Terrain* ground = nullptr;
        auto add_part = [&](DetailObjectSurface* dos, float from, float range, bool loose) {
            const std::vector<mat4>& transforms = dos->DrawnTransforms();
            const std::vector<DetailInstance>& instances = dos->DrawnInstances();
            const TextureRef color = dos->ColorTexture();
            if (transforms.empty() || transforms.size() != instances.size() || !color.valid() || dos->DetailModelId() < 0 || added >= most) {
                return;
            }
            const float height = dos->BatchHeight();
            const float gone = loose && dos->IsPlant() ? dos->GoneDistance() : 0.0f;
            const bool bends = dos->IsPlant() && (Weather::Blows() || Weather::Meadow()[3] > 0.0f || Weather::Now().look > 0.0f || dos->Stands() < 1.0f || scenegraph->sky->snow.Lies());  // (as it is drawn: a blade the rays didn't find where it was drawn was lit as ground, user 12-22)
            const float now = game_timer.GetRenderTime();
            const float* matrices;
            size_t count;
            {
                PROFILER_ZONE(g_profiler_ctx, "RT pack grass");
                if (jobs && transforms.size() >= 2048 && most - added >= 1024) {
                    static std::vector<float> packed;
                    count = PackGrass(transforms, instances, camera_pos, from, range, height, dos->BatchFloor(), dos->SinkDistanceLimit(), gone, bends, dos->Stands(), scenegraph->sky->snow, most - added, packed);
                    matrices = packed.data();
                } else {
                    s.grass.clear();
                    for (size_t i = 0; i < transforms.size() && added + s.grass.size() / 16 < most; ++i) {
                        const mat4& t = transforms[i];
                        const vec3 origin(t.entries[12], t.entries[13], t.entries[14]);
                        const float d = distance(origin, camera_pos);
                        const float left = GrassThere(instances[i].embed, d, gone) * (bends && d <= range ? Weather::BladeLeft(scenegraph->sky->snow, origin[0], origin[2], dos->Stands()) : 1.0f);
                        if (d > range || d <= from || left <= 0.05f) {
                            continue;
                        }
                        const float sink = std::max(instances[i].embed, dos->DistanceSink(d)) * height * instances[i].height_scale;  // (as the draw sinks it)
                        const size_t at = s.grass.size();
                        s.grass.insert(s.grass.end(), t.entries, t.entries + 16);
                        for (size_t k = at; left < 1.0f && k < at + 12; ++k) {
                            s.grass[k] *= left;
                        }
                        if (bends) {
                            Weather::LeanBlade(&s.grass[at], Weather::BladeLean(origin, now));
                        }
                        StandOn(&s.grass[at], dos->BatchFloor());
                        s.grass[at + 13] -= sink;
                    }
                    count = s.grass.size() / 16;
                    matrices = s.grass.data();
                }
            }
            if (!count) {
                return;
            }
            VkRt::Surface surface;
            surface.texture = Textures::Instance()->returnTexture(color);
            // (a strewn stone near by as any rock: as grass it let 0.42 of the sun through, faded out from 15 m and shut no ambient light out
            // about it, user 12-24. Past the prepass' range the screen's own shade does it: rt_shadow.comp's PlantShade)
            const bool stone = dos->Stone() && !loose;
            surface.alpha_tested = !stone && !dos->Solid();
            surface.double_sided = true;
            surface.grass = !stone;
            surface.loose = loose;
            if (s.reflections_wanted) {
                const vec4 average = dos->AverageColor();
                surface.kind = VkRt::Surface::kGrass;
                for (int i = 0; i < 4; ++i) {
                    surface.more[i] = average[i];
                }
                surface.material[0] = height;
                surface.material[1] = dos->Overbright();
                surface.material[2] = dos->IsPlant() ? (dos->IsLeafy() ? 2.0f : 1.0f) : 0.0f;  // (rt_hit.glsl)
                if (ground != nullptr && dos->BaseColorTexture().valid()) {
                    surface.weights = Textures::Instance()->returnTexture(dos->BaseColorTexture());
                    surface.land = 1.0f / ground->Wide();
                }
            }
            VkRt::AddMeshInstances(models->GetModel(dos->DetailModelId()), matrices, count, surface);
            added += count;
        };
        const Terrain* on = nullptr;
        auto add_surface = [&](DetailObjectSurface* dos) {
            if (dos->RtFiller()) {
                return;
            }
            // (thin blades in one mesh, or a big plant that sways far, and what is past the prepass' own: DetailObjectSurface::Draw says why)
            ground = on;
            if (!dos->RtLeftOut()) {
                add_part(dos, -1.0f, range, false);
            }
            if (dos->RtLeftOut() || seen_range > range) {
                add_part(dos, dos->RtLeftOut() ? -1.0f : range, seen_range, true);
            }
        };
        for (Object* obj : scenegraph->terrain_objects_) {
            if (!obj->enabled_) {
                continue;
            }
            if (obj->GetType() == _terrain_type) {
                on = &static_cast<TerrainObject*>(obj)->terrain_;
                for (DetailObjectSurface* dos : on->detail_object_surfaces) {
                    add_surface(dos);
                }
                on = nullptr;
            }
        }
        for (EnvObject* eo : rays ? rays->details : meshes) {
            if (eo->enabled_ && eo->HasDetailObjectSurfaces()) {
                for (DetailObjectSurface* dos : eo->DetailObjectSurfaces()) {
                    add_surface(dos);
                }
            }
        }
        s.grass_count = added;
    }
    PROFILER_ZONE(g_profiler_ctx, "RT gather characters");
    for (Object* obj : scenegraph->movement_objects_) {
        RiggedObject* ro = obj->enabled_ ? static_cast<MovementObject*>(obj)->rigged_object() : NULL;
        if (ro == NULL) {
            continue;
        }
        // (the bones its draw skins with: another machine's stream for a proxy)
        const std::vector<mat4>& bones = ro->network_proxy && ro->network_display_bone_matrices.size() == ro->display_bone_matrices.size()
                                             ? ro->network_display_bone_matrices
                                             : ro->display_bone_matrices;
        const int lod = ro->lod_level >= 0 && ro->lod_level < 4 && ro->model_id[ro->lod_level] != -1 ? ro->lod_level : 0;
        if (bones.empty() || ro->model_id[lod] == -1) {
            continue;
        }
        const GLuint texture = ro->texture_ref.valid() ? Textures::Instance()->returnTexture(ro->texture_ref) : 0;
        const auto& offsets = ro->deformations[lod].positions;
        VkRt::AddSkinnedMesh(ro, models->GetModel(ro->model_id[lod]), &bones[0].entries[0], bones.size(), texture,
                             offsets.empty() ? nullptr : offsets.front().entries, offsets.size());
    }
}

// The point lights as the colour pass has them (SceneGraph's ShaderLight: its light reaches
// half the radius), those whose reach is in view; the nearest kMaxLights if there are more
void GatherLights(SceneGraph* scenegraph, const mat4& proj_view, const vec3& camera_pos) {
    PROFILER_ZONE(g_profiler_ctx, "RT gather lights");
    const size_t kMaxLights = 256;
    s.lights.clear();
    // (the view's sides and its near plane, from the matrix's rows; the far plane is at infinity)
    float planes[5][4];
    for (int i = 0; i < 4; ++i) {
        const float w = proj_view.entries[i * 4 + 3];
        planes[0][i] = w + proj_view.entries[i * 4 + 0];
        planes[1][i] = w - proj_view.entries[i * 4 + 0];
        planes[2][i] = w + proj_view.entries[i * 4 + 1];
        planes[3][i] = w - proj_view.entries[i * 4 + 1];
        planes[4][i] = w - proj_view.entries[i * 4 + 2];
    }
    for (float* plane : planes) {
        const float len = sqrtf(plane[0] * plane[0] + plane[1] * plane[1] + plane[2] * plane[2]);
        if (len > 1e-12f) {
            for (int i = 0; i < 4; ++i) {
                plane[i] /= len;
            }
        }
    }
    struct Near {
        float distance;
        size_t index;
    };
    std::vector<Near> near;
    // The level's own lights (saved with it, placed by its designers) are often fill lights
    // with nothing giving them off, there to fake the light that bounces: hard shadows from
    // one read as light pouring out of a hole. Their shadows aren't traced unless something
    // that glows is by them (lava under a lava light: a lamp's) or they're a flame's colour;
    // those a script makes as it goes (fires, torches, lanterns) always are;
    // rt_light_shadows_fill 1: all are. Marked by the sign of their weight (below)
    static std::vector<int> fill_ids;
    fill_ids.clear();
    if (!config["rt_light_shadows_fill"].toNumber<bool>()) {
        for (Object* obj : scenegraph->non_env_objects_) {
            if (obj->GetType() == _dynamic_light_object && !obj->exclude_from_save) {
                fill_ids.push_back(static_cast<DynamicLightObject*>(obj)->LightId());
            }
        }
    }
    const std::vector<DynamicLight>& lights = scenegraph->dynamic_light_collection.GetLights();
    const bool jobs = GatherJobs();
    auto consider = [&](size_t i, std::vector<Near>& result) {
        const DynamicLight& dl = lights[i];
        const float reach = dl.radius / 2.0f;
        const float luminance = 0.2126f * dl.color[0] + 0.7152f * dl.color[1] + 0.0722f * dl.color[2];
        if (reach <= 0.8f || luminance <= 0.0f) {
            return;  // (none of its light gets anywhere: CalculateLightContrib's falloff is 0 past 0.8)
        }
        bool in_view = true;
        for (const float* plane : planes) {
            if (plane[0] * dl.pos[0] + plane[1] * dl.pos[1] + plane[2] * dl.pos[2] + plane[3] < -reach) {
                in_view = false;
                break;
            }
        }
        if (in_view) {
            result.push_back({distance(dl.pos, camera_pos) - reach, i});
        }
    };
    {
        PROFILER_ZONE(g_profiler_ctx, "RT select lights");
        if (jobs && lights.size() >= 512) {
            constexpr size_t grain = 128;
            static std::vector<std::vector<Near>> ranges;
            ranges.resize((lights.size() + grain - 1) / grain);
            Jobs::ParallelFor(Jobs::JobCategory::RayTracing, (int)ranges.size(), 1, [&](int begin, int end) {
                for (int r = begin; r < end; ++r) {
                    auto& result = ranges[r];
                    result.clear();
                    const size_t last = std::min(lights.size(), (r + 1) * grain);
                    for (size_t i = r * grain; i < last; ++i) consider(i, result);
                }
            });
            for (const auto& result : ranges) near.insert(near.end(), result.begin(), result.end());
        } else {
            for (size_t i = 0; i < lights.size(); ++i) consider(i, near);
        }
    }
    if (near.size() > kMaxLights) {
        std::nth_element(near.begin(), near.begin() + kMaxLights, near.end(), [](const Near& a, const Near& b) { return a.distance < b.distance; });
        near.resize(kMaxLights);
    }
    PROFILER_ZONE(g_profiler_ctx, "RT pack lights");
    auto pack = [&](const Near& n, float* out) {
        const DynamicLight& dl = lights[n.index];
        // (a flame's colour, orange with no blue in it, is a fire's or a torch's however it was
        // placed: the fills fake the sky's light, white or blue)
        const bool flame = dl.color[2] <= 0.1f * std::max(dl.color[0], dl.color[1]) && dl.color[0] >= dl.color[1] && dl.color[0] > 0.0f;
        bool fill = !flame && std::find(fill_ids.begin(), fill_ids.end(), dl.id) != fill_ids.end();
        for (size_t e = 0; fill && e < s.emitters.size(); ++e) {
            // (the nearest point of its box, in the world: within 3 units, it's this light's)
            const State::Emitter& em = s.emitters[e];
            const vec3 local = em.inverse * dl.pos;
            vec3 clamped;
            for (int k = 0; k < 3; ++k) {
                clamped[k] = std::max(em.min[k], std::min(em.max[k], local[k]));
            }
            fill = distance(em.transform * clamped, dl.pos) > 3.0f;
        }
        const float luminance = 0.2126f * dl.color[0] + 0.7152f * dl.color[1] + 0.0722f * dl.color[2];
        const float entry[8] = {dl.pos[0], dl.pos[1], dl.pos[2], dl.radius / 2.0f, dl.color[0], dl.color[1], dl.color[2],
                                fill ? -luminance : luminance};  // (negative: a fill light, its shadow not traced)
        if (out) memcpy(out, entry, sizeof(entry));
        else s.lights.insert(s.lights.end(), entry, entry + 8);
    };
    if (jobs && near.size() >= 64 && near.size() * (s.emitters.size() + fill_ids.size()) >= 4096) {
        s.lights.resize(near.size() * 8);
        Jobs::ParallelFor(Jobs::JobCategory::RayTracing, (int)near.size(), 16, [&](int begin, int end) {
            for (int i = begin; i < end; ++i) pack(near[i], s.lights.data() + i * 8);
        });
    } else {
        for (const Near& n : near) pack(n, nullptr);
    }
}

// An IEEE half's bits (round to nearest; the probes' colours: no NaNs, nothing tiny matters)
uint32_t HalfBits(float f) {
    uint32_t x;
    memcpy(&x, &f, sizeof(x));
    const uint32_t sign = (x >> 16) & 0x8000u;
    const int exponent = (int)((x >> 23) & 0xFFu) - 127 + 15;
    uint32_t mantissa = x & 0x7FFFFFu;
    if (exponent <= 0) {
        return sign;  // (too small: zero)
    }
    if (exponent >= 31) {
        return sign | 0x7BFFu;  // (too big: the largest)
    }
    mantissa += 0x1000u;  // (rounding)
    if (mantissa & 0x800000u) {
        mantissa = 0;
        if (exponent + 1 >= 31) {
            return sign | 0x7BFFu;
        }
        return sign | ((uint32_t)(exponent + 1) << 10);
    }
    return sign | ((uint32_t)exponent << 10) | (mantissa >> 13);
}

// The level's light probes, as GI's grid (State::ProbeGrid): what they are now (none:
// 0), started over when that changes and the probes aren't baking; a slice of points a
// frame; the finished grid's version bumped
void UpdateProbeGrid(SceneGraph* scenegraph) {
    PROFILER_ZONE(g_profiler_ctx, "RT probe grid");
    State::ProbeGrid& g = s.probes;
    LightProbeCollection& lpc = scenegraph->light_probe_collection;
    // (what they are: their count, places and colours, hashed)
    uint64_t source = 0;
    if (!lpc.tet_mesh.tet_points.empty() && lpc.probe_lighting_enabled) {
        source = 1469598103934665603ull;
        auto mix = [&source](float v) {
            uint32_t bits;
            memcpy(&bits, &v, sizeof(bits));
            source = (source ^ bits) * 1099511628211ull;
        };
        for (const LightProbe& probe : lpc.light_probes) {
            for (int k = 0; k < 3; ++k) {
                mix(probe.pos[k]);
            }
            for (int f = 0; f < 6; ++f) {
                for (int k = 0; k < 3; ++k) {
                    mix(probe.ambient_cube_color[f][k]);
                }
            }
            mix(probe.negative ? 1.0f : 0.0f);
        }
        mix((float)lpc.tet_mesh.tet_points.size());
        source |= 1u;
    }
    const bool baking = !lpc.to_process.empty();
    if (source != g.source && !baking) {
        g.source = source;
        g.active = false;
        g.building.clear();
        if (source == 0) {
            if (!g.data.empty()) {
                g.data.clear();
                ++g.version;
            }
            return;
        }
        // (the probes' bounds, a point every metre or more: at most 160 a side and about
        // 300k in all)
        const vec3 lo = lpc.grid_lookup.bounds[0], hi = lpc.grid_lookup.bounds[1];
        const vec3 extent = hi - lo;
        if (!(extent[0] > 0.0f && extent[1] > 0.0f && extent[2] > 0.0f)) {
            return;
        }
        float step = std::max(1.0f, std::cbrt(extent[0] * extent[1] * extent[2] / 300000.0f));
        for (int k = 0; k < 3; ++k) {
            step = std::max(step, extent[k] / 159.0f);
        }
        for (int k = 0; k < 3; ++k) {
            g.dims[k] = std::max(2, (int)std::ceil(extent[k] / step) + 1);
        }
        g.min = lo;
        g.cell = vec3(step);
        const size_t points = (size_t)g.dims[0] * g.dims[1] * g.dims[2];
        g.building.assign(points * 12, 0u);
        g.next = 0;
        g.guess = -1;
        g.active = true;
    }
    if (!g.active) {
        return;
    }
    // (a slice: points x fastest; each starts its tetrahedron walk from the last one's)
    const int points = g.dims[0] * g.dims[1] * g.dims[2];
    const int end = std::min(points, g.next + 6144);
    for (; g.next < end; ++g.next) {
        const int x = g.next % g.dims[0], y = (g.next / g.dims[0]) % g.dims[1], z = g.next / (g.dims[0] * g.dims[1]);
        const vec3 pos = g.min + vec3((float)x, (float)y, (float)z) * g.cell;
        vec3 cube[6];
        for (int f = 0; f < 6; ++f) {
            cube[f] = vec3(-1.0f);  // (GetTetrahedron can return without filling it: unset)
        }
        const int tet = lpc.GetTetrahedron(pos, cube, g.guess);
        uint32_t* out = &g.building[(size_t)g.next * 12];
        if (tet < 0 || cube[0][0] < 0.0f) {
            continue;  // (outside the probes: all zero, not valid)
        }
        g.guess = tet;
        for (int f = 0; f < 6; ++f) {
            out[f * 2] = HalfBits(cube[f][0]) | (HalfBits(cube[f][1]) << 16);
            out[f * 2 + 1] = HalfBits(cube[f][2]) | (HalfBits(f == 0 ? 1.0f : 0.0f) << 16);  // (face 0's: valid)
        }
    }
    if (g.next >= points) {
        for (int k = 0; k < 3; ++k) {
            g.data_dims[k] = g.dims[k];
            g.data_min[k] = g.min[k];
            g.data_inv[k] = 1.0f / g.cell[k];
        }
        g.data.swap(g.building);
        g.building.clear();
        g.active = false;
        ++g.version;
        LOGI << "Ray tracing: GI's light probe grid " << g.dims[0] << "x" << g.dims[1] << "x" << g.dims[2] << " (" << lpc.light_probes.size()
             << " probes)" << std::endl;
    }
}

// What GI's hits read of the game's ambient light (State::ambient): the probes' grid and
// the level's shadow decals (the colour pass's ambient_mult and env_ambient_mult: what
// keeps a cave dark), made again when either changes
void UpdateGameAmbient(SceneGraph* scenegraph) {
    UpdateProbeGrid(scenegraph);
    // (the shadow decals: kinds 1, 7 and 13, as decals.glsl's decalShadow, decalEnvShadow
    // and decalEnvShadowSquare)
    std::vector<uint32_t> decals;
    uint64_t decal_hash = 1469598103934665603ull;
    for (Object* o : scenegraph->decal_objects_) {
        DecalObject* d = static_cast<DecalObject*>(o);
        if (!d->enabled_ || !d->decal_file_ref.valid()) {
            continue;
        }
        const int kind = d->decal_file_ref->special_type;
        if (kind != 1 && kind != 7 && kind != 13) {
            continue;
        }
        const mat4 to_box = invert(d->GetTransform());
        float entry[16];
        for (int row = 0; row < 3; ++row) {
            for (int c = 0; c < 4; ++c) {
                entry[row * 4 + c] = to_box.entries[c * 4 + row];
            }
        }
        entry[12] = (float)kind;
        entry[13] = d->color_tint_component_.tint_[0] * (1.0f + d->color_tint_component_.overbright_ * 0.3f);
        entry[14] = entry[15] = 0.0f;
        const size_t at = decals.size();
        decals.resize(at + 16);
        memcpy(&decals[at], entry, sizeof(entry));
        for (int i = 0; i < 16; ++i) {
            decal_hash = (decal_hash ^ decals[at + i]) * 1099511628211ull;
        }
        if (decals.size() >= 256 * 16) {
            break;
        }
    }
    const State::ProbeGrid& g = s.probes;
    if (g.version == s.ambient_grid && decal_hash == s.ambient_decals && !s.ambient.empty()) {
        return;
    }
    s.ambient_grid = g.version;
    s.ambient_decals = decal_hash;
    const bool grid = !g.data.empty();
    s.ambient.assign(16, 0u);
    if (grid) {
        for (int k = 0; k < 3; ++k) {
            s.ambient[k] = (uint32_t)g.data_dims[k];
            memcpy(&s.ambient[4 + k], &g.data_min[k], sizeof(float));
            memcpy(&s.ambient[8 + k], &g.data_inv[k], sizeof(float));
        }
        s.ambient[3] = 1u;
        s.ambient.insert(s.ambient.end(), g.data.begin(), g.data.end());
    }
    s.ambient[12] = (uint32_t)(decals.size() / 16);
    s.ambient[13] = (uint32_t)s.ambient.size();
    s.ambient.insert(s.ambient.end(), decals.begin(), decals.end());
    ++s.ambient_version;
}

}  // namespace

bool GrassInPrepass() {
    return config["rt_grass"].toNumber<bool>() && Wanted();
}

float GrassRange() {
    return std::max(0.0f, config["rt_grass_range"].toNumber<float>());
}

bool Wanted() {
    return UseVulkan() &&
           (config["rt_shadows"].toNumber<bool>() || config["rt_ao"].toNumber<bool>() || config["rt_light_shadows"].toNumber<bool>() ||
            config["rt_reflections"].toNumber<bool>() || config["rt_gi"].toNumber<bool>()) &&
           VkRt::Available();
}

void TraceLighting(SceneGraph* scenegraph, Camera* camera, const mat4& proj, const mat4& view, int width, int height) {
    s.ready = false;
    s.gi_ready = false;
    if (!Wanted() || width <= 0 || height <= 0) {
        s.have_prev = false;
        return;
    }
    Textures* textures = Textures::Instance();
    if (!s.mask.valid() || s.width != width || s.height != height) {
        for (int i = 0; i < 2; ++i) {
            s.raw[i] = MakeTarget(width, height, GL_RGBA32F, GL_RGBA, "RT::Raw");
            s.history[i] = MakeTarget(width, height, GL_RGBA16F, GL_RGBA, "RT::History");
        }
        s.mask = MakeTarget(width, height, GL_RGBA32F, GL_RGBA, "RT::Lighting");
        s.extra = MakeTarget(width, height, GL_RG16F, GL_RG, "RT::Penumbra");
        s.full_depth = TextureRef();
        s.full_there = false;
        s.gi_raw = TextureRef();
        s.gi_dir = TextureRef();
        s.gi_sh0 = TextureRef();
        s.gi_sh1 = TextureRef();
        s.half_raw = TextureRef();
        s.width = width;
        s.height = height;
        s.have_prev = false;
    }
    PROFILER_GPU_ZONE(g_profiler_ctx, "RT lighting");
    const mat4 proj_view = proj * view;
    const vec3 camera_pos = camera->GetPos();
    GatherScene(scenegraph, camera_pos);
    if (FrameTimers::g_on) FrameTimers::workload.rt_instances += VkRt::SceneInstances();
    {
        // (where the camera is, now and then: a player's log says where to look)
        static float logged_at = -1000.0f;
        const float now = game_timer.GetWallTime();
        if (now - logged_at > 30.0f) {
            logged_at = now;
            LOGI << "Ray tracing: camera at " << camera_pos[0] << ", " << camera_pos[1] << ", " << camera_pos[2] << " looking "
                 << camera->GetFacing()[0] << ", " << camera->GetFacing()[1] << ", " << camera->GetFacing()[2] << std::endl;
        }
    }
    // Last frame's history goes on where last frame was traced too, from near here (a
    // camera cut starts it over)
    const uint64_t presented = VkBackend::FramesPresented();
    const bool has_history = s.have_prev && presented == s.prev_presented + 1 && distance(camera_pos, s.prev_camera) < 3.0f;
    s.current ^= 1;
    VkRt::LightingPass p;
    Graphics* graphics = Graphics::Instance();
    p.depth = textures->returnTexture(graphics->multisample_framebuffer_exists ? graphics->multisample_depth_tex : graphics->screen_depth_tex);
    p.raw = textures->returnTexture(s.raw[s.current]);
    p.raw_prev = textures->returnTexture(s.raw[s.current ^ 1]);
    p.history = textures->returnTexture(s.history[s.current]);
    p.history_prev = textures->returnTexture(s.history[s.current ^ 1]);
    p.mask = textures->returnTexture(s.mask);
    p.extra = textures->returnTexture(s.extra);
    p.width = (uint32_t)width;
    p.height = (uint32_t)height;
    const mat4 inv = invert(proj_view);
    memcpy(p.inv_view_proj, inv.entries, sizeof(p.inv_view_proj));
    p.has_history = has_history;
    if (has_history) {
        const mat4 reprojection = s.prev_proj_view * inv;
        memcpy(p.reprojection, reprojection.entries, sizeof(p.reprojection));
        if (s.full_there) {
            p.full_depth_prev = textures->returnTexture(s.full_depth);
            memcpy(p.to_prev, s.prev_proj_view.entries, sizeof(p.to_prev));
        }
    }
    s.full_there = false;
    p.denoise = config["rt_denoise"].toNumber<bool>();
    p.camera[0] = camera_pos[0];
    p.camera[1] = camera_pos[1];
    p.camera[2] = camera_pos[2];
    p.near_plane = camera->GetNearPlane();
    p.pixel_angle = 2.0f / (std::max(1e-6f, proj.entries[5]) * (float)height);  // (2 tan(fov / 2) over the height)
    const vec3 sun = normalize(scenegraph->primary_light.pos);
    p.sun[0] = sun[0];
    p.sun[1] = sun[1];
    p.sun[2] = sun[2];
    // (the sun's disk, its angular diameter in degrees: the real one is about 0.53)
    const float sun_size = std::max(0.0f, std::min(10.0f, config["rt_sun_size"].toNumber<float>()));
    p.cone = sun_size * 0.5f * 3.14159265f / 180.0f;
    p.sun_rounded = !config.HasKey("rt_shadow_rounded") || config["rt_shadow_rounded"].toNumber<bool>();
    p.sun_rays = config["rt_shadows"].toNumber<bool>() ? std::max(1, std::min(64, config["rt_shadow_rays"].toNumber<int>())) : 0;
    p.ao_rays = config["rt_ao"].toNumber<bool>() ? std::max(1, std::min(64, config["rt_ao_rays"].toNumber<int>())) : 0;
    p.ao_range = std::max(0.05f, std::min(20.0f, config["rt_ao_range"].toNumber<float>()));
    p.sand = scenegraph->sky != NULL && scenegraph->sky->sand.Lies();
    p.frame = s.frame++;
    p.bias = std::max(0.0f, config["rt_shadow_bias"].toNumber<float>());
    p.time = game_timer.GetRenderTime();
    // NVIDIA's denoisers (NRD) where they're there: the camera unjittered (the motion), the
    // matrices NRD takes, its rows flipped so its first image row is ours (the bottom)
    p.nrd = p.denoise && config["rt_nrd"].toNumber<bool>() && VkRt::NrdAvailable();
    const mat4 unjittered = Temporal::InScene() ? Temporal::ViewProj() : proj_view;
    mat4 nrd_proj = unjittered * invert(view);
    for (int c = 0; c < 4; ++c) {
        nrd_proj.entries[c * 4 + 1] = -nrd_proj.entries[c * 4 + 1];
    }
    if (p.nrd) {
        p.sun_rays = std::min(p.sun_rays, 1);  // (SIGMA: one ray a pixel)
        p.ao_rays = (p.ao_rays + 1) / 2;       // (REBLUR is made for one or so: half of what our own denoiser needs, better spread)
        const bool go_on = has_history && s.nrd_last;
        p.nrd_reset = !go_on;
        memcpy(p.view_proj, unjittered.entries, sizeof(p.view_proj));
        memcpy(p.prev_view_proj, (go_on ? s.prev_unjittered : unjittered).entries, sizeof(p.prev_view_proj));
        memcpy(p.nrd_view, view.entries, sizeof(p.nrd_view));
        memcpy(p.nrd_proj, nrd_proj.entries, sizeof(p.nrd_proj));
        memcpy(p.nrd_view_prev, (go_on ? s.prev_view : view).entries, sizeof(p.nrd_view_prev));
        memcpy(p.nrd_proj_prev, (go_on ? s.prev_nrd_proj : nrd_proj).entries, sizeof(p.nrd_proj_prev));
    }
    // Global illumination (NRD denoises it: no NRD, none): the sky's cube map for the rays
    // that meet nothing, the sun's light as the colour pass has it
    // (or DLSS Ray Reconstruction denoises it, in the frame)
    p.gi_rr = Temporal::RayReconstruction();
    const bool gi_wanted = (p.nrd || p.gi_rr) && config["rt_gi"].toNumber<bool>() && scenegraph->sky != NULL;
    // The soft light (AO, GI) at half the size each way, scaled up along the surfaces: a quarter of the pixels
    const bool half = p.nrd && !p.gi_rr && (p.ao_rays > 0 || gi_wanted) &&
                      (!config.HasKey("rt_half_light") || config["rt_half_light"].toNumber<bool>()) && 
                      VkRt::HalfLightAvailable(gi_wanted, graphics->multisample_framebuffer_exists);
    if (!half) {
        s.half_raw = TextureRef();
    } else if (!s.half_raw.valid()) {
        s.half_raw = MakeTarget((width + 1) / 2, (height + 1) / 2, GL_RGBA32F, GL_RGBA, "RT::HalfRaw");
    }
    p.half_raw = half ? textures->returnTexture(s.half_raw) : 0;
    if (gi_wanted) {
        TextureRef sky = scenegraph->sky->GetSpecularCubeMapTexture();
        if (sky.valid()) {
            if (!s.gi_raw.valid() || s.gi_half != half) {
                const int w = half ? (width + 1) / 2 : width, h = half ? (height + 1) / 2 : height;
                s.gi_half = half;
                s.gi_raw = MakeTarget(w, h, GL_RGBA16F, GL_RGBA, "RT::GiRaw");
                s.gi_dir = MakeTarget(w, h, GL_RGBA16F, GL_RGBA, "RT::GiDirection");
            }
            if (!s.gi_sh0.valid()) {
                s.gi_sh0 = MakeTarget(width, height, GL_RGBA16F, GL_RGBA, "RT::GiSh0");
                s.gi_sh1 = MakeTarget(width, height, GL_RGBA16F, GL_RGBA, "RT::GiSh1");
            }
            p.gi = true;
            p.gi_raw = textures->returnTexture(s.gi_raw);
            p.gi_dir = textures->returnTexture(s.gi_dir);
            p.gi_sh0 = textures->returnTexture(s.gi_sh0);
            p.gi_sh1 = textures->returnTexture(s.gi_sh1);
            p.gi_debug = (uint32_t)std::max(0, std::min(5, config["rt_gi_debug"].toNumber<int>()));
            p.sky = textures->returnTexture(sky);
            p.snow = scenegraph->sky->snow.Now()[1];
            {
                const LiveSky::Shade& shade = LiveSky::Shadows();
                const TextureRef& map = scenegraph->sky->ShadeMap();
                p.cloud_map = textures->returnTexture(map.valid() ? map : textures->GetBlankTextureRef());
                memcpy(p.cloud_shade, shade.shade, sizeof(p.cloud_shade));
                memcpy(p.cloud_shade_at, shade.at, sizeof(p.cloud_shade_at));
                if (!map.valid()) {
                    p.cloud_shade[3] = 0.0f;
                }
            }
            const vec3 sun_color = scenegraph->primary_light.color * scenegraph->primary_light.intensity;
            p.sun_color[0] = sun_color[0];
            p.sun_color[1] = sun_color[1];
            p.sun_color[2] = sun_color[2];
            const std::string level = scenegraph->level_path_.GetFullPathStr();
            p.gi_cache_reset = level != s.gi_level;
            s.gi_level = level;
            p.gi_voxel = std::max(0.05f, std::min(4.0f, config["rt_gi_voxel"].toNumber<float>()));
            p.gi_emission = std::max(0.0f, std::min(100.0f, config["rt_gi_emission"].toNumber<float>()));
            p.gi_sky_lod = std::max(0.0f, std::min(8.0f, config["rt_gi_sky_lod"].toNumber<float>()));
            p.gi_sky_scale = std::max(0.0f, std::min(10.0f, config["rt_gi_sky"].toNumber<float>()));
            p.gi_lights = std::max(0.0f, std::min(1.0f, config["rt_gi_lights"].toNumber<float>()));
            p.gi_strength = std::max(0.0f, std::min(8.0f, config["rt_gi_strength"].toNumber<float>()));
            p.gi_bounce = std::max(0.0f, std::min(8.0f, config["rt_gi_bounce"].toNumber<float>()));
            p.gi_raster_ambient = std::max(0.0f, std::min(1.0f, config["rt_gi_raster_ambient"].toNumber<float>()));
            // (the hits lit as the colour pass lights them: the probes' ambient there, by
            // GetAmbientContrib(1) for this sun)
            UpdateGameAmbient(scenegraph);
            p.probe_grid = s.ambient.data();
            p.probe_grid_words = s.ambient.size();
            p.probe_grid_version = s.ambient_version;
            p.ambient_contrib = std::max(0.0f, 1.5f - scenegraph->primary_light.intensity * 0.5f);
        }
    }
    // (the point lights: their shadows traced, or what GI's hits are lit by)
    if (config["rt_light_shadows"].toNumber<bool>() || p.gi) {
        GatherLights(scenegraph, proj_view, camera_pos);
        if (config["rt_log_lights"].toNumber<bool>()) {  // (diagnostics: the lights this frame uses, once)
            static bool logged = false;
            if (!logged && !s.lights.empty()) {
                logged = true;
                for (size_t i = 0; i + 8 <= s.lights.size(); i += 8) {
                    LOGI << "Ray tracing: light at " << s.lights[i] << ", " << s.lights[i + 1] << ", " << s.lights[i + 2] << " reach " << s.lights[i + 3]
                         << " colour " << s.lights[i + 4] << ", " << s.lights[i + 5] << ", " << s.lights[i + 6]
                         << (s.lights[i + 7] < 0.0f ? " (fill: no shadow)" : " (shadowed)") << std::endl;
                }
            }
        }
        p.lights = s.lights.data();
        p.light_count = (uint32_t)(s.lights.size() / 8);
        p.light_rays = config["rt_light_shadows"].toNumber<bool>() ? std::max(1, std::min(16, config["rt_light_rays"].toNumber<int>())) : 0;
        p.light_size = std::max(0.0f, std::min(2.0f, config["rt_light_size"].toNumber<float>()));
        p.light_clearance = std::max(0.0f, std::min(2.5f, config["rt_light_clearance"].toNumber<float>()));
        p.light_cull = !config.HasKey("rt_light_cull") || config["rt_light_cull"].toNumber<bool>();
    }
    s.ready = VkRt::TraceLighting(p);
    s.have_prev = s.ready;
    s.nrd_last = s.ready && p.nrd;
    s.prev_unjittered = unjittered;
    s.prev_view = view;
    s.prev_nrd_proj = nrd_proj;
    s.prev_presented = presented;
    s.prev_proj_view = proj_view;
    s.prev_camera = camera_pos;
    if (s.ready) {
        // (for the whole colour pass: programs changing don't empty its unit)
        textures->bindTexture(s.mask, TEX_RT_LIGHTING);
        textures->PinUnit(TEX_RT_LIGHTING, true);
        s.gi_ready = p.gi && VkRt::GiTraced();
        s.gi_rr = p.gi_rr;
        if (s.gi_ready) {
            textures->bindTexture(p.gi_rr ? s.gi_raw : s.gi_sh0, TEX_RT_GI);
            textures->bindTexture(p.gi_rr ? s.gi_dir : s.gi_sh1, TEX_RT_GI_SH1);
            textures->PinUnit(TEX_RT_GI, true);
            textures->PinUnit(TEX_RT_GI_SH1, true);
        }
    } else if (!p.gi) {
        s.gi_level.clear();  // (not traced: the cache may go stale meanwhile)
    }
}

bool MaskReady() {
    return s.ready;
}

bool GiReady() {
    return s.ready && s.gi_ready;
}

bool RaysReady() {
    VkRt::DrawScene scene;
    return s.ready && VkRt::DrawsCanTrace() && VkRt::SceneForDraws(&scene);
}

bool ReflectionsReady() {
    VkRt::DrawScene scene;
    return s.ready && config["rt_reflections"].toNumber<bool>() && VkRt::DrawsCanTrace() && VkRt::SceneForDraws(&scene);
}

void EndScene() {
    Graphics* graphics = Graphics::Instance();
    static const bool plant_shade = !config.HasKey("rt_plant_shade") || config["rt_plant_shade"].toNumber<bool>();
    if (s.ready && plant_shade && !graphics->multisample_framebuffer_exists) {
        PROFILER_GPU_ZONE(g_profiler_ctx, "RT keep the depth");
        Textures* textures = Textures::Instance();
        if (!s.full_depth.valid()) {
            s.full_depth = textures->makeRectangularTexture(s.width, s.height, GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT);
            textures->SetTextureName(s.full_depth, "RT::Last Depth");
        }
        RenderTarget from, to;
        from.Depth(graphics->screen_depth_tex);
        to.Depth(s.full_depth);
        const PixelRect all = {0, 0, s.width, s.height};
        graphics->BlitRenderTarget(from, 0, all, to, 0, all, true);
        s.full_there = true;
    }
    if (s.ready) {
        Textures::Instance()->PinUnit(TEX_RT_LIGHTING, false);
    }
    if (s.gi_ready) {
        Textures::Instance()->PinUnit(TEX_RT_GI, false);
        Textures::Instance()->PinUnit(TEX_RT_GI_SH1, false);
    }
    s.ready = false;
    s.gi_ready = false;
    VkRt::EndScene();
}

}  // namespace Raytrace
