#include "fire.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"

#include "fabgl.h"

namespace {

// Black -> deep red -> orange -> yellow -> near white.
const fabgl::RGB888 kPalette[Fire::kLevels] = {
  {  0,   0,   0}, { 32,   4,   0}, { 64,   8,   0}, { 96,  12,   0},
  {128,  16,   0}, {160,  24,   0}, {192,  32,   0}, {224,  48,   0},
  {255,  64,   0}, {255,  96,   0}, {255, 128,   0}, {255, 160,   0},
  {255, 192,  32}, {255, 224,  64}, {255, 240, 128}, {255, 255, 200},
};

}  // namespace

bool Fire::begin(fabgl::VGA16Controller & display)
{
  m_display = &display;
  m_width   = display.getViewPortWidth();
  m_height  = display.getViewPortHeight();

  // The heat map is plain CPU data, so it can live in PSRAM and leave internal
  // RAM for the framebuffer (which VGA DMA needs) and later Wi-Fi.
  heap_caps_free(m_heat);
  size_t size = (size_t) m_width * m_height;
  m_heat = (uint8_t *) heap_caps_calloc(size, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!m_heat)
    m_heat = (uint8_t *) heap_caps_calloc(size, 1, MALLOC_CAP_8BIT);
  if (!m_heat)
    return false;

  // Pick the average cooling per row so flames reach ~kFlameReach of the
  // screen at any resolution. Stored in 1/256ths (see step()).
  float coolPerRow = (kMaxHeat - 16) / (kFlameReach * m_height);
  m_coolQ8 = (uint16_t) (coolPerRow * 256.0f + 0.5f);

  for (int i = 0; i < kLevels; ++i)
    display.setPaletteItem(i, kPalette[i]);

  return true;
}

void Fire::setIntensity(float intensity)
{
  if (intensity < 0) intensity = 0;
  if (intensity > 1) intensity = 1;
  m_source = (uint8_t) (intensity * kMaxHeat + 0.5f);
}

// xorshift32: cheap enough to call once per pixel per frame.
uint32_t Fire::rand()
{
  m_rng ^= m_rng << 13;
  m_rng ^= m_rng >> 17;
  m_rng ^= m_rng << 5;
  return m_rng;
}

void Fire::step()
{
  if (!m_heat)
    return;

  // Feed the base of the fire, with a little flicker.
  uint8_t * bottom = m_heat + (m_height - 1) * m_width;
  for (int x = 0; x < m_width; ++x) {
    int h = m_source - (int) (rand() & 31);
    bottom[x] = h < 0 ? 0 : h;
  }

  // Each cell pulls heat from the cell below it, cools a little, and drifts
  // sideways at random. Rows are processed top-down so each reads last frame's
  // value from the row below.
  for (int y = 0; y < m_height - 1; ++y) {
    uint8_t *       dst = m_heat + y * m_width;
    const uint8_t * src = dst + m_width;
    for (int x = 0; x < m_width; ++x) {
      uint32_t r    = rand();
      // floor(cool + U[0,1)) averages exactly m_coolQ8 / 256 per row.
      int      cool = (m_coolQ8 + (r & 0xff)) >> 8;
      int      sx   = x + (int) ((r >> 8) % 3) - 1;
      if (sx < 0)         sx = 0;
      if (sx >= m_width)  sx = m_width - 1;
      int h = src[sx] - cool;
      dst[x] = h < 0 ? 0 : h;
    }
    drawRow(y);
  }
  drawRow(m_height - 1);
}

// VGA16 packs two pixels per byte, even x in the high nibble.
void Fire::drawRow(int y)
{
  uint8_t *       row  = m_display->getScanline(y);
  const uint8_t * heat = m_heat + y * m_width;
  for (int x = 0; x < m_width; x += 2)
    row[x >> 1] = (heat[x] & 0xf0) | (heat[x + 1] >> 4);
}
