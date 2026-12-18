/* SD logger scenarios for test_8di8ro.cpp (included before main). The host Serial does not feed the tee, so a test
   feeds its own lines with sdLogStream(). Needs setAmbientF(), Plant8, reset(), runFor(), runUntil(), logHas(), logCount(). */

static std::string sdFiles(const char* prefix) {
    std::string all;
    for (const auto& f : hostSdFiles) {
        if (f.first.compare(0, strlen(prefix), prefix) == 0) all += "[" + f.first + "]\n" + f.second;
    }
    return all;
}

static size_t sdFileCount(const char* prefix) {
    size_t n = 0;
    for (const auto& f : hostSdFiles) {
        if (f.first.compare(0, strlen(prefix), prefix) == 0) n++;
    }
    return n;
}

static void feed(const char* text) { sdLogStream(text, strlen(text)); }

static size_t countOf(const std::string& text, const char* needle) {
    size_t n = 0;
    for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + 1)) n++;
    return n;
}

static void testSdReadback() {
    extern bool hostSdBadRead, hostSdTaskFail;
    reset("SD logger: task failure, failed readback and verified append after remount");
    hostSdTaskFail = true;
    EXPECT(!logger.begin(), "task creation failure hidden");
    hostSdTaskFail = false;
    EXPECT(logger.begin(), "writer did not start");
    Plant8 p;
    hostSdPresent = hostSdBadRead = true;
    feed("first append\n");
    runFor(p, 2000);
    EXPECT(!sdLogReady() && logHas("Event: E05") && logHas("SD readback FAIL"), "missed failed verification");
    EXPECT(!logHas("SD readback PASS"), "false readback success");
    hostSdBadRead = false;
    feed("next append\n");
    runFor(p, 35000);
    feed("still writing\n");
    runFor(p, 1000);
    EXPECT(sdLogReady() && logCount("SD readback PASS") == 1, "expected one successful verification");
    EXPECT(!logHas("offset 0 bytes") && sdFiles("/idle/").find("still writing") != std::string::npos,
           "wrong append offset or log not reopened");
}

static void testSdNoCardThenCard() {
    reset("SD logger: no card = one E04 and no files; boot lines wait and land in the idle file when a card arrives");
    Plant8 p;
    feed("Boot line one\n");
    runFor(p, 100000);   // three remount tries
    EXPECT(logCount("Event: E04 SD_CARD_MISSING") == 1, "E04 logged %lu times", (unsigned long)logCount("Event: E04 SD_CARD_MISSING"));
    EXPECT(hostSdFiles.empty(), "files without a card");
    EXPECT(!sdLogReady(), "ready without a card");
    hostSdPresent = true;
    EXPECT(runUntil(p, [] { return sdLogReady(); }, 40000), "card not picked up within 40 s");
    runFor(p, 3000);
    const std::string idle = sdFiles("/idle/");
    EXPECT(idle.find("Boot line one") != std::string::npos, "boot line missing from the idle file: %s", idle.c_str());
    EXPECT(logHas("SD card ready"), "no ready line");
}

static void testSdRunFileAndEvents() {
    reset("SD logger: lines go to the idle file, a cycle's lines to its own run file, then back; Stop and Event lines to events.csv");
    Plant8 p;
    hostSdPresent = true;
    runFor(p, 2000);
    feed("line A idle\n");
    EXPECT(stateMachine.command(Command::START_PURGE), "purge refused");
    runFor(p, 3000);
    feed("line B in the purge\n");
    stateMachine.command(Command::STOP);
    feed("Stop: S01 USER_STOP mode=Purge | Stopped. | \"quoted\"\n");
    runFor(p, 3000);
    feed("line C idle again\n");
    feed("Event: E01 PANEL_LINK_LOST - test\n");
    runFor(p, 3000);
    const std::string idle = sdFiles("/idle/");
    const std::string runs = sdFiles("/runs/");
    EXPECT(sdFileCount("/runs/") == 1 && runs.find("-purge.log]") != std::string::npos, "run file: %s", runs.c_str());
    EXPECT(runs.find("line B in the purge") != std::string::npos, "line B not in the run file");
    EXPECT(runs.find("line A idle") == std::string::npos && runs.find("line C") == std::string::npos, "idle lines in the run file");
    EXPECT(idle.find("line A idle") != std::string::npos && idle.find("line C idle again") != std::string::npos, "idle lines missing");
    EXPECT(idle.find("line B") == std::string::npos, "run line in the idle file");
    const std::string events = sdFiles("/events.csv");
    EXPECT(events.find("date,time,text") != std::string::npos, "no events header");
    EXPECT(events.find("Stop: S01 USER_STOP") != std::string::npos && events.find("Event: E01") != std::string::npos, "events: %s", events.c_str());
    EXPECT(events.find("\"quoted\"") == std::string::npos, "a double quote was not replaced in the CSV");
}

static void testSdReadingsRows() {
    reset("SD logger: a readings row a minute idle and every 10 s in a cycle, with a header");
    Plant8 p;
    setAmbientF(55.0f);
    hostSdPresent = true;
    runFor(p, 125000);
    std::string data = sdFiles("/data/");
    EXPECT(data.find("date,time,epoch,mode,to_rh") != std::string::npos, "no header");
    const size_t idleRows = countOf(data, ",Idle,");
    EXPECT(idleRows >= 2 && idleRows <= 4, "%lu idle rows in 125 s", (unsigned long)idleRows);
    EXPECT(stateMachine.command(Command::START_PURGE), "purge refused");
    runFor(p, 61000);
    data = sdFiles("/data/");
    const size_t runRows = countOf(data, ",Purge,");
    EXPECT(runRows >= 5 && runRows <= 7, "%lu Purge rows in 61 s", (unsigned long)runRows);
    EXPECT(data.find(",12.8,") != std::string::npos, "ambient 55 F (12.8 C) not in the rows: %s", data.c_str());
}

static void testSdCardFailsAndReturns() {
    reset("SD logger: a refused write = one E05, the cycle is unaffected, logging resumes when the card works again");
    Plant8 p;
    hostSdPresent = true;
    runFor(p, 3000);
    EXPECT(stateMachine.command(Command::START_PURGE), "purge refused");
    runFor(p, 3000);
    hostSdFailWrites = true;
    feed("line while failing\n");
    runFor(p, 5000);
    EXPECT(logCount("Event: E05 SD_WRITE_FAILED") == 1, "E05 logged %lu times", (unsigned long)logCount("Event: E05 SD_WRITE_FAILED"));
    EXPECT(stateMachine.mode() == SystemMode::PURGE, "the failing card stopped the cycle");
    runFor(p, 40000);
    EXPECT(logCount("Event: E05 SD_WRITE_FAILED") == 1, "E05 repeated");
    hostSdFailWrites = false;
    feed("line after recovery\n");
    EXPECT(runUntil(p, [] { return sdLogReady(); }, 40000), "card not taken back");
    runFor(p, 3000);
    EXPECT(sdFiles("/").find("line after recovery") != std::string::npos, "no logging after the card came back");
}

static void testSdFullPrunesThenBlocks() {
    reset("SD logger: a nearly full card loses its oldest logs first; with nothing left to delete it stops writing (E06)");
    Plant8 p;
    hostSdPresent = true;
    hostSdFiles["/idle/2020-01-01.log"] = "old idle";
    hostSdFiles["/idle/2020-01-02.log"] = "old idle 2";
    hostSdFiles["/runs/20200101-000000-recharge.log"] = "old run";
    hostSdFree = 100000000LL;   // under the 200 MB limit; each delete frees about 100 MB in the fake
    runFor(p, 3000);
    EXPECT(hostSdFiles.find("/idle/2020-01-01.log") == hostSdFiles.end(), "the oldest idle log was not deleted");
    EXPECT(logHas("SD card low on space: deleted"), "no prune line");
    EXPECT(!sdLogStats().blocked, "blocked after a prune freed space");
    // Now nothing can be freed.
    hostSdFiles.clear();
    hostSdFree = 10000000LL;
    runFor(p, 700000, 100);   // past the next space check
    EXPECT(logCount("Event: E06 SD_FULL") == 1, "E06 logged %lu times", (unsigned long)logCount("Event: E06 SD_FULL"));
    EXPECT(sdLogStats().blocked && !sdLogReady(), "not blocked");
    const uint32_t bytes = sdLogStats().bytesWritten;
    feed("line while full\n");
    runFor(p, 3000);
    EXPECT(sdLogStats().bytesWritten == bytes, "wrote %lu bytes to a full card", (unsigned long)(sdLogStats().bytesWritten - bytes));
}
