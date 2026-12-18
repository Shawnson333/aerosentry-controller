#ifndef SD_BACKEND_H
#define SD_BACKEND_H

#include <Arduino.h>

/* ========================================================================
   SD BACKEND - the few file operations src/sd_log.cpp needs from the card.
   src/sd_backend_esp.cpp implements them on the 8DI-8RO's TF slot (SD_MMC,
   1-bit); the host sim implements them in memory (test/host/fakes_sd.cpp).
   Everything here may block: it is only called from the SD writer task.
   Paths start with '/'. Handles are small non-negative integers; -1 = failed.
   ======================================================================== */

bool sdbMount();                 // true when a card is mounted (also true if already mounted)
void sdbUnmount();
bool sdbMounted();
uint64_t sdbFreeBytes();         // can take seconds on a large card
/* Open for append, creating the directories on the way. sizeOut = the file size on open (0 = new file). */
int sdbOpen(const char* path, uint32_t* sizeOut);
bool sdbWrite(int handle, const uint8_t* data, size_t length);
bool sdbMatches(const char* path, uint32_t offset, const uint8_t* data, size_t length);
void sdbFlush(int handle);
void sdbClose(int handle);
/* The file in dir whose name sorts first (names start with the date). False when dir is empty or missing. */
bool sdbOldest(const char* dir, char* nameOut, size_t size);
bool sdbRemove(const char* path);
/* Start calling service() about every 100 ms from its own low-priority task (no-op on the host). */
bool sdbStartTask(void (*service)());

#endif  // SD_BACKEND_H
