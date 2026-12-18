#include "net.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <ArduinoOTA.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <WiFi.h>

#include "esp_system.h"
#include "esp_task_wdt.h"

#include "fire.h"
#include "sound.h"

#include "load_config.h"

namespace net {

namespace {

constexpr const char * kHostname       = "espfireplace";
constexpr const char * kDeviceName     = "Fireplace";
constexpr const char * kHaStatusTopic  = "homeassistant/status";
constexpr uint32_t     kRetryMs        = 5000;
constexpr uint32_t     kSaveDelayMs    = 2000;
constexpr uint32_t     kDiagMs         = 60 * 1000;
// Wi-Fi reconnects by itself, but not always. After this long without it, start
// over; after the longer one, restart the board. The same if MQTT won't connect
// even though Wi-Fi is up.
constexpr uint32_t     kWifiKickMs     = 2 * 60 * 1000;
constexpr uint32_t     kRestartMs      = 30 * 60 * 1000;

Fire *       g_fire = nullptr;
WiFiClient   g_wifiClient;
PubSubClient g_mqtt(g_wifiClient);

// Topics are built from the MAC so a second fireplace wouldn't collide.
String g_deviceId;
String g_cmdTopic;
String g_stateTopic;
String g_availTopic;
String g_discoveryTopic;
String g_volumeCmdTopic;
String g_volumeStateTopic;
String g_volumeDiscoveryTopic;
String g_diagTopic;

// What Home Assistant last asked for. Remembered across restarts, so a power
// cut doesn't light a fire that was off.
bool    g_on         = true;
uint8_t g_brightness = 255;

// Saved once changes have settled, to spare the flash.
bool     g_unsaved   = false;
uint32_t g_changedAt = 0;

void loadState()
{
  Preferences prefs;
  if (!prefs.begin("fireplace"))
    return;
  g_on         = prefs.getBool("on", g_on);
  g_brightness = prefs.getUChar("brightness", g_brightness);
  prefs.end();
  Serial.printf("net: starting %s, brightness %u\n", g_on ? "on" : "off", g_brightness);
}

void saveStateIfSettled()
{
  if (!g_unsaved || millis() - g_changedAt < kSaveDelayMs)
    return;
  g_unsaved = false;
  Preferences prefs;
  if (!prefs.begin("fireplace"))
    return;
  // Only write what's different.
  if (!prefs.isKey("on") || prefs.getBool("on") != g_on)
    prefs.putBool("on", g_on);
  if (!prefs.isKey("brightness") || prefs.getUChar("brightness") != g_brightness)
    prefs.putUChar("brightness", g_brightness);
  prefs.end();
}

void applyState()
{
  g_fire->setIntensity(g_on ? g_brightness / 255.0f : 0.0f);
}

void publishState()
{
  JsonDocument doc;
  doc["state"]      = g_on ? "ON" : "OFF";
  doc["brightness"] = g_brightness;
  doc["color_mode"] = "brightness";
  char buf[96];
  size_t n = serializeJson(doc, buf, sizeof buf);
  g_mqtt.publish(g_stateTopic.c_str(), (const uint8_t *) buf, n, true);
}

void publishVolume()
{
  g_mqtt.publish(g_volumeStateTopic.c_str(), String(sound::volume()).c_str(), true);
}

// For the diagnostic sensors in Home Assistant: how the board is doing, so a
// crash or a slow leak leaves a trace.
void publishDiag()
{
  JsonDocument doc;
  doc["uptime"]       = (uint32_t) (esp_timer_get_time() / 1000000);
  doc["free_memory"]  = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  doc["lowest_free"]  = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
  doc["largest_free"] = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  doc["wifi_signal"]  = WiFi.RSSI();
  doc["restart"]      = restartReason();
  char buf[192];
  size_t n = serializeJson(doc, buf, sizeof buf);
  g_mqtt.publish(g_diagTopic.c_str(), (const uint8_t *) buf, n, true);
}

void addDevice(JsonDocument & doc)
{
  JsonObject dev = doc["device"].to<JsonObject>();
  dev["identifiers"].add(g_deviceId);
  dev["name"]  = kDeviceName;
  dev["model"] = "ESP32-SBC-FabGL";
}

void publishConfig(const String & topic, const JsonDocument & doc)
{
  String payload;
  serializeJson(doc, payload);
  if (!g_mqtt.publish(topic.c_str(), payload.c_str(), true))
    Serial.printf("net: couldn't publish %s\n", topic.c_str());
}

// Home Assistant MQTT discovery: the fire shows up as a dimmable light, where
// brightness is the size of the fire and off lets it burn down.
// The crackling gets a volume slider, where 0 is mute.
void publishDiscovery()
{
  JsonDocument doc;
  doc["name"]                  = nullptr;  // entity takes the device's name
  doc["unique_id"]             = g_deviceId + "_fire";
  doc["schema"]                = "json";
  doc["command_topic"]         = g_cmdTopic;
  doc["state_topic"]           = g_stateTopic;
  doc["availability_topic"]    = g_availTopic;
  doc["supported_color_modes"].add("brightness");
  doc["brightness_scale"]      = 255;
  doc["icon"]                  = "mdi:fireplace";

  addDevice(doc);
  publishConfig(g_discoveryTopic, doc);

  JsonDocument vol;
  vol["name"]                = "Crackle volume";
  vol["unique_id"]           = g_deviceId + "_volume";
  vol["command_topic"]       = g_volumeCmdTopic;
  vol["state_topic"]         = g_volumeStateTopic;
  vol["availability_topic"]  = g_availTopic;
  vol["min"]                 = 0;
  vol["max"]                 = 100;
  vol["step"]                = 5;
  vol["mode"]                = "slider";
  vol["unit_of_measurement"] = "%";
  vol["icon"]                = "mdi:volume-high";
  addDevice(vol);
  publishConfig(g_volumeDiscoveryTopic, vol);

  struct Sensor { const char * key, * name, * unit, * deviceClass, * icon; };
  static const Sensor kSensors[] = {
    {"uptime",       "Uptime",              "s",   "duration",        nullptr},
    {"free_memory",  "Free memory",         "B",   "data_size",       "mdi:memory"},
    {"lowest_free",  "Lowest free memory",  "B",   "data_size",       "mdi:memory"},
    {"largest_free", "Largest free block",  "B",   "data_size",       "mdi:memory"},
    {"wifi_signal",  "Wi-Fi signal",        "dBm", "signal_strength", nullptr},
    {"restart",      "Last restart reason", nullptr, nullptr,         "mdi:restart-alert"},
  };
  for (const Sensor & s : kSensors) {
    JsonDocument d;
    d["name"]               = s.name;
    d["unique_id"]          = g_deviceId + "_" + s.key;
    d["state_topic"]        = g_diagTopic;
    d["value_template"]     = String("{{ value_json.") + s.key + " }}";
    d["availability_topic"] = g_availTopic;
    d["entity_category"]    = "diagnostic";
    if (s.unit) {
      d["unit_of_measurement"] = s.unit;
      d["state_class"]         = "measurement";
    }
    if (s.deviceClass)
      d["device_class"] = s.deviceClass;
    if (s.icon)
      d["icon"] = s.icon;
    addDevice(d);
    publishConfig("homeassistant/sensor/" + g_deviceId + "_" + s.key + "/config", d);
  }
}

void onMessage(char * topic, uint8_t * payload, unsigned int length)
{
  // Home Assistant restarted: re-announce so the entity comes back.
  if (strcmp(topic, kHaStatusTopic) == 0) {
    if (length == 6 && memcmp(payload, "online", 6) == 0) {
      publishDiscovery();
      publishState();
      publishVolume();
      publishDiag();
    }
    return;
  }

  if (g_volumeCmdTopic == topic) {
    char text[8] = {};
    memcpy(text, payload, length < sizeof text - 1 ? length : sizeof text - 1);
    if (text[0] >= '0' && text[0] <= '9')
      sound::setVolume(atoi(text));
    publishVolume();
    return;
  }

  JsonDocument doc;
  if (deserializeJson(doc, payload, length))
    return;

  if (doc["state"].is<const char *>())
    g_on = strcmp(doc["state"], "ON") == 0;
  if (doc["brightness"].is<int>()) {
    int b = doc["brightness"];
    g_brightness = b < 1 ? 1 : b > 255 ? 255 : b;
  }

  g_unsaved   = true;
  g_changedAt = millis();
  applyState();
  publishState();
}

bool connectMqtt()
{
  bool ok = g_mqtt.connect(g_deviceId.c_str(), MQTT_USER, MQTT_PASSWORD,
                           g_availTopic.c_str(), 0, true, "offline");
  if (!ok) {
    Serial.printf("net: MQTT connect failed (state %d)\n", g_mqtt.state());
    return false;
  }

  Serial.println("net: MQTT connected");
  g_mqtt.publish(g_availTopic.c_str(), "online", true);
  g_mqtt.subscribe(g_cmdTopic.c_str());
  g_mqtt.subscribe(g_volumeCmdTopic.c_str());
  g_mqtt.subscribe(kHaStatusTopic);
  publishDiscovery();
  publishState();
  publishVolume();
  publishDiag();
  return true;
}

void setupOta()
{
  ArduinoOTA.setHostname(kHostname);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([] { Serial.println("net: OTA update starting"); });
  ArduinoOTA.onEnd([] { Serial.println("net: OTA update done, rebooting"); });
  ArduinoOTA.onError([](ota_error_t e) { Serial.printf("net: OTA error %u\n", e); });
  ArduinoOTA.begin();
}

void netTask(void *)
{
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(kHostname);
  WiFi.setAutoReconnect(true);

  uint8_t mac[6];
  WiFi.macAddress(mac);
  char id[32];
  snprintf(id, sizeof id, "espfireplace_%02x%02x%02x", mac[3], mac[4], mac[5]);
  g_deviceId       = id;
  g_cmdTopic       = g_deviceId + "/set";
  g_stateTopic     = g_deviceId + "/state";
  g_availTopic     = g_deviceId + "/availability";
  g_discoveryTopic = "homeassistant/light/" + g_deviceId + "/config";
  g_volumeCmdTopic       = g_deviceId + "/volume/set";
  g_volumeStateTopic     = g_deviceId + "/volume/state";
  g_volumeDiscoveryTopic = "homeassistant/number/" + g_deviceId + "/config";
  g_diagTopic            = g_deviceId + "/diagnostics";

  g_mqtt.setServer(MQTT_HOST, MQTT_PORT);
  g_mqtt.setCallback(onMessage);
  g_mqtt.setBufferSize(1024);  // discovery payload is bigger than the 256 B default

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("net: connecting to %s as %s\n", WIFI_SSID, g_deviceId.c_str());

  bool     wasConnected = false;
  bool     otaStarted   = false;
  uint32_t lastMqttTry  = 0;
  uint32_t lastDiag     = 0;
  uint32_t lastOnline   = millis();  // last time MQTT was connected, or start
  uint32_t lastWifi     = millis();  // last time Wi-Fi was up, or kicked

  esp_task_wdt_add(nullptr);

  for (;;) {
    esp_task_wdt_reset();
    uint32_t now = millis();

    bool connected = WiFi.status() == WL_CONNECTED;
    if (connected != wasConnected) {
      if (connected)
        Serial.printf("net: Wi-Fi up, IP %s\n", WiFi.localIP().toString().c_str());
      else
        Serial.println("net: Wi-Fi lost, reconnecting");
      wasConnected = connected;
    }

    if (connected)
      lastWifi = now;
    else if (now - lastWifi >= kWifiKickMs) {
      Serial.println("net: Wi-Fi still down, starting over");
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
      lastWifi = now;
    }

    if (g_mqtt.connected())
      lastOnline = now;
    else if (now - lastOnline >= kRestartMs) {
      Serial.println("net: offline for too long, restarting");
      Serial.flush();
      ESP.restart();
    }

    if (connected) {
      if (!otaStarted) {
        setupOta();
        otaStarted = true;
      }
      ArduinoOTA.handle();

      if (!g_mqtt.connected() && (lastMqttTry == 0 || millis() - lastMqttTry >= kRetryMs)) {
        lastMqttTry = millis();
        connectMqtt();
      }
      g_mqtt.loop();

      if (g_mqtt.connected() && now - lastDiag >= kDiagMs) {
        lastDiag = now;
        publishDiag();
      }
    }

    saveStateIfSettled();

    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

}  // namespace

const char * restartReason()
{
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:   return "power on";
    case ESP_RST_SW:        return "restarted by the firmware";
    case ESP_RST_PANIC:     return "crash";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:       return "watchdog (something hung)";
    case ESP_RST_BROWNOUT:  return "brownout (power dipped)";
    case ESP_RST_EXT:       return "reset pin";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    default:                return "unknown";
  }
}

void begin(Fire & fire)
{
  g_fire = &fire;
  loadState();
  applyState();
  // Core 0 is where the Wi-Fi stack runs. The fire borrows that core too (see
  // parallel.h), but VGA stays on core 1.
  xTaskCreatePinnedToCore(netTask, "net", 8192, nullptr, 1, nullptr, 0);
}

}  // namespace net
