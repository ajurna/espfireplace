// espfireplace - a virtual fireplace on VGA, for the Olimex ESP32-SBC-FabGL.

#include <Arduino.h>

#include "fabgl.h"
#include "fire.h"

namespace {

fabgl::VGA16Controller display;
Fire                   fire;

// 640x480 in 16 colours needs ~150 KB of internal DMA RAM for the framebuffer
// (VGA DMA can't read PSRAM). Drop to VGA_320x200_75Hz if Wi-Fi etc. need room.
#define DISPLAY_MODE VGA_640x480_60Hz

constexpr uint32_t kFrameMs = 33;  // ~30 fps cap; a slower step looks more like real flames

uint32_t frames      = 0;
uint32_t statsStart  = 0;

}  // namespace

void setup()
{
  Serial.begin(115200);

  // The ESP32-SBC-FabGL is wired to FabGL's default VGA pins, so begin() with
  // no arguments is right for this board.
  display.begin();
  display.setResolution(DISPLAY_MODE);

  if (!fire.begin(display)) {
    Serial.println("espfireplace: out of memory for fire buffer");
    for (;;) delay(1000);
  }

  Serial.printf("espfireplace: %dx%d, free internal %u, free PSRAM %u\n",
                display.getViewPortWidth(), display.getViewPortHeight(),
                heap_caps_get_free_size(MALLOC_CAP_INTERNAL), ESP.getFreePsram());
  statsStart = millis();
}

void loop()
{
  uint32_t start = millis();
  fire.step();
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
