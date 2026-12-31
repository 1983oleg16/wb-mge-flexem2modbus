#include "flexem2modbus_app.h"

#include <stdio.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "board_pins.h"
#include "mio_control.h"
#include "setting_items.h"

#include "bridge/mbtcp_reasm.h"
#include "bridge/tcp_server.h"

#include "config.h"
#include "flexem_master.h"
#include "modbus_map.h"
#include "modbus_rtu.h"
#include "modbus_tcp_server.h"
#include "nvs_config.h"
#include "snapshot.h"
#include "web_api.h"

// UART ports the converter owns. RS485-1 (UART1) drives the Flexem ASCII master,
// RS485-2 (UART2) is the read-only Modbus RTU slave. The pin mapping comes from
// board_pins.h (mge_v3: TX10/RX9/DE4 and TX14/RX12/DE15).
#define FLEXEM2MODBUS_UART_FLEXEM (UART_NUM_1)
#define FLEXEM2MODBUS_UART_RTU    (UART_NUM_2)

#define FLEXEM2MODBUS_UART_RX_BUF (256)
#define FLEXEM2MODBUS_UART_TX_BUF (256)

// Inter-byte gap used to delimit a complete RTU frame (QEMU does not model the
// real 3.5-character silent interval, see bridge/serial.c).
#define FLEXEM2MODBUS_RTU_CHAR_TIMEOUT_MS (5)

// Maximum Modbus ADU sizes. RTU: 1 addr + 253 PDU + 2 CRC; TCP/MBAP: 7 header + 253.
#define FLEXEM2MODBUS_RTU_RX_CAP   (256)
#define FLEXEM2MODBUS_RTU_RESP_CAP (256)
#define FLEXEM2MODBUS_TCP_RESP_CAP (260)

#define FLEXEM2MODBUS_TASK_STACK (4096)
#define FLEXEM2MODBUS_TASK_PRIO  (5)

#define FLEXEM2MODBUS_TCP_RECONCILE_MS (1000)

static const char *TAG = "flexem2modbus";

// ---------------------------------------------------------------------------
// Runtime state
// ---------------------------------------------------------------------------

static converter_config_t s_cfg;
static flexem_master_config_t s_master_cfg;
static modbus_map_config_t s_map_cfg;
static modbus_map_diag_t s_diag;

// The master task owns these two and poll()s into them; the published copies
// below are what every consumer reads under the snapshot mutex.
static snapshot_t s_master_snapshot = {.stale = true};
static flexem_master_status_t s_master_status;
static snapshot_t s_shared_snapshot = {.stale = true};
static flexem_master_status_t s_shared_status;

static flexem_uart_t s_flexem_uart;
static SemaphoreHandle_t s_snapshot_mutex;

static TaskHandle_t s_tcp_task_handle;

static tcp_desc_t *s_tcp_desc;
static mbtcp_reasm_t s_tcp_reasm;
static uint16_t s_tcp_port;
static uint8_t s_tcp_clients;

// Set once app_init() has finished. The apply callback uses it to decide whether
// the UART/TCP resources are live yet (the httpd registers it before app_init()).
static bool s_initialized;

// ---------------------------------------------------------------------------
// Task watchdog. In the QEMU build the TWDT is compiled in but not initialised
// (sdkconfig.qemu.extra sets CONFIG_ESP_TASK_WDT_INIT=n to avoid spurious resets
// from the emulated idle-task timing), so feeding it is a no-op there.
// ---------------------------------------------------------------------------

#if QEMU_BUILD
static void flexem2modbus_twdt_add(void)
{
}
static void flexem2modbus_twdt_feed(void)
{
}
#else
static void flexem2modbus_twdt_add(void)
{
    (void)esp_task_wdt_add(NULL);
}
static void flexem2modbus_twdt_feed(void)
{
    (void)esp_task_wdt_reset();
}
#endif

// ---------------------------------------------------------------------------
// Clocks, version
// ---------------------------------------------------------------------------

static uint32_t flexem2modbus_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

static uint32_t flexem2modbus_uptime_seconds(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000000LL);
}

// Register 105 / web "version" code. The plan does not pin a format; pack the
// firmware major/minor from FIRMWARE_VERSION ("M.m.p") as (major << 8) | minor.
static uint16_t flexem2modbus_version_code(void)
{
    unsigned major = 0u;
    unsigned minor = 0u;

    (void)sscanf(FIRMWARE_VERSION, "%u.%u", &major, &minor);
    return (uint16_t)(((major & 0xFFu) << 8) | (minor & 0xFFu));
}

// ---------------------------------------------------------------------------
// Config -> runtime mapping
// ---------------------------------------------------------------------------

static uart_parity_t flexem2modbus_map_parity(uint8_t parity)
{
    switch (parity) {
    case CONFIG_PARITY_EVEN:
        return UART_PARITY_EVEN;
    case CONFIG_PARITY_ODD:
        return UART_PARITY_ODD;
    default:
        return UART_PARITY_DISABLE;
    }
}

static uart_stop_bits_t flexem2modbus_map_stop(uint8_t stop)
{
    return (stop == 2u) ? UART_STOP_BITS_2 : UART_STOP_BITS_1;
}

// Apply the line format (baud, parity, stop bits; data bits are always 8) to a
// live UART. Used both by the apply-config hook and by the app init.
static void flexem2modbus_uart_apply_line(uart_port_t port, uint32_t baud, uint8_t parity, uint8_t stop)
{
    uart_config_t uart_config = {
        .baud_rate = (int)baud,
        .data_bits = UART_DATA_8_BITS,
        .parity = flexem2modbus_map_parity(parity),
        .stop_bits = flexem2modbus_map_stop(stop),
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    (void)uart_param_config(port, &uart_config);
}

// Rebuild the derived Modbus map config, the master timings and the diagnostics
// from s_cfg. Note the addr_shift sign inversion required by §5.1 / P4: the
// config stores {-1, 0} while modbus_map subtracts addr_shift, so -1 maps to +1.
static void flexem2modbus_derive_from_config(void)
{
    s_map_cfg.strict = (s_cfg.modbus_undefined_policy == CONFIG_POLICY_STRICT);
    s_map_cfg.word_swap = (s_cfg.modbus_word_order == CONFIG_WORD_ORDER_CDAB);
    s_map_cfg.addr_shift = (s_cfg.modbus_addr_shift == -1) ? 1u : 0u;

    s_master_cfg.timeout_ms = s_cfg.flexem_timeout_ms;
    s_master_cfg.retries = s_cfg.flexem_retries;
    s_master_cfg.grace_ms = s_cfg.flexem_grace_ms;

    s_diag.mio_not_disabled = false;   // MIO is disabled by this module
    s_diag.config_invalid = false;     // nvs_config_load() always yields a valid config
    s_diag.version_code = flexem2modbus_version_code();
}

// ---------------------------------------------------------------------------
// UART
// ---------------------------------------------------------------------------

// Install the UART driver in blocking mode (no event queue / event task), so the
// converter's own read/write callbacks are the only consumers of the ring buffer.
// Mirrors bridge/serial.c: half-duplex on hardware, plain UART under QEMU.
static esp_err_t flexem2modbus_uart_init(uart_port_t port, int tx_pin, int rx_pin, int dir_pin,
                                         uint32_t baud, uart_parity_t parity, uart_stop_bits_t stop_bits)
{
    esp_err_t err;
    uart_config_t uart_config = {
        .baud_rate = (int)baud,
        .data_bits = UART_DATA_8_BITS,
        .parity = parity,
        .stop_bits = stop_bits,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    err = uart_driver_install(port, FLEXEM2MODBUS_UART_RX_BUF, FLEXEM2MODBUS_UART_TX_BUF, 0, NULL, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_driver_install(%d) failed: %s", (int)port, esp_err_to_name(err));
        return err;
    }
    err = uart_param_config(port, &uart_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_param_config(%d) failed: %s", (int)port, esp_err_to_name(err));
        uart_driver_delete(port);
        return err;
    }
    err = uart_set_pin(port, tx_pin, rx_pin, dir_pin, UART_PIN_NO_CHANGE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_set_pin(%d) failed: %s", (int)port, esp_err_to_name(err));
        uart_driver_delete(port);
        return err;
    }
#if QEMU_BUILD
    // QEMU does not implement RS485 half-duplex; see bridge/serial.c.
    err = uart_set_mode(port, UART_MODE_UART);
#else
    err = uart_set_mode(port, UART_MODE_RS485_HALF_DUPLEX);
#endif
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_set_mode(%d) failed: %s", (int)port, esp_err_to_name(err));
        uart_driver_delete(port);
        return err;
    }
    return ESP_OK;
}

static int flexem2modbus_uart_write(const uint8_t *data, size_t len)
{
    // Drop any stale bytes left in the RX ring from a previous timed-out exchange,
    // so the response read next belongs to this request.
    uart_flush_input(FLEXEM2MODBUS_UART_FLEXEM);
    int written = uart_write_bytes(FLEXEM2MODBUS_UART_FLEXEM, (const char *)data, len);
    if (written != (int)len) {
        return -1;
    }
    return written;
}

// Cap on a single blocking UART read so the master task keeps feeding the task
// watchdog. flexem_timeout_ms may reach 5000 ms and flexem_master_poll() retries
// each block, which could otherwise block without a TWDT feed for tens of
// seconds. Chunked reads preserve the read() contract: the first chunk that
// yields bytes is returned immediately (the parser rejects short/corrupt frames
// and the retry logic handles them); a zero-byte chunk keeps waiting until
// timeout_ms is exhausted.
#define FLEXEM2MODBUS_UART_READ_CHUNK_MS (1000u)

static int flexem2modbus_uart_read(uint8_t *buf, size_t cap, uint32_t timeout_ms)
{
    size_t total = 0u;
    uint32_t remaining_ms = timeout_ms;

    while (total < cap) {
        uint32_t chunk_ms = remaining_ms;
        int n;

        if (chunk_ms > FLEXEM2MODBUS_UART_READ_CHUNK_MS) {
            chunk_ms = FLEXEM2MODBUS_UART_READ_CHUNK_MS;
        }
        if (chunk_ms == 0u) {
            break;
        }

        n = uart_read_bytes(FLEXEM2MODBUS_UART_FLEXEM, buf + total, cap - total,
                            pdMS_TO_TICKS(chunk_ms));
        flexem2modbus_twdt_feed();

        if (n > 0) {
            total += (size_t)n;
            return (int)total;
        }
        if (n < 0) {
            return n;
        }

        // Zero bytes: keep waiting until the overall timeout elapses.
        remaining_ms -= chunk_ms;
    }

    return (int)total;
}

// ---------------------------------------------------------------------------
// Snapshot access (producer: master task; consumers: RTU/TCP/http)
// ---------------------------------------------------------------------------

static void flexem2modbus_snapshot_copy(snapshot_t *snap, flexem_master_status_t *st)
{
    if (s_snapshot_mutex != NULL) {
        xSemaphoreTake(s_snapshot_mutex, portMAX_DELAY);
    }
    *snap = s_shared_snapshot;
    *st = s_shared_status;
    if (s_snapshot_mutex != NULL) {
        xSemaphoreGive(s_snapshot_mutex);
    }
}

static void flexem2modbus_get_diag(modbus_map_diag_t *diag)
{
    *diag = s_diag;
    diag->uptime_seconds = flexem2modbus_uptime_seconds();
}

static void flexem2modbus_build_view(snapshot_t *snap, flexem_master_status_t *st, modbus_map_diag_t *diag)
{
    flexem2modbus_snapshot_copy(snap, st);
    flexem2modbus_get_diag(diag);
}

// ---------------------------------------------------------------------------
// Tasks
// ---------------------------------------------------------------------------

// Cap on a single vTaskDelay() so the master task keeps feeding the task
// watchdog between poll cycles. flexem_poll_ms may reach 60000 ms, which would
// otherwise leave the TWDT unfed for that whole gap. Sleep in bounded chunks,
// feeding after each one.
#define FLEXEM2MODBUS_DELAY_CHUNK_MS (5000u)

static void flexem2modbus_delay_feed(uint32_t delay_ms)
{
    uint32_t remaining_ms = delay_ms;

    while (remaining_ms > 0u) {
        uint32_t chunk_ms = remaining_ms;

        if (chunk_ms > FLEXEM2MODBUS_DELAY_CHUNK_MS) {
            chunk_ms = FLEXEM2MODBUS_DELAY_CHUNK_MS;
        }
        vTaskDelay(pdMS_TO_TICKS(chunk_ms));
        flexem2modbus_twdt_feed();
        remaining_ms -= chunk_ms;
    }
}

static void flexem2modbus_master_task(void *arg)
{
    (void)arg;
    flexem2modbus_twdt_add();

    while (1) {
        // One poll cycle blocks up to (retries + 1) * timeout_ms per block; the
        // feed_watchdog hook runs inside flexem_master_poll() too.
        (void)flexem_master_poll(&s_master_snapshot, &s_flexem_uart, &s_master_cfg, &s_master_status);

        if (s_snapshot_mutex != NULL) {
            xSemaphoreTake(s_snapshot_mutex, portMAX_DELAY);
        }
        s_shared_snapshot = s_master_snapshot;
        s_shared_status = s_master_status;
        if (s_snapshot_mutex != NULL) {
            xSemaphoreGive(s_snapshot_mutex);
        }

        flexem2modbus_twdt_feed();
        flexem2modbus_delay_feed(s_cfg.flexem_poll_ms);
    }
}

// Read one RTU frame delimited by a short inter-byte gap. Returns the byte count.
static int flexem2modbus_rtu_read_frame(uint8_t *buf, size_t cap)
{
    size_t total = 0u;

    while (total < cap) {
        int n = uart_read_bytes(FLEXEM2MODBUS_UART_RTU, buf + total, cap - total,
                                pdMS_TO_TICKS(FLEXEM2MODBUS_RTU_CHAR_TIMEOUT_MS));
        if (n <= 0) {
            break;
        }
        total += (size_t)n;
    }
    return (int)total;
}

static void flexem2modbus_rtu_task(void *arg)
{
    (void)arg;
    uint8_t rx[FLEXEM2MODBUS_RTU_RX_CAP];
    uint8_t resp[FLEXEM2MODBUS_RTU_RESP_CAP];

    flexem2modbus_twdt_add();

    while (1) {
        flexem2modbus_twdt_feed();

        int len = flexem2modbus_rtu_read_frame(rx, sizeof(rx));
        if (len < MODBUS_RTU_MIN_FRAME_LEN) {
            vTaskDelay(pdMS_TO_TICKS(1));
            continue;
        }

        snapshot_t snap;
        flexem_master_status_t st;
        modbus_map_diag_t diag;
        flexem2modbus_build_view(&snap, &st, &diag);

        int resp_len = modbus_rtu_handle_frame(s_cfg.modbus_slave_id, rx, (size_t)len,
                                               &snap, &st, &diag, &s_map_cfg, resp, sizeof(resp));
        if (resp_len > 0) {
            (void)uart_write_bytes(FLEXEM2MODBUS_UART_RTU, (const char *)resp, (size_t)resp_len);
        }
    }
}

// Modbus TCP: one complete MBAP frame -> modbus_tcp_handle_mbap() -> reply. Runs
// on the connection's receiver task, which owns `sock`, so the bare
// tcp_server_send() is safe (the descriptor comes through user_ctx, so a restart
// never hands a stale global to a receiver of the previous server).
static bool flexem2modbus_tcp_on_frame(void *user_ctx, int sock, const uint8_t *frame, size_t len)
{
    tcp_desc_t *desc = (tcp_desc_t *)user_ctx;
    uint8_t resp[FLEXEM2MODBUS_TCP_RESP_CAP];
    snapshot_t snap;
    flexem_master_status_t st;
    modbus_map_diag_t diag;

    flexem2modbus_build_view(&snap, &st, &diag);

    int resp_len = modbus_tcp_handle_mbap(frame, len, &snap, &st, &diag, &s_map_cfg,
                                          s_cfg.modbus_slave_id, resp, sizeof(resp));
    if (resp_len > 0) {
        (void)tcp_server_send(desc, sock, resp, (size_t)resp_len);
    }
    return resp_len > 0;
}

static void flexem2modbus_tcp_recv(tcp_desc_t *desc, int sock, uint8_t *data, size_t len)
{
    int fed = mbtcp_reasm_feed(&s_tcp_reasm, sock, data, len, flexem2modbus_tcp_on_frame, (void *)desc);
    if (fed == MBTCP_REASM_NO_SLOT) {
        ESP_LOGW(TAG, "TCP reassembly table full for sock=%d", sock);
    }
}

static void flexem2modbus_tcp_close(tcp_desc_t *desc, int sock)
{
    (void)desc;
    mbtcp_reasm_close(&s_tcp_reasm, sock);
}

static esp_err_t flexem2modbus_tcp_start(uint16_t port, uint8_t max_clients)
{
    esp_err_t err;

    if (!mbtcp_reasm_init(&s_tcp_reasm, TAG)) {
        ESP_LOGE(TAG, "failed to init TCP reassembly");
        return ESP_ERR_NO_MEM;
    }

    err = tcp_server_init((int)port, flexem2modbus_tcp_recv, &s_tcp_desc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "tcp_server_init(%u) failed: %s", (unsigned)port, esp_err_to_name(err));
        mbtcp_reasm_deinit(&s_tcp_reasm);
        return err;
    }

    s_tcp_desc->close_handler = flexem2modbus_tcp_close;
    tcp_server_set_max_connections(s_tcp_desc, (uint32_t)max_clients);
    s_tcp_port = port;
    s_tcp_clients = max_clients;

    ESP_LOGI(TAG, "Modbus TCP server listening on port %u (max %u clients)",
             (unsigned)port, (unsigned)max_clients);
    return ESP_OK;
}

static void flexem2modbus_tcp_stop(void)
{
    if (s_tcp_desc != NULL) {
        tcp_server_deinit(s_tcp_desc);   // joins the acceptor + receiver tasks
        s_tcp_desc = NULL;
    }
    mbtcp_reasm_deinit(&s_tcp_reasm);
}

// Bring the TCP listener in line with the current config (re-bind on port/client
// changes, retry a failed boot bind).
static void flexem2modbus_tcp_reconcile(void)
{
    uint16_t want_port = s_cfg.modbus_tcp_port;
    uint8_t want_clients = s_cfg.modbus_tcp_clients;

    if ((s_tcp_desc != NULL) && (want_port == s_tcp_port) && (want_clients == s_tcp_clients)) {
        return;
    }

    flexem2modbus_tcp_stop();
    if (flexem2modbus_tcp_start(want_port, want_clients) != ESP_OK) {
        ESP_LOGW(TAG, "Modbus TCP server not running (will retry)");
    }
}

static void flexem2modbus_tcp_server_task(void *arg)
{
    (void)arg;
    flexem2modbus_twdt_add();

    flexem2modbus_tcp_reconcile();

    while (1) {
        flexem2modbus_twdt_feed();
        // Wake on an apply-callback notification, or every second to feed the
        // watchdog and to retry a failed bind.
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(FLEXEM2MODBUS_TCP_RECONCILE_MS));
        flexem2modbus_tcp_reconcile();
    }
}

// ---------------------------------------------------------------------------
// web_api hooks
// ---------------------------------------------------------------------------

static void flexem2modbus_status_provider(snapshot_t *snap, flexem_master_status_t *st,
                                          uint32_t *uptime, uint16_t *version)
{
    modbus_map_diag_t diag;

    flexem2modbus_build_view(snap, st, &diag);
    *uptime = diag.uptime_seconds;
    *version = diag.version_code;
}

static void flexem2modbus_apply_config(const converter_config_t *c)
{
    s_cfg = *c;
    flexem2modbus_derive_from_config();

    if (!s_initialized) {
        // app_init() has not run yet; it will load this config from NVS and
        // bring the UARTs/TCP server up from scratch.
        return;
    }

    // Re-apply the Flexem link line parameters on the live UART.
    flexem2modbus_uart_apply_line(FLEXEM2MODBUS_UART_FLEXEM, s_cfg.flexem_baud,
                                  s_cfg.flexem_parity, s_cfg.flexem_stop);

    // Re-apply the Modbus RTU slave line parameters on the live UART.
    flexem2modbus_uart_apply_line(FLEXEM2MODBUS_UART_RTU, s_cfg.rtu_baud,
                                  s_cfg.rtu_parity, s_cfg.rtu_stop);

    // Ask the TCP server task to re-bind if the port / client limit changed.
    if (s_tcp_task_handle != NULL) {
        (void)xTaskNotify(s_tcp_task_handle, 0u, eNoAction);
    }
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

esp_err_t flexem2modbus_app_init(void)
{
    esp_err_t err;

    if (s_initialized) {
        return ESP_OK;
    }

    // 1. Converter configuration (falls back to defaults + writes them back).
    err = nvs_config_load(&s_cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "nvs_config_load failed (%s); using defaults", esp_err_to_name(err));
        config_set_defaults(&s_cfg);
    }

    // 2. Disable the built-in MIO (P10=0) and free both RS-485 ports from the
    //    stock bridge. These keys are written before port_manager_init() runs
    //    (it reads them in app_main's wait-for-network loop), so the stock
    //    bridge never opens UART1/UART2. update_io_bus_control() ran earlier in
    //    app_main with the default io_bus=true; the explicit call below turns
    //    the MIO off immediately, and the NVS write keeps it off across the
    //    settings paths.
    (void)mio_control_io_bus_onoff(false);
    (void)setting_items_save_bool(KEY_IO_BUS_ENABLED, false);
    (void)setting_items_save(KEY_PORT_MODE1, PORT_MODE_DISABLED_STR);
    (void)setting_items_save(KEY_PORT_MODE2, PORT_MODE_DISABLED_STR);

    // 3. Derived runtime state and the master's UART/time/watchdog callbacks.
    snapshot_init(&s_master_snapshot);
    snapshot_init(&s_shared_snapshot);
    flexem_master_init_defaults(&s_master_cfg, &s_master_status);
    s_master_cfg.feed_watchdog = flexem2modbus_twdt_feed;
    s_master_cfg.now_ms = flexem2modbus_now_ms;
    flexem2modbus_derive_from_config();

    s_flexem_uart.write = flexem2modbus_uart_write;
    s_flexem_uart.read = flexem2modbus_uart_read;

    // 4. Snapshot mutex (producer = master task, consumers = RTU/TCP/http).
    s_snapshot_mutex = xSemaphoreCreateMutex();
    if (s_snapshot_mutex == NULL) {
        ESP_LOGE(TAG, "failed to create snapshot mutex");
        return ESP_ERR_NO_MEM;
    }

    // 5. UART drivers: RS485-1 (Flexem master) and RS485-2 (Modbus RTU slave).
    err = flexem2modbus_uart_init(FLEXEM2MODBUS_UART_FLEXEM, SERIAL_OUTPUT_PIN_1, SERIAL_INPUT_PIN_1, SERIAL_IO_PIN_1,
                                  s_cfg.flexem_baud, flexem2modbus_map_parity(s_cfg.flexem_parity),
                                  flexem2modbus_map_stop(s_cfg.flexem_stop));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Flexem UART init failed: %s", esp_err_to_name(err));
        return err;
    }
    err = flexem2modbus_uart_init(FLEXEM2MODBUS_UART_RTU, SERIAL_OUTPUT_PIN_2, SERIAL_INPUT_PIN_2, SERIAL_IO_PIN_2,
                                  s_cfg.rtu_baud, flexem2modbus_map_parity(s_cfg.rtu_parity),
                                  flexem2modbus_map_stop(s_cfg.rtu_stop));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "RTU UART init failed: %s", esp_err_to_name(err));
        return err;
    }

    // 6. Converter tasks.
    if (xTaskCreate(flexem2modbus_master_task, "flexem_master", FLEXEM2MODBUS_TASK_STACK, NULL,
                    FLEXEM2MODBUS_TASK_PRIO, NULL) != pdPASS) {
        ESP_LOGE(TAG, "failed to create flexem master task");
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(flexem2modbus_rtu_task, "modbus_rtu", FLEXEM2MODBUS_TASK_STACK, NULL,
                    FLEXEM2MODBUS_TASK_PRIO, NULL) != pdPASS) {
        ESP_LOGE(TAG, "failed to create RTU slave task");
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(flexem2modbus_tcp_server_task, "modbus_tcp", FLEXEM2MODBUS_TASK_STACK, NULL,
                    FLEXEM2MODBUS_TASK_PRIO, &s_tcp_task_handle) != pdPASS) {
        ESP_LOGE(TAG, "failed to create Modbus TCP task");
        return ESP_ERR_NO_MEM;
    }

    s_initialized = true;
    ESP_LOGI(TAG, "converter runtime initialized (flexem_baud=%lu, rtu_baud=%lu, slave_id=%u, tcp_port=%u)",
             (unsigned long)s_cfg.flexem_baud, (unsigned long)s_cfg.rtu_baud,
             (unsigned)s_cfg.modbus_slave_id, (unsigned)s_cfg.modbus_tcp_port);
    return ESP_OK;
}

esp_err_t flexem2modbus_app_register_http(httpd_handle_t server)
{
    web_api_set_status_source(flexem2modbus_status_provider);
    web_api_set_apply_callback(flexem2modbus_apply_config);

    return web_api_register(server);
}
