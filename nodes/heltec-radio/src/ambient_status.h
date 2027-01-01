#pragma once

#include "link_packet.h"
#include <stdio.h>
#include <string.h>

// Keep the old serial format for legacy controllers. Never interpret a short
// packet as containing a reading, even if the validity bit was set.
inline bool decodeRadioStatus(const uint8_t* data, size_t len, LinkStatus& status, char* suffix, size_t capacity) {
    if (len != sizeof(LinkStatus) && len != sizeof(LinkStatusAmbient) && len != sizeof(LinkStatusCorrected)) return false;
    if (data[0] != AEROSENTRY_LINK_MAGIC || data[1] != LINK_KIND_STATUS || !capacity) return false;
    memcpy(&status, data, sizeof(status));
    suffix[0] = '\0';
    if (len == sizeof(LinkStatus)) return true;

    LinkStatusAmbient packet;
    memcpy(&packet, data, sizeof(packet));
    const int t = packet.ambientCTimes10;
    const unsigned rh = packet.ambientRhCenti;
    int n;
    if (!(status.flags2 & (LINK_FLAG_AMBIENT >> 8)) || t == INT16_MIN || rh > 10000) {
        n = snprintf(suffix, capacity, " ambientValid=0 ambientC=- ambientRh=-");
    } else {
        // The legacy formatter uses negative numbers as missing. Here -0.1 C is valid.
        const int magnitude = t < 0 ? -t : t;
        n = snprintf(suffix, capacity, " ambientValid=1 ambientC=%s%d.%d ambientRh=%u.%02u",
                     t < 0 ? "-" : "", magnitude / 10, magnitude % 10, rh / 100, rh % 100);
    }
    if (n < 0 || (size_t)n >= capacity) return false;
    if (len == sizeof(LinkStatusAmbient)) return true;
    LinkStatusCorrected corrected;
    memcpy(&corrected, data, sizeof(corrected));
    const int to = corrected.toAtAmbientCenti, from = corrected.fromAtAmbientCenti;
    if (to < -1 || to > 10001 || from < -1 || from > 10001) return false;
    const int extra = snprintf(suffix + n, capacity - n, " toAtAmbientCenti=%d fromAtAmbientCenti=%d", to, from);
    return extra >= 0 && (size_t)extra < capacity - n;
}
