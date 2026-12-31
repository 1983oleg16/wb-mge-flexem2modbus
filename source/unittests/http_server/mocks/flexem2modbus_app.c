#include "flexem2modbus_app.h"

// Host stub: the converter runtime is not exercised by the http_server unit
// tests, so both entry points collapse to a no-op returning ESP_OK.
esp_err_t flexem2modbus_app_init(void)
{
    return ESP_OK;
}

esp_err_t flexem2modbus_app_register_http(httpd_handle_t server)
{
    (void)server;
    return ESP_OK;
}
