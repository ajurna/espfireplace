#include "monitor_power.h"

#include "driver/gpio.h"
#include "rom/gpio.h"
#include "soc/gpio_sig_map.h"

#include "fabgl.h"

namespace monitor_power {

namespace {

// FabGL's default sync pins, which the ESP32-SBC-FabGL is wired to
// (see VGABaseController::begin()).
constexpr gpio_num_t kHSyncGpio = GPIO_NUM_23;
constexpr gpio_num_t kVSyncGpio = GPIO_NUM_15;

bool g_standby = false;

// Hand a pin to plain GPIO control and hold it low: no sync pulses.
void holdLow(gpio_num_t pin)
{
  gpio_set_level(pin, 0);
  gpio_matrix_out(pin, SIG_GPIO_OUT_IDX, false, false);
}

// Give a pin back to the I2S peripheral that FabGL streams video through.
void reconnect(gpio_num_t pin, int bit)
{
  gpio_matrix_out(pin, I2S1O_DATA_OUT0_IDX + bit, false, false);
}

}  // namespace

void standby()
{
  if (g_standby)
    return;
  holdLow(kHSyncGpio);
  holdLow(kVSyncGpio);
  g_standby = true;
}

void wake()
{
  if (!g_standby)
    return;
  reconnect(kHSyncGpio, VGA_HSYNC_BIT);
  reconnect(kVSyncGpio, VGA_VSYNC_BIT);
  g_standby = false;
}

bool isStandby()
{
  return g_standby;
}

}  // namespace monitor_power
