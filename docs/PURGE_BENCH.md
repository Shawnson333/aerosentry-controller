# Open-air Purge measurement

Use the installed hoses, wrap and bed. Engine disconnected, chamber cool, Engine Heat off.
Confirm the pump supports continuous duty before an extended run. Stay with the equipment.
For I2C analysis, arrange an authorized controller USB capture first. SD may miss Wire.cpp lines.

## Before starting

1. Follow AGENTS.md and NEXT_SESSION.md. Nothing here authorizes a flash, capture, log read or test.
2. After both approved flashes, verify idle, outputs off, controller link, SD readiness and clock.
   Compare panel ambient with Android over the existing Heltec bridge. Verify Engine Heat
   from panel and phone only in a separate approved dry setup. Verify Stop Heat and
   disarm before water testing. Defer the separate recovery-reset test until after
   Engine Heat checks. Use ordinary Purge for recovery, since Admin Purge will end on loss.
3. Keep Recharge off. Confirm a short Admin run, countdown and STOP before the long test.
   The water measurement can use ordinary Purge. Keep its timing separate from the 12 h run.

## Three identical rising-water trials in one 5-gallon bucket

Use 3.83 L as an estimate for the inverted jug. [O.Berk dairy jug](https://www.oberk.com/containers/plastic/plastic-jug/2173gba--1-gallon-natural-hdpe-dairy---38-400-neck) lists 129.6 US fl oz overflow. Actual jug unknown.
The [SEN0343](https://wiki.dfrobot.com/sen0343/) measures +/-500 Pa. The owner confirmed the vent tap is separate from standalone Purge. Leave it in place for timing alone. Standalone Purge (ordinary and Admin) does not trip on pressure and provides no blocked-line protection. Recharge including its own line purge depends on the vent tap. If temporarily relocated for supervised cold measurement, restore and verify the original dry vent connection before any other operation. Never run Recharge with the sensor moved.

Dec 9 hand calibration (PROJECT_NOTES.md) reached 10 cm. Indicated pressure was about 3.1 times low. This is not a verified extended rating. Keep raw results separate from physical pressure.

1. First do a water-only rehearsal away from equipment. Use a fixed upright bucket with
   room for displaced water. Support the inverted, water-filled jug and the hose tip
   at fixed heights. Put the tip just below the opening, outside the jug. Leave room for
   water to escape. Mark the starting level. Measure bucket inside diameter at both levels.
   Repeat from the same starting waterline and same geometry each time.
2. Owner suggested 1 inch initial immersion. Verify the final depth first. Each inch
   adds about 249 Pa before line and bubble losses. An 11-inch cylindrical bucket alone
   would rise about 2.5 inches for 3.83 L. Actual rise depends on taper and submerged jug.
   A full trial may exceed the sensor's specified range. If pressure headroom is uncertain,
   leave the vent tap in place and use dry bag timing instead. For a shorter in-range
   pressure trial use a known partial displacement with a marked endpoint and its actual
   volume. Never assume a full jug for partial trials.
3. Keep water below and away from electrical equipment. Keep sensor ports dry. For a
   separately approved temporary pressure setup, use a dry side tap with free outlet.
   Capture controller USB pump-off and unrestricted pump-on baselines (P lines, nominal
   5 Hz, indicated 0.1 Pa/count). Verify the tap responds. If the original vent tap
   remains in place, its readings cannot represent Purge outlet pressure.
4. Use only cool air. With steady flow time from first captured air to the chosen
   endpoint (first escaping air for full jug). Keep the tip stationary as water rises.
   Record start/end timestamps, depth from surface to tip, and intermediate waterline
   marks with times if possible. Stop early for restriction, approaching range limit,
   wet tubing or unreliable readings. Lift hose clear before stopping the pump.
   Return to free air between trials. Remove test plumbing, restore original dry vent
   sensing and verify before long Purge. No water apparatus during the extended test.

| Trial | Start/end times | Start/end depth | Volume L | Seconds | L/h | Baseline and peak indicated Pa |
|---|---|---|---|---|---|---|
| 1 | | | | | | |
| 2 | | | | | | |
| 3 | | | | | | |

Compute L/h = 3600 x displaced litres / seconds. Report median and spread. Overlay
indicated pressure versus elapsed time for three runs and plot pressure against measured
depths. With endpoints alone label interpolated depth as an estimate. Changing flow,
bucket shape and jug immersion can make depth nonlinear with time. Report loaded
average flow. Identical repeats alone cannot establish unrestricted flow.

## Alternative dry bag method

1. Choose a straight-sided, open container. Measure its brim volume with the jug away
   from the unit, then dry it completely. Aim for 2 to 5 L. A dry graduated jug can
   itself be the container. Use a thin, flexible bag larger than the container.
2. With ordinary Purge steady, identify the dry-air outlet by outward flow. Keep all
   inlets and vents clear. Loosely line the container with the flattened bag.
   Leave a path for air outside the bag to escape up the wall.
3. Start timing as you gather the bag mouth around the hose. Hold by hand, keep
   the hose end clear of the plastic. Stop and remove immediately when the bag
   just fills the container to the rim. Never let it stretch or restrict flow.
   If the bag bridges the rim early, leaks or changes the pump sound, discard that trial.
4. Empty the bag between trials. Repeat three times. Use the middle time.
   If times differ by more than about 10%, check technique and repeat.
   Remove the bag and leave the outlet open for the long run.

| Volume L | Trial 1 s | Trial 2 s | Trial 3 s | Median s | L/min | L/h |
|---|---|---|---|---|---|---|
| | | | | | | |

L/min = 60 x litres / median seconds. L/h = 3600 x litres / median seconds.
Example only: 3 L in 45 s gives 4 L/min or 240 L/h. Multiply by actual pump hours
for approximate volume. Bag folds, trapped air and restriction limit accuracy.
This is a household adaptation of the [IEA bag timing method, Appendix G](https://www.iea-ebc.org/Data/publications/EBC_Annex_11_source_book_vol2.pdf#page=156).
Do not put plastic on hot exhaust or use this figure as calibrated Recharge flow.
Recharge uses different valve positions. Measure that path separately with suitable equipment.

## Bench observations

- Compare ambient and From readings with both exposed to the same stable air, if the
  plumbing allows. Check Android ambient against the panel while idle.
- Before the long run, confirm a short Admin Purge starts, shows remaining time and
  stops from the panel. Record initial outlet and ambient temperature and RH.
- For the long run use Admin, select 12 h and confirm locally. Record actual start,
  interruptions and stop code. Review outlet and ambient vapour pressures and equivalent
  outlet RH at ambient temperature over time. Compare the first and last stable half hours.
- Compare Wire errors per steady pump hour with errors per switch, keeping mux resets
  and isolated chamber jumps separate. A quiet steady run cannot validate heater switching.

## Proposed software evaluation

1. Timestamp successful relay transitions and sensor job start, read and failure in
   controller milliseconds. Separate mux, pressure, SHT and both ADC conversions.
   Use bounded counters and summary logs. USB arrival times alone can be misleading.
2. Replay offsets around transitions. Compare 0, 25, 50 and 75 ms deferral of new
   noncritical humidity work. Account for jobs already in progress. Pressure runs
   every 200 ms with 35 ms conversion, chamber every second with two 9 ms conversions.
   Keep pressure and chamber deadlines, probe timing and STOP priority. Never delay
   protective shutdown. Avoid blocking waits or renewing timestamps on failed reads.
3. Compare missed samples, maximum sample ages, vent checks and bus resets before
   adopting a window. Exercise lost sensors and repeated transitions offline first.

## Adaptive Recharge evaluation

Keep the 8 h maximum and existing cooldown and safety samples. Log candidate endpoints
without acting on them. Compare repeated light and heavier loads at 243 F using the
same flow path and pump stages. A 12 h Purge measures uptake under one set of conditions.
Use measured flow and humidity differences to estimate uptake, then compare the next
cooled Purge under matched inlet conditions. No bed weighing required.

The disabled plateau rule accepts rising ratios because negative falls are below 5%.
Invalid readings can also leave old counters in place. Reject rising or high plateaus,
reset evidence across gaps and stage changes, and require sustained low excess vapour
pressure with stable ambient and verified flow. Compare candidate times against later
moisture release, cooled safety results and next-run drying performance. A separate
supervised shorter run is needed to validate any proposed cutoff. Keep the saturation
threshold separate from the regeneration endpoint.
