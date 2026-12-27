// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>

// An expression may have several shapes. A remote animation has its own
// clock, so both shape indices and the blend fraction come from its phase.
struct MorphSample {
    float phase;
    int first;
    int second;
    float fraction;

    MorphSample(int parts, float value) {
        const int last = parts > 0 ? parts - 1 : 0;
        phase = std::min((float)last, std::max(0.0f, value));
        first = (int)phase;
        second = first < last ? first + 1 : last;
        fraction = phase - (float)first;
    }

    static bool Active(float weight) {
        return weight > 0.0f && weight <= 1.0f;
    }
};
