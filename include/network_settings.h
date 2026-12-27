#pragma once
#include <stdint.h>
#include <string.h>

// APN is the only editable text ever sent to the controller. Accept DNS-style
// names only, so a panel frame cannot inject extra modem commands.
constexpr unsigned APN_CAPACITY = 64;
inline bool validApn(const char* name) {
    bool start = true;
    for (unsigned i = 0; i < APN_CAPACITY; ++i) {
        char c = name[i];
        if (!c) return !start && name[i-1] != '-';
        if (c == '.') {
            if (start || name[i-1] == '-') return false;
            start = true;
            continue;
        }
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
            !(c >= '0' && c <= '9') && !(c == '-' && !start)) return false;
        start = false;
    }
    return false;
}

inline bool validPersonalKey(const char* key) {
    const size_t n = strlen(key);
    if (n < 8 || n > 63) return false;
    for (size_t i = 0; i < n; ++i)
        if (key[i] < 32 || key[i] > 126) return false;
    return true;
}

enum class CellPolicy : uint8_t { Off, Primary, Backup };
struct NetworkSettings {
    CellPolicy cell = CellPolicy::Off;
    uint8_t radio = 1;
    uint8_t economy = 1;
    char apn[APN_CAPACITY] = "simbase";
    bool valid() const {
        return cell <= CellPolicy::Backup && radio <= 1 && economy <= 1 && validApn(apn);
    }
};
