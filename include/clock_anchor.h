#pragma once

#include <stdint.h>
#include <time.h>

/* Software clock anchor: the epoch at one millis() value. The time is the
   anchor plus whole seconds since it. Re-anchoring keeps the elapsed part short
   so millis() rollover can never build up; it must keep the sub-second
   remainder, or every re-anchor loses up to a second (about 12 min a day when
   done once a minute; fixed 2026-12-09). No Arduino dependency: the host
   simulation runs this same code. */
class ClockAnchor {
public:
    ClockAnchor() : _epoch(0), _ms(0) {}

    /* The clock is exactly `epoch` at `nowMs`. */
    void set(time_t epoch, uint32_t nowMs) {
        _epoch = epoch;
        _ms = nowMs;
    }

    time_t now(uint32_t nowMs) const {
        return _epoch + (time_t)((uint32_t)(nowMs - _ms) / 1000UL);
    }

    /* Move the anchor forward by the whole seconds elapsed, keeping the remainder. */
    void reanchor(uint32_t nowMs) {
        const uint32_t whole = (uint32_t)(nowMs - _ms) / 1000UL;
        _epoch += (time_t)whole;
        _ms += whole * 1000UL;
    }

private:
    time_t _epoch;
    uint32_t _ms;
};
