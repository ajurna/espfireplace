#include "crackle.h"

#include <math.h>

float Crackle::random()
{
  m_rng ^= m_rng << 13;
  m_rng ^= m_rng >> 17;
  m_rng ^= m_rng << 5;
  return (m_rng >> 8) / 16777216.0f;
}

void Crackle::start()
{
  Burst * b = &m_bursts[0];
  for (auto & other : m_bursts)
    if (other.level < b->level)
      b = &other;

  float ms;  // time to fade to about a third
  float kind = random();
  if (kind < 0.66f) {         // tick
    b->level = 0.70f + 0.25f * random();
    b->grain = 1 + (int) (random() * 2);
    ms       = 0.15f + 0.45f * random();
  } else if (kind < 0.93f) {  // snap
    b->level = 0.85f + 0.15f * random();
    b->grain = 2 + (int) (random() * 3);
    ms       = 1.5f + 3.5f * random();
  } else {                    // pop, near the buzzer's own pitch so it's loudest
    b->level = 1.0f;
    b->grain = 3 + (int) (random() * 3);
    ms       = 6.0f + 9.0f * random();
  }
  b->decay = expf(-1000.0f / (ms * kSampleRate));
  b->left  = b->grain;
  b->value = 1;               // start with a bang
}

void Crackle::schedule()
{
  float seconds;
  if (random() < 0.38f)
    seconds = 0.012f + 0.07f * random();  // part of a flurry
  else
    seconds = -logf(random() + 0.0001f) * 0.42f / (0.12f + 0.88f * m_fire);
  m_wait = (int) (seconds * kSampleRate) + 1;
}

uint8_t Crackle::next()
{
  const float volume = m_volume;
  if (m_fire > 0 && volume > 0 && --m_wait <= 0) {
    start();
    schedule();
  }

  float sum = 0;
  for (auto & b : m_bursts) {
    if (b.level == 0)
      continue;
    if (--b.left < 0) {
      b.left  = b.grain - 1;
      b.value = random() < 0.5f ? 0.0f : 0.7f + 0.3f * random();
    }
    sum += b.level * b.value;
    b.level *= b.decay;
    if (b.level < 0.02f)
      b.level = 0;
  }
  if (sum > 1)
    sum = 1;
  // The quiet end of the slider is where only the peaks still work the buzzer.
  return volume > 0 ? (uint8_t) (sum * (0.60f + 0.40f * volume) * 255) : 0;
}
