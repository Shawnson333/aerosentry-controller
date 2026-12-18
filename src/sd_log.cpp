#include "sd_log.h"

#ifdef AEROSENTRY_BOARD_8DI8RO

#include "sd_backend.h"
#include "config.h"
#include "sensors.h"
#include "statemachine.h"
#include "engine_heat.h"
#include "system_clock.h"
#include <string.h>
#include <stdarg.h>
#include <time.h>

#ifdef Serial
#undef Serial   // the real port: the writer task's notes must not go through the tee (its line assembler has one producer)
#endif

/* See sd_log.h. Producers (the serial tee on the main task, the ESP log hook on others) only copy a stamped line into
   a RAM queue under a short spinlock. The writer (sdLogService) owns every file and every SD call. */

enum SlotKind : uint8_t { SLOT_TEXT = 0, SLOT_RUN_START = 1, SLOT_RUN_END = 2 };

struct Slot {
    uint16_t length;
    uint8_t kind;
    char text[SD_LOG_SLOT_BYTES];
};

static portMUX_TYPE queueMux = portMUX_INITIALIZER_UNLOCKED;

template <size_t N>
struct Queue {
    Slot slots[N];
    size_t head = 0;
    size_t count = 0;
    uint32_t dropped = 0;

    bool push(const char* text, size_t length, uint8_t kind) {
        if (length >= SD_LOG_SLOT_BYTES) length = SD_LOG_SLOT_BYTES - 1;
        bool ok = false;
        portENTER_CRITICAL(&queueMux);
        if (count < N) {
            Slot& s = slots[(head + count) % N];
            s.length = (uint16_t)length;
            s.kind = kind;
            memcpy(s.text, text, length);
            s.text[length] = '\0';
            count++;
            ok = true;
        } else {
            dropped++;
        }
        portEXIT_CRITICAL(&queueMux);
        return ok;
    }
    bool pop(Slot& out) {
        bool ok = false;
        portENTER_CRITICAL(&queueMux);
        if (count > 0) {
            out = slots[head];
            head = (head + 1) % N;
            count--;
            ok = true;
        }
        portEXIT_CRITICAL(&queueMux);
        return ok;
    }
};

static Queue<SD_LOG_STREAM_SLOTS> streamQueue;
static Queue<SD_LOG_ROW_SLOTS> rowQueue;
static Queue<SD_LOG_EVENT_SLOTS> eventQueue;

// Line assembly for the serial tee (one producer).
static char lineBuf[SD_LOG_SLOT_BYTES];
static size_t lineLen = 0;

// Writer state (the writer task only).
static bool mounted = false;
static bool verifyAppend = false;
static uint32_t streamOffset = 0;
static bool blocked = false;
static bool everTried = false;
static uint32_t lastMountTryMs = 0;
static uint32_t lastSpaceCheckMs = 0;
static uint32_t lastFlushMs = 0;
static bool dirty = false;
static int hStream = -1, hRows = -1, hEvents = -1;
static char streamPath[80] = "";
static char rowsPath[40] = "";
static bool runActive = false;       // writer's view, changed by the run markers in the stream queue
static char runPath[80] = "";
static uint32_t bytesWritten = 0;
static bool reportedMissing = false;
static bool reportedWriteFail = false;   // E05 once per failure, not on every remount try

// Producer side of the run markers.
static uint32_t lastRowMs = 0;
static bool runningNow = false;

static void stampNow(char* date, size_t dateSize, char* clock, size_t clockSize, char* compact, size_t compactSize) {
    const time_t t = systemClockEpoch();
    struct tm v = {};
    localtime_r(&t, &v);
    if (date != nullptr) snprintf(date, dateSize, "%04d-%02d-%02d", v.tm_year + 1900, v.tm_mon + 1, v.tm_mday);
    if (clock != nullptr) snprintf(clock, clockSize, "%02d:%02d:%02d", v.tm_hour, v.tm_min, v.tm_sec);
    if (compact != nullptr) {
        snprintf(compact, compactSize, "%04d%02d%02d-%02d%02d%02d", v.tm_year + 1900, v.tm_mon + 1, v.tm_mday,
                 v.tm_hour, v.tm_min, v.tm_sec);
    }
}

/* A message from the writer task: to the USB serial port and, as a whole line, to the log queue. */
static void note(const char* format, ...) {
    char text[200];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    Serial.println(text);
    sdLogLine(text);
}

static bool startsWith(const char* text, const char* prefix) { return strncmp(text, prefix, strlen(prefix)) == 0; }

/* A finished serial line: stamp it, queue it, and copy the lines worth finding later into the events file. */
static void finishLine(const char* line, size_t length) {
    char clock[12];
    char date[12];
    stampNow(date, sizeof(date), clock, sizeof(clock), nullptr, 0);
    char out[SD_LOG_SLOT_BYTES];
    const int n = snprintf(out, sizeof(out), "%s %.*s\n", clock, (int)length, line);
    if (n > 0) streamQueue.push(out, (size_t)n < sizeof(out) ? (size_t)n : sizeof(out) - 1, SLOT_TEXT);
    if (startsWith(line, "Stop: ") || startsWith(line, "Event: ") || startsWith(line, "Engine Heat started") ||
        startsWith(line, "Engine Heat ended") || startsWith(line, "Engine Heat resumed")) {
        char row[SD_LOG_SLOT_BYTES];
        size_t o = (size_t)snprintf(row, sizeof(row), "%s,%s,\"", date, clock);
        for (size_t i = 0; i < length && o + 3 < sizeof(row); ++i) row[o++] = line[i] == '"' ? '\'' : line[i];
        row[o++] = '"';
        row[o++] = '\n';
        eventQueue.push(row, o, SLOT_TEXT);
    }
}

void sdLogStream(const char* data, size_t length) {
    for (size_t i = 0; i < length; ++i) {
        const char c = data[i];
        if (c == '\r') continue;
        if (c == '\n') {
            finishLine(lineBuf, lineLen);
            lineLen = 0;
        } else if (lineLen < sizeof(lineBuf) - 24) {  // room for the stamp
            lineBuf[lineLen++] = c;
        }
    }
}

void sdLogLine(const char* text) {
    if (text == nullptr) return;
    size_t n = strlen(text);
    while (n > 0 && (text[n - 1] == '\n' || text[n - 1] == '\r')) n--;
    if (n > sizeof(lineBuf) - 24) n = sizeof(lineBuf) - 24;
    finishLine(text, n);
}

void sdLogRunChange(SystemMode newMode) {
    runningNow = newMode != SystemMode::IDLE;
    if (runningNow) {
        char compact[20];
        stampNow(nullptr, 0, nullptr, 0, compact, sizeof(compact));
        char name[24];
        snprintf(name, sizeof(name), "%s", systemModeName(newMode));
        char clean[24];
        size_t k = 0;
        for (const char* c = name; *c != '\0' && k + 1 < sizeof(clean); ++c) {
            if (*c == '(' || *c == ')') continue;
            clean[k++] = *c == ' ' ? '_' : (*c >= 'A' && *c <= 'Z' ? (char)(*c - 'A' + 'a') : *c);
        }
        clean[k] = '\0';
        char path[80];
        snprintf(path, sizeof(path), "/runs/%s-%s.log", compact, clean);
        streamQueue.push(path, strlen(path), SLOT_RUN_START);
    } else {
        streamQueue.push("", 0, SLOT_RUN_END);
    }
}

/* ---------- writer side ---------- */

static void closeAll() {
    if (hStream >= 0) sdbClose(hStream);
    if (hRows >= 0) sdbClose(hRows);
    if (hEvents >= 0) sdbClose(hEvents);
    hStream = hRows = hEvents = -1;
    streamPath[0] = rowsPath[0] = '\0';
    dirty = false;
}

static void cardFailed(const char* why) {
    closeAll();
    sdbUnmount();
    mounted = false;
    lastMountTryMs = millis();
    if (!reportedWriteFail) {
        reportedWriteFail = true;
        note("Event: E05 SD_WRITE_FAILED - %s. Logging to the card is paused; the control loop is not affected.", why);
    }
}

static bool writeTo(int& handle, const uint8_t* data, size_t length) {
    if (handle < 0) return false;
    if (!sdbWrite(handle, data, length)) return false;
    bytesWritten += (uint32_t)length;
    if (!verifyAppend) reportedWriteFail = false;
    dirty = true;
    return true;
}

static const char* const PRUNE_DIRS[] = {"/idle", "/runs", "/data"};

/* Free space: below SD_LOG_MIN_FREE_BYTES delete the oldest files (idle logs first, then run logs, then the daily
   readings) until SD_LOG_PRUNE_TARGET_BYTES is free. Nothing left to delete and still almost full: stop writing (E06). */
static void checkSpace() {
    lastSpaceCheckMs = millis();
    uint64_t freeBytes = sdbFreeBytes();
    if (freeBytes >= SD_LOG_MIN_FREE_BYTES) {
        blocked = false;
        return;
    }
    uint32_t deleted = 0;
    for (size_t d = 0; d < sizeof(PRUNE_DIRS) / sizeof(PRUNE_DIRS[0]) && freeBytes < SD_LOG_PRUNE_TARGET_BYTES; ++d) {
        for (uint8_t guard = 0; guard < 200 && freeBytes < SD_LOG_PRUNE_TARGET_BYTES; ++guard) {
            char name[64];
            if (!sdbOldest(PRUNE_DIRS[d], name, sizeof(name))) break;
            char path[100];
            snprintf(path, sizeof(path), "%s/%s", PRUNE_DIRS[d], name);
            if (strcmp(path, streamPath) == 0 || strcmp(path, rowsPath) == 0) break;  // never the open file
            if (!sdbRemove(path)) break;
            deleted++;
            freeBytes = sdbFreeBytes();
        }
    }
    if (deleted > 0) note("SD card low on space: deleted %lu old log files", (unsigned long)deleted);
    if (freeBytes < SD_LOG_MIN_FREE_BYTES / 4) {
        if (!blocked) {
            note("Event: E06 SD_FULL - %lu MB free, nothing left to delete. Logging to the card is paused.",
                 (unsigned long)(freeBytes / 1000000ULL));
        }
        blocked = true;
    } else {
        blocked = false;
    }
}

static bool tryMount() {
    lastMountTryMs = millis();
    everTried = true;
    Serial.println("SD mount starting");
    if (!sdbMount()) {
        if (!reportedMissing) {
            reportedMissing = true;
            note("Event: E04 SD_CARD_MISSING - no usable card in the controller's TF slot: none inserted, not FAT32 or unreadable (checked again every 30 s). Logging to the card is off.");
        }
        return false;
    }
    mounted = true;
    verifyAppend = true;
    Serial.println("SD mounted, checking free space");
    reportedMissing = false;
    blocked = false;
    note("SD card ready, %lu MB free", (unsigned long)(sdbFreeBytes() / 1000000ULL));
    checkSpace();
    return true;
}

static void openStream(const char* path) {
    if (hStream >= 0) sdbClose(hStream);
    hStream = -1;
    hStream = sdbOpen(path, &streamOffset);
    if (hStream < 0) {
        streamPath[0] = '\0';
        cardFailed("could not open a log file");
        return;
    }
    snprintf(streamPath, sizeof(streamPath), "%s", path);
}

static const char* idlePathFor(char* buf, size_t size) {
    char date[12];
    stampNow(date, sizeof(date), nullptr, 0, nullptr, 0);
    snprintf(buf, size, "/idle/%s.log", date);
    return buf;
}

/* The stream file wanted now: the run file while a cycle runs, else today's idle file. */
static void ensureStreamFile() {
    char want[80];
    if (runActive) snprintf(want, sizeof(want), "%s", runPath);
    else idlePathFor(want, sizeof(want));
    if (hStream < 0 || strcmp(want, streamPath) != 0) openStream(want);
}

// Once per mount, verify the actual first append, including on an existing daily log.
static bool writeStream(const uint8_t* data, size_t length) {
    if (!writeTo(hStream, data, length)) {
        cardFailed("a write was refused");
        return false;
    }
    if (!verifyAppend) return true;
    sdbFlush(hStream);
    sdbClose(hStream);
    hStream = -1;
    if (!sdbMatches(streamPath, streamOffset, data, length)) {
        cardFailed("SD readback FAIL after flush and close");
        return false;
    }
    note("SD readback PASS %s offset %lu bytes %lu", streamPath, (unsigned long)streamOffset, (unsigned long)length);
    hStream = sdbOpen(streamPath, nullptr);
    if (hStream < 0) {
        cardFailed("could not reopen log for append");
        return false;
    }
    verifyAppend = false;
    reportedWriteFail = false;
    return true;
}

static void drainStream() {
    static uint8_t chunk[2048];
    size_t used = 0;
    Slot slot;
    for (uint8_t i = 0; i < 48 && mounted; ++i) {
        if (!streamQueue.pop(slot)) break;
        if (slot.kind == SLOT_RUN_START || slot.kind == SLOT_RUN_END) {
            if (used > 0) {
                if (!writeStream(chunk, used)) return;
                used = 0;
            }
            runActive = slot.kind == SLOT_RUN_START;
            if (runActive) snprintf(runPath, sizeof(runPath), "%s", slot.text);
            ensureStreamFile();
            continue;
        }
        if (blocked) continue;
        if (used + slot.length > sizeof(chunk)) {
            if (!writeStream(chunk, used)) return;
            used = 0;
        }
        memcpy(chunk + used, slot.text, slot.length);
        used += slot.length;
    }
    if (used > 0 && mounted) {
        writeStream(chunk, used);
    }
}

static void drainRows() {
    Slot slot;
    while (mounted && rowQueue.pop(slot)) {
        char date[12];
        stampNow(date, sizeof(date), nullptr, 0, nullptr, 0);
        char path[40];
        snprintf(path, sizeof(path), "/data/%s.csv", date);
        if (hRows < 0 || strcmp(path, rowsPath) != 0) {
            if (hRows >= 0) sdbClose(hRows);
            uint32_t size = 0;
            hRows = sdbOpen(path, &size);
            if (hRows < 0) { cardFailed("could not open the readings file"); return; }
            snprintf(rowsPath, sizeof(rowsPath), "%s", path);
            if (size == 0) {
                static const char header[] =
                    "date,time,epoch,mode,to_rh,to_c,from_rh,from_c,amb_rh,amb_c,chamber_f,vent_pa,pump,heater,fan,valve,"
                    "engine_heat,engine_heat_out\n";
                writeTo(hRows, (const uint8_t*)header, sizeof(header) - 1);
            }
        }
        if (blocked) continue;
        if (!writeTo(hRows, (const uint8_t*)slot.text, slot.length)) { cardFailed("a write was refused"); return; }
    }
}

static void drainEvents() {
    Slot slot;
    while (mounted && eventQueue.pop(slot)) {
        if (hEvents < 0) {
            uint32_t size = 0;
            hEvents = sdbOpen("/events.csv", &size);
            if (hEvents < 0) { cardFailed("could not open the events file"); return; }
            if (size == 0) {
                static const char header[] = "date,time,text\n";
                writeTo(hEvents, (const uint8_t*)header, sizeof(header) - 1);
            }
        }
        if (blocked) continue;
        if (!writeTo(hEvents, (const uint8_t*)slot.text, slot.length)) { cardFailed("a write was refused"); return; }
    }
}

void sdLogService() {
    const uint32_t now = millis();
    if (!mounted) {
        if (!everTried || now - lastMountTryMs >= SD_LOG_REMOUNT_MS) tryMount();
        return;
    }
    if (!sdbMounted()) {
        cardFailed("the card was removed");
        return;
    }
    if (now - lastSpaceCheckMs >= SD_LOG_SPACE_CHECK_MS) checkSpace();
    if (hStream < 0) ensureStreamFile();
    if (!mounted) return;
    drainStream();
    drainRows();
    drainEvents();
    if (mounted && dirty && now - lastFlushMs >= SD_LOG_FLUSH_MS) {
        lastFlushMs = now;
        if (hStream >= 0) sdbFlush(hStream);
        if (hRows >= 0) sdbFlush(hRows);
        if (hEvents >= 0) sdbFlush(hEvents);
        dirty = false;
    }
}

bool sdLogBegin() {
    return sdbStartTask(sdLogService);
}

void sdLogResetForTest() {
    streamQueue = Queue<SD_LOG_STREAM_SLOTS>();
    rowQueue = Queue<SD_LOG_ROW_SLOTS>();
    eventQueue = Queue<SD_LOG_EVENT_SLOTS>();
    lineLen = 0;
    verifyAppend = false;
    mounted = blocked = everTried = dirty = runActive = reportedMissing = reportedWriteFail = runningNow = false;
    lastMountTryMs = lastSpaceCheckMs = lastFlushMs = lastRowMs = bytesWritten = 0;
    hStream = hRows = hEvents = -1;
    streamPath[0] = rowsPath[0] = runPath[0] = '\0';
}

bool sdLogReady() { return mounted && !blocked; }

SdLogStats sdLogStats() {
    SdLogStats s = {};
    s.mounted = mounted;
    s.blocked = blocked;
    s.droppedLines = streamQueue.dropped + rowQueue.dropped + eventQueue.dropped;
    s.bytesWritten = bytesWritten;
    return s;
}

/* ---------- the readings row ---------- */

static void putValue(char* row, size_t size, size_t& o, bool valid, float value, const char* format) {
    if (valid) o += (size_t)snprintf(row + o, size - o, format, value);
    if (o + 2 < size) row[o++] = ',';
}

void sdLogUpdate() {
    const uint32_t now = millis();
    const uint32_t interval = runningNow ? SD_LOG_ROW_RUN_MS : SD_LOG_ROW_IDLE_MS;
    if (lastRowMs != 0 && now - lastRowMs < interval) return;
    lastRowMs = now | 1;
    if (!sdLogReady()) return;  // no card: no stale rows queued
    char date[12], clock[12];
    stampNow(date, sizeof(date), clock, sizeof(clock), nullptr, 0);
    char row[SD_LOG_SLOT_BYTES];
    size_t o = (size_t)snprintf(row, sizeof(row), "%s,%s,%lu,%s,", date, clock, (unsigned long)systemClockEpoch(),
                                systemModeName(stateMachine.mode()));
    putValue(row, sizeof(row), o, toEngineReady(), sensors.toEngineRH, "%.1f");
    putValue(row, sizeof(row), o, toEngineReady(), sensors.toEngineTemp, "%.1f");
    putValue(row, sizeof(row), o, fromEngineReady(), sensors.fromEngineRH, "%.1f");
    putValue(row, sizeof(row), o, fromEngineReady(), sensors.fromEngineTemp, "%.1f");
    putValue(row, sizeof(row), o, ambientReady(), sensors.ambientRH, "%.1f");
    putValue(row, sizeof(row), o, ambientReady(), sensors.ambientTemp, "%.1f");
    putValue(row, sizeof(row), o, chamberReady(), sensors.chamberTemp * 9.0f / 5.0f + 32.0f, "%.1f");
    putValue(row, sizeof(row), o, pressureReady(), sensors.ventPressureRaw / 10.0f, "%.1f");
    o += (size_t)snprintf(row + o, sizeof(row) - o, "%d,%d,%d,%d,%d,%d\n", stateMachine.pumpOn() ? 1 : 0,
                          stateMachine.heaterOn() ? 1 : 0, stateMachine.fanOn() ? 1 : 0,
                          stateMachine.valveOpen() ? 1 : 0, engineHeatActive() ? 1 : 0, engineHeatOutputOn() ? 1 : 0);
    rowQueue.push(row, o, SLOT_TEXT);
}

#else  // 4.3 single board: no SD logger

bool sdLogBegin() { return false; }
void sdLogService() {}
void sdLogUpdate() {}
void sdLogStream(const char*, size_t) {}
void sdLogLine(const char*) {}
void sdLogRunChange(SystemMode) {}
void sdLogResetForTest() {}
bool sdLogReady() { return false; }
SdLogStats sdLogStats() { return SdLogStats{}; }

#endif
