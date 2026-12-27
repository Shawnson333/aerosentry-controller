# Optional cellular and hangar Wi-Fi

## Local settings in v1-beta (2026-12-26, awaiting hardware verification)

Use the gear on the idle touchscreen. The existing Android and browser clients still need the Heltec and PC bridge. Neither a Wi-Fi IP address nor an active modem context establishes authenticated app connectivity. No new app commands or endpoints.

- Wi-Fi defaults off. Scan up to 16 visible 2.4 GHz personal networks. Enter a printable 8-63 character passphrase. Connect replaces the previous profile after association and IP assignment. Test reconnects locally. Forget removes the saved profile. Credentials remain in ordinary panel NVS without configured flash encryption. No credentials cross RS485 or appear in status.
- Cellular requires the SIM7080 build. Data off requests deactivation of context 0, leaving the modem powered. Cellular on requests activation independently of Wi-Fi. Backup requests activation after 30 seconds without a Wi-Fi connected poll, including panel loss, and returns to standby when polls confirm Wi-Fi. No WAN probe. Low data mode spaces healthy UART checks at three minutes instead of one. No cellular app payloads yet. There is no billing meter.
- The controller restores an explicitly factory-empty profile 0 from the saved APN even in standby. It first confirms context 0 is inactive and verifies profile readback. A populated mismatch on boot reports E12 without rewriting the modem. Verify a changed APN before power cycling. Operator may appear as a numeric carrier ID. Signal comes from CSQ when available.
- Heltec defaults on. Disabling it suppresses status and starts. STOP and paired heat-off remain available. Panel shows the configured bridge MAC and recent reception because this receive callback supplies no RSSI.
- After authorization verify panel responsiveness, warning priority, wrong password recovery, reconnect after reboot, forget, signal, IP, context activation and release, loss and restoration of Wi-Fi, and Heltec controls. Compare SD bytes written across two logging intervals. Keep live control and recovery checks separate.

Design proposal, 2026-12-21. No deployment, packet change or hardware operation is authorized by this note.

## Laptop result, 2026-12-21

The temporary Windows probe in %TEMP%/AeroSentry-SIM7080-20261221/probe.py used COM7 with the SIM7080 on AT&T LTE-M. A laptop TLS client sent encrypted bytes over the modem TCP socket. A second laptop client used ordinary internet access. Both verified the server certificate. Two exchanges with the [EMQX public test broker](https://www.emqx.com/en/mqtt/public-mqtt5-broker) passed in both directions using fresh random topics and non-retained test messages. The broker is public. Never use it for control, user information or real telemetry. Both clients disconnected. No ongoing service.

The second exchange encoded four synthetic measurements as scaled 16-bit integers. The laptop checked the received message against the expected bytes, then injected those values into the existing bridge with simulated flags. A temporary loopback-only server returned the web page and matching /api/status data. A local dummy Recharge POST was rejected before any transport call. The return MQTT message was a test echo only. No real controller, Android UI, authentication, failover, firmware TLS implementation or remote actuation tested.

Each session used 808 bytes up and 4,617 down of cellular TCP payload, including 5,089 bytes to complete the TLS handshake. No carrier billing or IP overhead measured. Reconnecting every 15 minutes would spend about 14.7 MB/month on those handshakes alone. Prefer connection reuse and test idle timeouts with Simbase.

## Controller UART bring-up (2026-12-22)

Build environment `controller-8di8ro-sim7080` adds the modem on Serial2 at 115200 8N1 to the normal controller build. USB CDC stays on GPIO19/20 and RS485 stays on 17/18. Use physical header positions, not GPIO numbers, to identify the connectors. Confirm the actual board revision and pin 1 marks with power disconnected.

| Controller expansion header | SIM7080 HAT connector | Purpose |
| --- | --- | --- |
| 13 (GPIO43 TX) | H1 pin 5 RXD, equivalent to P1 physical 8 | Controller sends AT commands |
| 15 (GPIO44 RX) | H1 pin 6 TXD, equivalent to P1 physical 10 | Controller receives replies |
| 11 (GND) or another free GND | H1 pin 4 GND or P1 physical 6 | Common signal reference |
| 2 or 4 (5 V), only after confirming current capacity | P1 physical 2 or 4 (5 V) | Optional single power source |

Use one connector per signal. [HAT schematic](https://files.waveshare.com/upload/0/0d/SIM7080X-Cat-M-NB-IoT-HAT-Schematic.pdf) P1 labels are from the Raspberry Pi side. H1 labels are from the modem side. Set the HAT translator to **3.3 V**. Never feed 5 V into H1 VBAT, VCC_UP or a GPIO. HAT USB and P1 share power. Use only one supply. For initial verification use HAT USB power with the controller 5 V lead disconnected, common ground, LTE antenna and manual PWRKEY. Do not assume the controller regulator can supply transmit peaks. No PWR control GPIO assigned. A cold start that requires the button still needs a verified unattended start mechanism. Keep the modem away from mains and relay wiring.

With data requested, the firmware waits for an identified SIM7080, ready SIM, home or roaming registration and the configured IPv4 application profile 0 (default simbase). It requests activation only if that context reports inactive, then queries again. A local APN edit also permits a profile 0 write after verifying the context is down. It never changes the carrier or SIM configuration. No PIN entry, IP traffic probes, MQTT or remote controls. Data activation can incur carrier charges. It does not resolve registration denial or switch a modem from NB-IoT to LTE-M. If settings were lost after power removal, check provisioning separately. E08-E13 are modem events only. A data-active line does not prove internet or cloud reachability.

## Standalone recommendation

The 4.3B panel's GPIO43/44 are already RS485 to the controller. The documented connectors do not establish a spare TTL UART. Panel Wi-Fi uses the display processor. For cellular the owner wants no adapter or additional gateway. The HAT does not speak ESP-NOW and the sensor mux cannot convert I2C to UART. The [8DI-8RO header diagram](https://www.waveshare.com/w/upload/c/cd/900px-ESP32-S3-ETH-8DI-8RO-details-2.jpg) identifies header 13 GPIO43 TX and 15 GPIO44 RX on the relay board. These pins are assigned in the opt-in build only. Its RS485 is on 17/18. Verify physical access, 3.3 V UART levels, boot traffic, HAT 5 V supply capacity and unattended PWRKEY startup/recovery before wiring or assigning pins. Keep modem waits out of the control loop and route authenticated commands through remote-only checks. Avoid requiring Heltec, a laptop or an internet connection for normal local operation. Do not silently expand the bridge MAC allowlist. If combining station Wi-Fi and ESP-NOW on one gateway, account for channel conflicts. Verify unattended cold boot, certificate time, data limits, reconnection with backoff and carrier selection before leaving it unattended. The current manual AT&T selection is a bench setting.

## Private pilot proposal

Use [AWS IoT Core](https://docs.aws.amazon.com/iot/latest/developerguide/protocols.html) MQTT on 8883 with a revocable X.509 identity per gateway. Scope client ID, publish and subscribe permissions to each unit. Use Cognito user sign-in, API Gateway and Lambda with server-side owner checks and a DynamoDB latest-state record. Serve the existing web UI over HTTPS and add Android sign-in. Replace bridge long polling with a compatible adapter or bounded active-view reads. Never return an accepted command until a matching controller reply arrives. No public access to the PC bridge. Start read-only with synthetic data, test cross-account denial and revoked credentials, then admit telemetry. Provisioning requires an owner-controlled account and explicit billing approval. Set MFA, spending alerts and log retention first. No provider resources created.

## Paths

- Keep the Heltec ESP-NOW bridge and private PC service working independently.
- Use the panel's 2.4 GHz Wi-Fi for sites with internet. This leaves the controller on its existing ESP-NOW channel. Panel-only joins approved 2026-12-26. Keep RS485 polling and local Stop responsive during network outages.
- For sites without Wi-Fi, evaluate the SIM7080 HAT directly on the controller UART. No additional gateway or adapter board. Do not share or repurpose the panel RS485 UART.
- Both internet options would make outbound MQTT connections over TLS to a broker. A service would expose the existing status and command JSON over authenticated HTTPS for Android and the browser. Never put the current unauthenticated PC server on the public internet. Require user-to-unit authorization, individual device credentials, certificate verification and topic restrictions. No broker or provider selected.

## Control boundary

The current PANEL_START calls panelStart in src/panel_server.cpp. src/panel_direct.cpp uses the LOCAL default from include/statemachine.h. Never forward internet commands to that path. Before remote writes, agree on a distinct controller input that always applies REMOTE semantics and the same checks as src/radio_link.cpp. An old controller must ignore unsupported requests.

Only allow purge, manual, auto, stop, heaton and heatoff. Never start Recharge remotely. Never arm Auto Recharge on remote dryers even if enabled locally. Block wet-bed starts. No panel settings, admin or relay commands. Keep cycle Stop and Engine Heat Off separate. Preserve hot Recharge cool-down. Review the existing Purge side effect on dryer settings.

Bind a short-lived command ID to the current device session. Reject expired, replayed and duplicate starts. No retained commands or offline command queue. Never replay after reconnect or route change. Require an individual controller acknowledgement. A service receipt is insufficient. On timeout show unknown and refresh. Preserve stop availability.

## Data budget

Proposed starting point for a 30-day month

| Activity | Payload estimate |
| --- | --- |
| Idle and unattended heartbeat every 15 minutes at 80 bytes | 2,880 messages, 230,400 bytes |
| Live view every 10 seconds for 10 minutes per day at 80 bytes | 1,800 messages, 144,000 bytes extra |

These estimates exclude events, downlink, headers, keepalives, reconnects, TLS, retries and carrier rounding. Measure actual billable traffic before promising a monthly cost. Send transitions, faults and replies immediately. Send a fresh snapshot on opening the app, share a short live interval between viewers, and expire it automatically. Keep an online subscription for interactive control. Measure carrier idle timeout before tuning keepalives. Do not assume a sleeping modem can receive commands immediately.

Serve repeated web and Android reads from the service cache. Report observation time, transport and data age. Never treat a cached heartbeat as fresh control state. The current bridge's 25-second loss threshold cannot simply be used for sparse cellular telemetry. Require fresh confirmation before starts. Keep high resolution CSV on SD and bulk transfers off cellular by default.

## Bring-up sequence

1. Identify the SIMCom AT port from Windows device information. Query model, firmware, SIM readiness, network registration, operator, signal, radio mode and APN without writing settings. Do not store SIM identifiers or credentials.
2. Verify carrier LTE-M or NB-IoT coverage and plan, APN, roaming terms and billing increments. Prefer LTE-M for the first interactive trial if available.
3. With approval, validate data activation, time and TLS trust, then run a metered outbound telemetry-only trial. Compare usage against carrier records. Check disconnect and stale display behavior before enabling control.
4. Review the remote protocol with the owner. Verify interlocks with host fakes before any separately authorized equipment checks.

References: [Waveshare HAT](https://www.waveshare.com/wiki/SIM7080G_Cat-M/NB-IoT_HAT), [SIMCom AT and MQTT notes](https://www.simcom.com/product/SIM7080G.html), [4.3B panel](https://docs.waveshare.com/ESP32-S3-Touch-LCD-4.3B).
