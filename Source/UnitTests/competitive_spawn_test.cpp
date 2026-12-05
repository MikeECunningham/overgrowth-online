// Spawn exclusion and preference for competitive modes. Apache-2.0.
#include <Online/competitive_spawn.h>
#include <tut/tut.hpp>

namespace tut {
struct competitive_spawn_data {};
typedef test_group<competitive_spawn_data> spawn_group;
spawn_group spawn_tests("CompetitiveSpawn");
typedef spawn_group::object spawn_test;

template<> template<> void spawn_test::test<1>() {
    using namespace CompetitiveSpawn;
    const vec3 home(0.f);
    for (bool friendly_base : {false, true}) {
        for (bool hostile_base : {false, true}) {
            const float radius = hostile_base ? 14.f : 7.f;
            std::vector<Field> fields{{home, 18.f, true, friendly_base}, {home, radius, false, hostile_base}};
            for (int order = 0; order < 2; ++order) {
                ensure("a hostile field vetoes even an elevated overlapping friendly field",
                       !std::isfinite(Score(vec3(3, 8, 0), home, fields)));
                ensure("the boundary is excluded", !std::isfinite(Score(vec3(radius, 0, 0), home, fields)));
                ensure("a grounded point just outside the hostile field is eligible",
                       std::isfinite(Score(vec3(radius + .25f, 0, 0), home, fields)));
                std::reverse(fields.begin(), fields.end());
            }
        }
    }
}

template<> template<> void spawn_test::test<2>() {
    using namespace CompetitiveSpawn;
    const vec3 home(0.f);
    std::vector<Field> raid{{home, 14.f, true, true}, {home, 7.f, false, false}};
    ensure("a defender prefers a safe part of its raided base",
           Score(vec3(8, 0, 0), home, raid) > Score(vec3(20, 0, 0), home, raid));
    raid.push_back({home, 14.f, false, true});
    raid.push_back({vec3(10, 0, 0), 7.f, false, false});
    ensure("an enemy overlapping both bases still vetoes an otherwise legal point",
           !std::isfinite(Score(vec3(15, 0, 0), home, raid)));
    ensure("when opposing bases coincide a defender prefers their free perimeter",
           Score(vec3(-15, 0, 0), home, raid) > Score(vec3(-30, 0, 0), home, raid));
    for (auto& field : raid) field.friendly = !field.friendly;
    ensure("attackers also stay outside the defending base",
           !std::isfinite(Score(vec3(10, 0, 0), home, raid)));
    ensure("the safe perimeter remains available to attackers",
           std::isfinite(Score(vec3(15, 0, 0), home, raid)));
}
}  // namespace tut
