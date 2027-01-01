#pragma once

#include <math.h>
#include <stdint.h>

// Magnus water vapour pressure, shared with the Recharge calculations.
inline float vapourKpa(float rh, float celsius) {
    return rh / 100.0f * 0.61094f * expf(17.625f * celsius / (celsius + 243.04f));
}

inline float rhAtAmbientC(float rh, float probeC, float ambientC) {
    if (!(rh >= 0 && rh <= 100) || !isfinite(probeC) || !isfinite(ambientC)) return NAN;
    const float sat = vapourKpa(100.0f, ambientC);
    return sat > 0 ? vapourKpa(rh, probeC) / sat * 100.0f : NAN;
}

// Display transport only: reserve one code for supersaturation, never wrap hot exhaust.
inline int16_t displayRhCenti(float rh) {
    if (!isfinite(rh) || rh < 0) return -1;
    return rh > 100 ? 10001 : (int16_t)lroundf(rh * 100.0f);
}
