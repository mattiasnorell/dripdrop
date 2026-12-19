/**
 * DripDrop - Scenario action execution
 *
 * ScenarioManager members that carry out a fired scenario's actions (relay,
 * driver, callUrl, display). Split out of scenarios.cpp; compiled as its own
 * translation unit for the esp32dev build and #included by the native test
 * harness.
 */

#include "scenarios.h"
#include "relays.h"
#include "timers.h"
#include "modules.h"
#include "display.h"
#include "net_worker.h"

void ScenarioManager::executeActions(const std::vector<Action> &actions, time_t now)
{
  for (const Action &a : actions)
  {
    switch (a.type)
    {
    case ActionType::RELAY:
    {
      int8_t index = Relays.findByRelayId(a.relayId);
      const Relay *relay = index < 0 ? nullptr : Relays.getRelay(index);
      if (!relay)
        break;

      // Respect priority: Manual > user Timer > Scenario.
      // A scenario-owned relay reports source SCENARIO even while its auto-off
      // timer runs (the timer remembers SCENARIO), so it stays re-assignable by
      // this or another scenario; only manual / user timers block us here.
      if (relay->isManuallyControlled() || relay->isTimerControlled())
      {
        DEBUG_SCENARIO("Skipping relay %d — overridden by %s\n",
                       a.relayId,
                       relay->isManuallyControlled() ? "manual" : "timer");
        break;
      }

      if (a.on)
      {
        // Idempotent re-fire: a repeatInterval scenario re-runs every cycle. If
        // this scenario already holds the relay on with a live auto-off timer,
        // skip it — no GPIO write, no MQTT, no timer reset. After the timer
        // expires the relay is off, so a re-fire here re-arms it (the intended
        // duty-cycle when duration < repeatInterval).
        if (relay->isOn && relay->isScenarioControlled() &&
            Timers.isActive(a.relayId, now))
        {
          break;
        }

        // The auto-off timer drives the relay but keeps SCENARIO as the logical
        // owner (see Timers.start source param).
        uint32_t duration = a.duration > MAX_SCENARIO_DURATION_SEC ? MAX_SCENARIO_DURATION_SEC
                                                                   : a.duration;
        Timers.start(a.relayId, duration, RelaySource::SCENARIO);
        DEBUG_SCENARIO("Relay %d ON for %lu sec\n", a.relayId, (unsigned long)duration);
      }
      else
      {
        // Timers.abort() already drops the relay if a timer was running; the
        // setState covers the no-timer case and is a no-op otherwise.
        Timers.abort(a.relayId);
        Relays.setState(index, false, RelaySource::NONE);
        DEBUG_SCENARIO("Relay %d OFF\n", a.relayId);
      }
      break;
    }

    case ActionType::CALL_URL:
      // Runs on the network worker; a slow host never blocks this loop.
      if (!netWorkerCallUrl(a.url, a.post, a.headers, a.body))
      {
        DEBUG_SCENARIO("callUrl queue full, dropping request\n");
      }
      break;

    case ActionType::DRIVER:
      if (!Modules.commandModule(a.uid.c_str(), a.cmd))
      {
        DEBUG_SCENARIO("driver action: command failed for uid=%s cmd=%d\n", a.uid.c_str(), a.cmd);
      }
      break;

    case ActionType::DISPLAY_TEXT:
      // Note: with repeatInterval set this re-applies every cycle. Give the
      // override a timeout >= repeatInterval so it refreshes seamlessly instead
      // of lapsing to the normal screen and snapping back (visible flicker).
      if (a.timeout == 0)
      {
        DEBUG_SCENARIO("display action: timeout=0, skipping\n");
        break;
      }
      Display.showOverride(a.rows[0], a.rows[1], a.rows[2], a.rows[3], a.timeout);
      DEBUG_SCENARIO("display action: override for %lu sec\n", (unsigned long)a.timeout);
      break;
    }
  }
}
