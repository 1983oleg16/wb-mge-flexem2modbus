#ifndef NVS_CONFIG_H
#define NVS_CONFIG_H

#include <esp_err.h>

#include "config.h"

#ifdef __cplusplus
extern "C" {
#endif

// Thin NVS adapter for the converter configuration blob (flexem2modbus_plan.md
// §11 / §1.5). Serializes converter_config_t with config_serialize() and stores
// it as one blob under a dedicated namespace, mirroring the stock nv_storage.c
// style (open / get|set / commit / close). Host unit tests do not cover this
// file: it requires ESP-IDF (nvs.h).
//
// The blob key is NVS_CONFIG_KEY in namespace NVS_CONFIG_NAMESPACE.

// Load the configuration from NVS. When the blob is absent, too short, has a bad
// header/version/CRC, or holds out-of-range fields, the caller gets the defaults
// and the defaults are written back to NVS so the next load is cheap. Returns
// ESP_OK on a successful load (or a successful fallback-to-defaults write), or
// the first failing esp_err_t otherwise.
esp_err_t nvs_config_load(converter_config_t *c);

// Serialize `c` and write it to NVS. Returns ESP_OK on success or the failing
// esp_err_t (invalid argument / NVS open/set/commit error).
esp_err_t nvs_config_save(const converter_config_t *c);

// Erase the blob key (factory reset, flexem2modbus_plan.md §11). An absent key
// is reported as success. Returns ESP_OK or the failing esp_err_t.
esp_err_t nvs_config_reset(void);

#ifdef __cplusplus
}
#endif

#endif // NVS_CONFIG_H
