// Copy this file to include/config.h (which git ignores) and fill it in.

#pragma once

// How the monitor is mounted, as you face it:
//   PortraitClockwise   turned 90 degrees clockwise
//   PortraitCounterCW   turned 90 degrees counter-clockwise
//   Landscape           the normal way up
// If the flames burn downwards, swap the two portrait ones.
#define ORIENTATION    Orientation::PortraitClockwise

#define WIFI_SSID      "your-wifi-name"
#define WIFI_PASSWORD  "your-wifi-password"

// Your MQTT broker, e.g. the Mosquitto add-on in Home Assistant. Use an IP
// address: .local names don't resolve here.
#define MQTT_HOST      "192.168.1.10"
#define MQTT_PORT      1883
#define MQTT_USER      "mqtt-user"
#define MQTT_PASSWORD  "mqtt-password"

// Needed to flash new firmware over Wi-Fi. Set the same value in the
// ESPFIREPLACE_OTA_PASSWORD environment variable before running the ota env.
#define OTA_PASSWORD   "choose-an-ota-password"
