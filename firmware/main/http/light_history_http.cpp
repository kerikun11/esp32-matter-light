#include "http/light_history_http.h"

#include <esp_timer.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>

#include "app/light_history.h"

namespace {
constexpr uint32_t kPageSize = 32;
const char* const kKinds[] = {"boot", "accepted", "rejected", "before", "after",
                              "occupancy", "ir_sent", "ir_missing", "observed", "observation_cancelled", "settings", "matter_report", "ir_received", "ir_failed"};
const char* const kSources[] = {"system", "matter", "web", "button", "ir", "occupancy"};
bool parameter(const char* query, const char* key, uint32_t& value) {
  char text[24];
  auto err = httpd_query_key_value(query, key, text, sizeof(text));
  if (err == ESP_ERR_NOT_FOUND) return true;
  if (err != ESP_OK || !text[0]) return false;
  for (const char* p = text; *p; ++p)
    if (*p < '0' || *p > '9') return false;
  errno = 0;
  char* end;
  unsigned long long parsed = strtoull(text, &end, 10);
  if (errno || *end || parsed > UINT32_MAX) return false;
  value = static_cast<uint32_t>(parsed);
  return true;
}
esp_err_t handleHistory(httpd_req_t* req) {
  char query[160] = {};
  uint32_t after = 0, through = 0, limit = kPageSize, boot = 0;
  if (httpd_req_get_url_query_len(req)) {
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        !parameter(query, "after", after) || !parameter(query, "through", through) ||
        !parameter(query, "limit", limit) || !parameter(query, "boot_id", boot) || limit < 1 || limit > kPageSize)
      return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid history cursor");
  }
  HistoryEvent events[kPageSize];
  const auto page = LightHistory::instance().read(after, through, events, limit);
  if (boot && boot != page.boot_id) {
    httpd_resp_set_status(req, "409 Conflict");
    return httpd_resp_sendstr(req, "Device restarted; retrieve history again");
  }
  const uint32_t next = page.count ? events[page.count - 1].sequence : after;
  char buffer[640];
  httpd_resp_set_type(req, "application/json; charset=utf-8");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  int length = snprintf(buffer, sizeof(buffer),
                        "{\"boot_id\":%lu,\"uptime_ms\":%lld,\"oldest\":%lu,\"latest\":%lu,\"overwritten\":%lu,\"next\":%lu,\"gap\":%s,\"events\":[",
                        static_cast<unsigned long>(page.boot_id), static_cast<long long>(esp_timer_get_time() / 1000),
                        static_cast<unsigned long>(page.oldest),
                        static_cast<unsigned long>(page.latest), static_cast<unsigned long>(page.overwritten),
                        static_cast<unsigned long>(next), after < page.oldest - 1 ? "true" : "false");
  if (httpd_resp_send_chunk(req, buffer, length) != ESP_OK) return ESP_FAIL;
  for (size_t i = 0; i < page.count; ++i) {
    const auto& e = events[i];
    const auto& s = e.snapshot;
    length = snprintf(buffer, sizeof(buffer),
                      "%s{\"seq\":%lu,\"ms\":%lld,\"operation_id\":%lu,\"kind\":\"%s\",\"source\":\"%s\","
                      "\"target\":%u,\"action\":%u,\"detail\":%lu,\"flags\":%u,\"brightness\":%u,"
                      "\"idle_seconds\":%ld,\"timeout_seconds\":%ld,\"threshold\":%u}",
                      i ? "," : "", static_cast<unsigned long>(e.sequence), static_cast<long long>(e.time_ms),
                      static_cast<unsigned long>(e.operation_id), kKinds[static_cast<unsigned>(e.kind)],
                      kSources[static_cast<unsigned>(e.source)], e.target, e.action,
                      static_cast<unsigned long>(e.detail), s.flags, s.brightness,
                      static_cast<long>(s.idle_seconds), static_cast<long>(s.timeout_seconds), s.threshold);
    if (length < 0 || static_cast<size_t>(length) >= sizeof(buffer)) return ESP_FAIL;
    if (httpd_resp_send_chunk(req, buffer, length) != ESP_OK) return ESP_FAIL;
  }
  if (httpd_resp_send_chunk(req, "]}", 2) != ESP_OK) return ESP_FAIL;
  return httpd_resp_send_chunk(req, nullptr, 0);
}
}  // namespace
void registerLightHistory(httpd_handle_t server) {
  const httpd_uri_t uri = {.uri = "/history", .method = HTTP_GET, .handler = handleHistory, .user_ctx = nullptr};
  ESP_ERROR_CHECK(httpd_register_uri_handler(server, &uri));
}
