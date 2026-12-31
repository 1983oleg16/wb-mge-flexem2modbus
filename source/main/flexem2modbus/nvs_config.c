#include "nvs_config.h"

#include <string.h>

#include <esp_log.h>
#include "nvs.h"

// Log tag and NVS namespace/key, in the same style as stock nv_storage.c. The
// converter keeps its own namespace so the blob never collides with the stock
// "storage" namespace (which stores strings via nvs_write_str/nvs_read_str).
static const char *TAG = "nvs_config";
static const char *NVS_CONFIG_NAMESPACE = "flexem2modbus";
static const char *NVS_CONFIG_KEY = "conv_cfg";

// Serialize `c` and write the blob, committing before closing. Used by both save
// and the load fallback path.
static esp_err_t nvs_config_write(const converter_config_t *c)
{
    uint8_t blob[CONFIG_BLOB_SIZE];
    size_t blob_len = sizeof(blob);
    nvs_handle_t nvs_handle;
    esp_err_t ret;

    if (config_serialize(c, blob, &blob_len, sizeof(blob)) != 0) {
        ESP_LOGE(TAG, "Failed to serialize converter config");
        return ESP_ERR_INVALID_ARG;
    }

    ret = nvs_open(NVS_CONFIG_NAMESPACE, NVS_READWRITE, &nvs_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to open NVS handle: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = nvs_set_blob(nvs_handle, NVS_CONFIG_KEY, blob, blob_len);
    if (ret == ESP_OK) {
        ret = nvs_commit(nvs_handle);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to commit NVS: %s", esp_err_to_name(ret));
        }
    } else {
        ESP_LOGE(TAG, "Failed to write blob %s: %s", NVS_CONFIG_KEY, esp_err_to_name(ret));
    }

    nvs_close(nvs_handle);
    return ret;
}

esp_err_t nvs_config_load(converter_config_t *c)
{
    nvs_handle_t nvs_handle;
    esp_err_t ret;
    size_t required_size = 0;
    uint8_t blob[CONFIG_BLOB_SIZE];

    if (c == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    ret = nvs_open(NVS_CONFIG_NAMESPACE, NVS_READONLY, &nvs_handle);
    if (ret != ESP_OK) {
        // No namespace yet: first boot. Write defaults and report the write
        // result so the caller knows whether persistence is healthy.
        config_set_defaults(c);
        return nvs_config_write(c);
    }

    ret = nvs_get_blob(nvs_handle, NVS_CONFIG_KEY, NULL, &required_size);
    if ((ret != ESP_OK) ||
        ((required_size != CONFIG_BLOB_SIZE) && (required_size != CONFIG_BLOB_SIZE_V1))) {
        nvs_close(nvs_handle);
        config_set_defaults(c);
        return nvs_config_write(c);
    }

    ret = nvs_get_blob(nvs_handle, NVS_CONFIG_KEY, blob, &required_size);
    nvs_close(nvs_handle);
    if (ret != ESP_OK) {
        config_set_defaults(c);
        return nvs_config_write(c);
    }

    if (config_parse(blob, required_size, c) != 0) {
        ESP_LOGW(TAG, "Stored converter config is corrupt, restoring defaults");
        config_set_defaults(c);
        return nvs_config_write(c);
    }
    if (required_size != CONFIG_BLOB_SIZE) {
        // Migrate a version 1 blob to the current layout, keeping all stored fields.
        return nvs_config_write(c);
    }

    return ESP_OK;
}

esp_err_t nvs_config_save(const converter_config_t *c)
{
    if (c == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return nvs_config_write(c);
}

esp_err_t nvs_config_reset(void)
{
    nvs_handle_t nvs_handle;
    esp_err_t ret;

    ret = nvs_open(NVS_CONFIG_NAMESPACE, NVS_READWRITE, &nvs_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to open NVS handle: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = nvs_erase_key(nvs_handle, NVS_CONFIG_KEY);
    if (ret == ESP_ERR_NVS_NOT_FOUND) {
        // Nothing to erase: an absent key is not an error (stock style).
        ESP_LOGD(TAG, "Key %s not found in NVS, nothing to erase", NVS_CONFIG_KEY);
        nvs_close(nvs_handle);
        return ESP_OK;
    }
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to erase key %s: %s", NVS_CONFIG_KEY, esp_err_to_name(ret));
        nvs_close(nvs_handle);
        return ret;
    }

    ret = nvs_commit(nvs_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to commit NVS: %s", esp_err_to_name(ret));
    } else {
        ESP_LOGD(TAG, "Erased key %s", NVS_CONFIG_KEY);
    }

    nvs_close(nvs_handle);
    return ret;
}
