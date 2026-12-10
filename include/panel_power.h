#ifndef PANEL_POWER_H
#define PANEL_POWER_H

/* RO6 panel power reset on the 8DI-8RO (user decision 2026-12-10, docs/RS485_PANEL_LINK.md section 7).
   The panel's 12 V runs through RO6's NC contact: relay off = panel powered, so a dead or unpowered
   controller never cuts the panel. Call every loop after panelServerUpdate(). */
void panelPowerBegin();
void panelPowerUpdate();

/* True while RO6 holds the panel's power off. */
bool panelPowerCutting();

#endif  // PANEL_POWER_H
