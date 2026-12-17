#ifndef SERIAL_TEE_H
#define SERIAL_TEE_H

/* ========================================================================
   SERIAL TEE (8DI-8RO controller env only, 2026-12-16)
   Force-included into every file of src/ by build_src_flags (-include serial_tee.h), so `Serial` in project code means
   this object: everything printed still goes to the USB serial port, and each line is also copied to the SD log
   (src/sd_log.cpp). Libraries and the framework are not touched. Serial1 (RS485) is a different token and unaffected.
   ======================================================================== */

#include <Arduino.h>

class TeeSerial : public Print {
public:
    void begin(unsigned long baud = 115200);
    void flush();
    size_t write(uint8_t value) override;
    size_t write(const uint8_t* buffer, size_t size) override;
    using Print::write;
};

extern TeeSerial teeSerial;

/* Also copies the ESP-IDF log (Wire errors and the like, when they go through esp_log) into the SD log. */
void serialTeeBegin();

#define Serial teeSerial

#endif  // SERIAL_TEE_H
