/* Panel build: the Admin relay test page. The single-board page (ui_relay_test.cpp)
   drives the old XL9535 board directly; on the 8DI-8RO the relays belong to the
   controller, so the page waits for an ADMIN relay test over the link (planned,
   docs/RS485_PANEL_LINK.md). */

#include "ui.h"

void uiShowRelayTest() {
    uiShowWarning("Relay test runs on the controller.\nNot in this panel build yet.",
                  [](lv_event_t*) { uiShowAdmin(); }, "OK");
}

bool uiRelayTestVisible() { return false; }

void uiUpdateRelayTest() {}
