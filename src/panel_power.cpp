/* RO6 panel power reset (8DI-8RO). See panel_power.h.

   The panel has its own 5 s loop watchdog for a firmware hang. This is for a panel that is dead or
   locked up in hardware: once the server has seen no request for PANEL_LOSS_MS (event E01), RO6 cuts
   the panel's 12 V for PANEL_RESET_OFF_MS (event E02), then waits PANEL_RESET_RETRY_MS before another
   try while the link stays down. The cycle carries on throughout (a lost panel is not a stop). RO6
   drives no load; this file is its only writer, through relay.setPanelPowerCut(). A stop's allOff()
   also ends a cut early (RO6 off = panel powered), which is safe. */

#include "panel_power.h"
#include "config.h"
#include "panel_server.h"
#include "relay.h"

static bool cutting = false;
static bool everCut = false;
static uint32_t cutStartMs = 0;

bool panelPowerCutting() { return cutting; }

void panelPowerBegin() {
    cutting = false;
    everCut = false;
    cutStartMs = 0;
}

void panelPowerUpdate() {
    const uint32_t now = millis();
    if (cutting) {
        if (now - cutStartMs < PANEL_RESET_OFF_MS) return;
        cutting = false;
        relay.setPanelPowerCut(false);
        Serial.println(F("Panel power back on (RO6 off)"));
        return;
    }
    if (panelServerLinkUp() || !relay.isReady()) return;
    if (everCut && now - cutStartMs < PANEL_RESET_RETRY_MS) return;
    cutting = true;
    everCut = true;
    cutStartMs = now;
    relay.setPanelPowerCut(true);
    Serial.printf("Event: E02 PANEL_POWER_RESET - Panel power cut for %lu s (RO6), no panel request\n",
                  (unsigned long)(PANEL_RESET_OFF_MS / 1000UL));
}
