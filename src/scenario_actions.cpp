/**
 * DripDrop - Scenario action execution
 *
 * ScenarioManager members that carry out a fired scenario's actions (relay,
 * driver, callUrl, display).
 */

#include "scenarios.h"
#include "relays.h"
#include "timers.h"
#include "modules.h"
#include "display.h"
#include "net_worker.h"

void ScenarioManager::executeActions(const Scenario &scenario)
{
  for (const Action &a : scenario.actions)
  {
    switch (a.type)
    {
    case ActionType::RELAY:
      Timers.scenario(a.relayId, a.on, a.duration,
                      scenario.repeatInterval && a.duration >= scenario.repeatInterval);
      break;

    case ActionType::CALL_URL:
      // Runs on the network worker; a slow host never blocks this loop.
      if (!netWorkerCallUrl(a.request->url, a.request->post, a.request->headers, a.request->body))
      {
        DEBUG_SCENARIO("callUrl queue full, dropping request\n");
      }
      break;

    case ActionType::DRIVER:
      if (!Modules.commandModule(a.uid->c_str(), a.cmd))
      {
        DEBUG_SCENARIO("driver action: command failed for uid=%s cmd=%d\n", a.uid->c_str(), a.cmd);
      }
      break;

    case ActionType::DISPLAY_TEXT:
      // Note: with repeatInterval set this re-applies every cycle. Give the
      // override a timeout >= repeatInterval so it refreshes seamlessly instead
      // of lapsing to the normal screen and snapping back (visible flicker).
      if (a.display->timeout == 0)
      {
        DEBUG_SCENARIO("display action: timeout=0, skipping\n");
        break;
      }
      Display.showOverride(a.display->rows[0], a.display->rows[1], a.display->rows[2], a.display->rows[3], a.display->timeout);
      DEBUG_SCENARIO("display action: override for %lu sec\n", (unsigned long)a.display->timeout);
      break;
    }
  }
}
