//-----------------------------------------------------------------------------
//           Name: models.cpp
//      Developer: Wolfire Games LLC
//         Author: David Rosen
//    Description: The models class keeps track of all loaded models
//        License: Read below
//-----------------------------------------------------------------------------
//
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
#include "models.h"
#include <cstring>
#include <iterator>

#include <Internal/checksum.h>
#include <Internal/common.h>
#include <Internal/error.h>
#include <Internal/filesystem.h>
#include <Math/enginemath.h>

#include <Graphics/simplify.hpp>
#include <Compat/compat.h>
#include <Logging/logdata.h>
#include <Utility/waveform_obj_serializer.h>
#include <Utility/fqms_simplify.hpp>

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4244)
#pragma warning(disable : 4291)
#endif

#ifdef __GNU_LIBRARY__
#define HAVE_RINT
#endif

#ifdef _MSC_VER
#pragma warning(pop)
#endif

//-----------------------------------------------------------------------------
// Functions
//-----------------------------------------------------------------------------

static void FillSimplifier(const Model& model) {
    Simplify::vertices.clear();
    for (int i = 0; i < model.vertices.size(); i += 3) {
        Simplify::Vertex v;
        v.p.x = model.vertices[i + 0];
        v.p.y = model.vertices[i + 1];
        v.p.z = model.vertices[i + 2];
        Simplify::vertices.push_back(v);
    }

    Simplify::triangles.clear();
    for (int i = 0; i < model.faces.size(); i += 3) {
        Simplify::Triangle t;

        t.v[0] = model.faces[i + 0];
        t.v[1] = model.faces[i + 1];
        t.v[2] = model.faces[i + 2];
        t.deleted = false;
        t.dirty = false;
        t.attr = 0UL;
        t.material = -1;
        Simplify::triangles.push_back(t);
    }
}

// Overgrowth Online: for terrain made anew every match (SimplifyModel goes over a text file and back)
void SimplifyModelInPlace(Model& model, int edge_target) {
    FillSimplifier(model);
    Simplify::simplify_mesh(edge_target);
    model.Dispose();
    model.vertices.reserve(Simplify::vertices.size() * 3);
    for (const Simplify::Vertex& v : Simplify::vertices) {
        model.vertices.push_back((float)v.p.x);
        model.vertices.push_back((float)v.p.y);
        model.vertices.push_back((float)v.p.z);
    }
    for (const Simplify::Triangle& t : Simplify::triangles) {
        if (!t.deleted) {
            for (int k = 0; k < 3; ++k) {
                model.faces.push_back(t.v[k]);
            }
        }
    }
    model.precollapse_num_vertices = model.vertices.size() / 3;
    model.calcFaceNormals();  // (as LoadObj leaves them: RemoveDoubledTriangles reads them when it finds a double, a crash on the rare map that had one)
    LOGI << "Simplified in place: " << model.faces.size() / 3 << " triangles" << std::endl;
}

void SimplifyModel(std::string name, Model& model, int edge_target) {
    LOGI << "Simplification - starting..." << std::endl;

    char path[kPathSize];
    FormatString(path, kPathSize, "%s%slow.obj", GetWritePath(CoreGameModID).c_str(), name.c_str());
    CreateParentDirs(path);

#ifdef _WIN32
    createfile(path);
    string short_path = path;
    ShortenWindowsPath(short_path);
    string output_filename = short_path.c_str();
#else
    string output_filename = path;
#endif

    FillSimplifier(model);

    LOGW << "Simplifying terrain mesh, face count in: " << model.faces.size() << std::endl;
    Simplify::simplify_mesh(edge_target);
    LOGW << "Simplified terrain mesh, face count out: " << Simplify::triangle_count() << std::endl;

    Simplify::write_obj(output_filename.c_str());

    LOGW << "Saving simplified terrain mesh to \"" << output_filename << "\"" << std::endl;
}

int Models::CopyModel(int model_id) {
    int id = AddModel();
    GetModel(id) = GetModel(model_id);
    return id;
}

// Load a model and return its ID
int Models::loadModel(const std::string& rel_path, char flags, const std::string& store_name) {
    int which_model = -1;
    const std::string& check_name = store_name.empty() ? rel_path : store_name;
    // Check if the model is already loaded
    std::map<std::string, int>::iterator iter = name_map.find(check_name);
    if (iter != name_map.end()) {
        which_model = iter->second;
    }
    // If model is not loaded; load it
    unsigned int i = 0;
    if (which_model == -1) {
        which_model = AddModel();
        ModelData& md = GetModelData(which_model);
        // Check extension
        while (i < rel_path.size() && rel_path[i] != '.') {
            i++;
        }
        if (rel_path[i + 1] == 'o') {
            md.model.LoadObj(rel_path, flags, check_name);
        }
        md.name = rel_path;
        name_map[check_name] = which_model;
    }
    return which_model;
}

// Return the radius of a model
float Models::Radius(int which_model) {
    return GetModel(which_model).bounding_sphere_radius;
}

const MorphModel* Models::LoadModelAsMorph(const std::string& rel_path, int base_model_id, const std::string& base_model_name,
                                           MorphSource& source, unsigned short& checksum) {
    MorphIndex index;
    index.first = rel_path;
    index.second = base_model_id;
    MorphMap::iterator iter = morph_map_.find(index);
    if (iter != morph_map_.end()) {
        // A resident mesh may predate an edit or a change of mounted mods.
        char path[kPathSize];
        if (!source.files.Find(rel_path, path)) {
            FatalError("Error", "Could not find %s", rel_path.c_str());
            return nullptr;
        }
        checksum = Checksum(path);
        return &iter->second;
    }

    int morph_model_id = AddModel();
    Model& morph_model = GetModel(morph_model_id);
    morph_model.LoadObjMorph(rel_path, base_model_name, GetModel(base_model_id), source);
    checksum = morph_model.checksum;
    GetModelData(morph_model_id).name = rel_path;

    MorphModel& record = morph_map_[index];
    record.id = morph_model_id;
    const auto& pos = morph_model.vertices;
    const auto& uv = morph_model.tex_coords;
    for (size_t i = 0; i < pos.size() / 3; ++i) {
        if (fabsf(pos[i * 3]) > EPSILON || fabsf(pos[i * 3 + 1]) > EPSILON || fabsf(pos[i * 3 + 2]) > EPSILON)
            record.positions.push_back(static_cast<int>(i));
        if (i < uv.size() / 2 && (fabsf(uv[i * 2]) > EPSILON || fabsf(uv[i * 2 + 1]) > EPSILON))
            record.uvs.push_back(static_cast<int>(i));
    }
    return &record;
}

void Models::Dispose() {
    expression_lods_.clear();
    morph_map_.clear();
    models.clear();
    name_map.clear();
    id_map.clear();
}

void Models::DeleteModel(int id) {
    IDMap::iterator id_iter = id_map.find(id);
    if (id_iter == id_map.end()) {
        return;
    }
    auto data = id_iter->second;
    id_map.erase(id_iter);
    auto name = name_map.find(data->name);
    if (name != name_map.end() && name->second == id) {
        name_map.erase(name);
    }
    models.erase(data);
}

int Models::ShareExpression(int source, int lod, int id) {
    auto result = expression_lods_.emplace(std::make_pair(source, lod), Leaf{id, 1});
    if (result.second) return id;
    Leaf& entry = result.first->second;
    auto same = [](const std::vector<GLfloat>& a, const std::vector<GLfloat>& b) {
        return a.size() == b.size() &&
               (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(GLfloat)) == 0);
    };
    const auto& a = GetModel(id);
    const auto& b = GetModel(entry.id);
    if (!same(a.vertices, b.vertices) || !same(a.tex_coords, b.tex_coords)) return id;
    ++entry.users;
    DeleteModel(id);
    return entry.id;
}

void Models::ReleaseExpression(int source, int lod, int id) {
    auto it = expression_lods_.find({source, lod});
    if (it != expression_lods_.end() && it->second.id == id) {
        if (--it->second.users) return;
        expression_lods_.erase(it);
    }
    DeleteModel(id);
}

int Models::AddModel() {
    models.emplace_back();
    int the_id = next_id++;
    id_map[the_id] = std::prev(models.end());
    return the_id;
}

// (Overgrowth Online: find, not operator[], which inserts: a lookup that only reads,
// safe from several threads while nothing loads or frees models)
Model& Models::GetModel(int id) {
    return id_map.find(id)->second->model;
}

ModelData& Models::GetModelData(int id) {
    return *id_map.find(id)->second;
}

int Models::loadFlippedModel(const std::string& name, char flags /*= 0*/) {
    flags = flags | _MDL_FLIP_FACES;
    int id = loadModel(name, flags, name + "_flipped");
    return id;
}

int Models::NumModels() {
    return id_map.size();
}
