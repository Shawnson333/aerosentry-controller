#ifndef PANEL_SERVER_H
#define PANEL_SERVER_H

/* Controller side of the RS485 panel link (docs/RS485_PANEL_LINK.md).
   Turns panel requests into panel API calls (src/panel_direct.cpp) and answers
   each one with a STATUS frame, plus one EVENT or DIAG frame when due.
   The transport is passed in, so the host sim can drive it without a UART. */

#include <stdint.h>
#include <stddef.h>

typedef void (*PanelWriteFn)(const uint8_t* data, size_t length);

void panelServerBegin(PanelWriteFn write);
/* Bytes received from the panel. */
void panelServerFeed(const uint8_t* data, size_t length);
/* Call every loop: picks up stop messages and watches for a lost panel. */
void panelServerUpdate();
bool panelServerLinkUp();
uint32_t panelServerGoodFrames();
uint32_t panelServerBadFrames();

#endif  // PANEL_SERVER_H
