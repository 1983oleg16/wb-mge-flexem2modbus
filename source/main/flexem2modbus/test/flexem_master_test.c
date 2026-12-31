#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../flexem_frame.h"
#include "../flexem_master.h"
#include "../snapshot.h"

// Host unit test for the flexem_master module. Build and run (from main/flexem2modbus):
//   gcc -std=c11 -Wall -Wextra -Werror -I. flexem_master.c test/flexem_master_test.c
//       flexem_frame.c snapshot.c -o test/flexem_master_test
//   test/flexem_master_test

static int g_failures;

static void check(bool cond, const char *name)
{
    if (cond) {
        printf("ok:   %s\n", name);
    } else {
        printf("FAIL: %s\n", name);
        g_failures++;
    }
}

static void check_float(float actual, float expected, float eps, const char *name)
{
    float d = actual - expected;

    if (d < 0.0f) {
        d = -d;
    }
    if (d <= eps) {
        printf("ok:   %s\n", name);
    } else {
        printf("FAIL: %s (got %.6f, want %.6f)\n", name, (double)actual, (double)expected);
        g_failures++;
    }
}

static void pack_float_le(uint8_t *p, float v)
{
    uint32_t raw;

    memcpy(&raw, &v, sizeof(raw));
    p[0] = (uint8_t)(raw & 0xFFu);
    p[1] = (uint8_t)((raw >> 8) & 0xFFu);
    p[2] = (uint8_t)((raw >> 16) & 0xFFu);
    p[3] = (uint8_t)((raw >> 24) & 0xFFu);
}

// ASCII hex helpers (test-local).
static uint8_t hex_hi(uint8_t b)
{
    uint8_t n = (uint8_t)(b >> 4);

    if (n < 10U) {
        return (uint8_t)('0' + n);
    }
    return (uint8_t)('A' + (n - 10U));
}

static uint8_t hex_lo(uint8_t b)
{
    uint8_t n = (uint8_t)(b & 0x0FU);

    if (n < 10U) {
        return (uint8_t)('0' + n);
    }
    return (uint8_t)('A' + (n - 10U));
}

// Scripted mock UART. `base_kind` is what read() answers normally; the first
// `fail_next` reads are answered with `fail_kind` instead.
enum {
    MOCK_KIND_OK = 0,
    MOCK_KIND_TIMEOUT,
    MOCK_KIND_ERROR,
    MOCK_KIND_BAD_CRC,
    MOCK_KIND_BAD_BODY,
};

#define MOCK_MAX_WRITES 8

// Number of hex chars in the address field of a read request (bytes 2..7).
#define TEST_FRAME_ADDR_LEN 6U

struct mock_state {
    uint8_t base_kind;
    uint8_t fail_kind;
    uint32_t fail_next;
    uint32_t write_calls;
    uint32_t read_calls;
    uint32_t watchdog_calls;
    uint16_t last_addr;
    uint8_t tx[MOCK_MAX_WRITES][FLEXEM_READ_FRAME_LEN];
    size_t tx_len[MOCK_MAX_WRITES];
};

static struct mock_state g_mock;

// Injected monotonic clock value and the fixed Flexem block payloads.
static uint32_t g_now_ms;
static uint8_t g_measure[SNAPSHOT_BLOCK_MEASURE_LEN];
static uint8_t g_setpoint[SNAPSHOT_BLOCK_SETPOINT_LEN];
static uint8_t g_alarm[SNAPSHOT_BLOCK_ALARM_LEN];

static uint32_t fake_now_ms(void)
{
    return g_now_ms;
}

static void fake_watchdog(void)
{
    g_mock.watchdog_calls++;
}

static void mock_init_data(void)
{
    memset(g_measure, 0, sizeof(g_measure));
    memset(g_setpoint, 0, sizeof(g_setpoint));
    memset(g_alarm, 0, sizeof(g_alarm));

    pack_float_le(&g_measure[SNAPSHOT_OFF_CO2], 0.08f);
    pack_float_le(&g_measure[SNAPSHOT_OFF_ENV_TEMP], 21.2f);
    pack_float_le(&g_measure[SNAPSHOT_OFF_CHAMBER_TEMP], 37.0f);
    pack_float_le(&g_setpoint[SNAPSHOT_OFF_SETPOINT_TEMP], 37.0f);
    pack_float_le(&g_setpoint[SNAPSHOT_OFF_SETPOINT_CO2], 5.0f);

    g_alarm[0] |= 0x01U;   // M200 door open
    g_alarm[12] |= 0x10U;  // M300 -> alarm 2301 (bit 4)
    g_alarm[25] |= 0x04U;  // M402 -> alarm 2403 (bit 2)
}

static int mock_build_response(uint16_t addr, uint8_t *out, size_t cap)
{
    const uint8_t *data;
    size_t data_len;
    size_t i;
    size_t pos = 0U;
    uint8_t cs;

    if (addr == SNAPSHOT_BLOCK_MEASURE_ADDR) {
        data = g_measure;
        data_len = sizeof(g_measure);
    } else if (addr == SNAPSHOT_BLOCK_SETPOINT_ADDR) {
        data = g_setpoint;
        data_len = sizeof(g_setpoint);
    } else if (addr == SNAPSHOT_BLOCK_ALARM_ADDR) {
        data = g_alarm;
        data_len = sizeof(g_alarm);
    } else {
        return 0;
    }

    if (cap < (2U * data_len) + 4U) {
        return 0;
    }

    out[pos++] = 0x02;
    for (i = 0U; i < data_len; i++) {
        out[pos++] = hex_hi(data[i]);
        out[pos++] = hex_lo(data[i]);
    }
    cs = flexem_frame_checksum(out + 1, pos - 1U);
    out[pos++] = 0x03;
    out[pos++] = hex_hi(cs);
    out[pos++] = hex_lo(cs);
    return (int)pos;
}

static int hex_nibble(uint8_t c)
{
    if ((c >= '0') && (c <= '9')) {
        return (int)(c - '0');
    }
    if ((c >= 'A') && (c <= 'F')) {
        return (int)(c - 'A') + 10;
    }
    if ((c >= 'a') && (c <= 'f')) {
        return (int)(c - 'a') + 10;
    }
    return -1;
}

// Decode the 24-bit address from a read request frame (bytes 2..7, 6 hex chars).
static uint16_t decode_addr(const uint8_t *tx)
{
    uint16_t addr = 0U;
    int i;

    for (i = 0; i < 6; i++) {
        addr = (uint16_t)((addr << 4) | (uint16_t)hex_nibble(tx[2U + (size_t)i]));
    }
    return addr;
}

static int mock_write(const uint8_t *data, size_t len)
{
    uint32_t n = g_mock.write_calls;

    if (n < MOCK_MAX_WRITES) {
        size_t c = (len < FLEXEM_READ_FRAME_LEN) ? len : (size_t)FLEXEM_READ_FRAME_LEN;

        memcpy(g_mock.tx[n], data, c);
        g_mock.tx_len[n] = c;
    }
    if (len >= (TEST_FRAME_ADDR_LEN + 2U)) {
        g_mock.last_addr = decode_addr(data);
    }
    g_mock.write_calls++;
    return (int)len;
}

static int mock_read(uint8_t *buf, size_t cap, uint32_t timeout_ms)
{
    uint8_t kind;

    (void)timeout_ms;
    g_mock.read_calls++;
    if (g_mock.fail_next > 0U) {
        g_mock.fail_next--;
        kind = g_mock.fail_kind;
    } else {
        kind = g_mock.base_kind;
    }

    switch (kind) {
    case MOCK_KIND_TIMEOUT:
        return 0;
    case MOCK_KIND_ERROR:
        return -1;
    case MOCK_KIND_BAD_CRC: {
        int n = mock_build_response(g_mock.last_addr, buf, cap);

        if (n > 0) {
            buf[n - 1] = (uint8_t)(buf[n - 1] ^ 0x01U);  // corrupt checksum
        }
        return n;
    }
    case MOCK_KIND_BAD_BODY: {
        // Valid checksum ("G0" -> 0x7A) but a non-hex body: broken frame.
        static const uint8_t bad_body[] = { 0x02, 'G', '0', 0x03, '7', 'A' };
        size_t n = (sizeof(bad_body) < cap) ? sizeof(bad_body) : cap;

        memcpy(buf, bad_body, n);
        return (int)n;
    }
    case MOCK_KIND_OK:
    default:
        return mock_build_response(g_mock.last_addr, buf, cap);
    }
}

static void reset_mock(void)
{
    memset(&g_mock, 0, sizeof(g_mock));
    g_mock.base_kind = MOCK_KIND_OK;
    g_now_ms = 0U;
}

static void setup(snapshot_t *snap, flexem_uart_t *uart, flexem_master_config_t *cfg,
                  flexem_master_status_t *st)
{
    reset_mock();
    snapshot_init(snap);

    uart->write = mock_write;
    uart->read = mock_read;

    memset(cfg, 0, sizeof(*cfg));
    flexem_master_init_defaults(cfg, st);
    cfg->now_ms = fake_now_ms;
    cfg->feed_watchdog = fake_watchdog;
}

static void test_full_cycle(void)
{
    static const uint8_t meas[FLEXEM_READ_FRAME_LEN] = {
        0x02, 'E', '0', '0', '4', '0', '3', '0', '1', 'C', 0x03, 'E', '3',
    };
    static const uint8_t setp[FLEXEM_READ_FRAME_LEN] = {
        0x02, 'E', '0', '0', '4', '1', 'A', '4', '1', '4', 0x03, 'E', '7',
    };
    static const uint8_t alarm[FLEXEM_READ_FRAME_LEN] = {
        0x02, 'E', '0', '0', '0', '0', '1', '9', '1', 'A', 0x03, 'E', '4',
    };
    snapshot_t snap;
    flexem_uart_t uart;
    flexem_master_config_t cfg;
    flexem_master_status_t st;
    int ret;

    setup(&snap, &uart, &cfg, &st);
    ret = flexem_master_poll(&snap, &uart, &cfg, &st);

    check(ret == FLEXEM_MASTER_OK, "full cycle returns OK");
    check_float(snap.co2_pct, 0.08f, 1e-4f, "co2");
    check_float(snap.env_temp, 21.2f, 1e-4f, "env temp");
    check_float(snap.chamber_temp, 37.0f, 1e-4f, "chamber temp");
    check_float(snap.setpoint_temp, 37.0f, 1e-4f, "setpoint temp");
    check_float(snap.setpoint_co2, 5.0f, 1e-4f, "setpoint co2");
    check(snap.door_open == true, "door open");
    check((unsigned)snap.alarms == 0x8001u, "alarms 2301 + 2403");
    check(snap.plc_alive == true, "plc_alive true");
    check(snap.stale == false, "stale false");

    check(st.poll_ok == 1U, "poll_ok 1");
    check(st.poll_fail == 0U, "poll_fail 0");
    check(st.timeouts == 0U, "timeouts 0");
    check(st.checksum_errors == 0U, "checksum_errors 0");
    check(st.last_error == FLEXEM_MASTER_ERR_NONE, "last_error none");
    check(st.sec_since_last_ok == 0U, "sec_since_last_ok 0");

    check(g_mock.write_calls == 3U, "3 writes");
    check(g_mock.read_calls == 3U, "3 reads");
    check(g_mock.watchdog_calls == 1U, "watchdog fed once");

    check((g_mock.tx_len[0] == (size_t)FLEXEM_READ_FRAME_LEN)
              && (memcmp(g_mock.tx[0], meas, FLEXEM_READ_FRAME_LEN) == 0),
          "request[0] measure");
    check((g_mock.tx_len[1] == (size_t)FLEXEM_READ_FRAME_LEN)
              && (memcmp(g_mock.tx[1], setp, FLEXEM_READ_FRAME_LEN) == 0),
          "request[1] setpoint");
    check((g_mock.tx_len[2] == (size_t)FLEXEM_READ_FRAME_LEN)
              && (memcmp(g_mock.tx[2], alarm, FLEXEM_READ_FRAME_LEN) == 0),
          "request[2] alarm");
}

static void test_retry(void)
{
    snapshot_t snap;
    flexem_uart_t uart;
    flexem_master_config_t cfg;
    flexem_master_status_t st;
    int ret;

    setup(&snap, &uart, &cfg, &st);
    g_mock.fail_kind = MOCK_KIND_BAD_CRC;
    g_mock.fail_next = 1U;  // first read (measure attempt 1) returns a bad CRC

    ret = flexem_master_poll(&snap, &uart, &cfg, &st);

    check(ret == FLEXEM_MASTER_OK, "retry cycle returns OK");
    check(snap.plc_alive == true, "retry plc_alive true");
    check(snap.stale == false, "retry stale false");
    check_float(snap.co2_pct, 0.08f, 1e-4f, "retry co2");
    check(st.checksum_errors == 1U, "checksum_errors 1");
    check(st.timeouts == 0U, "timeouts 0");
    check(st.poll_ok == 1U, "retry poll_ok 1");
    check(st.poll_fail == 0U, "retry poll_fail 0");
    check(g_mock.read_calls == 4U, "retry 4 reads (3 + 1 retry)");
}

static void test_timeout_fail_grace(void)
{
    snapshot_t snap;
    flexem_uart_t uart;
    flexem_master_config_t cfg;
    flexem_master_status_t st;
    int ret;

    setup(&snap, &uart, &cfg, &st);
    check(flexem_master_poll(&snap, &uart, &cfg, &st) == FLEXEM_MASTER_OK, "pre: success");

    g_mock.base_kind = MOCK_KIND_TIMEOUT;
    g_now_ms = 1000U;  // within the 5000 ms grace window
    ret = flexem_master_poll(&snap, &uart, &cfg, &st);

    check(ret == FLEXEM_MASTER_ERR_CYCLE, "timeout cycle fails");
    check(snap.plc_alive == false, "plc_alive false");
    check(snap.stale == false, "stale false (within grace)");
    check_float(snap.co2_pct, 0.08f, 1e-4f, "held co2");
    check(snap.door_open == true, "held door");
    check((unsigned)snap.alarms == 0x8001u, "held alarms");
    check(st.poll_fail == 1U, "poll_fail 1");
    check(st.timeouts == 12U, "timeouts 12 (3 blocks x 4 attempts)");
    check(st.last_error == FLEXEM_MASTER_ERR_NO_RESPONSE, "last_error no response");
}

static void test_grace_boundary(void)
{
    snapshot_t snap;
    flexem_uart_t uart;
    flexem_master_config_t cfg;
    flexem_master_status_t st;
    int ret;

    setup(&snap, &uart, &cfg, &st);
    check(flexem_master_poll(&snap, &uart, &cfg, &st) == FLEXEM_MASTER_OK, "pre: success");

    g_mock.base_kind = MOCK_KIND_TIMEOUT;

    g_now_ms = cfg.grace_ms;  // exactly at the boundary: still hold
    ret = flexem_master_poll(&snap, &uart, &cfg, &st);
    check(ret == FLEXEM_MASTER_ERR_CYCLE, "fail at grace boundary");
    check(snap.plc_alive == false, "alive false at boundary");
    check(snap.stale == false, "stale false at boundary");
    check_float(snap.co2_pct, 0.08f, 1e-4f, "held at boundary");

    g_now_ms = cfg.grace_ms + 1U;  // just past grace: reset
    ret = flexem_master_poll(&snap, &uart, &cfg, &st);
    check(ret == FLEXEM_MASTER_ERR_CYCLE, "fail past grace");
    check(snap.plc_alive == false, "alive false past grace");
    check(snap.stale == true, "stale true past grace");
    check(snap.co2_pct == 0.0f, "co2 zero");
    check(snap.env_temp == 0.0f, "env zero");
    check(snap.chamber_temp == 0.0f, "chamber zero");
    check(snap.setpoint_temp == 0.0f, "setpoint temp zero");
    check(snap.setpoint_co2 == 0.0f, "setpoint co2 zero");
    check(snap.door_open == false, "door closed");
    check(snap.alarms == 0, "alarms zero");
}

static void test_recovery(void)
{
    snapshot_t snap;
    flexem_uart_t uart;
    flexem_master_config_t cfg;
    flexem_master_status_t st;

    setup(&snap, &uart, &cfg, &st);
    check(flexem_master_poll(&snap, &uart, &cfg, &st) == FLEXEM_MASTER_OK, "pre: success");

    g_mock.base_kind = MOCK_KIND_TIMEOUT;
    g_now_ms = 10000U;  // beyond grace
    check(flexem_master_poll(&snap, &uart, &cfg, &st) == FLEXEM_MASTER_ERR_CYCLE, "fail past grace");
    check(snap.stale == true, "stale true after loss");
    check(snap.co2_pct == 0.0f, "zeroed after loss");

    g_mock.base_kind = MOCK_KIND_OK;
    g_now_ms = 11000U;
    check(flexem_master_poll(&snap, &uart, &cfg, &st) == FLEXEM_MASTER_OK, "recovered success");
    check(snap.plc_alive == true, "recovered alive");
    check(snap.stale == false, "recovered stale false");
    check_float(snap.co2_pct, 0.08f, 1e-4f, "recovered co2");
}

static void test_garbage_frame(void)
{
    snapshot_t snap;
    flexem_uart_t uart;
    flexem_master_config_t cfg;
    flexem_master_status_t st;
    int ret;

    setup(&snap, &uart, &cfg, &st);
    g_mock.base_kind = MOCK_KIND_BAD_BODY;

    ret = flexem_master_poll(&snap, &uart, &cfg, &st);

    check(ret == FLEXEM_MASTER_ERR_CYCLE, "garbage cycle fails");
    check(st.last_error == FLEXEM_MASTER_ERR_BAD_FRAME, "last_error bad frame (3)");
    check(snap.plc_alive == false, "garbage plc_alive false");
    check(snap.stale == true, "garbage: no prior success -> stale true");
}

static void test_sec_since_last_ok(void)
{
    snapshot_t snap;
    flexem_uart_t uart;
    flexem_master_config_t cfg;
    flexem_master_status_t st;

    setup(&snap, &uart, &cfg, &st);

    // No successful cycle yet -> sentinel.
    g_mock.base_kind = MOCK_KIND_TIMEOUT;
    check(flexem_master_poll(&snap, &uart, &cfg, &st) == FLEXEM_MASTER_ERR_CYCLE, "never: fail");
    check(st.sec_since_last_ok == FLEXEM_MASTER_NEVER_OK_SEC, "never succeeded -> 0xFFFFFFFF");

    // Full success resets it to zero.
    g_mock.base_kind = MOCK_KIND_OK;
    check(flexem_master_poll(&snap, &uart, &cfg, &st) == FLEXEM_MASTER_OK, "first success");
    check(st.sec_since_last_ok == 0U, "success -> 0");

    // Loss at 1000 ms -> 1 s since last ok.
    g_mock.base_kind = MOCK_KIND_TIMEOUT;
    g_now_ms = 1000U;
    check(flexem_master_poll(&snap, &uart, &cfg, &st) == FLEXEM_MASTER_ERR_CYCLE, "fail at 1s");
    check(st.sec_since_last_ok == 1U, "1s since last ok");

    // Loss at 3500 ms -> 3 s (value grows cycle by cycle).
    g_now_ms = 3500U;
    check(flexem_master_poll(&snap, &uart, &cfg, &st) == FLEXEM_MASTER_ERR_CYCLE, "fail at 3.5s");
    check(st.sec_since_last_ok == 3U, "3s since last ok (growth)");
}

static void test_null_watchdog(void)
{
    snapshot_t snap;
    flexem_uart_t uart;
    flexem_master_config_t cfg;
    flexem_master_status_t st;

    setup(&snap, &uart, &cfg, &st);
    cfg.feed_watchdog = NULL;

    check(flexem_master_poll(&snap, &uart, &cfg, &st) == FLEXEM_MASTER_OK, "null watchdog cycle OK");
    check(g_mock.watchdog_calls == 0U, "watchdog not called");
}

static void test_internal_clock(void)
{
    snapshot_t snap;
    flexem_uart_t uart;
    flexem_master_config_t cfg;
    flexem_master_status_t st;

    setup(&snap, &uart, &cfg, &st);
    cfg.now_ms = NULL;  // use the internal call counter

    check(flexem_master_poll(&snap, &uart, &cfg, &st) == FLEXEM_MASTER_OK, "internal clock success");

    g_mock.base_kind = MOCK_KIND_TIMEOUT;
    check(flexem_master_poll(&snap, &uart, &cfg, &st) == FLEXEM_MASTER_ERR_CYCLE, "internal clock fail");
    check(snap.stale == false, "internal clock holds within grace");
    check_float(snap.co2_pct, 0.08f, 1e-4f, "internal clock held co2");
}

static void test_invalid_args(void)
{
    snapshot_t snap;
    flexem_uart_t uart;
    flexem_master_config_t cfg;
    flexem_master_status_t st;

    setup(&snap, &uart, &cfg, &st);

    check(flexem_master_poll(NULL, &uart, &cfg, &st) == FLEXEM_MASTER_ERR_ARG, "NULL snap");
    check(flexem_master_poll(&snap, NULL, &cfg, &st) == FLEXEM_MASTER_ERR_ARG, "NULL uart");
    check(flexem_master_poll(&snap, &uart, NULL, &st) == FLEXEM_MASTER_ERR_ARG, "NULL cfg");
    check(flexem_master_poll(&snap, &uart, &cfg, NULL) == FLEXEM_MASTER_ERR_ARG, "NULL st");

    {
        flexem_uart_t uart2 = uart;

        uart2.write = NULL;
        check(flexem_master_poll(&snap, &uart2, &cfg, &st) == FLEXEM_MASTER_ERR_ARG, "NULL write");
        uart2.write = mock_write;
        uart2.read = NULL;
        check(flexem_master_poll(&snap, &uart2, &cfg, &st) == FLEXEM_MASTER_ERR_ARG, "NULL read");
    }
}

int main(void)
{
    g_failures = 0;
    mock_init_data();

    test_full_cycle();
    test_retry();
    test_timeout_fail_grace();
    test_grace_boundary();
    test_recovery();
    test_garbage_frame();
    test_sec_since_last_ok();
    test_null_watchdog();
    test_internal_clock();
    test_invalid_args();

    if (g_failures == 0) {
        printf("\nRESULT: PASS\n");
        return 0;
    }
    printf("\nRESULT: FAIL (%d check(s) failed)\n", g_failures);
    return 1;
}
