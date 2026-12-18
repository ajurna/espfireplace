#pragma once

class Fire;

namespace net {

// Starts Wi-Fi, OTA updates and the Home Assistant MQTT link in their own
// task on core 0, so waiting on the network never stalls the fire.
// Home Assistant controls the fire through fire.setIntensity().
// Why the board last restarted, e.g. "power on" or "watchdog".
const char * restartReason();

void begin(Fire & fire);

}  // namespace net
