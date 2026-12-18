#ifndef SD_LOG_H
#define SD_LOG_H

#include <Arduino.h>

enum class SystemMode;

/* ========================================================================
   SD LOGGER (8DI-8RO, 2026-12-16) - the TF slot on the controller board.
   Files (all appended, one line per record):
     /idle/YYYY-MM-DD.log          the whole serial log while no cycle runs, one file a day
     /runs/YYYYMMDD-HHMMSS-<mode>.log   the whole serial log of one cycle (Purge, Dryer, Recharge), one file per run
     /data/YYYY-MM-DD.csv          one row of readings every SD_LOG_ROW_IDLE_MS (SD_LOG_ROW_RUN_MS in a cycle): a day of
                                   ambient, chamber, probes, outputs and Engine Heat for long-view graphs
     /events.csv                   every "Stop:" and "Event:" line, Engine Heat start/end, with date and time
   Every serial line gets an HH:MM:SS stamp from the RTC. The card is optional: with none, lines wait in a small RAM
   queue (the oldest boot lines are kept, the rest dropped and counted) and nothing else changes. All SD work is done by
   a separate low-priority task, never by the control loop. Events (docs/ERROR_CODES.md): E04 card missing, E05 write
   failed, E06 card full.
   ======================================================================== */

bool sdLogBegin();                          // starts the writer task (the card is looked for there, every SD_LOG_REMOUNT_MS)
void sdLogService();                        // the writer task body; the host sim calls it directly
void sdLogUpdate();                         // main loop: the readings row, when due
void sdLogStream(const char* data, size_t length);  // serial tee: raw bytes from the main task only (one producer)
void sdLogLine(const char* text);           // one whole line from any task (the ESP log hook)
void sdLogRunChange(SystemMode newMode);    // a cycle started (new run file) or ended (back to the idle file)
bool sdLogReady();                          // a card is mounted and writes are going through

struct SdLogStats {
    bool mounted;
    bool blocked;               // card full and nothing left to delete: not writing
    uint32_t droppedLines;      // lines lost because the queue was full or the card was away
    uint32_t bytesWritten;
};
SdLogStats sdLogStats();
void sdLogResetForTest();                   // host sim only: forget every handle, queue and flag

#endif  // SD_LOG_H
