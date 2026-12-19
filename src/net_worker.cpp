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

// Queue descriptors only. Each URL owns a slot until the worker releases it.
struct Request {
  String url, headers, body;
  bool post;
};
struct Job {
  void (*callback)();
  Request* request;
};
static Request requests[NET_WORKER_QUEUE_SIZE + 1];
static QueueHandle_t ready, available;
static TaskHandle_t worker;
#if DRIPDROP_DIAGNOSTICS
static uint32_t peak;
#endif

static void executeCallUrl(const String&, bool, const String&, const String&);

static void release(Request* r) {
  r->url = String();
  r->headers = String();
  r->body = String();
  xQueueSend(available, &r, 0);
}

static void workerTask(void*) {
  Job job;
  for (;;) {
    if (xQueueReceive(ready, &job, portMAX_DELAY) != pdTRUE) continue;
    if (job.callback) {
      job.callback();
    } else {
      Request* r = job.request;
      executeCallUrl(r->url, r->post, r->headers, r->body);
      release(r);
    }
  }
}

void netWorkerBegin() {
  if (ready) return;
  ready = xQueueCreate(NET_WORKER_QUEUE_SIZE, sizeof(Job));
  available = xQueueCreate(NET_WORKER_QUEUE_SIZE + 1, sizeof(Request*));
  if (!ready || !available ||
      xTaskCreatePinnedToCore(workerTask, "net_worker", NET_WORKER_STACK_BYTES, nullptr,
                              NET_WORKER_PRIORITY, &worker, ARDUINO_RUNNING_CORE) != pdPASS) {
    if (ready) vQueueDelete(ready);
    if (available) vQueueDelete(available);
    ready = available = nullptr;
    return;
  }
  for (Request& request : requests) release(&request);
}

#if DRIPDROP_DIAGNOSTICS
uint32_t netWorkerMinStack() { return worker ? uxTaskGetStackHighWaterMark(worker) : 0; }
uint32_t netWorkerPeak() { return peak; }
#endif

static bool enqueue(Job job) {
  if (!ready || xQueueSend(ready, &job, 0) != pdTRUE) return false;
#if DRIPDROP_DIAGNOSTICS
  uint32_t count = uxQueueMessagesWaiting(ready);
  if (count > peak) peak = count;
#endif
  return true;
}

bool netWorkerPost(void (*callback)()) {
  return callback && enqueue({callback, nullptr});
}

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
    // This client does not verify the server certificate.
    // The handshake timeout defaults to 120 s.
    tls.reset(new (std::nothrow) WiFiClientSecure);
    if (!tls) return;
    tls->setInsecure();
    tls->setHandshakeTimeout(CALL_URL_HANDSHAKE_TIMEOUT_SEC);
    if (!http.begin(*tls, url)) return;
  }
  else
  {
    if (!http.begin(url)) return;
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
  Request* r;
  if (!available || url.length() > CALL_URL_MAX_URL_LEN ||
      headers.length() > CALL_URL_MAX_HEADERS_LEN || body.length() > CALL_URL_MAX_BODY_LEN ||
      xQueueReceive(available, &r, 0) != pdTRUE) return false;
  r->post = post;
  r->url = url;
  r->headers = headers;
  r->body = body;
  if (r->url.length() == url.length() && r->headers.length() == headers.length() &&
      r->body.length() == body.length() && enqueue({nullptr, r})) return true;
  release(r);
  return false;
}
