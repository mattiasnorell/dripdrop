/**
 * DripDrop - Timer Manager Implementation
 */

#include "timers.h"
#include "relays.h"
#include "mqtt.h"

// Global instance
TimerManager Timers;

void TimerManager::begin()
{
  for (uint8_t i = 0; i < NUM_RELAYS; i++)
  {
    _timers[i].relayId = i + 1;
    _timers[i].cancel(); // Inactive
    _timers[i].source = RelaySource::NONE;
  }
  DEBUG_PRINTLN(F("Timers initialized"));
}

void TimerManager::check(uint32_t nowMs)
{
  for (uint8_t i = 0; i < NUM_RELAYS; i++)
  {
    if (_timers[i].durationMs == 0)
      continue; // Inactive timer

    Relay *relay = Relays.getRelay(i);
    if (!relay)
      continue;

    if (_timers[i].remaining(nowMs))
    {
      // Timer still active - ensure relay is on, restoring the logical owner
      // that started the timer (TIMER for user timers, SCENARIO for auto-shutoff)
      if (!relay->isOn)
      {
        const uint32_t elapsed = nowMs - _timers[i].startedMs;
        Relays.setState(i, true, _timers[i].source, _timers[i].durationMs - elapsed);
        if (!relay->isOn) _timers[i].cancel();
      }
    }
    else
    {
      // Timer expired - turn off relay
      uint8_t relayId = _timers[i].relayId;
      DEBUG_PRINTF("Timer expired for relay %d\n", relayId);
      _timers[i].cancel();
      releaseRelay(i);

      Mqtt.publishRelayEvent(LogEvent::TIMER_EXPIRE, relayId);
    }
  }
}

bool TimerManager::start(uint8_t relayId, uint32_t durationSeconds, RelaySource source)
{
  int8_t index = Relays.findByRelayId(relayId);
  if (index < 0)
  {
    DEBUG_PRINTF("Timer start failed: invalid relayId %d\n", relayId);
    return false;
  }

  if (durationSeconds == 0 || durationSeconds > MAX_TIMER_DURATION_SEC)
  {
    DEBUG_PRINTF("Timer start failed: invalid duration %lu\n", durationSeconds);
    return false;
  }

  _timers[index].startedMs = millis();
  _timers[index].durationMs = durationSeconds * 1000U;
  _timers[index].source = source;

  // Start the relay immediately under the requested logical owner. If it was
  // already on under that owner, still report the new timer.
  const bool changed = Relays.setState(index, true, source, _timers[index].durationMs);
  if (!Relays.getState(index)) {
    _timers[index].cancel();
    return false;
  }
  if (!changed)
  {
    Relays.notifyChanged(index);
  }

  Mqtt.publishRelayEvent(LogEvent::TIMER_START, relayId, durationSeconds);

  return true;
}

bool TimerManager::abort(uint8_t relayId)
{
  int8_t index = Relays.findByRelayId(relayId);
  if (index < 0)
  {
    return false;
  }

  if (_timers[index].durationMs == 0)
  {
    return false; // No timer to abort
  }

  _timers[index].cancel();

  releaseRelay(index);

  DEBUG_PRINTF("Timer aborted for relay %d\n", relayId);

  Mqtt.publishRelayEvent(LogEvent::TIMER_ABORT, relayId);

  return true;
}

bool TimerManager::manualOn(uint8_t relayId)
{
  int8_t index = Relays.findByRelayId(relayId);
  if (index < 0)
    return false;

  if (_manualMaxOnSec == 0)
  {
    // An unlimited manual ON supersedes any previous deadline, including a
    // manual failsafe started before the user changed the limit to zero.
    const bool hadTimer = _timers[index].durationMs != 0;
    _timers[index].cancel();
    if (!Relays.setState(index, true, RelaySource::MANUAL) && hadTimer)
      Relays.notifyChanged(index);
    return true;
  }
  return start(relayId, _manualMaxOnSec, RelaySource::MANUAL);
}

void TimerManager::releaseRelay(uint8_t index)
{
  // A relay switched to manual after its timer started outranks that timer
  // and stays on; the manual failsafe timer (source MANUAL) does turn it off.
  Relay *relay = Relays.getRelay(index);
  bool outranked = relay && relay->isManuallyControlled() &&
                   _timers[index].source != RelaySource::MANUAL;
  if (!relay || outranked || !Relays.setState(index, false, RelaySource::NONE))
  {
    Relays.notifyChanged(index);  // report the timer change on its own
  }
}

void TimerManager::abortAll()
{
  for (uint8_t i = 0; i < NUM_RELAYS; i++)
  {
    if (_timers[i].durationMs != 0)
    {
      abort(_timers[i].relayId);
    }
  }
}

Timer *TimerManager::get(uint8_t index)
{
  if (index >= NUM_RELAYS)
    return nullptr;
  return &_timers[index];
}

const Timer *TimerManager::get(uint8_t index) const
{
  if (index >= NUM_RELAYS)
    return nullptr;
  return &_timers[index];
}

bool TimerManager::isActive(uint8_t relayId, uint32_t nowMs) const
{
  int8_t index = Relays.findByRelayId(relayId);
  if (index < 0)
    return false;
  return _timers[index].remaining(nowMs) > 0;
}

uint32_t TimerManager::getRemainingSeconds(uint8_t relayId, uint32_t nowMs) const
{
  int8_t index = Relays.findByRelayId(relayId);
  if (index < 0)
    return 0;

  return _timers[index].remaining(nowMs);
}

void TimerManager::off(uint8_t relayId)
{
  int8_t index = Relays.findByRelayId(relayId);
  if (index < 0) return;
  abort(relayId);
  Relays.setState(index, false, RelaySource::NONE);
}

void TimerManager::allOff()
{
  abortAll();
  Relays.allOff();
}

void TimerManager::scenario(uint8_t relayId, bool on, uint32_t seconds, bool renew)
{
  int8_t index = Relays.findByRelayId(relayId);
  if (index < 0) return;
  const Relay* relay = Relays.getRelay(index);
  if (relay->isManuallyControlled() || relay->isTimerControlled()) return;
  if (!on) {
    off(relayId);
    return;
  }
  if (seconds > MAX_SCENARIO_DURATION_SEC) seconds = MAX_SCENARIO_DURATION_SEC;
  if (relay->isOn && isActive(relayId, millis())) {
    // An overlapping repeat extends the deadline without toggling the GPIO.
    if (renew && _timers[index].durationMs == seconds * 1000U) {
      _timers[index].startedMs = millis();
      Relays.setState(index, true, RelaySource::SCENARIO, _timers[index].durationMs);
      if (!relay->isOn) _timers[index].cancel();
    }
    return;
  }
  start(relayId, seconds, RelaySource::SCENARIO);
}
