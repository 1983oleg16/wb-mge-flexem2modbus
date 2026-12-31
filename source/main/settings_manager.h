#pragma once

#include <esp_http_server.h>
#include "setting_items.h"

// Forward declaration — consumers that call settings_process_request_json or
// settings_build_response_json must include <cJSON.h> themselves.
struct cJSON;
typedef struct cJSON cJSON;

// HTTP handler for settings GET endpoint
esp_err_t settings_get_handler(httpd_req_t *req);
// HTTP handler for settings POST endpoint
esp_err_t settings_post_handler(httpd_req_t *req);

// Process a parsed settings request JSON and produce a response JSON.
// Both request_json and response_json must be non-NULL.
// Returns ESP_OK in all cases where a JSON response was produced (including
// validation errors); the caller must inspect the "success" field in the
// response to determine whether the settings were applied.
esp_err_t settings_process_request_json(cJSON *request_json, cJSON **response_json);

// Build the full settings response JSON (used by the GET handler).
esp_err_t settings_build_response_json(cJSON **response_json);

// Returns ESP_OK if switching RS-485 port `port_index` (0-based) to `new_port_mode`
// introduces no new local TCP listener collision, ESP_ERR_INVALID_STATE if it does.
// Mirrors the collision check POST /settings runs, so POST /ports/{n}/mode rejects the
// same conflicts up front instead of failing later at bind().
esp_err_t settings_manager_check_port_mode_collision(unsigned port_index, const char *new_port_mode);

// Client-facing messages of the converter-active port guard.
#define SETTINGS_MANAGER_STOCK_MODE_FORBIDDEN_ERROR \
    "Stock port modes (tcp_bridge, passive, repeater) are disabled while the converter is active"
#define SETTINGS_MANAGER_IO_BUS_FORBIDDEN_ERROR \
    "io_bus cannot be enabled while the converter is active"

// True while the Flexem->Modbus converter owns both RS-485 ports and the MIO bus. The converter is
// always active in this firmware; the unit-test build can switch the guard off to keep testing the
// stock bridge paths that physically remain in the firmware.
bool settings_manager_converter_active(void);

#ifdef __unittest_env__
void settings_manager_set_converter_active_for_test(bool active);
#endif

// Returns the client-facing error message when request_json tries to enable a stock port mode
// (tcp_bridge, passive, repeater) or io_bus=true while the converter is active; NULL otherwise.
// Does not modify the request.
const char *settings_manager_forbidden_stock_config_error(const cJSON *request_json);

// Writes the only stock configuration allowed beside the converter into NVS:
// rs485_N.port_mode=disabled and io_bus=false. Used after a factory reset so the reset cannot
// switch the stock bridge or the built-in MIO bus on.
esp_err_t settings_manager_force_converter_safe_stock_config(void);
