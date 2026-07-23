#pragma once

namespace network {

// Minimal synchronous JSON POST client for the dashboard API.
//
// Auth is the X-API-Key header -- the dashboard's apiKeyAuth middleware
// (dashboard/src/lib/auth.ts) compares it against $WAVEPLUS_API_KEY. Do not
// switch this to a Bearer token; the misc/waveplus_bridge skeleton uses
// Bearer and gets a 401 from this API.
class HttpClient {
public:
  // POSTs `body` as application/json to `url`. Any 2xx counts as success
  // (the endpoint returns 201 on insert, 200 on duplicate -- duplicates are
  // a successful no-op thanks to ON CONFLICT (ts) DO NOTHING).
  //
  // Retries up to `retries` times with linear backoff
  // (backoff_ms * attempt between attempts), mirroring the Python client's
  // post_reading(). Returns false when every attempt failed; the caller is
  // expected to buffer the reading for a later cycle.
  bool post_json(const char *url, const char *api_key, const char *body,
                 int timeout_ms = 10'000, int retries = 3,
                 int backoff_ms = 2'000);

private:
  bool post_once(const char *url, const char *api_key, const char *body,
                 int timeout_ms);
};

} // namespace network
