#pragma once

// Shares a loop between the ESP32's two cores.
namespace parallel {

constexpr int kWorkers = 2;

// Handles items from .. to - 1. worker is 0 or 1 and never runs twice at once.
using Job = void (*)(void * context, int worker, int from, int to);

// Starts the helper task on the other core. Returns false if out of memory.
bool begin();

// Runs job over items 0 .. count - 1, a chunk at a time on whichever core is
// free, and returns once all are done. Chunks may finish in any order.
void run(int count, int chunk, Job job, void * context);

}  // namespace parallel
