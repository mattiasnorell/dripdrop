/**
 * Network worker stub for native unit testing.
 *
 * Records callUrl requests instead of performing them; scenario tests do not
 * exercise real HTTP.
 */
#include "../src/net_worker.h"

static int s_callUrlCount = 0;

int stub_callUrlCount() { return s_callUrlCount; }
void stub_resetCallUrlCount() { s_callUrlCount = 0; }

void netWorkerBegin() {}

void (*stubJob)() = nullptr;
bool netWorkerPost(void (*job)()) {
  if (stubJob) return false;
  stubJob = job;
  return true;
}

bool netWorkerCallUrl(const String&, bool, const String&, const String&) {
  s_callUrlCount++;
  return true;
}
