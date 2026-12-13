#include "logs.h"

#include <math.h>

namespace logs {

// VGA has four levels per channel: 0, 85, 170 and 255.
const uint8_t kWood[kWoodColours][3] = {
  {85, 0, 0}, {170, 85, 0}, {170, 85, 85}, {255, 170, 85},
};

namespace {

float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

float hash(int x, int y)
{
  uint32_t h = (uint32_t) x * 374761393u + (uint32_t) y * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return ((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}

float noise(float x, float y)
{
  int   x0 = (int) floorf(x), y0 = (int) floorf(y);
  float fx = x - x0, fy = y - y0;
  fx = fx * fx * (3 - 2 * fx);
  fy = fy * fy * (3 - 2 * fy);
  float a = hash(x0, y0) + (hash(x0 + 1, y0) - hash(x0, y0)) * fx;
  float b = hash(x0, y0 + 1) + (hash(x0 + 1, y0 + 1) - hash(x0, y0 + 1)) * fx;
  return a + (b - a) * fy;
}

// Shade 0 .. 1 to a palette entry, dithered as there are so few colours.
uint8_t wood(float shade, int x, int y)
{
  static const uint8_t kBayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  static const uint8_t kRamp[] = {kBlack, kFirstWood, kFirstWood + 1, kFirstWood + 2, kFirstWood + 3};
  float v = clamp01(shade) * 4;
  int   i = (int) (v + (kBayer[y & 3][x & 3] + 0.5f) / 16);
  return kRamp[i > 4 ? 4 : i];
}

uint8_t ember(float glow)
{
  return (uint8_t) (kEmber + clamp01(glow) * (255 - kEmber));
}

// A log from (x0, y0) to (x1, y1), in pixels up from the bottom left of a
// 360 pixel wide screen. The sawn face is at the first end.
struct Log { float x0, y0, x1, y1, r; };

// Front to back.
const Log kLogs[] = {
  { 44, 32, 232,  40, 21},
  {322, 34, 168,  72, 19},
  {296, 64,  62,  74, 22},
};

uint8_t logPixel(const Log & g, int id, float x, float y, int px, int py)
{
  float dx = g.x1 - g.x0, dy = g.y1 - g.y0;
  float len = sqrtf(dx * dx + dy * dy);
  dx /= len;
  dy /= len;
  float along  = (x - g.x0) * dx + (y - g.y0) * dy;
  float across = (y - g.y0) * dx - (x - g.x0) * dy;
  if (dx < 0)
    across = -across;  // keep positive as up

  // The sawn end: an ellipse with growth rings.
  float ex = along / (g.r * 0.42f), ey = across / g.r;
  float ring = sqrtf(ex * ex + ey * ey);
  if (ring <= 1) {
    if (ring > 0.86f)
      return wood(0.12f, px, py);
    float rings = sinf((ring + 0.08f * noise(ex * 2 + id * 9, ey * 2)) * 24);
    return wood(0.62f + 0.16f * rings - 0.18f * ring, px, py);
  }

  // The bark, with a knobbly outline and a rounded far end.
  float r = g.r * (0.93f + 0.14f * noise(along * 0.07f + id * 31, id));
  float over = along > len ? (along - len) / (r * 0.5f) : 0;
  float v = across / r;
  if (along < 0 || v * v + over * over > 1)
    return kClear;

  // Cracks run along the grain. Lower down they still glow.
  float grain = noise(along * 0.055f + id * 17, v * 3.6f + 40 * id);
  float crack = fabsf(grain - 0.5f);
  float patch = noise(along * 0.035f + id * 5, v * 1.3f + 7);
  if (crack < 0.045f && patch > 0.42f)
    return ember(0.35f + 0.9f * (patch - 0.42f) + 0.25f * (1 - crack / 0.045f));
  if (crack < 0.07f)
    return kBlack;

  // Lit from above by the flames, dark underneath.
  float shade = 0.10f + 0.42f * clamp01((v + 0.75f) / 1.6f);
  shade += 0.30f * (noise(along * 0.11f, v * 9 + id * 13) - 0.5f);
  if (v > 0.80f)
    shade += 0.22f;
  return wood(shade, px, py);
}

// A heap of coals along the bottom: lumps with glowing gaps between them.
uint8_t coalPixel(float x, float y, int px, int py)
{
  float top = 17 + 9 * noise(x * 0.045f, 3) + 5 * noise(x * 0.16f, 8);
  top *= clamp01((180 - fabsf(x - 180)) / 26);
  if (y > top)
    return kClear;

  // Nearest lump centre on a jittered grid, and the runner-up.
  float gx = x / 11, gy = y / 8;
  float best = 9, second = 9, tone = 0;
  for (int j = (int) floorf(gy) - 1; j <= (int) floorf(gy) + 1; ++j)
    for (int i = (int) floorf(gx) - 1; i <= (int) floorf(gx) + 1; ++i) {
      float ox = i + 0.15f + 0.7f * hash(i, j) - gx;
      float oy = j + 0.15f + 0.7f * hash(i + 91, j) - gy;
      float d  = sqrtf(ox * ox + oy * oy);
      if (d < best) {
        second = best;
        best   = d;
        tone   = hash(i + 17, j + 5);
      } else if (d < second) {
        second = d;
      }
    }
  float gap  = second - best;
  float heat = noise(x * 0.04f + 50, y * 0.09f);  // some parts of the heap are hotter
  if (gap < 0.06f + 0.22f * heat)
    return heat < 0.25f ? kBlack : ember(0.15f + 0.85f * heat - gap);
  if (tone > 0.75f - 0.4f * heat)  // this lump is alight
    return ember(0.10f + 0.45f * heat * (1.3f - gap) + 0.12f * hash(px, py));
  return wood(0.04f + 0.34f * clamp01(1 - best) * tone, px, py);
}

}  // namespace

void build(uint8_t * layer, int lanes)
{
  const float scale = 360.0f / (lanes * 2);  // logs stretch to the screen's width
  for (int l = 0; l < lanes; ++l)
    for (int d = 0; d < kCells; ++d)
      for (int i = 0; i < 4; ++i) {
        int   px = l * 2 + (i >> 1);
        int   py = d * 2 + (i & 1);
        float x  = (px + 0.5f) * scale;
        float y  = py + 0.5f;

        uint8_t p = kClear;
        // Coals heap up in front of the logs' undersides.
        p = coalPixel(x, y * 1.25f, px, py);
        for (int g = 0; p == kClear && g < 3; ++g)
          p = logPixel(kLogs[g], g + 1, x, y, px, py);
        if (p == kClear)
          p = coalPixel(x, y * 0.8f, px, py);
        *layer++ = p;
      }
}

}  // namespace logs
