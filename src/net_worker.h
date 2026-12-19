/**
 * DripDrop - Background network worker
 *
 * A FreeRTOS task for network work that can block for seconds: DNS lookups
 * (up to ~14 s in lwIP) and outbound HTTP requests. Running it here keeps
 * loop() — the web server, relays, timers and the task watchdog — from ever
 * waiting on a slow or unreachable host.
 *
 * Jobs run one at a time, in order. A job must not touch state owned by
 * loop() unless that state is atomic; hand results back through atomics.
 */

#ifndef DRIPDROP_NET_WORKER_H
#define DRIPDROP_NET_WORKER_H

#include <Arduino.h>
#include <functional>

/**
 * Create the job queue and the worker task. Call once in setup().
 */
void netWorkerBegin();

/**
 * Queue a job for the worker task.
 * @return false if the queue is full (the job is dropped).
 */
bool netWorkerPost(std::function<void()> job);

/**
 * Queue an HTTP request (the scenario callUrl action). The response is ignored.
 * @param headers Raw "Key: Value" lines separated by '\n'; may be empty.
 * @param body    Sent as the POST body; ignored for GET.
 * @return false if the queue is full (the request is dropped).
 */
bool netWorkerCallUrl(const String& url, bool post, const String& headers, const String& body);

#endif // DRIPDROP_NET_WORKER_H
