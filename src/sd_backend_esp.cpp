#include "sd_backend.h"

/* SD backend on the 8DI-8RO (2026-12-16). Pins from the Waveshare wiki: TF card MISO 45, MOSI 47, SCLK 48, CS not
   connected, D1/D2 not connected. The wiki does not name the mode; with no chip select this looks like the SD-MMC
   peripheral in 1-bit mode (SCLK = CLK 48, MOSI = CMD 47, MISO = D0 45). UNVERIFIED until a card is in the slot. */

#ifdef AEROSENTRY_BOARD_8DI8RO

#ifdef Serial
#undef Serial
#endif

#include <FS.h>
#include <SD_MMC.h>
#include <string.h>

#define SD_CLK_PIN 48
#define SD_CMD_PIN 47
#define SD_D0_PIN  45
#define MAX_FILES  4

static File files[MAX_FILES];
static bool open_[MAX_FILES] = {};
static bool isMounted = false;
static bool pinsSet = false;
static void (*serviceFn)() = nullptr;

bool sdbMounted() { return isMounted && SD_MMC.cardType() != CARD_NONE; }

bool sdbMount() {
    if (isMounted) return true;
    if (!pinsSet) {
        SD_MMC.setPins(SD_CLK_PIN, SD_CMD_PIN, SD_D0_PIN);
        pinsSet = true;
    }
    SD_MMC.end();
    if (!SD_MMC.begin("/sdcard", true /* 1-bit */, false /* do not format */)) return false;
    if (SD_MMC.cardType() == CARD_NONE) {
        SD_MMC.end();
        return false;
    }
    isMounted = true;
    return true;
}

void sdbUnmount() {
    for (int i = 0; i < MAX_FILES; ++i) {
        if (open_[i]) {
            files[i].close();
            open_[i] = false;
        }
    }
    SD_MMC.end();
    isMounted = false;
}

uint64_t sdbFreeBytes() {
    if (!isMounted) return 0;
    return SD_MMC.totalBytes() - SD_MMC.usedBytes();
}

static void makeDirs(const char* path) {
    char partial[100];
    size_t n = strlen(path);
    if (n >= sizeof(partial)) return;
    for (size_t i = 1; i < n; ++i) {
        if (path[i] != '/') continue;
        memcpy(partial, path, i);
        partial[i] = '\0';
        if (!SD_MMC.exists(partial)) SD_MMC.mkdir(partial);
    }
}

int sdbOpen(const char* path, uint32_t* sizeOut) {
    if (!isMounted) return -1;
    for (int i = 0; i < MAX_FILES; ++i) {
        if (open_[i]) continue;
        makeDirs(path);
        files[i] = SD_MMC.open(path, FILE_APPEND);
        if (!files[i]) return -1;
        open_[i] = true;
        if (sizeOut != nullptr) *sizeOut = (uint32_t)files[i].size();
        return i;
    }
    return -1;
}

bool sdbWrite(int handle, const uint8_t* data, size_t length) {
    if (handle < 0 || handle >= MAX_FILES || !open_[handle]) return false;
    return files[handle].write(data, length) == length;
}

bool sdbMatches(const char* path, uint32_t offset, const uint8_t* data, size_t length) {
    File file = SD_MMC.open(path, FILE_READ);
    if (!file || !file.seek(offset)) return false;
    uint8_t buf[128];
    while (length) {
        const size_t n = length < sizeof(buf) ? length : sizeof(buf);
        if (file.read(buf, n) != n || memcmp(buf, data, n) != 0) return false;
        data += n;
        length -= n;
    }
    return true;
}

void sdbFlush(int handle) {
    if (handle >= 0 && handle < MAX_FILES && open_[handle]) files[handle].flush();
}

void sdbClose(int handle) {
    if (handle < 0 || handle >= MAX_FILES || !open_[handle]) return;
    files[handle].close();
    open_[handle] = false;
}

bool sdbOldest(const char* dir, char* nameOut, size_t size) {
    if (!isMounted) return false;
    File d = SD_MMC.open(dir);
    if (!d || !d.isDirectory()) return false;
    char best[64] = "";
    for (File f = d.openNextFile(); f; f = d.openNextFile()) {
        if (f.isDirectory()) continue;
        const char* name = strrchr(f.name(), '/');
        name = name != nullptr ? name + 1 : f.name();
        if (best[0] == '\0' || strcmp(name, best) < 0) snprintf(best, sizeof(best), "%s", name);
    }
    d.close();
    if (best[0] == '\0') return false;
    snprintf(nameOut, size, "%s", best);
    return true;
}

bool sdbRemove(const char* path) { return isMounted && SD_MMC.remove(path); }

static void writerTask(void*) {
    for (;;) {
        if (serviceFn != nullptr) serviceFn();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

bool sdbStartTask(void (*service)()) {
    if (serviceFn != nullptr) return true;
    serviceFn = service;
    // Core 0 with the Wi-Fi task, priority 1: the control loop (core 1) never waits for the card.
    if (xTaskCreatePinnedToCore(writerTask, "sdlog", 6144, nullptr, 1, nullptr, 0) == pdPASS) return true;
    serviceFn = nullptr;
    return false;
}

#else

bool sdbMount() { return false; }
void sdbUnmount() {}
bool sdbMounted() { return false; }
uint64_t sdbFreeBytes() { return 0; }
int sdbOpen(const char*, uint32_t*) { return -1; }
bool sdbWrite(int, const uint8_t*, size_t) { return false; }
void sdbFlush(int) {}
void sdbClose(int) {}
bool sdbOldest(const char*, char*, size_t) { return false; }
bool sdbRemove(const char*) { return false; }
bool sdbStartTask(void (*)()) { return false; }
bool sdbMatches(const char*, uint32_t, const uint8_t*, size_t) { return false; }

#endif
