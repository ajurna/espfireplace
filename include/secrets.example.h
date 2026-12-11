#pragma once

// Copy this file to include/secrets.h (which git ignores) and fill it in.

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
