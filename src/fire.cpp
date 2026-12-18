// The per-cell loops below dominate the frame time; the default is -Os.
#pragma GCC optimize("O2")

#include "fire.h"

#include <math.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"

#include "fabgl.h"
#include "logs.h"

namespace {

// Black -> deep red -> orange -> yellow -> white. VGA has four levels per
// channel (0, 85, 170, 255), so these are all the steps there are. The rest of
// the 16 palette entries are the logs'.
constexpr int kFireColours = logs::kFirstWood;
const fabgl::RGB888 kPalette[kFireColours] = {
  {  0,   0,   0}, { 85,   0,   0}, {170,   0,   0}, {255,   0,   0},
  {255,  85,   0}, {255, 170,   0}, {255, 255,   0}, {255, 255,  85},
  {255, 255, 170}, {255, 255, 255},
};

// The border for the monitor to line itself up with, see showEdges(). This is the
// darkest grey there is: the next step down is black.
constexpr int kEdgeColour = logs::kFirstWood + logs::kWoodColours;
static_assert(kEdgeColour < 16, "no palette entry left for the border");
const fabgl::RGB888 kEdgeGrey = {85, 85, 85};

// Heat / 16 to palette entry.
DRAM_ATTR const uint8_t kColour[16] = {0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 7, 8, 9};

// The same for two pixels at once, both packed in a byte.
uint8_t g_colourPair[256];

// For the big buffers: they're plain CPU data, so they can live in PSRAM and
// leave internal RAM for the framebuffer (which VGA DMA needs) and Wi-Fi. Wi-Fi
// fails to start with 88 KB of internal RAM free, so keep well clear of that.
uint8_t * allocHeat(size_t size)
{
  uint8_t * p = (uint8_t *) heap_caps_calloc(size, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p)
    p = (uint8_t *) heap_caps_calloc(size, 1, MALLOC_CAP_8BIT);
  return p;
}

// (Re)allocates one of the small tables, zeroed, in fast internal RAM.
template <typename T>
bool allocTable(T *& table, size_t count)
{
  heap_caps_free(table);
  table = (T *) heap_caps_calloc(count, sizeof(T), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  return table != nullptr;
}

// xorshift32: cheap enough to call once per cell per frame. The step loops keep
// the state in a local so it stays in a register.
inline uint32_t nextRand(uint32_t & s)
{
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return s;
}

// floor(cool + U[0,1)) averages exactly coolQ8 / 256 per step. Uses the low 8
// bits of r; the sideways drift comes from the bits above.
inline uint8_t coolDown(int heat, int coolQ8, uint32_t r)
{
  int h = heat - ((coolQ8 + (int) (r & 0xff)) >> 8);
  return h < 0 ? 0 : h;
}

// Cells at the base where the flames are mostly behind the logs.
constexpr int kHidden = logs::kCells * 3 / 4;

// Where flames pass in front of the logs. Their outline is borrowed from higher
// up, where the fire has split into tongues: from this cell up, squashed to half
// the height and mirrored left to right so the likeness doesn't show.
constexpr int kFrontFrom = 72;

// Screen-door transparency: which of 16 levels of cover each pixel needs.
DRAM_ATTR const uint8_t kScreen[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

inline float smooth(float t) { return t * t * (3 - 2 * t); }

}  // namespace

bool Fire::begin(fabgl::VGA16Controller & display, Orientation orientation)
{
  m_display     = &display;
  m_orientation = orientation;

  const int w = display.getViewPortWidth() / 2;
  const int h = display.getViewPortHeight() / 2;
  m_lanes  = orientation == Orientation::Landscape ? w : h;
  m_length = orientation == Orientation::Landscape ? h : w;
  if (m_length > kMaxSegs << kSegShift || m_length < logs::kCells)
    return false;

  heap_caps_free(m_heat);
  heap_caps_free(m_prev);
  size_t size = (size_t) m_lanes * m_length;
  m_heat = allocHeat(size);
  m_prev = allocHeat(size);
  heap_caps_free(m_logs);
  m_logs = allocHeat((size_t) m_lanes * logs::kCells * 4);
  if (!parallel::begin() || !m_heat || !m_prev || !m_logs
      || !allocTable(m_used, m_lanes) || !allocTable(m_prevUsed, m_lanes)
      || !allocTable(m_drawn, m_lanes) || !allocTable(m_laneCool, m_lanes)
      || !allocTable(m_laneHeat, m_lanes) || !allocTable(m_lanePull, m_lanes)
      || !allocTable(m_noise, m_lanes * kNoiseLen)) {
    heap_caps_free(m_heat);
    m_heat = nullptr;  // step() checks this
    return false;
  }

  buildShape();
  buildNoise();
  logs::build(m_logs, m_lanes);

  for (int i = 0; i < kFireColours; ++i)
    display.setPaletteItem(i, kPalette[i]);
  display.setPaletteItem(kEdgeColour, kEdgeGrey);
  for (int i = 0; i < 256; ++i)
    g_colourPair[i] = (kColour[i >> 4] << 4) | kColour[i & 15];
  m_woodLevel = -1;

  return true;
}

// How hot, how tall and how strongly drawn inwards each lane is.
void Fire::buildShape()
{
  // Flames stay hot while the logs hide them, so only count from there up.
  const float coolMiddle = (kMaxHeat - 16) * kRise / (kFlameReach * m_length - kHidden);
  for (int l = 0; l < m_lanes; ++l) {
    // -1 .. 1 across the fire bed.
    float u = ((l + 0.5f) / m_lanes * 2 - 1) / kBedWidth;
    float a = fabsf(u) < 1 ? fabsf(u) : 1;

    float height = kSideHeight + (1 - kSideHeight) * (1 - a * a);
    m_laneCool[l] = (uint16_t) (coolMiddle / height * 256 + 0.5f);

    float edge = (1 - a) / 0.15f;  // heat fades out over the last 15%
    m_laneHeat[l] = (uint8_t) (255 * smooth(edge < 1 ? edge : 1) + 0.5f);

    m_lanePull[l] = (int16_t) (u * kPull * 256);
  }
}

// Two octaves of smooth noise, stretched along the flames. Wraps around in
// the direction it scrolls.
void Fire::buildNoise()
{
  constexpr int   kGridLanes = 48, kGridSegs = 16;
  static uint8_t  grid[kGridLanes][kGridSegs];
  for (auto & row : grid)
    for (auto & v : row)
      v = nextRand(m_rng[0]) >> 24;

  auto sample = [&](float l, float s) {
    int   l0 = (int) l, s0 = (int) s;
    float fl = smooth(l - l0), fs = smooth(s - s0);
    auto  at = [&](int i, int j) { return (float) grid[i % kGridLanes][j % kGridSegs]; };
    float a = at(l0, s0) + (at(l0, s0 + 1) - at(l0, s0)) * fs;
    float b = at(l0 + 1, s0) + (at(l0 + 1, s0 + 1) - at(l0 + 1, s0)) * fs;
    return (a + (b - a) * fl) / 255;
  };

  for (int l = 0; l < m_lanes; ++l) {
    float across = (float) l / m_lanes;
    for (int s = 0; s < kNoiseLen; ++s) {
      float along = (float) s / kNoiseLen;
      float n = 0.65f * sample(across * 9, along * 8) + 0.35f * sample(across * 21 + 13, along * 16);
      // Centre on 1x cooling and stretch, as blended noise bunches up mid-range.
      float f = 1 + (n - 0.5f) * 3.2f * kRagged;
      f = f < 0.25f ? 0.25f : f > 1.99f ? 1.99f : f;
      m_noise[l * kNoiseLen + s] = (uint8_t) (f * 128);
    }
  }
}

void Fire::setIntensity(float intensity)
{
  if (intensity < 0) intensity = 0;
  if (intensity > 1) intensity = 1;
  m_target = (uint8_t) (intensity * kMaxHeat + 0.5f);
}

// Two waves travelling up the flames, stronger towards the tips.
void Fire::updateSway()
{
  const int segs = (m_length + (1 << kSegShift) - 1) >> kSegShift;
  const float t = m_time * 0.05f;
  for (int s = 0; s < segs; ++s) {
    float up   = (float) s / segs;
    float wave = sinf(up * 7 - t * 2.1f) + 0.6f * sinf(up * 15 - t * 3.7f + 1);
    m_sway[s] = (int16_t) (256 * kSway * wave * (0.25f + up));
  }
}

// The embers follow the fire but take their time, so they're the last thing to
// go out. The wood is lit by them, by way of its palette entries.
void Fire::updateGlow()
{
  int target = m_source > 0 ? 128 + m_source / 2 : 0;
  if (m_glow < target)
    m_glow = m_glow + 3 < target ? m_glow + 3 : target;
  else if (m_glow > target && (m_time & 1))
    --m_glow;

  int level = (m_glow + 31) >> 5;  // 0 .. 8
  if (level > 5)
    level = 5;
  if (level == m_woodLevel)
    return;
  m_woodLevel = level;
  for (int i = 0; i < logs::kWoodColours; ++i) {
    const uint8_t * c = logs::kWood[i];
    m_display->setPaletteItem(logs::kFirstWood + i,
      fabgl::RGB888(c[0] * level / 5, c[1] * level / 5, c[2] * level / 5));
  }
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

  uint8_t * heat = m_prev;
  m_prev = m_heat;
  m_heat = heat;
  uint16_t * used = m_prevUsed;
  m_prevUsed = m_used;
  m_used     = used;

  ++m_time;
  updateSway();
  updateGlow();

  // Lanes only read the previous frame, so they can be done in any order; but
  // drawing one needs the next one too, so that waits until all are done.
  constexpr int kChunk = 6;
  parallel::run(m_lanes, kChunk, [](void * self, int worker, int from, int to) {
    Fire & f = *(Fire *) self;
    for (int l = from; l < to; ++l)
      f.stepLane(l, f.m_rng[worker]);
  }, this);
  parallel::run(m_lanes, kChunk, [](void * self, int, int from, int to) {
    Fire & f = *(Fire *) self;
    for (int l = from; l < to; ++l) {
      f.drawLane(l);
      if (f.m_edges)
        f.drawEdges(l);
    }
  }, this);

  bool any = false;
  for (int l = 0; l < m_lanes; ++l)
    any |= m_used[l] != 0;
  m_anyHeat = any;
}

void Fire::showEdges(bool show)
{
  // Have the lanes redrawn in full once, to wipe the border off.
  if (m_edges && !show)
    for (int l = 0; l < m_lanes; ++l)
      m_drawn[l] = m_length;
  m_edges = show;
}

// This lane's part of the border, two pixels thick. Done lane by lane, right
// after the lane itself, so that the border doesn't flicker.
void Fire::drawEdges(int lane)
{
  constexpr uint8_t kPair = kEdgeColour * 0x11;  // two pixels
  const bool outer = lane == 0 || lane == m_lanes - 1;
  if (m_orientation == Orientation::Landscape) {
    const int height = m_length * 2;
    for (int y = 0; y < height; ++y)
      if (outer || y < 2 || y >= height - 2)
        m_display->getScanline(y)[lane] = kPair;
  } else {
    for (int y = lane * 2; y < lane * 2 + 2; ++y) {
      uint8_t * row = m_display->getScanline(y);
      if (outer)
        memset(row, kPair, m_length);
      row[0] = row[m_length - 1] = kPair;
    }
  }
}

// Heat climbs kRise cells, coming from one of five neighbouring lanes picked at
// random around the local drift, and cools a little on the way.
void Fire::stepLane(int lane, uint32_t & rngState)
{
  const uint8_t * src[5];
  int top = 0;
  for (int i = 0; i < 5; ++i) {
    int l = lane + i - 2;
    l = l < 0 ? 0 : l >= m_lanes ? m_lanes - 1 : l;
    src[i] = m_prev + l * m_length - kRise;
    if (m_prevUsed[l] > top)
      top = m_prevUsed[l];
  }
  // Nothing can have climbed past here, so there's no need to look.
  int end = top + kRise;
  if (end > m_length)
    end = m_length;

  uint8_t *       dst   = m_heat + lane * m_length;
  const uint8_t * noise = m_noise + lane * kNoiseLen;
  const int       cool  = m_laneCool[lane];
  const int       pull  = m_lanePull[lane];
  uint32_t        rng   = rngState;

  // The base, flaring and dimming slowly.
  int flare = 256 - noise[(m_time >> 2) % kNoiseLen] / 3;
  int base  = (m_source * m_laneHeat[lane] >> 8) * flare >> 8;
  for (int d = 0; d < kRise; ++d) {
    int h = base - (int) (nextRand(rng) & 31);
    dst[d] = h < 0 ? 0 : h;
  }

  // The noise climbs a little slower than the heat does.
  constexpr int kSeg = 1 << kSegShift;
  const uint32_t scroll = m_time * kRise * 3 / 4;
  for (int d = kRise; d < end; ) {
    uint32_t n    = (uint32_t) d - scroll;
    int      stop = d + kSeg - (int) (n & (kSeg - 1));
    if (stop > end)
      stop = end;
    int coolQ8 = cool * noise[(n >> kSegShift) % kNoiseLen] >> 7;
    if (d < kHidden)
      coolQ8 >>= 3;
    // In 1/256 lanes, 512 being straight up. The random part only dithers
    // between the two nearest lanes; more than that frays the flames' edges.
    int drift = 512 + pull + m_sway[d >> kSegShift];
    drift = drift < 0 ? 0 : drift > 1024 ? 1024 : drift;
    for (; d < stop; ++d) {
      uint32_t r = nextRand(rng);
      dst[d] = coolDown(src[(((r >> 8) & 0xff) + drift) >> 8][d], coolQ8, r);
    }
  }
  rngState = rng;

  // Wipe what this buffer still holds above that from two frames ago.
  if (end < kRise)
    end = kRise;
  if (m_used[lane] > end)
    memset(dst + end, 0, m_used[lane] - end);
  while (end > 0 && dst[end - 1] == 0)
    --end;
  m_used[lane] = end;
}

// VGA16 packs two pixels per byte, even x in the high nibble, so a cell is one
// byte on each of two scanlines. The cell's own heat goes in one pixel and the
// other three are averages with the cell above, the next lane, and both. Near
// the base, the logs go on top.
void Fire::drawLane(int lane)
{
  const int       nextLane = lane < m_lanes - 1 ? lane + 1 : lane;
  const uint8_t * heat     = m_heat + lane * m_length;
  const uint8_t * next     = m_heat + nextLane * m_length;

  const int used  = m_used[lane] > m_used[nextLane] ? m_used[lane] : m_used[nextLane];
  const int drawn = m_drawn[lane];
  int       end   = used > drawn ? used : drawn;  // also clears what's gone out
  if (end < logs::kCells)
    end = logs::kCells;
  m_drawn[lane] = used;

  uint32_t a = heat[0];
  uint32_t c = next[0];

  // Portrait: a lane is a pair of scanlines. Clockwise has the base at the last
  // column, counter-clockwise at the first.
  const bool landscape = m_orientation == Orientation::Landscape;
  const bool cw  = m_orientation == Orientation::PortraitClockwise;
  const int  inc = cw ? -1 : 1;
  const int  x0  = cw ? m_length - 1 : 0;
  uint8_t * row0 = landscape ? nullptr : m_display->getScanline(lane * 2) + x0;
  uint8_t * row1 = landscape ? nullptr : m_display->getScanline(lane * 2 + 1) + x0;

  // The four pixels are: near and far from the base in this half of the lane,
  // then near and far in the other half.
  auto put = [&](int d, uint32_t n0, uint32_t f0, uint32_t n1, uint32_t f1) {
    if (landscape) {
      int y = (m_length - 1 - d) * 2;
      m_display->getScanline(y + 1)[lane] = (n0 << 4) | n1;
      m_display->getScanline(y)[lane]     = (f0 << 4) | f1;
    } else {
      *row0 = cw ? (f0 << 4) | n0 : (n0 << 4) | f0;
      *row1 = cw ? (f1 << 4) | n1 : (n1 << 4) | f1;
      row0 += inc;
      row1 += inc;
    }
  };

  // Flames in front of the logs, for this half of the lane and the other.
  const int       mirror   = m_lanes - 1 - lane;
  const uint8_t * front[2] = {
    m_heat + mirror * m_length + kFrontFrom,
    m_heat + (mirror > 0 ? mirror - 1 : 0) * m_length + kFrontFrom,
  };

  const int frontEnd = m_length - kFrontFrom;
  int       pulse    = 0;

  // The logs, with flames behind, around and in front of them.
  const uint8_t * log   = m_logs + lane * logs::kCells * 4;
  const uint8_t * noise = m_noise + lane * kNoiseLen;
  int d = 0;
  for (; d < logs::kCells; ++d, log += 4) {
    uint32_t b = heat[d + 1 < m_length ? d + 1 : d];
    uint32_t e = next[d + 1 < m_length ? d + 1 : d];
    const uint32_t behind[4] = {a, (a + b) >> 1, (a + c) >> 1, (a + b + c + e) >> 2};
    uint32_t       px[4];
    // Embers pulse slowly, each patch in its own time.
    if ((d & 3) == 0)
      pulse = m_glow * (330 - noise[((m_time >> 3) + (d >> 2) * 5) % kNoiseLen]) >> 8;
    for (int i = 0; i < 4; ++i) {
      const uint32_t what = log[i];
      if (what == logs::kClear) {
        px[i] = kColour[behind[i] >> 4];
        continue;
      }

      // The thicker the flame in front, the less of the log shows through. Heat
      // fades with height, so ask for less of it higher up.
      const int y = d * 2 + (i & 1);
      if (y < frontEnd) {
        int thick = (front[i >> 1][y] - (132 - y * 7 / 8)) * 3;
        if (thick > 255)
          thick = 255;
        if (thick > 0 && thick * kFront >> 8 >= kScreen[y & 3][(lane * 2 + (i >> 1)) & 3]) {
          // Red where thin to orange in the middle. Not yellow: in a screen of
          // dots over black that turns green.
          px[i] = kColour[(100 + (thick * 5 >> 4)) >> 4];
          continue;
        }
      }

      if (what >= logs::kEmber) {
        uint32_t h = what * pulse >> 8;
        px[i] = kColour[h > 255 ? 15 : h >> 4];
      } else {
        px[i] = what == logs::kBlack ? 0 : what;
      }
    }
    put(d, px[0], px[1], px[2], px[3]);
    a = b;
    c = e;
  }

  // Flames only.
  for (; d < end; ++d) {
    int      up = d < m_length - 1 ? d + 1 : d;
    uint32_t b  = heat[up];
    uint32_t e  = next[up];
    uint32_t ab = (a + b) >> 5, ac = (a + c) >> 5, all = (a + b + c + e) >> 6;
    if (landscape) {
      put(d, kColour[a >> 4], kColour[ab], kColour[ac], kColour[all]);
    } else {
      *row0 = g_colourPair[cw ? (ab << 4) | (a >> 4) : (a & 0xf0) | ab];
      *row1 = g_colourPair[cw ? (all << 4) | ac : (ac << 4) | all];
      row0 += inc;
      row1 += inc;
    }
    a = b;
    c = e;
  }
}
