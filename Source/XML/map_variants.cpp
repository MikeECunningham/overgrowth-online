// SPDX-License-Identifier: Apache-2.0
#include <XML/map_variants.h>

#include <Compat/fileio.h>
#include <Internal/filesystem.h>
#include <Internal/modloading.h>
#include <Internal/path.h>
#include <Online/online.h>
#include <tinyxml.h>

#include <algorithm>
#include <cstdio>
#include <set>

namespace MapVariants {
namespace {
const std::string prefix = "Data/Levels/";

std::string LevelPath(std::string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    return path.compare(0, prefix.size(), prefix) == 0 ? path : prefix + path;
}

bool LibraryPath(const std::string& name) {
    return IsMap(name) && name.find("/_gen/") == std::string::npos &&
           name.find("/_online/") == std::string::npos && name.find("/autosave/") == std::string::npos;
}

// Only the short, literal header is needed to list saved builds. Never load
// terrain, objects, scripts or the whole XML document in the camp.
std::string Parent(const Path& path) {
    if (!path.isValid()) return {};
    FILE* in = my_fopen(path.GetFullPath(), "rb");
    if (!in) return {};
    char header[8192];
    size_t count = fread(header, 1, sizeof(header), in);
    fclose(in);
    const std::string text(header, count);
    const std::string open = "<VariantOf>", close = "</VariantOf>";
    size_t start = text.find(open);
    if (start == std::string::npos) return {};
    size_t end = text.find('<', start + open.size());
    if (end == std::string::npos || text.compare(end, close.size(), close) != 0) return {};
    TiXmlDocument doc;
    doc.Parse(text.substr(start, end + close.size() - start).c_str());
    auto* element = doc.FirstChildElement("VariantOf");
    if (doc.Error() || !element || !element->GetText()) return {};
    std::string parent = element->GetText();
    return LibraryPath(parent) ? parent : std::string();
}
}  // namespace

bool IsMap(const std::string& name) {
    return name.size() > prefix.size() + 4 && name.size() < kPathSize &&
           name.compare(0, prefix.size(), prefix) == 0 && name.compare(name.size() - 4, 4, ".xml") == 0 &&
           name.find("..") == std::string::npos && name.find("/./") == std::string::npos &&
           name.find("//") == std::string::npos && name.find_first_of(":\\") == std::string::npos &&
           std::none_of(name.begin(), name.end(), [](unsigned char c) { return c < 32; });
}

std::string Family(const Path& file) {
    if (!file.isValid()) return {};
    std::string parent = Parent(file);
    if (!parent.empty()) return parent;
    std::string path = file.GetOriginalPathStr();
    return LibraryPath(path) ? path : std::string();
}

std::string Original(const std::string& name) {
    if (!IsMap(name)) return {};
    return Family(FindFilePath(name, kAnyPath, false));
}

std::vector<std::string> Builds(const std::string& name) {
    const auto root = Original(name);
    if (root.empty()) return {};
    std::set<std::string> candidates;
    for (const auto& file : Online::SavedLevels()) candidates.insert(file);
    // Mods can declare a build as a standalone level or a campaign entry.
    for (auto* mod : ModLoading::Instance().GetMods()) {
        if (!mod->IsActive() || mod->IsCore()) continue;
        for (const auto& level : mod->levels) candidates.insert(LevelPath(level.path.str()));
        for (const auto& campaign : mod->campaigns) {
            for (const auto& level : campaign.levels) candidates.insert(LevelPath(level.path.str()));
        }
    }
    std::vector<std::string> builds;
    if (FindFilePath(root, kAnyPath, false).isValid()) builds.push_back(root);
    for (const auto& file : candidates) {
        if (file != root && LibraryPath(file) && Original(file) == root) builds.push_back(file);
    }
    return builds;
}

std::string Campaign(const std::string& name) {
    auto& mods = ModLoading::Instance();
    std::string campaign = mods.WhichCampaignLevelBelongsTo(name);
    if (!campaign.empty()) return campaign;
    const auto root = Original(name);
    if (root.empty() || root == name) return {};
    return mods.WhichCampaignLevelBelongsTo(root);
}
}  // namespace MapVariants
