#ifndef ESPNOW_RX_H
#define ESPNOW_RX_H

#include "sensor_packet.h"

/* ESP-NOW receiver shared by both boards (split out of src/sensors.cpp, 2026-12-10): starts the radio
   on AEROSENTRY_ESPNOW_CHANNEL and takes the radio bridge's beacons and link packets
   (src/radio_link.cpp). The 4.3 also takes the sensor node's packets; the 8DI-8RO does not (its
   sensors are on I2C, and the old node may still be on the air). */
bool espnowBegin(bool takeSensorPackets);

/* Call every loop: prints a waiting bridge beacon line. */
void espnowService();

/* The newest sensor-node packet since the last call. False when none came (always on the 8DI-8RO). */
bool espnowTakeSensorPacket(SensorPacket &out);

#endif  // ESPNOW_RX_H
