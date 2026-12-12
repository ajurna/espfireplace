#pragma once

#include <stdint.h>

namespace fabgl { class VGA16Controller; }

// Which way the monitor is mounted, as seen by someone facing it.
enum class Orientation {
  Landscape,          // normal: the signal's top edge is at the top
  PortraitClockwise,  // monitor turned 90° clockwise: the signal's left edge is at the top
  PortraitCounterCW,  // monitor turned 90° counter-clockwise: the signal's right edge is at the top
};

// Classic "spreading heat" fire simulation, rendered straight into a
// 16-colour VGA16Controller framebuffer. Each heat cell covers 2x2 pixels, which
// is what lets the ESP32 keep up 30 fps; drawing blends neighbouring cells so
// the flames don't look blocky. The heat map has the framebuffer's orientation,
// and only the direction heat travels changes with how the monitor is mounted.
class Fire {
public:
  static constexpr int     kLevels     = 16;    // palette entries
  static constexpr uint8_t kMaxHeat    = 255;   // heat is 8-bit; colour = heat >> 4
  static constexpr float   kFlameReach = 0.8f;  // flame height as a fraction of the screen

  // Allocates the heat buffers and installs the fire palette.
  bool begin(fabgl::VGA16Controller & display, Orientation orientation = Orientation::Landscape);

  // Advances the simulation one step and writes it to the screen.
  void step();

  // 0 = fire dies down, 1 = full blaze. The fire eases towards the new level
  // over a few seconds. Safe to call from another task or core.
  void setIntensity(float intensity);

  // True once the fire has been asked to go out and the last ember has gone.
  bool isOut() const { return m_target == 0 && m_source == 0 && !m_anyHeat; }

  // True when the fire has been asked to burn (intensity above zero).
  bool wantsHeat() const { return m_target > 0; }

private:
  void stepRising();   // heat travels towards row 0
  void stepSideways(); // heat travels along each scanline
  void drawRow(int y); // draws cell row y, blending into row y + 1

  fabgl::VGA16Controller * m_display = nullptr;
  Orientation m_orientation = Orientation::Landscape;
  int       m_width  = 0;   // in cells, half the screen's pixels
  int       m_height = 0;
  // Double-buffered so every cell reads the previous frame, whichever
  // direction heat travels.
  uint8_t * m_heat   = nullptr;   // current frame, drawn to the screen
  uint8_t * m_prev   = nullptr;   // previous frame
  uint8_t   m_source = kMaxHeat;  // heat fed in at the base of the fire
  volatile uint8_t m_target = kMaxHeat;  // m_source eases towards this
  bool      m_anyHeat = true;     // did the last step leave any heat on screen?
  uint16_t  m_coolQ8 = 256;       // average cooling per cell travelled, in 1/256ths
  uint32_t  m_rng    = 0x9E3779B9u;
};
