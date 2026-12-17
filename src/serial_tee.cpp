#include "serial_tee.h"

#ifdef Serial
#undef Serial   // in this file `Serial` is the real port
#endif

#include "sd_log.h"
#include <esp_log.h>
#include <stdarg.h>
#include <stdio.h>

TeeSerial teeSerial;

void TeeSerial::begin(unsigned long baud) { Serial.begin(baud); }
void TeeSerial::flush() { Serial.flush(); }

size_t TeeSerial::write(uint8_t value) {
    const size_t sent = Serial.write(value);
    sdLogStream((const char*)&value, 1);
    return sent;
}

size_t TeeSerial::write(const uint8_t* buffer, size_t size) {
    const size_t sent = Serial.write(buffer, size);
    sdLogStream((const char*)buffer, size);
    return sent;
}

static vprintf_like_t previousVprintf = nullptr;

static int teeVprintf(const char* format, va_list args) {
    char text[256];
    va_list copy;
    va_copy(copy, args);
    const int n = vsnprintf(text, sizeof(text), format, copy);
    va_end(copy);
    if (n > 0) sdLogLine(text);
    return previousVprintf != nullptr ? previousVprintf(format, args) : vprintf(format, args);
}

void serialTeeBegin() {
    previousVprintf = esp_log_set_vprintf(teeVprintf);
}
