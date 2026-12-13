#pragma once

#include <stdint.h>

// The logs and coals the fire burns on: a picture of the bottom of the screen,
// worked out once at startup and laid over the flames.
namespace logs {

constexpr int kCells = 54;  // height in heat cells (2 pixels each)

// What a layer pixel can hold. Anything from kEmber up is an ember, the value
// being how hot it glows.
constexpr uint8_t kClear = 0;       // the fire shows through
constexpr uint8_t kBlack = 1;
constexpr uint8_t kFirstWood = 10;  // palette entries kFirstWood onwards
constexpr int     kWoodColours = 4;
constexpr uint8_t kEmber = 16;

// Wood colours from dark to light, as R, G, B.
extern const uint8_t kWood[kWoodColours][3];

// Fills layer with lanes * kCells * 4 pixels. Each cell holds, in order: near
// and far (from the base) pixel of its own lane half, then of the other half.
void build(uint8_t * layer, int lanes);

}  // namespace logs
