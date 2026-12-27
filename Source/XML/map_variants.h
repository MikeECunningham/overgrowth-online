// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>
#include <vector>

struct Path;

// A variant is an ordinary editable level. The optional VariantOf header
// identifies its original map, never another file to execute or overwrite.
namespace MapVariants {
bool IsMap(const std::string& name);
std::string Family(const Path& file);
std::string Original(const std::string& name);
std::vector<std::string> Builds(const std::string& name);
std::string Campaign(const std::string& name);
}  // namespace MapVariants
