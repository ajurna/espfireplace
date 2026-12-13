#pragma once

#include <stdint.h>

// Makes the sound of a wood fire: ticks, snaps and the odd pop, at random but
// in flurries, as real ones come.
//
// It's written for the board's buzzer. A transistor drives that from the audio
// pin and only conducts above roughly half scale, so there's no point in quiet
// or smooth sound: everything is short, strong pulses up from zero.
class Crackle {
public:
  static constexpr int kSampleRate = 16000;

  // Size of the fire, 0 .. 1: bigger fires crackle more. 0 is silent.
  void setFire(float size) { m_fire = size; }

  // 0 .. 1. 0 is silent.
  void setVolume(float volume) { m_volume = volume; }

  // The next sample, 0 .. 255.
  uint8_t next();

private:
  struct Burst {
    float   level = 0;   // how loud it is now; 0 = free
    float   decay = 0;   // multiplied in every sample
    int     grain = 1;   // samples per random step: more is deeper
    int     left  = 0;   // samples until the next step
    float   value = 0;
  };

  float random();        // 0 .. 1
  void  start();
  void  schedule();

  static constexpr int kBursts = 4;
  Burst    m_bursts[kBursts];
  volatile float m_fire   = 0;
  volatile float m_volume = 0.8f;
  int      m_wait = 0;   // samples until the next crackle
  uint32_t m_rng  = 0x2545F491u;
};
