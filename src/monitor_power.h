#pragma once

// Puts the monitor into standby by cutting the VGA sync signals, the same way
// a PC does when it powers its display down (DPMS "off"). Video generation
// keeps running; only the HSync/VSync pins are disconnected from it, so waking
// up is instant on our side and needs no memory reallocation. The monitor
// itself typically takes a second or two to come back.
namespace monitor_power {

void standby();
void wake();
bool isStandby();

}  // namespace monitor_power
