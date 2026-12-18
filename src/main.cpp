// espfireplace - a virtual fireplace on VGA, for the Olimex ESP32-SBC-FabGL.

#include <Arduino.h>

#include "esp_task_wdt.h"

#include "fabgl.h"
#include "fire.h"
#include "load_config.h"
#include "monitor_power.h"
#include "net.h"
#include "sound.h"

namespace {

fabgl::VGA16Controller display;
Fire                   fire;

// 16:9 for widescreen monitors: 640x360 sent with standard CEA 1280x720@60
// timing (half the 74.25 MHz pixel clock, each line doubled), so the monitor
// sees ordinary 720p and scales it to fill the panel. Vertical values are in
// doubled lines: 360*2 = 720 visible, 375*2 = 750 total.
// Every horizontal value must be a multiple of 4: FabGL streams lines by DMA in
// 32-bit words, and an odd length stops the output completely (no sync at all).
// So the line is 824 pixels, not 720p's exact 825, with the clock trimmed from
// 37.125 to 37.08 MHz to keep the 45 kHz line rate.
// The framebuffer needs ~115 KB of internal DMA RAM (VGA DMA can't read PSRAM).
#define MODE_640x360_60Hz "\"640x360@60Hz\" 37.08 640 696 716 824 360 362 365 375 +HSync +VSync DoubleScan"

// If the monitor won't lock on to the mode above, fall back to VGA_640x480_60Hz.
#define DISPLAY_MODE MODE_640x360_60Hz

constexpr uint32_t kWatchdogS = 60;  // long enough for a slow MQTT connect
constexpr uint32_t kFrameMs = 33;  // ~30 fps cap; a slower step looks more like real flames

// A VGA monitor finds the edges of the picture by looking for where it stops
// being black, usually when the signal comes back. A fire growing from black
// doesn't show it any edges and it can end up misaligned, so draw a border for
// as long as a monitor may take to wake up and settle.
constexpr uint32_t kEdgesMs = 10000;

uint32_t edgesStart  = 0;
uint32_t frames      = 0;
uint32_t statsStart  = 0;

void showEdges()
{
  fire.showEdges(true);
  edgesStart = millis();
}

}  // namespace

void setup()
{
  Serial.begin(115200);
  Serial.printf("espfireplace: started, last restart: %s\n", net::restartReason());

  // Restart if the drawing, network or sound task stops for this long, rather
  // than sit there frozen. Each task signs itself up.
  esp_task_wdt_init(kWatchdogS, true);
  esp_task_wdt_add(nullptr);

  // The ESP32-SBC-FabGL is wired to FabGL's default VGA pins, so begin() with
  // no arguments is right for this board.
  display.begin();
  display.setResolution(DISPLAY_MODE);

  if (!fire.begin(display, ORIENTATION)) {
    Serial.println("espfireplace: out of memory for fire buffer");
    for (;;) delay(1000);
  }

  Serial.printf("espfireplace: %dx%d, free internal %u, free PSRAM %u\n",
                display.getViewPortWidth(), display.getViewPortHeight(),
                heap_caps_get_free_size(MALLOC_CAP_INTERNAL), ESP.getFreePsram());

  if (!sound::begin())
    Serial.println("espfireplace: no sound");

  net::begin(fire);  // also restores whether the fire is on
  if (fire.wantsHeat())
    showEdges();
  statsStart = millis();
}

void loop()
{
  esp_task_wdt_reset();

  // Once the fire has burnt out, let the monitor sleep; wake it as soon as
  // the fire is turned back on, so it grows from black while the monitor
  // comes up.
  if (monitor_power::isStandby()) {
    if (!fire.wantsHeat()) {
      delay(50);
      return;
    }
    Serial.println("espfireplace: waking monitor");
    showEdges();
    monitor_power::wake();
    frames     = 0;
    statsStart = millis();
  } else if (fire.isOut()) {
    Serial.println("espfireplace: fire out, monitor to standby");
    monitor_power::standby();
    sound::setFire(0);
    return;
  }

  uint32_t start = millis();
  if (fire.showingEdges() && start - edgesStart >= kEdgesMs)
    fire.showEdges(false);
  fire.step();
  sound::setFire(fire.size());
  uint32_t spent = millis() - start;
  if (spent < kFrameMs)
    delay(kFrameMs - spent);

  ++frames;
  uint32_t now = millis();
  if (now - statsStart >= 5000) {
    Serial.printf("fps %.1f (step %u ms)\n", frames * 1000.0f / (now - statsStart), spent);
    frames     = 0;
    statsStart = now;
  }
}
