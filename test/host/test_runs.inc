/* Long pump run scenarios for test_8di8ro.cpp (included before main): the vent check inside a run, the cold-front
   guard, the burn-off in the pause and the per-run record. Needs Plant8, reset(), runFor(), runUntil(), logHas(),
   ratioModel(), pumpRelay(), idle(). */

/* Hot, soaked, in the 60 s run stage, about 15 s into a pump run. */
static bool reachLongRun(Plant8& p) {
    p.model = [](Plant8& q) { ratioModel(q, 2.5f); };
    runFor(p, 10000);
    if (!stateMachine.command(Command::START_RECHARGE)) return false;
    if (!runUntil(p, [] { return logHas("Heat soak done - pump stages start"); }, 3UL * 3600000UL, 20)) return false;
    runFor(p, 25UL * 60000UL, 20);   // past the 20 min first stage
    if (idle()) return false;
    if (!runUntil(p, [] { return !pumpRelay(); }, 120000, 20)) return false;     // a pause...
    if (!runUntil(p, [] { return pumpRelay(); }, 120000, 20)) return false;      // ...then a new run
    runFor(p, 15000, 20);
    return pumpRelay() && !idle();
}

static void testLongRunVentLostMidRun() {
    reset("Long run: flow lost 15 s into a 60 s run is caught by the mid-run vent check (S09) long before the run ends");
    Plant8 p;
    EXPECT(reachLongRun(p), "never reached a long run");
    EXPECT(!logHas("Stop: S"), "a stop before the fault");
    EXPECT(logHas("recharge run check"), "no mid-run vent check was logged");
    const uint32_t at = hostNowMs;
    p.valveStuck = true;
    EXPECT(runUntil(p, [] { return logHas("Stop: S09 VALVE_SUSPECT"); }, 40000, 20), "no S09 after the flow was lost");
    EXPECT(hostNowMs - at < 30000UL, "S09 took %lu ms", (unsigned long)(hostNowMs - at));
}

static void testLongRunBlockedMidRun() {
    reset("Long run: a blocked line 15 s into a run is caught mid-run (S20)");
    Plant8 p;
    EXPECT(reachLongRun(p), "never reached a long run");
    const uint32_t at = hostNowMs;
    p.flowPa = 700.0f;   // far over the 450 Pa blocked limit
    EXPECT(runUntil(p, [] { return logHas("Stop: S20 VENT_BLOCKED"); }, 40000, 20), "no S20 after the line blocked");
    EXPECT(hostNowMs - at < 30000UL, "S20 took %lu ms", (unsigned long)(hostNowMs - at));
}

static float coldDropC = 0.0f;   // the exit air temperature drop the cold-front scenario applies on top of the model

static void testLongRunColdFront() {
    reset("Long run: exit air falling more than 10 C ends the run early (logged, not a stop) and the next run goes on");
    Plant8 p;
    coldDropC = 0.0f;
    p.model = [](Plant8& q) { ratioModel(q, 2.5f); hostBoard.sht[0].tempC -= coldDropC; };
    runFor(p, 10000);
    EXPECT(stateMachine.command(Command::START_RECHARGE), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Heat soak done - pump stages start"); }, 3UL * 3600000UL, 20), "no soak end");
    runFor(p, 25UL * 60000UL, 20);
    EXPECT(runUntil(p, [] { return !pumpRelay(); }, 120000, 20), "no pause");
    EXPECT(runUntil(p, [] { return pumpRelay(); }, 120000, 20), "no run");
    runFor(p, 7000, 20);
    const uint32_t runStart = hostNowMs - 7000UL;
    coldDropC = 15.0f;   // the exit air falls 15 C
    EXPECT(runUntil(p, [] { return logHas("Cold front:"); }, 20000, 20), "the cold-front guard did not trip");
    EXPECT(runUntil(p, [] { return !pumpRelay(); }, 5000, 20), "the pump kept running after the guard");
    EXPECT(hostNowMs - runStart < 30000UL, "run ended after %lu ms", (unsigned long)(hostNowMs - runStart));
    EXPECT(!logHas("Stop: S"), "the guard stopped the cycle");
    coldDropC = 0.0f;
    EXPECT(runUntil(p, [] { return pumpRelay(); }, 120000, 20), "no next run after the guard");
}

static void testLongRunBurnOffAndRecord() {
    reset("Long run: a burn-off in every pause, a record per run with the steady reading and the estimate");
    Plant8 p;
    EXPECT(reachLongRun(p), "never reached a long run");
    runFor(p, 4UL * 60000UL, 20);
    EXPECT(logHas("between pump runs"), "no burn-off in the pauses");
    EXPECT(logHas("plateau") && logHas("est ") && logHas("cold fronts 0"), "the record lacks the new fields");
    EXPECT(!logHas("Stop: S"), "a stop in a normal long run");
}
