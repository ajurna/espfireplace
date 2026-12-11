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

// The heat maps are plain CPU data, so they can live in PSRAM and leave
// internal RAM for the framebuffer (which VGA DMA needs) and later Wi-Fi.
uint8_t * allocHeat(size_t size)
{
  uint8_t * p = (uint8_t *) heap_caps_calloc(size, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p)
    p = (uint8_t *) heap_caps_calloc(size, 1, MALLOC_CAP_8BIT);
  return p;
}

}  // namespace

bool Fire::begin(fabgl::VGA16Controller & display, Orientation orientation)
{
  m_display     = &display;
  m_orientation = orientation;
  m_width       = display.getViewPortWidth();
  m_height      = display.getViewPortHeight();

  heap_caps_free(m_heat);
  heap_caps_free(m_prev);
  size_t size = (size_t) m_width * m_height;
  m_heat = allocHeat(size);
  m_prev = allocHeat(size);
  if (!m_heat || !m_prev)
    return false;

  // Pick the average cooling per cell so flames reach ~kFlameReach of the
  // screen's height as the viewer sees it. Stored in 1/256ths (see coolDown()).
  int   flameAxis  = orientation == Orientation::Landscape ? m_height : m_width;
  float coolPerRow = (kMaxHeat - 16) / (kFlameReach * flameAxis);
  m_coolQ8 = (uint16_t) (coolPerRow * 256.0f + 0.5f);

  for (int i = 0; i < kLevels; ++i)
    display.setPaletteItem(i, kPalette[i]);

  return true;
}

void Fire::setIntensity(float intensity)
{
  if (intensity < 0) intensity = 0;
  if (intensity > 1) intensity = 1;
  m_target = (uint8_t) (intensity * kMaxHeat + 0.5f);
}

// xorshift32: cheap enough to call once per pixel per frame.
uint32_t Fire::rand()
{
  m_rng ^= m_rng << 13;
  m_rng ^= m_rng >> 17;
  m_rng ^= m_rng << 5;
  return m_rng;
}

// floor(cool + U[0,1)) averages exactly m_coolQ8 / 256 per cell. Uses the low
// 8 bits of r; callers take the drift from the bits above.
inline uint8_t Fire::coolDown(int heat, uint32_t r) const
{
  int h = heat - (int) ((m_coolQ8 + (r & 0xff)) >> 8);
  return h < 0 ? 0 : h;
}

// Heat fed in at the base of the fire, with a little flicker.
inline uint8_t Fire::baseHeat()
{
  int h = m_source - (int) (rand() & 31);
  return h < 0 ? 0 : h;
}

void Fire::step()
{
  if (!m_heat || !m_prev)
    return;

  // Ease towards the target: ~3 s from out to full blaze at 30 fps.
  constexpr int kRamp = 3;
  int target = m_target;
  if (m_source < target)
    m_source = m_source + kRamp < target ? m_source + kRamp : target;
  else if (m_source > target)
    m_source = m_source - kRamp > target ? m_source - kRamp : target;

  uint8_t * t = m_prev;
  m_prev = m_heat;
  m_heat = t;

  if (m_orientation == Orientation::Landscape)
    stepRising();
  else
    stepSideways();
}

// Landscape: the base is the bottom scanline and heat moves up one row per
// step, drifting left or right at random.
void Fire::stepRising()
{
  uint8_t any = 0;
  for (int y = 0; y < m_height - 1; ++y) {
    uint8_t *       dst = m_heat + y * m_width;
    const uint8_t * src = m_prev + (y + 1) * m_width;
    for (int x = 0; x < m_width; ++x) {
      uint32_t r  = rand();
      int      sx = x + (int) ((r >> 8) % 3) - 1;
      if (sx < 0)        sx = 0;
      if (sx >= m_width) sx = m_width - 1;
      dst[x] = coolDown(src[sx], r);
      any   |= dst[x];
    }
    drawRow(y);
  }

  uint8_t * bottom = m_heat + (m_height - 1) * m_width;
  for (int x = 0; x < m_width; ++x) {
    bottom[x] = baseHeat();
    any      |= bottom[x];
  }
  drawRow(m_height - 1);
  m_anyHeat = any != 0;
}

// Portrait: the base is the first or last column, and heat moves one pixel
// along the scanline per step, drifting to the scanline above or below at
// random. Every read is from one of three neighbouring rows of the previous
// frame, so memory access stays sequential.
void Fire::stepSideways()
{
  // Clockwise: the viewer's top is x = 0, so the base is the last column and
  // heat flows towards lower x. Counter-clockwise is the mirror image.
  const bool cw    = m_orientation == Orientation::PortraitClockwise;
  const int  from  = cw ? 1 : -1;          // offset to the cell heat comes from
  const int  base  = cw ? m_width - 1 : 0;
  const int  first = cw ? 0 : 1;
  const int  last  = cw ? m_width - 2 : m_width - 1;

  uint8_t any = 0;
  for (int y = 0; y < m_height; ++y) {
    const uint8_t * rows[3] = {
      m_prev + (y > 0 ? y - 1 : y) * m_width,
      m_prev + y * m_width,
      m_prev + (y < m_height - 1 ? y + 1 : y) * m_width,
    };
    uint8_t * dst = m_heat + y * m_width;
    for (int x = first; x <= last; ++x) {
      uint32_t r = rand();
      dst[x] = coolDown(rows[(r >> 8) % 3][x + from], r);
      any   |= dst[x];
    }
    dst[base] = baseHeat();
    any      |= dst[base];
    drawRow(y);
  }
  m_anyHeat = any != 0;
}

// VGA16 packs two pixels per byte, even x in the high nibble.
void Fire::drawRow(int y)
{
  uint8_t *       row  = m_display->getScanline(y);
  const uint8_t * heat = m_heat + y * m_width;
  for (int x = 0; x < m_width; x += 2)
    row[x >> 1] = (heat[x] & 0xf0) | (heat[x + 1] >> 4);
}
