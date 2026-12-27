// SPDX-License-Identifier: Apache-2.0
// Small CPU caches for actor construction. IDs and names can be reused
// after a costume change, a mod remount or a live edit.
#pragma once

#include <cstring>
#include <list>
#include <mutex>
#include <utility>
#include <vector>

namespace MeshTopology {
struct Geometry {
    std::vector<float> vertices;
    std::vector<unsigned> faces;

    bool Matches(const std::vector<float>& points, const std::vector<unsigned>& tris) const {
        return vertices.size() == points.size() && faces == tris &&
               (points.empty() || !std::memcmp(vertices.data(), points.data(), points.size() * sizeof(float)));
    }
};

template <typename T>
class Cache {
    struct Row {
        size_t size;
        T value;
    };
    std::mutex mutex;
    std::list<Row> rows;
    size_t used = 0;

   public:
    template <typename CopyIfMatching>
    bool Read(CopyIfMatching copy) {
        std::lock_guard<std::mutex> lock(mutex);
        for (auto i = rows.begin(); i != rows.end(); ++i) {
            if (copy(i->value)) {
                rows.splice(rows.begin(), rows, i);
                return true;
            }
        }
        return false;
    }

    template <typename Snapshot>
    void Remember(size_t size, Snapshot snapshot) {
        constexpr size_t limit = 6 * 1024 * 1024;
        if (size > limit) return;
        std::lock_guard<std::mutex> lock(mutex);
        while (used + size > limit || rows.size() >= 16) {
            used -= rows.back().size;
            rows.pop_back();
        }
        rows.push_front({size, snapshot()});
        used += size;
    }
};
}  // namespace MeshTopology
