// Fixed-step timing across inactive menus and slow frames. Apache-2.0.
#include <Internal/timer.h>
#include <tut/tut.hpp>

namespace tut {
struct TimerFixture {};
typedef test_group<TimerFixture> TimerTests;
TimerTests timer_tests("FixedStepTimer");

template <> template <>
void TimerTests::object::test<1>() {
    Timer timer;
    timer.simulations_per_second = 120;
    uint32_t tick = 0;
    for (uint32_t idle : {35532000u, 36000000u}) {
        tick += idle;
        ensure_equals("resume bounded", timer.GetStepsNeeded(tick), 4);
        ensure_equals("no outstanding whole steps", timer.GetStepsNeeded(tick), 0);
        ensure_equals("camera interpolation after idle", timer.GetInterpWeightX(1, 0), 0.0f);
        tick += 25;
        ensure_equals("normal simulation resumes", timer.GetStepsNeeded(tick), 3);
    }
}

template <> template <>
void TimerTests::object::test<2>() {
    Timer timer;
    timer.simulations_per_second = 120;
    int steps = 0;
    for (uint32_t tick = 1; tick <= 1000; ++tick) steps += timer.GetStepsNeeded(tick);
    ensure_equals("fractional frames sum to one second", steps, 120);
    timer.GetStepsNeeded(UINT32_MAX - 4);
    timer.time_scale = 0.0f;
    ensure_equals("stopped clock consumes elapsed time", timer.GetStepsNeeded(UINT32_MAX), 0);
    timer.time_scale = 0.5f;
    float previous = timer.GetInterpWeight();
    ensure_equals("25 ms across rollover at half speed", timer.GetStepsNeeded(24), int(previous + 1.5f));
    ensure("bounded fraction", timer.GetInterpWeight() >= 0 && timer.GetInterpWeight() < 1);
}
}  // namespace tut
