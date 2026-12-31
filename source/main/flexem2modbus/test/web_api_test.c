// Host unit test for the web_api JSON helpers (Phase 4.2).
// Build and run from main/flexem2modbus:
//
//   gcc -std=c11 -Wall -Wextra -Werror -O2 -I. -I<IDF>/components/json/cJSON
//       web_api.c config.c <IDF>/components/json/cJSON/cJSON.c test/web_api_test.c -o test/web_api_test
//   test/web_api_test
//
// Links web_api.c (pure JSON helpers only), config.c and the stock cJSON. The
// httpd handlers inside web_api.c need esp_http_server.h and are compiled out on
// the host (WEB_API_HAVE_HTTPD), so they are deliberately not covered here.
//
// Covers: config->JSON->config round-trip (24 fields), status->JSON (all keys and
// values, alarms bit array, status word), json_to_config with an out-of-range
// value -> error + bad_field, partial JSON merged into the current values, and
// malformed / non-object JSON -> error + bad_field = CONFIG_FIELD_COUNT.

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "config.h"
#include "flexem_master.h"
#include "snapshot.h"
#include "web_api.h"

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

static void check_double(double actual, double expected, const char *name)
{
    if (fabs(actual - expected) < 1e-4) {
        printf("ok:   %s\n", name);
    } else {
        printf("FAIL: %s (got %.6f, want %.6f)\n", name, actual, expected);
        g_failures++;
    }
}

static void check_bool(int actual, int expected, const char *name)
{
    check_int(actual, expected, name);
}

// Read a number member of a parsed JSON object, or 0 when absent/not a number.
static double json_number(const cJSON *obj, const char *key)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);

    if ((item == NULL) || (!cJSON_IsNumber(item))) {
        return 0.0;
    }
    return item->valuedouble;
}

// Read a bool member of a parsed JSON object, or -1 when absent/not a bool.
static int json_bool(const cJSON *obj, const char *key)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);

    if ((item == NULL) || (!cJSON_IsBool(item))) {
        return -1;
    }
    return cJSON_IsTrue(item) ? 1 : 0;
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

// A non-default but valid configuration covering every field and its extremes.
static void fill_config(converter_config_t *c)
{
    config_set_defaults(c);
    c->flexem_baud = 115200u;
    c->flexem_parity = CONFIG_PARITY_EVEN;
    c->flexem_stop = 2u;
    c->flexem_poll_ms = 500u;
    c->flexem_timeout_ms = 250u;
    c->flexem_retries = 5u;
    c->flexem_grace_ms = 7000u;
    c->modbus_slave_id = 247u;
    c->modbus_tcp_port = 10502u;
    c->modbus_tcp_clients = 8u;
    c->modbus_addr_shift = -1;
    c->modbus_undefined_policy = CONFIG_POLICY_ZEROS;
    c->modbus_word_order = CONFIG_WORD_ORDER_CDAB;
    c->modbus_reg_co2 = 125u;
    c->modbus_reg_temp_env = 135u;
    c->modbus_reg_temp_chamber = 137u;
    c->modbus_reg_setpoint_temp = 139u;
    c->modbus_reg_setpoint_co2 = 141u;
    c->modbus_coil_base = 3301u;
    c->modbus_diag_base = 65535u;
    c->alarm_polarity = CONFIG_POLARITY_INVERTED;
    c->rtu_baud = 38400u;
    c->rtu_parity = CONFIG_PARITY_ODD;
    c->rtu_stop = 2u;
}

// Parse `buf` and check that every config key is present with the right type.
static void check_config_keys(const char *buf, const converter_config_t *c)
{
    cJSON *root = cJSON_Parse(buf);

    check_int(root != NULL, 1, "config JSON parses");
    if (root == NULL) {
        return;
    }
    check_int(cJSON_IsObject(root), 1, "config JSON is an object");
    check_u32((uint32_t)json_number(root, "flexem_baud"), c->flexem_baud, "flexem_baud");
    check_u32((uint32_t)json_number(root, "flexem_parity"), c->flexem_parity, "flexem_parity");
    check_u32((uint32_t)json_number(root, "flexem_stop"), c->flexem_stop, "flexem_stop");
    check_u32((uint32_t)json_number(root, "flexem_poll_ms"), c->flexem_poll_ms, "flexem_poll_ms");
    check_u32((uint32_t)json_number(root, "flexem_timeout_ms"), c->flexem_timeout_ms, "flexem_timeout_ms");
    check_u32((uint32_t)json_number(root, "flexem_retries"), c->flexem_retries, "flexem_retries");
    check_u32((uint32_t)json_number(root, "flexem_grace_ms"), c->flexem_grace_ms, "flexem_grace_ms");
    check_u32((uint32_t)json_number(root, "modbus_slave_id"), c->modbus_slave_id, "modbus_slave_id");
    check_u32((uint32_t)json_number(root, "modbus_tcp_port"), c->modbus_tcp_port, "modbus_tcp_port");
    check_u32((uint32_t)json_number(root, "modbus_tcp_clients"), c->modbus_tcp_clients,
              "modbus_tcp_clients");
    check_int((int)json_number(root, "modbus_addr_shift"), c->modbus_addr_shift, "modbus_addr_shift");
    check_u32((uint32_t)json_number(root, "modbus_undefined_policy"), c->modbus_undefined_policy,
              "modbus_undefined_policy");
    check_u32((uint32_t)json_number(root, "modbus_word_order"), c->modbus_word_order,
              "modbus_word_order");
    check_u32((uint32_t)json_number(root, "modbus_reg_co2"), c->modbus_reg_co2, "modbus_reg_co2");
    check_u32((uint32_t)json_number(root, "modbus_reg_temp_env"), c->modbus_reg_temp_env,
              "modbus_reg_temp_env");
    check_u32((uint32_t)json_number(root, "modbus_reg_temp_chamber"), c->modbus_reg_temp_chamber,
              "modbus_reg_temp_chamber");
    check_u32((uint32_t)json_number(root, "modbus_reg_setpoint_temp"), c->modbus_reg_setpoint_temp,
              "modbus_reg_setpoint_temp");
    check_u32((uint32_t)json_number(root, "modbus_reg_setpoint_co2"), c->modbus_reg_setpoint_co2,
              "modbus_reg_setpoint_co2");
    check_u32((uint32_t)json_number(root, "modbus_coil_base"), c->modbus_coil_base,
              "modbus_coil_base");
    check_u32((uint32_t)json_number(root, "modbus_diag_base"), c->modbus_diag_base,
              "modbus_diag_base");
    check_u32((uint32_t)json_number(root, "alarm_polarity"), c->alarm_polarity, "alarm_polarity");
    check_u32((uint32_t)json_number(root, "rtu_baud"), c->rtu_baud, "rtu_baud");
    check_u32((uint32_t)json_number(root, "rtu_parity"), c->rtu_parity, "rtu_parity");
    check_u32((uint32_t)json_number(root, "rtu_stop"), c->rtu_stop, "rtu_stop");
    cJSON_Delete(root);
}

static void test_config_roundtrip(void)
{
    converter_config_t src;
    converter_config_t dst;
    char buf[2048];
    int bad_field = -1;

    fill_config(&src);
    check_int(web_api_config_to_json(&src, buf, sizeof(buf)), 0, "config_to_json");
    check_config_keys(buf, &src);

    config_set_defaults(&dst);
    check_int(web_api_json_to_config(buf, &dst, &bad_field), 0, "json_to_config round-trip");
    check_int(bad_field, -1, "  bad_field untouched on success");
    check_int(config_fields_equal(&src, &dst), 1, "  round-trip config identical");

    // Defaults round-trip too.
    config_set_defaults(&src);
    check_int(web_api_config_to_json(&src, buf, sizeof(buf)), 0, "config_to_json defaults");
    config_set_defaults(&dst);
    check_int(web_api_json_to_config(buf, &dst, &bad_field), 0, "json_to_config defaults");
    check_int(config_fields_equal(&src, &dst), 1, "  defaults round-trip");
}

static void test_config_partial_merge(void)
{
    converter_config_t c;
    int bad_field = -1;

    config_set_defaults(&c);
    check_int(web_api_json_to_config("{\"flexem_baud\":115200,\"modbus_addr_shift\":-1}", &c,
                                     &bad_field),
              0, "partial JSON merges");
    check_u32(c.flexem_baud, 115200u, "  flexem_baud overridden");
    check_int(c.modbus_addr_shift, -1, "  modbus_addr_shift overridden");
    check_u32(c.flexem_poll_ms, CONFIG_DEFAULT_FLEXEM_POLL_MS, "  flexem_poll_ms untouched");
    check_u32(c.modbus_tcp_port, CONFIG_DEFAULT_MODBUS_TCP_PORT, "  modbus_tcp_port untouched");
    check_int(c.modbus_word_order, CONFIG_WORD_ORDER_ABCD, "  modbus_word_order untouched");
    check_u32(c.alarm_polarity, CONFIG_POLARITY_NORMAL, "  alarm_polarity untouched");
    check_u32(c.rtu_baud, CONFIG_DEFAULT_RTU_BAUD, "  rtu_baud untouched");
    check_int(c.rtu_parity, CONFIG_DEFAULT_RTU_PARITY, "  rtu_parity untouched");
    check_int(c.rtu_stop, CONFIG_DEFAULT_RTU_STOP, "  rtu_stop untouched");

    check_int(web_api_json_to_config("{\"rtu_baud\":57600,\"rtu_parity\":2,\"rtu_stop\":2}", &c,
                                     &bad_field),
              0, "partial JSON sets the RTU line");
    check_u32(c.rtu_baud, 57600u, "  rtu_baud overridden");
    check_int(c.rtu_parity, CONFIG_PARITY_ODD, "  rtu_parity overridden");
    check_int(c.rtu_stop, 2, "  rtu_stop overridden");
    check_u32(c.flexem_baud, 115200u, "  flexem_baud kept");
}

static void test_config_invalid(void)
{
    converter_config_t c;
    int bad_field = -1;

    config_set_defaults(&c);
    check_int(web_api_json_to_config("{\"flexem_baud\":1199}", &c, &bad_field), -1,
              "out-of-range flexem_baud -> -1");
    check_int(bad_field, CONFIG_FIELD_FLEXEM_BAUD, "  bad_field = FLEXEM_BAUD");

    bad_field = -1;
    check_int(web_api_json_to_config("{\"modbus_tcp_port\":0}", &c, &bad_field), -1,
              "modbus_tcp_port 0 -> -1");
    check_int(bad_field, CONFIG_FIELD_MODBUS_TCP_PORT, "  bad_field = TCP_PORT");

    bad_field = -1;
    check_int(web_api_json_to_config("{\"modbus_reg_co2\":65536}", &c, &bad_field), -1,
              "modbus_reg_co2 65536 -> -1");
    check_int(bad_field, CONFIG_FIELD_MODBUS_REG_CO2, "  bad_field = REG_CO2");

    bad_field = -1;
    check_int(web_api_json_to_config("{\"modbus_addr_shift\":1}", &c, &bad_field), -1,
              "modbus_addr_shift 1 -> -1");
    check_int(bad_field, CONFIG_FIELD_MODBUS_ADDR_SHIFT, "  bad_field = ADDR_SHIFT");

    bad_field = -1;
    check_int(web_api_json_to_config("{\"flexem_retries\":3.5}", &c, &bad_field), -1,
              "fractional flexem_retries -> -1");
    check_int(bad_field, CONFIG_FIELD_FLEXEM_RETRIES, "  bad_field = RETRIES");

    bad_field = -1;
    check_int(web_api_json_to_config("{\"alarm_polarity\":\"normal\"}", &c, &bad_field), -1,
              "string alarm_polarity -> -1");
    check_int(bad_field, CONFIG_FIELD_ALARM_POLARITY, "  bad_field = ALARM_POLARITY");

    bad_field = -1;
    check_int(web_api_json_to_config("{\"rtu_baud\":1199}", &c, &bad_field), -1,
              "out-of-range rtu_baud -> -1");
    check_int(bad_field, CONFIG_FIELD_RTU_BAUD, "  bad_field = RTU_BAUD");

    bad_field = -1;
    check_int(web_api_json_to_config("{\"rtu_parity\":3}", &c, &bad_field), -1,
              "out-of-range rtu_parity -> -1");
    check_int(bad_field, CONFIG_FIELD_RTU_PARITY, "  bad_field = RTU_PARITY");

    bad_field = -1;
    check_int(web_api_json_to_config("{\"rtu_stop\":3}", &c, &bad_field), -1,
              "out-of-range rtu_stop -> -1");
    check_int(bad_field, CONFIG_FIELD_RTU_STOP, "  bad_field = RTU_STOP");
}

static void test_config_malformed(void)
{
    converter_config_t c;
    int bad_field = -1;

    config_set_defaults(&c);
    check_int(web_api_json_to_config("not json", &c, &bad_field), -1, "malformed JSON -> -1");
    check_int(bad_field, CONFIG_FIELD_COUNT, "  bad_field = COUNT");

    bad_field = -1;
    check_int(web_api_json_to_config("[1,2,3]", &c, &bad_field), -1, "non-object root -> -1");
    check_int(bad_field, CONFIG_FIELD_COUNT, "  bad_field = COUNT");

    bad_field = -1;
    check_int(web_api_json_to_config("42", &c, &bad_field), -1, "scalar root -> -1");
    check_int(bad_field, CONFIG_FIELD_COUNT, "  bad_field = COUNT");

    bad_field = -1;
    check_int(web_api_json_to_config(NULL, &c, &bad_field), -1, "NULL json -> -1");
    check_int(bad_field, CONFIG_FIELD_COUNT, "  bad_field = COUNT");
}

static void test_status(void)
{
    snapshot_t snap;
    flexem_master_status_t st;
    char buf[2048];
    cJSON *root;
    cJSON *alarms;
    int i;

    memset(&snap, 0, sizeof(snap));
    memset(&st, 0, sizeof(st));
    snap.co2_pct = 5.0f;
    snap.env_temp = 24.5f;
    snap.chamber_temp = 37.25f;
    snap.setpoint_temp = 37.0f;
    snap.setpoint_co2 = 5.0f;
    snap.alarms = 0x8005u;   // bits 0, 2 and 15 set
    snap.door_open = true;
    snap.plc_alive = true;
    snap.stale = false;
    st.poll_fail = 3u;
    st.last_error = FLEXEM_MASTER_ERR_NO_RESPONSE;
    st.sec_since_last_ok = 12u;

    check_int(web_api_status_to_json(&snap, &st, 123456u, 0x1234u, buf, sizeof(buf)), 0,
              "status_to_json");

    root = cJSON_Parse(buf);
    check_int(root != NULL, 1, "status JSON parses");
    if (root == NULL) {
        return;
    }

    check_double(json_number(root, "co2_pct"), 5.0, "co2_pct");
    check_double(json_number(root, "env_temp"), 24.5, "env_temp");
    check_double(json_number(root, "chamber_temp"), 37.25, "chamber_temp");
    check_double(json_number(root, "setpoint_temp"), 37.0, "setpoint_temp");
    check_double(json_number(root, "setpoint_co2"), 5.0, "setpoint_co2");
    check_bool(json_bool(root, "door_open"), 1, "door_open");
    check_bool(json_bool(root, "stale"), 0, "stale");
    check_bool(json_bool(root, "plc_alive"), 1, "plc_alive");

    // status_word: PLC connected (bit 0) + timeout (bit 2) = 0x05.
    check_u32((uint32_t)json_number(root, "status_word"), 0x05u, "status_word");
    check_u32((uint32_t)json_number(root, "last_error"), FLEXEM_MASTER_ERR_NO_RESPONSE,
              "last_error");
    check_u32((uint32_t)json_number(root, "poll_fail"), 3u, "poll_fail");
    check_u32((uint32_t)json_number(root, "sec_since"), 12u, "sec_since");
    check_u32((uint32_t)json_number(root, "uptime"), 123456u, "uptime");
    check_u32((uint32_t)json_number(root, "version"), 0x1234u, "version");

    alarms = cJSON_GetObjectItemCaseSensitive(root, "alarms");
    check_int(alarms != NULL, 1, "alarms present");
    if (alarms != NULL) {
        check_int(cJSON_IsArray(alarms), 1, "alarms is an array");
        check_int(cJSON_GetArraySize(alarms), SNAPSHOT_ALARM_COUNT, "alarms size 16");
        for (i = 0; i < SNAPSHOT_ALARM_COUNT; i++) {
            const cJSON *bit = cJSON_GetArrayItem(alarms, i);
            int expected = (int)((snap.alarms >> i) & 1u);

            check_int((bit != NULL) && cJSON_IsBool(bit) ? (cJSON_IsTrue(bit) ? 1 : 0) : -1,
                      expected, "  alarm bit");
        }
    }

    cJSON_Delete(root);

    // A stale snapshot with a bad (out-of-range) error code clamps to 0 and sets
    // the data-invalid bit (7) plus the stale bit (1) = 0x82.
    memset(&snap, 0, sizeof(snap));
    memset(&st, 0, sizeof(st));
    snap.stale = true;
    st.last_error = 99;
    check_int(web_api_status_to_json(&snap, &st, 0u, 0u, buf, sizeof(buf)), 0, "stale status");
    root = cJSON_Parse(buf);
    check_int(root != NULL, 1, "stale status parses");
    if (root != NULL) {
        check_u32((uint32_t)json_number(root, "status_word"), 0x82u, "stale status_word");
        check_u32((uint32_t)json_number(root, "last_error"), 0u, "clamped last_error");
        check_bool(json_bool(root, "plc_alive"), 0, "plc_alive false");
        cJSON_Delete(root);
    }

    // NULL arguments.
    check_int(web_api_status_to_json(NULL, &st, 0u, 0u, buf, sizeof(buf)), -1, "status NULL snap");
    check_int(web_api_status_to_json(&snap, NULL, 0u, 0u, buf, sizeof(buf)), -1, "status NULL st");
}

int main(void)
{
    printf("web_api unit test\n");
    test_config_roundtrip();
    test_config_partial_merge();
    test_config_invalid();
    test_config_malformed();
    test_status();

    if (g_failures == 0) {
        printf("PASS\n");
        return 0;
    }
    printf("FAILED: %d checks\n", g_failures);
    return 1;
}
