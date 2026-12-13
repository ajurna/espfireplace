#pragma once

#include <stdint.h>

// Plays the crackling of the fire on the audio pin, which feeds both the
// headphone jack and, if its BUZ_EN1 jumper is fitted, the board's buzzer.
namespace sound {

// Starts the sound task, with the volume it was last set to.
bool begin();

// How big the fire is, 0 .. 255. 0 is silent.
void setFire(uint8_t size);

// 0 .. 100. Remembered across restarts.
void setVolume(int percent);
int  volume();

}  // namespace sound
