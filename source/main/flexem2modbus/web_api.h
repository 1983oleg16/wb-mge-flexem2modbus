#ifndef WEB_API_H
#define WEB_API_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "flexem_master.h"
#include "snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

// REST API for the converter (flexem2modbus_plan.md §5.2 / §13 Phase 4): three
// JSON routes (GET/POST /api/config, GET /api/status, POST /api/reset) registered
// on top of the stock httpd. The JSON helpers below are pure logic (cJSON only,
// no ESP-IDF) and are host unit-tested; the httpd handlers that wrap them need
// esp_http_server.h and are compiled only on the target (see WEB_API_HAVE_HTTPD).

// Serialize a converter configuration to a compact JSON object with all 21 keys
// (flexem2modbus_plan.md §11). Writes a NUL-terminated string into buf (cap
// bytes). Returns 0 on success, -1 on a NULL argument, an empty buffer or a
// buffer too small (buf is then left empty).
int web_api_config_to_json(const converter_config_t *c, char *buf, size_t cap);

// Parse a JSON object (full or partial) into `c`. Fields present in the object
// overwrite the corresponding members of `c`; fields absent keep the current
// value, so the caller may pass the current config as a merge base. The result
// is validated with config_validate().
//
// Returns 0 on success. On failure returns -1 and, when bad_field is non-NULL,
// sets *bad_field to the offending config_field_t code: the field that is not a
// whole number, is out of range, or (for any other parse error, e.g. malformed
// JSON or a non-object root) CONFIG_FIELD_COUNT.
int web_api_json_to_config(const char *json, converter_config_t *c, int *bad_field);

// Serialize a status snapshot plus master diagnostics to a compact JSON object
// (flexem2modbus_plan.md §5.2): co2_pct, env_temp, chamber_temp, setpoint_temp,
// setpoint_co2, door_open, alarms[16], stale, plc_alive, status_word, last_error,
// poll_fail, sec_since, uptime, version. Writes a NUL-terminated string into buf
// (cap bytes). Returns 0 on success, -1 on a NULL argument, an empty buffer or a
// buffer too small.
int web_api_status_to_json(const snapshot_t *s, const flexem_master_status_t *st,
                           uint32_t uptime, uint16_t version, char *buf, size_t cap);

// Register the optional "apply on the fly" callback (flexem2modbus_plan.md §11).
// The handler calls it with the new configuration after a successful
// POST /api/config or POST /api/reset; Phase 5 installs the re-initialization
// hook. A NULL callback clears it.
void web_api_set_apply_callback(void (*apply)(const converter_config_t *c));

// Provider of the live runtime state for GET /api/status. The handler calls it
// and passes the result straight to web_api_status_to_json(); Phase 5 installs a
// function that copies the latest snapshot, the master diagnostics, the uptime
// seconds and the firmware version code. With no provider set the handler answers
// a zeroed snapshot (stale) with zero uptime/version.
typedef void (*web_api_status_provider_t)(snapshot_t *snap, flexem_master_status_t *st,
                                          uint32_t *uptime, uint16_t *version);
void web_api_set_status_source(web_api_status_provider_t provider);

// httpd_handle_t / esp_err_t live in esp_http_server.h, which the host build
// does not have. Expose web_api_register() only where that header exists.
#if defined(__has_include)
    #if __has_include(<esp_http_server.h>)
        #define WEB_API_HAVE_HTTPD (1)
    #endif
#endif

#if WEB_API_HAVE_HTTPD
#include <esp_err.h>
#include <esp_http_server.h>

// Register the three routes on the already-started stock httpd through the stock
// registration mechanism (http_server_register_uri_handler), never httpd_register
// directly. Returns ESP_OK or the first failing registration error.
esp_err_t web_api_register(httpd_handle_t server);
#endif

#ifdef __cplusplus
}
#endif

#endif // WEB_API_H
