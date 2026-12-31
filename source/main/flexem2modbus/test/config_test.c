// Host unit test for the converter configuration module (Phase 4.1).
// Build and run from main/flexem2modbus:
//
//   gcc -std=c11 -Wall -Wextra -Werror -O2 -I. config.c test/config_test.c -o test/config_test
//   test/config_test
//
// Links only config.c (pure logic, no ESP-IDF). The NVS adapter (nvs_config.c)
// is deliberately not covered here: it needs nvs.h.
//
// Covers: defaults, per-field validation (in-range / below / above), the CRC32
// known vector, serialize->parse byte-identical round-trip, and the failure
// paths (corrupted byte, short blob, wrong version, bad magic, bad CRC, and
// out-of-range packed field) leaving the destination untouched.

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "config.h"

static int g_failures;

static void check_int(int actual, int expected, const char *name)
{
    if (actual == expected) {
        printf("ok:   %s\n", name);
    } else {
        printf("FAIL: %s (got %d, want %d)\n", name, actual, expected);
        g_failures++;
    }
}

static void check_u32(uint32_t actual, uint32_t expected, const char *name)
{
    if (actual == expected) {
        printf("ok:   %s\n", name);
    } else {
        printf("FAIL: %s (got %u, want %u)\n", name, (unsigned)actual, (unsigned)expected);
        g_failures++;
    }
}

static void check_mem(const uint8_t *actual, const uint8_t *expected, size_t n, const char *name)
{
    if (memcmp(actual, expected, n) == 0) {
        printf("ok:   %s\n", name);
    } else {
        size_t i;

        printf("FAIL: %s\n      got:", name);
        for (i = 0; i < n; i++) {
            printf(" %02X", actual[i]);
        }
        printf("\n     want:");
        for (i = 0; i < n; i++) {
            printf(" %02X", expected[i]);
        }
        printf("\n");
        g_failures++;
    }
}

// Validate `c`, expecting success and no bad_field write.
static void expect_valid(const converter_config_t *c, const char *name)
{
    int bad_field = -1;

    check_int(config_validate(c, &bad_field), 0, name);
    check_int(bad_field, -1, "  bad_field untouched on success");
}

// Validate `c`, expecting failure with the given field code.
static void expect_invalid(const converter_config_t *c, int field, const char *name)
{
    int bad_field = -1;

    check_int(config_validate(c, &bad_field), -1, name);
    check_int(bad_field, field, "  bad_field");
}

// Compare two configs field-by-field (struct padding is not part of the value).
static int config_fields_equal(const converter_config_t *a, const converter_config_t *b)
{
    return (a->flexem_baud == b->flexem_baud) && (a->flexem_parity == b->flexem_parity) &&
           (a->flexem_stop == b->flexem_stop) && (a->flexem_poll_ms == b->flexem_poll_ms) &&
           (a->flexem_timeout_ms == b->flexem_timeout_ms) && (a->flexem_retries == b->flexem_retries) &&
           (a->flexem_grace_ms == b->flexem_grace_ms) && (a->modbus_slave_id == b->modbus_slave_id) &&
           (a->modbus_tcp_port == b->modbus_tcp_port) && (a->modbus_tcp_clients == b->modbus_tcp_clients) &&
           (a->modbus_addr_shift == b->modbus_addr_shift) &&
           (a->modbus_undefined_policy == b->modbus_undefined_policy) &&
           (a->modbus_word_order == b->modbus_word_order) && (a->modbus_reg_co2 == b->modbus_reg_co2) &&
           (a->modbus_reg_temp_env == b->modbus_reg_temp_env) &&
           (a->modbus_reg_temp_chamber == b->modbus_reg_temp_chamber) &&
           (a->modbus_reg_setpoint_temp == b->modbus_reg_setpoint_temp) &&
           (a->modbus_reg_setpoint_co2 == b->modbus_reg_setpoint_co2) &&
           (a->modbus_coil_base == b->modbus_coil_base) && (a->modbus_diag_base == b->modbus_diag_base) &&
           (a->alarm_polarity == b->alarm_polarity) && (a->rtu_baud == b->rtu_baud) &&
           (a->rtu_parity == b->rtu_parity) && (a->rtu_stop == b->rtu_stop);
}

static void test_defaults(void)
{
    converter_config_t c;

    memset(&c, 0xAA, sizeof(c));
    config_set_defaults(&c);

    check_u32(c.flexem_baud, 9600u, "default flexem_baud");
    check_int(c.flexem_parity, CONFIG_PARITY_NONE, "default flexem_parity");
    check_int(c.flexem_stop, 1, "default flexem_stop");
    check_u32(c.flexem_poll_ms, 1000u, "default flexem_poll_ms");
    check_u32(c.flexem_timeout_ms, 300u, "default flexem_timeout_ms");
    check_int(c.flexem_retries, 3, "default flexem_retries");
    check_u32(c.flexem_grace_ms, 5000u, "default flexem_grace_ms");
    check_int(c.modbus_slave_id, 1, "default modbus_slave_id");
    check_int(c.modbus_tcp_port, 1502, "default modbus_tcp_port");
    check_int(c.modbus_tcp_clients, 4, "default modbus_tcp_clients");
    check_int(c.modbus_addr_shift, 0, "default modbus_addr_shift");
    check_int(c.modbus_undefined_policy, CONFIG_POLICY_STRICT, "default modbus_undefined_policy");
    check_int(c.modbus_word_order, CONFIG_WORD_ORDER_ABCD, "default modbus_word_order");
    check_int(c.modbus_reg_co2, 25, "default modbus_reg_co2");
    check_int(c.modbus_reg_temp_env, 35, "default modbus_reg_temp_env");
    check_int(c.modbus_reg_temp_chamber, 37, "default modbus_reg_temp_chamber");
    check_int(c.modbus_reg_setpoint_temp, 39, "default modbus_reg_setpoint_temp");
    check_int(c.modbus_reg_setpoint_co2, 41, "default modbus_reg_setpoint_co2");
    check_int(c.modbus_coil_base, 2301, "default modbus_coil_base");
    check_int(c.modbus_diag_base, 100, "default modbus_diag_base");
    check_int(c.alarm_polarity, CONFIG_POLARITY_NORMAL, "default alarm_polarity");
    check_u32(c.rtu_baud, 9600u, "default rtu_baud");
    check_int(c.rtu_parity, CONFIG_PARITY_NONE, "default rtu_parity");
    check_int(c.rtu_stop, 1, "default rtu_stop");

    expect_valid(&c, "defaults validate");
}

static void test_validation(void)
{
    converter_config_t c;
    int bad_field = -1;

    config_set_defaults(&c);

    // flexem_baud: 1200..115200.
    c.flexem_baud = 1199u;
    expect_invalid(&c, CONFIG_FIELD_FLEXEM_BAUD, "flexem_baud below");
    c.flexem_baud = 1200u;
    expect_valid(&c, "flexem_baud lower bound");
    c.flexem_baud = 115200u;
    expect_valid(&c, "flexem_baud upper bound");
    c.flexem_baud = 115201u;
    expect_invalid(&c, CONFIG_FIELD_FLEXEM_BAUD, "flexem_baud above");

    // flexem_parity: N/E/O (0..2).
    config_set_defaults(&c);
    c.flexem_parity = CONFIG_PARITY_ODD;
    expect_valid(&c, "flexem_parity O");
    c.flexem_parity = 3u;
    expect_invalid(&c, CONFIG_FIELD_FLEXEM_PARITY, "flexem_parity above");

    // flexem_stop: 1..2.
    config_set_defaults(&c);
    c.flexem_stop = 0u;
    expect_invalid(&c, CONFIG_FIELD_FLEXEM_STOP, "flexem_stop below");
    c.flexem_stop = 1u;
    expect_valid(&c, "flexem_stop 1");
    c.flexem_stop = 2u;
    expect_valid(&c, "flexem_stop 2");
    c.flexem_stop = 3u;
    expect_invalid(&c, CONFIG_FIELD_FLEXEM_STOP, "flexem_stop above");

    // flexem_poll_ms: 200..60000.
    config_set_defaults(&c);
    c.flexem_poll_ms = 199u;
    expect_invalid(&c, CONFIG_FIELD_FLEXEM_POLL_MS, "flexem_poll_ms below");
    c.flexem_poll_ms = 200u;
    expect_valid(&c, "flexem_poll_ms lower bound");
    c.flexem_poll_ms = 60000u;
    expect_valid(&c, "flexem_poll_ms upper bound");
    c.flexem_poll_ms = 60001u;
    expect_invalid(&c, CONFIG_FIELD_FLEXEM_POLL_MS, "flexem_poll_ms above");

    // flexem_timeout_ms: 50..5000.
    config_set_defaults(&c);
    c.flexem_timeout_ms = 49u;
    expect_invalid(&c, CONFIG_FIELD_FLEXEM_TIMEOUT_MS, "flexem_timeout_ms below");
    c.flexem_timeout_ms = 50u;
    expect_valid(&c, "flexem_timeout_ms lower bound");
    c.flexem_timeout_ms = 5000u;
    expect_valid(&c, "flexem_timeout_ms upper bound");
    c.flexem_timeout_ms = 5001u;
    expect_invalid(&c, CONFIG_FIELD_FLEXEM_TIMEOUT_MS, "flexem_timeout_ms above");

    // flexem_retries: 0..5.
    config_set_defaults(&c);
    c.flexem_retries = 0u;
    expect_valid(&c, "flexem_retries 0");
    c.flexem_retries = 5u;
    expect_valid(&c, "flexem_retries 5");
    c.flexem_retries = 6u;
    expect_invalid(&c, CONFIG_FIELD_FLEXEM_RETRIES, "flexem_retries above");

    // flexem_grace_ms: 1000..60000.
    config_set_defaults(&c);
    c.flexem_grace_ms = 999u;
    expect_invalid(&c, CONFIG_FIELD_FLEXEM_GRACE_MS, "flexem_grace_ms below");
    c.flexem_grace_ms = 1000u;
    expect_valid(&c, "flexem_grace_ms lower bound");
    c.flexem_grace_ms = 60000u;
    expect_valid(&c, "flexem_grace_ms upper bound");
    c.flexem_grace_ms = 60001u;
    expect_invalid(&c, CONFIG_FIELD_FLEXEM_GRACE_MS, "flexem_grace_ms above");

    // modbus_slave_id: 1..247.
    config_set_defaults(&c);
    c.modbus_slave_id = 0u;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_SLAVE_ID, "modbus_slave_id below");
    c.modbus_slave_id = 1u;
    expect_valid(&c, "modbus_slave_id lower bound");
    c.modbus_slave_id = 247u;
    expect_valid(&c, "modbus_slave_id upper bound");
    c.modbus_slave_id = 248u;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_SLAVE_ID, "modbus_slave_id above");

    // modbus_tcp_port: 1..65535. 65536 does not fit a u16, so the "above" case
    // is inherently unreachable; the upper bound is validated via 65535.
    config_set_defaults(&c);
    c.modbus_tcp_port = 0u;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_TCP_PORT, "modbus_tcp_port 0");
    c.modbus_tcp_port = 1u;
    expect_valid(&c, "modbus_tcp_port lower bound");
    c.modbus_tcp_port = 1502u;
    expect_valid(&c, "modbus_tcp_port 1502");
    c.modbus_tcp_port = 65535u;
    expect_valid(&c, "modbus_tcp_port upper bound");

    // modbus_tcp_clients: 1..8.
    config_set_defaults(&c);
    c.modbus_tcp_clients = 0u;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_TCP_CLIENTS, "modbus_tcp_clients below");
    c.modbus_tcp_clients = 1u;
    expect_valid(&c, "modbus_tcp_clients lower bound");
    c.modbus_tcp_clients = 8u;
    expect_valid(&c, "modbus_tcp_clients upper bound");
    c.modbus_tcp_clients = 9u;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_TCP_CLIENTS, "modbus_tcp_clients above");

    // modbus_addr_shift: 0 or -1.
    config_set_defaults(&c);
    c.modbus_addr_shift = -1;
    expect_valid(&c, "modbus_addr_shift -1");
    c.modbus_addr_shift = 1;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_ADDR_SHIFT, "modbus_addr_shift 1");
    c.modbus_addr_shift = -2;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_ADDR_SHIFT, "modbus_addr_shift -2");

    // modbus_undefined_policy: strict/zeros (0..1).
    config_set_defaults(&c);
    c.modbus_undefined_policy = CONFIG_POLICY_ZEROS;
    expect_valid(&c, "modbus_undefined_policy zeros");
    c.modbus_undefined_policy = 2u;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_UNDEFINED_POLICY, "modbus_undefined_policy above");

    // modbus_word_order: ABCD/CDAB (0..1).
    config_set_defaults(&c);
    c.modbus_word_order = CONFIG_WORD_ORDER_CDAB;
    expect_valid(&c, "modbus_word_order CDAB");
    c.modbus_word_order = 2u;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_WORD_ORDER, "modbus_word_order above");

    // Register/coil/diag base addresses: 1..65535 (1-based, 0 rejected).
    config_set_defaults(&c);
    c.modbus_reg_co2 = 0u;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_REG_CO2, "modbus_reg_co2 below");
    c.modbus_reg_co2 = 65535u;
    expect_valid(&c, "modbus_reg_co2 upper bound");

    config_set_defaults(&c);
    c.modbus_reg_temp_env = 0u;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_REG_TEMP_ENV, "modbus_reg_temp_env below");

    config_set_defaults(&c);
    c.modbus_reg_temp_chamber = 0u;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_REG_TEMP_CHAMBER, "modbus_reg_temp_chamber below");

    config_set_defaults(&c);
    c.modbus_reg_setpoint_temp = 0u;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_REG_SETPOINT_TEMP, "modbus_reg_setpoint_temp below");

    config_set_defaults(&c);
    c.modbus_reg_setpoint_co2 = 0u;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_REG_SETPOINT_CO2, "modbus_reg_setpoint_co2 below");

    config_set_defaults(&c);
    c.modbus_coil_base = 0u;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_COIL_BASE, "modbus_coil_base below");

    config_set_defaults(&c);
    c.modbus_diag_base = 0u;
    expect_invalid(&c, CONFIG_FIELD_MODBUS_DIAG_BASE, "modbus_diag_base below");

    // alarm_polarity: normal/inverted (0..1).
    config_set_defaults(&c);
    c.alarm_polarity = CONFIG_POLARITY_INVERTED;
    expect_valid(&c, "alarm_polarity inverted");
    c.alarm_polarity = 2u;
    expect_invalid(&c, CONFIG_FIELD_ALARM_POLARITY, "alarm_polarity above");

    // rtu_baud: 1200..115200.
    config_set_defaults(&c);
    c.rtu_baud = 1199u;
    expect_invalid(&c, CONFIG_FIELD_RTU_BAUD, "rtu_baud below");
    c.rtu_baud = 1200u;
    expect_valid(&c, "rtu_baud lower bound");
    c.rtu_baud = 115200u;
    expect_valid(&c, "rtu_baud upper bound");
    c.rtu_baud = 115201u;
    expect_invalid(&c, CONFIG_FIELD_RTU_BAUD, "rtu_baud above");

    // rtu_parity: N/E/O (0..2).
    config_set_defaults(&c);
    c.rtu_parity = CONFIG_PARITY_ODD;
    expect_valid(&c, "rtu_parity O");
    c.rtu_parity = 3u;
    expect_invalid(&c, CONFIG_FIELD_RTU_PARITY, "rtu_parity above");

    // rtu_stop: 1..2.
    config_set_defaults(&c);
    c.rtu_stop = 0u;
    expect_invalid(&c, CONFIG_FIELD_RTU_STOP, "rtu_stop below");
    c.rtu_stop = 1u;
    expect_valid(&c, "rtu_stop 1");
    c.rtu_stop = 2u;
    expect_valid(&c, "rtu_stop 2");
    c.rtu_stop = 3u;
    expect_invalid(&c, CONFIG_FIELD_RTU_STOP, "rtu_stop above");

    // NULL config: failure and sentinel field.
    expect_invalid(NULL, CONFIG_FIELD_COUNT, "validate(NULL)");
    config_validate(NULL, &bad_field);
    check_int(bad_field, CONFIG_FIELD_COUNT, "  bad_field = COUNT for NULL");
}

static void test_crc32(void)
{
    static const uint8_t vector[] = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };

    check_u32(config_crc32(vector, sizeof(vector)), 0xCBF43926u, "CRC32 \"123456789\"");
    check_u32(config_crc32(NULL, 0u), 0x00000000u, "CRC32 empty (init^xor)");
}

static void test_roundtrip(void)
{
    converter_config_t src;
    converter_config_t dst;
    uint8_t blob_a[CONFIG_BLOB_SIZE];
    uint8_t blob_b[CONFIG_BLOB_SIZE];
    size_t len = 0;

    // A non-default but valid configuration.
    config_set_defaults(&src);
    src.flexem_baud = 115200u;
    src.flexem_parity = CONFIG_PARITY_EVEN;
    src.flexem_stop = 2u;
    src.flexem_poll_ms = 500u;
    src.flexem_timeout_ms = 250u;
    src.flexem_retries = 5u;
    src.flexem_grace_ms = 7000u;
    src.modbus_slave_id = 10u;
    src.modbus_tcp_port = 10502u;
    src.modbus_tcp_clients = 8u;
    src.modbus_addr_shift = -1;
    src.modbus_undefined_policy = CONFIG_POLICY_ZEROS;
    src.modbus_word_order = CONFIG_WORD_ORDER_CDAB;
    src.modbus_reg_co2 = 125u;
    src.modbus_reg_temp_env = 135u;
    src.modbus_reg_temp_chamber = 137u;
    src.modbus_reg_setpoint_temp = 139u;
    src.modbus_reg_setpoint_co2 = 141u;
    src.modbus_coil_base = 3301u;
    src.modbus_diag_base = 200u;
    src.alarm_polarity = CONFIG_POLARITY_INVERTED;
    src.rtu_baud = 19200u;
    src.rtu_parity = CONFIG_PARITY_EVEN;
    src.rtu_stop = 2u;

    check_int(config_serialize(&src, blob_a, &len, sizeof(blob_a)), 0, "serialize");
    check_int((int)len, (int)CONFIG_BLOB_SIZE, "serialize length");

    // Header magic and version.
    check_int(blob_a[0], 'F', "header magic F");
    check_int(blob_a[1], '2', "header magic 2");
    check_int(blob_a[2], 'M', "header magic M");
    check_int(blob_a[3], CONFIG_BLOB_VERSION, "header version");

    check_int(config_parse(blob_a, len, &dst), 0, "parse");
    check_int(config_fields_equal(&src, &dst), 1, "round-trip struct identical");

    // Re-serializing the parsed struct must be byte-identical.
    len = 0;
    check_int(config_serialize(&dst, blob_b, &len, sizeof(blob_b)), 0, "re-serialize");
    check_mem(blob_a, blob_b, sizeof(blob_a), "serialize deterministic");

    // Defaults round-trip too.
    config_set_defaults(&src);
    len = 0;
    check_int(config_serialize(&src, blob_a, &len, sizeof(blob_a)), 0, "serialize defaults");
    check_int(config_parse(blob_a, len, &dst), 0, "parse defaults");
    check_int(config_fields_equal(&src, &dst), 1, "defaults round-trip");
}

// A version 1 blob (before the rtu_* fields) loads its stored fields and takes
// the RTU line defaults instead of being rejected.
static void test_v1_compat(void)
{
    converter_config_t c;
    uint8_t blob[CONFIG_BLOB_SIZE_V1];
    uint32_t crc;

    config_set_defaults(&c);
    c.flexem_baud = 19200u;
    c.flexem_parity = CONFIG_PARITY_EVEN;
    c.modbus_slave_id = 7u;
    c.modbus_tcp_port = 1503u;
    c.alarm_polarity = CONFIG_POLARITY_INVERTED;
    c.rtu_baud = 57600u;    // must NOT be carried into a v1 blob
    c.rtu_parity = CONFIG_PARITY_ODD;
    c.rtu_stop = 2u;

    // Build the v1 layout by hand: version 1, 41-byte payload, CRC over header+payload.
    blob[0] = CONFIG_BLOB_MAGIC_0;
    blob[1] = CONFIG_BLOB_MAGIC_1;
    blob[2] = CONFIG_BLOB_MAGIC_2;
    blob[3] = CONFIG_BLOB_VERSION_V1;
    memset(blob + CONFIG_BLOB_HEADER_LEN, 0, CONFIG_BLOB_PAYLOAD_LEN_V1);
    {
        uint8_t *payload = blob + CONFIG_BLOB_HEADER_LEN;

        payload[CONFIG_OFF_FLEXEM_BAUD] = 0x00u;
        payload[CONFIG_OFF_FLEXEM_BAUD + 1u] = 0x4Bu;   // 19200
        payload[CONFIG_OFF_FLEXEM_PARITY] = CONFIG_PARITY_EVEN;
        payload[CONFIG_OFF_FLEXEM_STOP] = 1u;
        payload[CONFIG_OFF_FLEXEM_POLL_MS] = 0xE8u;
        payload[CONFIG_OFF_FLEXEM_POLL_MS + 1u] = 0x03u;  // 1000
        payload[CONFIG_OFF_FLEXEM_TIMEOUT_MS] = 0x2Cu;
        payload[CONFIG_OFF_FLEXEM_TIMEOUT_MS + 1u] = 0x01u; // 300
        payload[CONFIG_OFF_FLEXEM_RETRIES] = 3u;
        payload[CONFIG_OFF_FLEXEM_GRACE_MS] = 0x88u;
        payload[CONFIG_OFF_FLEXEM_GRACE_MS + 1u] = 0x13u;  // 5000
        payload[CONFIG_OFF_MODBUS_SLAVE_ID] = 7u;
        payload[CONFIG_OFF_MODBUS_TCP_PORT] = 0xDFu;
        payload[CONFIG_OFF_MODBUS_TCP_PORT + 1u] = 0x05u;  // 1503
        payload[CONFIG_OFF_MODBUS_TCP_CLIENTS] = 4u;
        payload[CONFIG_OFF_MODBUS_UNDEFINED_POLICY] = CONFIG_POLICY_STRICT;
        payload[CONFIG_OFF_MODBUS_WORD_ORDER] = CONFIG_WORD_ORDER_ABCD;
        payload[CONFIG_OFF_MODBUS_REG_CO2] = 25u;
        payload[CONFIG_OFF_MODBUS_REG_TEMP_ENV] = 35u;
        payload[CONFIG_OFF_MODBUS_REG_TEMP_CHAMBER] = 37u;
        payload[CONFIG_OFF_MODBUS_REG_SETPOINT_TEMP] = 39u;
        payload[CONFIG_OFF_MODBUS_REG_SETPOINT_CO2] = 41u;
        payload[CONFIG_OFF_MODBUS_COIL_BASE] = 0xFDu;
        payload[CONFIG_OFF_MODBUS_COIL_BASE + 1u] = 0x08u; // 2301
        payload[CONFIG_OFF_MODBUS_DIAG_BASE] = 100u;
        payload[CONFIG_OFF_ALARM_POLARITY] = CONFIG_POLARITY_INVERTED;
    }
    crc = config_crc32(blob, CONFIG_BLOB_CRC_OFFSET_V1);
    blob[CONFIG_BLOB_CRC_OFFSET_V1] = (uint8_t)(crc & 0xFFu);
    blob[CONFIG_BLOB_CRC_OFFSET_V1 + 1u] = (uint8_t)((crc >> 8) & 0xFFu);
    blob[CONFIG_BLOB_CRC_OFFSET_V1 + 2u] = (uint8_t)((crc >> 16) & 0xFFu);
    blob[CONFIG_BLOB_CRC_OFFSET_V1 + 3u] = (uint8_t)((crc >> 24) & 0xFFu);

    memset(&c, 0, sizeof(c));
    check_int(config_parse(blob, sizeof(blob), &c), 0, "parse v1 blob");
    check_u32(c.flexem_baud, 19200u, "  v1 flexem_baud kept");
    check_int(c.flexem_parity, CONFIG_PARITY_EVEN, "  v1 flexem_parity kept");
    check_u32(c.flexem_poll_ms, 1000u, "  v1 flexem_poll_ms kept");
    check_int(c.flexem_retries, 3, "  v1 flexem_retries kept");
    check_int(c.modbus_slave_id, 7, "  v1 modbus_slave_id kept");
    check_int(c.modbus_tcp_port, 1503, "  v1 modbus_tcp_port kept");
    check_int(c.modbus_coil_base, 2301, "  v1 modbus_coil_base kept");
    check_int(c.alarm_polarity, CONFIG_POLARITY_INVERTED, "  v1 alarm_polarity kept");
    check_u32(c.rtu_baud, CONFIG_DEFAULT_RTU_BAUD, "  v1 gains default rtu_baud");
    check_int(c.rtu_parity, CONFIG_DEFAULT_RTU_PARITY, "  v1 gains default rtu_parity");
    check_int(c.rtu_stop, CONFIG_DEFAULT_RTU_STOP, "  v1 gains default rtu_stop");

    // The old blob is still rejected when truncated or corrupted.
    check_int(config_parse(blob, sizeof(blob) - 1u, &c), -1, "  v1 short blob -> -1");
    blob[CONFIG_BLOB_CRC_OFFSET_V1] ^= 0x01u;
    check_int(config_parse(blob, sizeof(blob), &c), -1, "  v1 bad CRC -> -1");
}

static void test_parse_failures(void)
{
    converter_config_t c;
    converter_config_t untouched;
    uint8_t blob[CONFIG_BLOB_SIZE];
    size_t len = sizeof(blob);
    int i;

    config_set_defaults(&c);
    check_int(config_serialize(&c, blob, &len, sizeof(blob)), 0, "build blob for failure tests");

    // Corrupt one payload byte at a time: parse must fail and leave c untouched.
    for (i = (int)CONFIG_BLOB_HEADER_LEN; i < (int)CONFIG_BLOB_CRC_OFFSET; i++) {
        uint8_t saved = blob[i];

        blob[i] = (uint8_t)(saved ^ 0xFFu);
        memset(&untouched, 0x55, sizeof(untouched));
        check_int(config_parse(blob, len, &untouched), -1, "corrupted payload -> -1");
        check_int(untouched.flexem_baud, 0x55555555u, "  c untouched on corruption");
        blob[i] = saved;
    }

    // Short blob.
    check_int(config_parse(blob, CONFIG_BLOB_SIZE - 1u, &c), -1, "short blob -> -1");

    // Wrong version byte.
    blob[3] = CONFIG_BLOB_VERSION + 1u;
    check_int(config_parse(blob, len, &c), -1, "wrong version -> -1");
    blob[3] = CONFIG_BLOB_VERSION;

    // Bad magic.
    blob[0] = 'X';
    check_int(config_parse(blob, len, &c), -1, "bad magic -> -1");
    blob[0] = CONFIG_BLOB_MAGIC_0;

    // Bad CRC (valid header, corrupted payload with matching... just flip the
    // stored CRC itself).
    blob[CONFIG_BLOB_CRC_OFFSET] ^= 0x01u;
    check_int(config_parse(blob, len, &c), -1, "bad CRC -> -1");
    blob[CONFIG_BLOB_CRC_OFFSET] ^= 0x01u;

    // Out-of-range packed field still passes CRC but fails validation: pack a
    // valid blob, then rewrite tcp_port=0 and fix the CRC so parse reaches
    // validation.
    {
        uint8_t bad[CONFIG_BLOB_SIZE];
        uint32_t crc;

        memcpy(bad, blob, sizeof(bad));
        bad[CONFIG_BLOB_HEADER_LEN + CONFIG_OFF_MODBUS_TCP_PORT] = 0x00u;
        bad[CONFIG_BLOB_HEADER_LEN + CONFIG_OFF_MODBUS_TCP_PORT + 1u] = 0x00u;
        crc = config_crc32(bad, CONFIG_BLOB_CRC_OFFSET);
        bad[CONFIG_BLOB_CRC_OFFSET] = (uint8_t)(crc & 0xFFu);
        bad[CONFIG_BLOB_CRC_OFFSET + 1u] = (uint8_t)((crc >> 8) & 0xFFu);
        bad[CONFIG_BLOB_CRC_OFFSET + 2u] = (uint8_t)((crc >> 16) & 0xFFu);
        bad[CONFIG_BLOB_CRC_OFFSET + 3u] = (uint8_t)((crc >> 24) & 0xFFu);
        check_int(config_parse(bad, sizeof(bad), &c), -1, "out-of-range field -> -1");
    }

    // NULL arguments.
    check_int(config_parse(NULL, len, &c), -1, "parse(NULL blob) -> -1");
    check_int(config_parse(blob, len, NULL), -1, "parse(NULL c) -> -1");
}

static void test_serialize_failures(void)
{
    converter_config_t c;
    uint8_t blob[CONFIG_BLOB_SIZE];
    size_t len = 0;

    config_set_defaults(&c);

    // Buffer too small: reports the required size.
    check_int(config_serialize(&c, blob, &len, CONFIG_BLOB_SIZE - 1u), -1, "serialize cap too small");
    check_int((int)len, (int)CONFIG_BLOB_SIZE, "  required size reported");

    // Invalid config is not serialized.
    len = 0;
    c.modbus_tcp_port = 0u;
    check_int(config_serialize(&c, blob, &len, sizeof(blob)), -1, "serialize invalid config");

    // NULL arguments.
    check_int(config_serialize(NULL, blob, &len, sizeof(blob)), -1, "serialize(NULL c)");
    check_int(config_serialize(&c, NULL, &len, sizeof(blob)), -1, "serialize(NULL blob)");
    check_int(config_serialize(&c, blob, NULL, sizeof(blob)), -1, "serialize(NULL blob_len)");
}

int main(void)
{
    printf("config unit test\n");
    test_defaults();
    test_validation();
    test_crc32();
    test_roundtrip();
    test_v1_compat();
    test_parse_failures();
    test_serialize_failures();

    if (g_failures == 0) {
        printf("PASS\n");
        return 0;
    }
    printf("FAILED: %d checks\n", g_failures);
    return 1;
}
