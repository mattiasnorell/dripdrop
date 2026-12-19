/**
 * DripDrop - Background network worker implementation
 */

#include "net_worker.h"
#include "config.h"
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <memory>

// TLS handshakes are stack-hungry; 8 KB matches the Arduino loop task, which
// ran these requests before they moved here.
static constexpr uint32_t NET_WORKER_STACK_BYTES = 8192;
static constexpr UBaseType_t NET_WORKER_PRIORITY = 1;  // same as loop()

using Job = std::function<void()>;

static QueueHandle_t s_queue = nullptr;

static void workerTask(void*)
{
  for (;;)
  {
    Job* raw = nullptr;
    if (xQueueReceive(s_queue, &raw, portMAX_DELAY) != pdTRUE)
      continue;
    std::unique_ptr<Job> job(raw);
    (*job)();
  }
}

void netWorkerBegin()
{
  if (s_queue)
    return;
  s_queue = xQueueCreate(NET_WORKER_QUEUE_SIZE, sizeof(Job*));
  if (!s_queue)
    return;
  if (xTaskCreatePinnedToCore(workerTask, "net_worker", NET_WORKER_STACK_BYTES, nullptr,
                              NET_WORKER_PRIORITY, nullptr, ARDUINO_RUNNING_CORE) != pdPASS)
  {
    // No worker: make netWorkerPost() refuse jobs instead of queueing them
    // forever (callers already handle a refused job).
    DEBUG_PRINTLN(F("[NET] Worker task creation failed"));
    vQueueDelete(s_queue);
    s_queue = nullptr;
  }
}

bool netWorkerPost(Job job)
{
  if (!s_queue)
    return false;
  std::unique_ptr<Job> boxed(new Job(std::move(job)));
  Job* raw = boxed.get();
  if (xQueueSend(s_queue, &raw, 0) != pdTRUE)
    return false;  // full: `boxed` frees the job
  boxed.release();  // now owned by the worker
  return true;
}

// =============================================================================
// callUrl
// =============================================================================

static void applyParsedHeaders(HTTPClient& http, const String& raw)
{
  int start = 0;
  int len = raw.length();
  while (start < len)
  {
    int nl = raw.indexOf('\n', start);
    String line = (nl < 0) ? raw.substring(start) : raw.substring(start, nl);
    start = (nl < 0) ? len : nl + 1;

    int colon = line.indexOf(':');
    if (colon <= 0)
      continue;  // blank, no colon, or colon at position 0 — malformed

    String key = line.substring(0, colon);
    String val = line.substring(colon + 1);
    key.trim();
    val.trim();
    if (key.length() > 0)
      http.addHeader(key, val);
  }
}

static void executeCallUrl(const String& url, bool post, const String& headers, const String& body)
{
  if (WiFi.status() != WL_CONNECTED)
  {
    DEBUG_SCENARIO("callUrl %s skipped: WiFi down\n", url.c_str());
    return;
  }

  unsigned long t0 = millis();
  // Declared before `http` so it is destroyed after it.
  std::unique_ptr<WiFiClientSecure> tls;
  HTTPClient http;

  if (url.startsWith("https://"))
  {
    // HTTPS: cert verification skipped — standard for embedded devices.
    // The handshake timeout defaults to 120 s.
    tls.reset(new WiFiClientSecure);
    tls->setInsecure();
    tls->setHandshakeTimeout(CALL_URL_HANDSHAKE_TIMEOUT_SEC);
    http.begin(*tls, url);
  }
  else
  {
    http.begin(url);
  }
  http.setConnectTimeout(CALL_URL_CONNECT_TIMEOUT_MS);
  http.setTimeout(CALL_URL_TIMEOUT_MS);
  applyParsedHeaders(http, headers);

  int code = post ? http.POST(body) : http.GET();  // POST sets Content-Length itself
  http.end();

  DEBUG_SCENARIO("callUrl %s → %d (%lums)\n", url.c_str(), code, millis() - t0);
  (void)code;
  (void)t0;
}

bool netWorkerCallUrl(const String& url, bool post, const String& headers, const String& body)
{
  return netWorkerPost([url, post, headers, body]() {
    executeCallUrl(url, post, headers, body);
  });
}
