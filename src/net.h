#pragma once

class Fire;

namespace net {

// Starts Wi-Fi, OTA updates and the Home Assistant MQTT link in their own
// task on core 0, so slow network calls never stall the fire on core 1.
// Home Assistant controls the fire through fire.setIntensity().
void begin(Fire & fire);

}  // namespace net
