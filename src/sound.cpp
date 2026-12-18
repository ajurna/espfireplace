#include "sound.h"

#include <Arduino.h>
#include <Preferences.h>

#include "driver/i2s.h"
#include "esp_task_wdt.h"

#include "crackle.h"

namespace sound {

namespace {

// I2S0 can feed the DAC on GPIO 25 by DMA. FabGL's VGA output uses I2S1.
constexpr i2s_port_t kPort   = I2S_NUM_0;
constexpr int        kFrames = 128;  // samples per DMA buffer

Crackle g_crackle;
int     g_volume = 80;

void soundTask(void *)
{
  static uint16_t buffer[kFrames * 2];
  esp_task_wdt_add(nullptr);
  for (;;) {
    esp_task_wdt_reset();
    // The DAC takes the top byte of each 16 bit sample. Left and right are the
    // same; only the one for GPIO 25 is switched on.
    for (int i = 0; i < kFrames; ++i)
      buffer[i * 2] = buffer[i * 2 + 1] = (uint16_t) g_crackle.next() << 8;
    size_t written;
    i2s_write(kPort, buffer, sizeof buffer, &written, portMAX_DELAY);
  }
}

}  // namespace

bool begin()
{
  Preferences prefs;
  if (prefs.begin("fireplace")) {
    g_volume = prefs.getInt("volume", g_volume);
    prefs.end();
  }
  g_crackle.setVolume(g_volume / 100.0f);

  i2s_config_t config = {};
  config.mode                 = (i2s_mode_t) (I2S_MODE_MASTER | I2S_MODE_TX | I2S_MODE_DAC_BUILT_IN);
  config.sample_rate          = Crackle::kSampleRate;
  config.bits_per_sample      = I2S_BITS_PER_SAMPLE_16BIT;
  config.channel_format       = I2S_CHANNEL_FMT_RIGHT_LEFT;
  config.communication_format = I2S_COMM_FORMAT_STAND_MSB;
  config.intr_alloc_flags     = ESP_INTR_FLAG_LEVEL1;
  config.dma_buf_count        = 4;
  config.dma_buf_len          = kFrames;
  config.use_apll             = false;  // VGA has the APLL
  config.tx_desc_auto_clear   = true;   // silence, not a stuck buffer, if we're late

  if (i2s_driver_install(kPort, &config, 0, nullptr) != ESP_OK)
    return false;
  // "Right" is GPIO 25. The other channel's pin, 26, belongs to the mouse port.
  if (i2s_set_dac_mode(I2S_DAC_CHANNEL_RIGHT_EN) != ESP_OK)
    return false;

  // Away from the VGA interrupt, and ahead of drawing, which can wait.
  return xTaskCreatePinnedToCore(soundTask, "sound", 2560, nullptr, 3, nullptr, 0) == pdPASS;
}

void setFire(uint8_t size)
{
  g_crackle.setFire(size / 255.0f);
}

void setVolume(int percent)
{
  percent = constrain(percent, 0, 100);
  if (percent == g_volume)
    return;
  g_volume = percent;
  g_crackle.setVolume(percent / 100.0f);

  Preferences prefs;
  if (prefs.begin("fireplace")) {
    prefs.putInt("volume", percent);
    prefs.end();
  }
}

int volume()
{
  return g_volume;
}

}  // namespace sound
