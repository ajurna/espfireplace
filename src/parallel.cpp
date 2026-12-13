#include "parallel.h"

#include <atomic>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace parallel {

namespace {

SemaphoreHandle_t g_start = nullptr;
SemaphoreHandle_t g_done  = nullptr;

Job              g_job;
void *           g_context;
int              g_count;
int              g_chunk;
std::atomic<int> g_next;

// Taking chunks as they come, rather than half each, evens out the time one
// core loses to generating video and the other to Wi-Fi.
void work(int worker)
{
  for (;;) {
    int from = g_next.fetch_add(g_chunk);
    if (from >= g_count)
      return;
    int to = from + g_chunk < g_count ? from + g_chunk : g_count;
    g_job(g_context, worker, from, to);
  }
}

void helperTask(void *)
{
  for (;;) {
    xSemaphoreTake(g_start, portMAX_DELAY);
    work(1);
    xSemaphoreGive(g_done);
  }
}

}  // namespace

bool begin()
{
  if (g_start)
    return true;
  g_done  = xSemaphoreCreateBinary();
  g_start = xSemaphoreCreateBinary();
  return g_done && g_start
      && xTaskCreatePinnedToCore(helperTask, "fire", 3072, nullptr, 1, nullptr,
                                 xPortGetCoreID() ^ 1) == pdPASS;
}

void run(int count, int chunk, Job job, void * context)
{
  g_job     = job;
  g_context = context;
  g_count   = count;
  g_chunk   = chunk;
  g_next    = 0;
  xSemaphoreGive(g_start);
  work(0);
  xSemaphoreTake(g_done, portMAX_DELAY);
}

}  // namespace parallel
