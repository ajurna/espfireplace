#pragma once

#include <stdint.h>

namespace fabgl { class VGA16Controller; }

// Classic "spreading heat" fire simulation, rendered straight into a
// 16-colour VGA16Controller framebuffer.
class Fire {
public:
  static constexpr int     kLevels  = 16;   // palette entries
  static constexpr uint8_t kMaxHeat = 255;  // heat is 8-bit; colour = heat >> 4
  static constexpr float   kFlameReach = 0.8f;  // flame height as a fraction of the screen

  // Allocates the heat buffer and installs the fire palette.
  bool begin(fabgl::VGA16Controller & display);

  // Advances the simulation one step and writes it to the screen.
  void step();

  // 0 = fire dies down, 1 = full blaze.
  void setIntensity(float intensity);

private:
  uint32_t rand();
  void     drawRow(int y);

  fabgl::VGA16Controller * m_display = nullptr;
  int       m_width  = 0;
  int       m_height = 0;
  uint8_t * m_heat   = nullptr;
  uint8_t   m_source = kMaxHeat;     // heat written into the bottom row
  uint16_t  m_coolQ8 = 256;          // average cooling per row, in 1/256ths
  uint32_t  m_rng    = 0x9E3779B9u;
};
