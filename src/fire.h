#pragma once

#include <stdint.h>

#include "parallel.h"

namespace fabgl { class VGA16Controller; }

// Which way the monitor is mounted, as seen by someone facing it.
enum class Orientation {
  Landscape,          // normal: the signal's top edge is at the top
  PortraitClockwise,  // monitor turned 90° clockwise: the signal's left edge is at the top
  PortraitCounterCW,  // monitor turned 90° counter-clockwise: the signal's right edge is at the top
};

// Fire simulation, rendered straight into a 16-colour VGA16Controller
// framebuffer. Heat is fed in along the bottom and rises, cooling as it goes.
// What makes it look like flames rather than a flat wall of heat:
//   - a hearth shape: the middle burns hotter and higher than the sides
//   - noise that drifts upwards and cools some parts faster, leaving tongues
//   - air drawn in towards the middle, plus a wavering sideways sway
//
// The heat map is stored in "lanes": one lane per cell across the fire, each
// running from the base upwards. Only drawing depends on how the monitor is
// mounted. Each cell covers 2x2 pixels, blended with its neighbours, and cells
// above the flames are skipped, and both cores share the work; together that
// lets the ESP32 keep up 30 fps.
class Fire {
public:
  static constexpr uint8_t kMaxHeat = 255;   // heat is 8-bit

  // Shape of the fire. These are the ones to play with.
  static constexpr float kFlameReach = 0.80f;  // typical height of the middle, as a fraction of the screen
  static constexpr float kBedWidth   = 1.08f;  // width of the base, as a fraction of the screen
  static constexpr float kSideHeight = 0.50f;  // height at the sides relative to the middle
  static constexpr float kRagged     = 0.75f;  // 0 = smooth dome, 1 = deeply split tongues
  static constexpr float kPull       = 0.35f;  // how strongly flames lean in towards the middle
  static constexpr float kSway       = 0.60f;  // how far flames waver from side to side
  static constexpr int   kFront      = 13;     // flames in front of the logs: 0 = none, 16 = hide the logs
  static constexpr int   kRise       = 3;      // cells climbed per step: flame speed

  // Allocates the heat buffers and installs the fire palette.
  bool begin(fabgl::VGA16Controller & display, Orientation orientation = Orientation::Landscape);

  // Advances the simulation one step and writes it to the screen.
  void step();

  // Draws a thin dark grey border along the edges of the picture, for the monitor
  // to line itself up with. Call from the same task as step().
  void showEdges(bool show);
  bool showingEdges() const { return m_edges; }

  // 0 = fire dies down, 1 = full blaze. The fire eases towards the new level
  // over a few seconds. Safe to call from another task or core.
  void setIntensity(float intensity);

  // True once the fire has been asked to go out and the last ember has gone.
  bool isOut() const { return m_target == 0 && m_source == 0 && !m_anyHeat && m_glow == 0; }

  // How big the fire is right now, 0 .. 255. The embers still count for a bit
  // once the flames have gone.
  uint8_t size() const { return m_source > m_glow / 6 ? m_source : m_glow / 6; }

  // True when the fire has been asked to burn (intensity above zero).
  bool wantsHeat() const { return m_target > 0; }

private:
  static constexpr int kSegShift  = 3;    // noise and sway change every 8 cells
  static constexpr int kNoiseLen  = 64;   // noise length in segments; wraps around
  static constexpr int kMaxSegs   = 64;   // enough for a lane of 512 cells

  void buildShape();
  void buildNoise();
  void updateSway();
  void updateGlow();
  void stepLane(int lane, uint32_t & rng);
  void drawEdges(int lane);
  void drawLane(int lane);   // blends into lane + 1, which must be up to date

  fabgl::VGA16Controller * m_display = nullptr;
  Orientation m_orientation = Orientation::Landscape;
  int       m_lanes  = 0;         // cells across the fire
  int       m_length = 0;         // cells from the base to the top of the screen
  // Double-buffered so every cell reads the previous frame.
  uint8_t * m_heat   = nullptr;   // current frame, drawn to the screen
  uint8_t * m_prev   = nullptr;   // previous frame
  // Cells in use per lane, counted from the base. Everything above is zero.
  uint16_t * m_used     = nullptr;  // for m_heat
  uint16_t * m_prevUsed = nullptr;  // for m_prev
  uint16_t * m_drawn    = nullptr;  // for the screen
  // Per-lane shape.
  uint16_t * m_laneCool = nullptr;  // average cooling per step, in 1/256ths
  uint8_t *  m_laneHeat = nullptr;  // heat fed in, 255 = all of m_source
  int16_t *  m_lanePull = nullptr;  // sideways drift, in 1/256 cells per step
  uint8_t *  m_noise    = nullptr;  // [lane][segment] cooling factor, 128 = 1x
  int16_t    m_sway[kMaxSegs] = {}; // sideways drift by height, 1/256 cells per step

  uint8_t *  m_logs     = nullptr;  // picture of the logs, see logs::build()

  uint8_t   m_source = 0;         // heat fed in at the base; starts out cold
  volatile uint8_t m_target = kMaxHeat;  // m_source eases towards this
  uint8_t   m_glow   = 0;         // how brightly the logs and embers glow
  int       m_woodLevel = -1;     // brightness the wood colours were last set to
  bool      m_edges = false;      // draw the border?
  bool      m_anyHeat = true;     // did the last step leave any heat on screen?
  uint32_t  m_time   = 0;         // steps since start
  uint32_t  m_rng[parallel::kWorkers] = {0x9E3779B9u, 0x7F4A7C15u};
};
