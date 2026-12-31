#ifndef FLEXEM2MODBUS_APP_H
#define FLEXEM2MODBUS_APP_H

#include <esp_err.h>
#include <esp_http_server.h>

#ifdef __cplusplus
extern "C" {
#endif

// Runtime glue between the platform-neutral converter modules (flexem_master,
// modbus_rtu, modbus_tcp_server, modbus_map, config, nvs_config, web_api) and
// the ESP-IDF runtime: NVS config, UART drivers, FreeRTOS tasks, the snapshot
// mutex, the task watchdog and the stock httpd/tcp_server/mio_control pieces.
//
// flexem2modbus_app_init() is called once from app_main() after http_server_init()
// and before port_manager_init(): it must claim both RS-485 ports (and disable
// the built-in MIO) before the stock bridge brings them up, otherwise the two
// would fight over UART1/UART2.
//
// flexem2modbus_app_register_http() is called from http_server.c next to the
// other handler registrations; it wires the converter REST routes plus the
// live-status source and the on-the-fly apply callback.

// Initialise the converter runtime. Idempotent: a second call is a no-op.
esp_err_t flexem2modbus_app_init(void);

// Register the /api/* handlers on the running stock httpd.
esp_err_t flexem2modbus_app_register_http(httpd_handle_t server);

#ifdef __cplusplus
}
#endif

#endif // FLEXEM2MODBUS_APP_H
