#include "web_api.h"

#include <string.h>

#include "cJSON.h"

#if WEB_API_HAVE_HTTPD
#include <esp_log.h>

#include "http_server_register.h"
#include "nvs_config.h"
#endif

// ---------------------------------------------------------------------------
// Pure JSON helpers (cJSON only, host unit-tested). flexem2modbus_plan.md §11
// fixes the config key names and §5.2 the status key names; rtu_* were added
// for the RS-485-2 line parameters.
// ---------------------------------------------------------------------------

// Config keys (flexem2modbus_plan.md §11), in struct order.
#define WEB_API_KEY_FLEXEM_BAUD              "flexem_baud"
#define WEB_API_KEY_FLEXEM_PARITY            "flexem_parity"
#define WEB_API_KEY_FLEXEM_STOP              "flexem_stop"
#define WEB_API_KEY_FLEXEM_POLL_MS           "flexem_poll_ms"
#define WEB_API_KEY_FLEXEM_TIMEOUT_MS        "flexem_timeout_ms"
#define WEB_API_KEY_FLEXEM_RETRIES           "flexem_retries"
#define WEB_API_KEY_FLEXEM_GRACE_MS          "flexem_grace_ms"
#define WEB_API_KEY_MODBUS_SLAVE_ID          "modbus_slave_id"
#define WEB_API_KEY_MODBUS_TCP_PORT          "modbus_tcp_port"
#define WEB_API_KEY_MODBUS_TCP_CLIENTS       "modbus_tcp_clients"
#define WEB_API_KEY_MODBUS_ADDR_SHIFT        "modbus_addr_shift"
#define WEB_API_KEY_MODBUS_UNDEFINED_POLICY  "modbus_undefined_policy"
#define WEB_API_KEY_MODBUS_WORD_ORDER        "modbus_word_order"
#define WEB_API_KEY_MODBUS_REG_CO2           "modbus_reg_co2"
#define WEB_API_KEY_MODBUS_REG_TEMP_ENV      "modbus_reg_temp_env"
#define WEB_API_KEY_MODBUS_REG_TEMP_CHAMBER  "modbus_reg_temp_chamber"
#define WEB_API_KEY_MODBUS_REG_SETPOINT_TEMP "modbus_reg_setpoint_temp"
#define WEB_API_KEY_MODBUS_REG_SETPOINT_CO2  "modbus_reg_setpoint_co2"
#define WEB_API_KEY_MODBUS_COIL_BASE         "modbus_coil_base"
#define WEB_API_KEY_MODBUS_DIAG_BASE         "modbus_diag_base"
#define WEB_API_KEY_ALARM_POLARITY           "alarm_polarity"
#define WEB_API_KEY_RTU_BAUD                 "rtu_baud"
#define WEB_API_KEY_RTU_PARITY               "rtu_parity"
#define WEB_API_KEY_RTU_STOP                 "rtu_stop"

// Status keys (flexem2modbus_plan.md §5.2).
#define WEB_API_KEY_STATUS_CO2_PCT       "co2_pct"
#define WEB_API_KEY_STATUS_ENV_TEMP      "env_temp"
#define WEB_API_KEY_STATUS_CHAMBER_TEMP  "chamber_temp"
#define WEB_API_KEY_STATUS_SETPOINT_TEMP "setpoint_temp"
#define WEB_API_KEY_STATUS_SETPOINT_CO2  "setpoint_co2"
#define WEB_API_KEY_STATUS_DOOR_OPEN     "door_open"
#define WEB_API_KEY_STATUS_ALARMS        "alarms"
#define WEB_API_KEY_STATUS_STALE         "stale"
#define WEB_API_KEY_STATUS_PLC_ALIVE     "plc_alive"
#define WEB_API_KEY_STATUS_WORD          "status_word"
#define WEB_API_KEY_STATUS_LAST_ERROR    "last_error"
#define WEB_API_KEY_STATUS_POLL_FAIL     "poll_fail"
#define WEB_API_KEY_STATUS_SEC_SINCE     "sec_since"
#define WEB_API_KEY_STATUS_UPTIME        "uptime"
#define WEB_API_KEY_STATUS_VERSION       "version"

// Status word bits (flexem2modbus_plan.md §5.1). Bits 4/5 (MIO self-check and
// config-invalid) are firmware diagnostics not available to web_api_status_to_json,
// so they stay 0 here; the Modbus register 100 carries them via modbus_map.c.
#define WEB_API_STATUS_BIT_PLC_CONNECTED (1u << 0)
#define WEB_API_STATUS_BIT_STALE         (1u << 1)
#define WEB_API_STATUS_BIT_TIMEOUT       (1u << 2)
#define WEB_API_STATUS_BIT_CHECKSUM      (1u << 3)
#define WEB_API_STATUS_BIT_DATA_INVALID  (1u << 7)

// Upper bound of the u16 config fields (1-based, 0 rejected by config_validate).
#define WEB_API_U16_MAX (65535L)

// JSON buffer for the httpd handlers (config and status both fit well under it).
#define WEB_API_JSON_BUF_SIZE (1024)

// Add a number member; returns 0 on success, -1 on allocation failure.
static int web_api_add_num(cJSON *obj, const char *key, double value)
{
    if (cJSON_AddNumberToObject(obj, key, value) == NULL) {
        return -1;
    }
    return 0;
}

// Read member `key` of a JSON object as a whole number within [min, max].
// Returns 1 = present and stored in *out, 0 = absent, -1 = present but not a
// whole number or out of range.
static int web_api_read_range(const cJSON *obj, const char *key, long min, long max, long *out)
{
    const cJSON *item;
    double d;

    if ((obj == NULL) || (key == NULL) || (out == NULL)) {
        return -1;
    }
    item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (item == NULL) {
        return 0;
    }
    if (!cJSON_IsNumber(item)) {
        return -1;
    }
    d = item->valuedouble;
    if ((d < (double)min) || (d > (double)max)) {
        return -1;
    }
    // d is bounded by [min, max] (small), so the long cast below is defined; the
    // comparison rejects fractional numbers.
    if (d != (double)(long)d) {
        return -1;
    }
    *out = (long)d;
    return 1;
}

int web_api_config_to_json(const converter_config_t *c, char *buf, size_t cap)
{
    cJSON *root;
    cJSON_bool printed;

    if ((c == NULL) || (buf == NULL) || (cap == 0u)) {
        return -1;
    }

    root = cJSON_CreateObject();
    if (root == NULL) {
        return -1;
    }

    if ((web_api_add_num(root, WEB_API_KEY_FLEXEM_BAUD, (double)c->flexem_baud) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_FLEXEM_PARITY, (double)c->flexem_parity) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_FLEXEM_STOP, (double)c->flexem_stop) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_FLEXEM_POLL_MS, (double)c->flexem_poll_ms) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_FLEXEM_TIMEOUT_MS, (double)c->flexem_timeout_ms) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_FLEXEM_RETRIES, (double)c->flexem_retries) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_FLEXEM_GRACE_MS, (double)c->flexem_grace_ms) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_MODBUS_SLAVE_ID, (double)c->modbus_slave_id) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_MODBUS_TCP_PORT, (double)c->modbus_tcp_port) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_MODBUS_TCP_CLIENTS, (double)c->modbus_tcp_clients) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_MODBUS_ADDR_SHIFT, (double)c->modbus_addr_shift) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_MODBUS_UNDEFINED_POLICY,
                         (double)c->modbus_undefined_policy) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_MODBUS_WORD_ORDER, (double)c->modbus_word_order) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_MODBUS_REG_CO2, (double)c->modbus_reg_co2) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_MODBUS_REG_TEMP_ENV, (double)c->modbus_reg_temp_env) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_MODBUS_REG_TEMP_CHAMBER,
                         (double)c->modbus_reg_temp_chamber) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_MODBUS_REG_SETPOINT_TEMP,
                         (double)c->modbus_reg_setpoint_temp) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_MODBUS_REG_SETPOINT_CO2,
                         (double)c->modbus_reg_setpoint_co2) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_MODBUS_COIL_BASE, (double)c->modbus_coil_base) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_MODBUS_DIAG_BASE, (double)c->modbus_diag_base) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_ALARM_POLARITY, (double)c->alarm_polarity) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_RTU_BAUD, (double)c->rtu_baud) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_RTU_PARITY, (double)c->rtu_parity) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_RTU_STOP, (double)c->rtu_stop) != 0))
    {
        cJSON_Delete(root);
        return -1;
    }

    printed = cJSON_PrintPreallocated(root, buf, (int)cap, 0);
    cJSON_Delete(root);
    if (!printed) {
        buf[0] = '\0';
        return -1;
    }
    return 0;
}

// Apply the fields present in `root` onto `c`. Returns -1 when every present
// field was read cleanly, otherwise the first offending config_field_t code.
static int web_api_apply_fields(const cJSON *root, converter_config_t *c)
{
    long v;
    int r;

    r = web_api_read_range(root, WEB_API_KEY_FLEXEM_BAUD, CONFIG_MIN_FLEXEM_BAUD,
                           CONFIG_MAX_FLEXEM_BAUD, &v);
    if (r < 0) {
        return CONFIG_FIELD_FLEXEM_BAUD;
    }
    if (r == 1) {
        c->flexem_baud = (uint32_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_FLEXEM_PARITY, CONFIG_PARITY_NONE, CONFIG_PARITY_ODD, &v);
    if (r < 0) {
        return CONFIG_FIELD_FLEXEM_PARITY;
    }
    if (r == 1) {
        c->flexem_parity = (uint8_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_FLEXEM_STOP, CONFIG_MIN_FLEXEM_STOP,
                           CONFIG_MAX_FLEXEM_STOP, &v);
    if (r < 0) {
        return CONFIG_FIELD_FLEXEM_STOP;
    }
    if (r == 1) {
        c->flexem_stop = (uint8_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_FLEXEM_POLL_MS, CONFIG_MIN_FLEXEM_POLL_MS,
                           CONFIG_MAX_FLEXEM_POLL_MS, &v);
    if (r < 0) {
        return CONFIG_FIELD_FLEXEM_POLL_MS;
    }
    if (r == 1) {
        c->flexem_poll_ms = (uint32_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_FLEXEM_TIMEOUT_MS, CONFIG_MIN_FLEXEM_TIMEOUT_MS,
                           CONFIG_MAX_FLEXEM_TIMEOUT_MS, &v);
    if (r < 0) {
        return CONFIG_FIELD_FLEXEM_TIMEOUT_MS;
    }
    if (r == 1) {
        c->flexem_timeout_ms = (uint32_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_FLEXEM_RETRIES, 0L, CONFIG_MAX_FLEXEM_RETRIES, &v);
    if (r < 0) {
        return CONFIG_FIELD_FLEXEM_RETRIES;
    }
    if (r == 1) {
        c->flexem_retries = (uint8_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_FLEXEM_GRACE_MS, CONFIG_MIN_FLEXEM_GRACE_MS,
                           CONFIG_MAX_FLEXEM_GRACE_MS, &v);
    if (r < 0) {
        return CONFIG_FIELD_FLEXEM_GRACE_MS;
    }
    if (r == 1) {
        c->flexem_grace_ms = (uint32_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_MODBUS_SLAVE_ID, CONFIG_MIN_MODBUS_SLAVE_ID,
                           CONFIG_MAX_MODBUS_SLAVE_ID, &v);
    if (r < 0) {
        return CONFIG_FIELD_MODBUS_SLAVE_ID;
    }
    if (r == 1) {
        c->modbus_slave_id = (uint8_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_MODBUS_TCP_PORT, CONFIG_MIN_MODBUS_TCP_PORT,
                           WEB_API_U16_MAX, &v);
    if (r < 0) {
        return CONFIG_FIELD_MODBUS_TCP_PORT;
    }
    if (r == 1) {
        c->modbus_tcp_port = (uint16_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_MODBUS_TCP_CLIENTS, CONFIG_MIN_MODBUS_TCP_CLIENTS,
                           CONFIG_MAX_MODBUS_TCP_CLIENTS, &v);
    if (r < 0) {
        return CONFIG_FIELD_MODBUS_TCP_CLIENTS;
    }
    if (r == 1) {
        c->modbus_tcp_clients = (uint8_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_MODBUS_ADDR_SHIFT, CONFIG_ADDR_SHIFT_MIN,
                           CONFIG_ADDR_SHIFT_MAX, &v);
    if (r < 0) {
        return CONFIG_FIELD_MODBUS_ADDR_SHIFT;
    }
    if (r == 1) {
        c->modbus_addr_shift = (int8_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_MODBUS_UNDEFINED_POLICY, CONFIG_POLICY_STRICT,
                           CONFIG_POLICY_ZEROS, &v);
    if (r < 0) {
        return CONFIG_FIELD_MODBUS_UNDEFINED_POLICY;
    }
    if (r == 1) {
        c->modbus_undefined_policy = (uint8_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_MODBUS_WORD_ORDER, CONFIG_WORD_ORDER_ABCD,
                           CONFIG_WORD_ORDER_CDAB, &v);
    if (r < 0) {
        return CONFIG_FIELD_MODBUS_WORD_ORDER;
    }
    if (r == 1) {
        c->modbus_word_order = (uint8_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_MODBUS_REG_CO2, CONFIG_REG_ADDR_MIN, WEB_API_U16_MAX, &v);
    if (r < 0) {
        return CONFIG_FIELD_MODBUS_REG_CO2;
    }
    if (r == 1) {
        c->modbus_reg_co2 = (uint16_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_MODBUS_REG_TEMP_ENV, CONFIG_REG_ADDR_MIN,
                           WEB_API_U16_MAX, &v);
    if (r < 0) {
        return CONFIG_FIELD_MODBUS_REG_TEMP_ENV;
    }
    if (r == 1) {
        c->modbus_reg_temp_env = (uint16_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_MODBUS_REG_TEMP_CHAMBER, CONFIG_REG_ADDR_MIN,
                           WEB_API_U16_MAX, &v);
    if (r < 0) {
        return CONFIG_FIELD_MODBUS_REG_TEMP_CHAMBER;
    }
    if (r == 1) {
        c->modbus_reg_temp_chamber = (uint16_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_MODBUS_REG_SETPOINT_TEMP, CONFIG_REG_ADDR_MIN,
                           WEB_API_U16_MAX, &v);
    if (r < 0) {
        return CONFIG_FIELD_MODBUS_REG_SETPOINT_TEMP;
    }
    if (r == 1) {
        c->modbus_reg_setpoint_temp = (uint16_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_MODBUS_REG_SETPOINT_CO2, CONFIG_REG_ADDR_MIN,
                           WEB_API_U16_MAX, &v);
    if (r < 0) {
        return CONFIG_FIELD_MODBUS_REG_SETPOINT_CO2;
    }
    if (r == 1) {
        c->modbus_reg_setpoint_co2 = (uint16_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_MODBUS_COIL_BASE, CONFIG_REG_ADDR_MIN,
                           WEB_API_U16_MAX, &v);
    if (r < 0) {
        return CONFIG_FIELD_MODBUS_COIL_BASE;
    }
    if (r == 1) {
        c->modbus_coil_base = (uint16_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_MODBUS_DIAG_BASE, CONFIG_REG_ADDR_MIN,
                           WEB_API_U16_MAX, &v);
    if (r < 0) {
        return CONFIG_FIELD_MODBUS_DIAG_BASE;
    }
    if (r == 1) {
        c->modbus_diag_base = (uint16_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_ALARM_POLARITY, CONFIG_POLARITY_NORMAL,
                           CONFIG_POLARITY_INVERTED, &v);
    if (r < 0) {
        return CONFIG_FIELD_ALARM_POLARITY;
    }
    if (r == 1) {
        c->alarm_polarity = (uint8_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_RTU_BAUD, CONFIG_MIN_RTU_BAUD,
                           CONFIG_MAX_RTU_BAUD, &v);
    if (r < 0) {
        return CONFIG_FIELD_RTU_BAUD;
    }
    if (r == 1) {
        c->rtu_baud = (uint32_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_RTU_PARITY, CONFIG_PARITY_NONE, CONFIG_PARITY_ODD, &v);
    if (r < 0) {
        return CONFIG_FIELD_RTU_PARITY;
    }
    if (r == 1) {
        c->rtu_parity = (uint8_t)v;
    }

    r = web_api_read_range(root, WEB_API_KEY_RTU_STOP, CONFIG_MIN_RTU_STOP,
                           CONFIG_MAX_RTU_STOP, &v);
    if (r < 0) {
        return CONFIG_FIELD_RTU_STOP;
    }
    if (r == 1) {
        c->rtu_stop = (uint8_t)v;
    }

    return -1;
}

int web_api_json_to_config(const char *json, converter_config_t *c, int *bad_field)
{
    cJSON *root;
    int field;

    if ((json == NULL) || (c == NULL)) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_COUNT;
        }
        return -1;
    }

    root = cJSON_Parse(json);
    if ((root == NULL) || (!cJSON_IsObject(root))) {
        if (root != NULL) {
            cJSON_Delete(root);
        }
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_COUNT;
        }
        return -1;
    }

    field = web_api_apply_fields(root, c);
    cJSON_Delete(root);
    if (field >= 0) {
        if (bad_field != NULL) {
            *bad_field = field;
        }
        return -1;
    }

    return config_validate(c, bad_field);
}

// Status word (register 100) from the snapshot flags and the last error code,
// mirroring modbus_map_status_word() minus the firmware-diagnostic bits 4/5.
static uint16_t web_api_status_word(const snapshot_t *s, const flexem_master_status_t *st)
{
    uint16_t word = 0u;

    if (s->plc_alive) {
        word |= WEB_API_STATUS_BIT_PLC_CONNECTED;
    }
    if (s->stale) {
        word |= WEB_API_STATUS_BIT_STALE;
    }
    if (st->last_error == FLEXEM_MASTER_ERR_NO_RESPONSE) {
        word |= WEB_API_STATUS_BIT_TIMEOUT;
    }
    if ((st->last_error == FLEXEM_MASTER_ERR_BAD_CHECKSUM) ||
        (st->last_error == FLEXEM_MASTER_ERR_BAD_FRAME) ||
        (st->last_error == FLEXEM_MASTER_ERR_OVERFLOW))
    {
        word |= WEB_API_STATUS_BIT_CHECKSUM;
    }
    if (s->stale) {
        word |= WEB_API_STATUS_BIT_DATA_INVALID;
    }
    return word;
}

// Clamp the master error code to the documented 0..4 range before exposing it.
static int web_api_clamp_error(int last_error)
{
    if ((last_error < FLEXEM_MASTER_ERR_NONE) || (last_error > FLEXEM_MASTER_ERR_OVERFLOW)) {
        return FLEXEM_MASTER_ERR_NONE;
    }
    return last_error;
}

int web_api_status_to_json(const snapshot_t *s, const flexem_master_status_t *st,
                           uint32_t uptime, uint16_t version, char *buf, size_t cap)
{
    cJSON *root;
    cJSON *alarms;
    cJSON_bool printed;
    int i;

    if ((s == NULL) || (st == NULL) || (buf == NULL) || (cap == 0u)) {
        return -1;
    }

    root = cJSON_CreateObject();
    if (root == NULL) {
        return -1;
    }
    alarms = cJSON_CreateArray();
    if (alarms == NULL) {
        cJSON_Delete(root);
        return -1;
    }
    if (!cJSON_AddItemToObject(root, WEB_API_KEY_STATUS_ALARMS, alarms)) {
        // Unreachable in practice (both pointers valid); delete both so a later
        // cJSON_Delete(root) is never left with a dangling reference.
        cJSON_Delete(alarms);
        cJSON_Delete(root);
        return -1;
    }

    for (i = 0; i < SNAPSHOT_ALARM_COUNT; i++) {
        cJSON *bit = cJSON_CreateBool((cJSON_bool)((s->alarms >> i) & 1u));

        if (bit == NULL) {
            cJSON_Delete(root);
            return -1;
        }
        if (!cJSON_AddItemToArray(alarms, bit)) {
            cJSON_Delete(bit);
            cJSON_Delete(root);
            return -1;
        }
    }

    if ((web_api_add_num(root, WEB_API_KEY_STATUS_CO2_PCT, (double)s->co2_pct) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_STATUS_ENV_TEMP, (double)s->env_temp) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_STATUS_CHAMBER_TEMP, (double)s->chamber_temp) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_STATUS_SETPOINT_TEMP, (double)s->setpoint_temp) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_STATUS_SETPOINT_CO2, (double)s->setpoint_co2) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_STATUS_WORD, (double)web_api_status_word(s, st)) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_STATUS_LAST_ERROR,
                         (double)web_api_clamp_error(st->last_error)) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_STATUS_POLL_FAIL, (double)st->poll_fail) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_STATUS_SEC_SINCE, (double)st->sec_since_last_ok) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_STATUS_UPTIME, (double)uptime) != 0) ||
        (web_api_add_num(root, WEB_API_KEY_STATUS_VERSION, (double)version) != 0) ||
        (cJSON_AddBoolToObject(root, WEB_API_KEY_STATUS_DOOR_OPEN, (cJSON_bool)s->door_open) == NULL) ||
        (cJSON_AddBoolToObject(root, WEB_API_KEY_STATUS_STALE, (cJSON_bool)s->stale) == NULL) ||
        (cJSON_AddBoolToObject(root, WEB_API_KEY_STATUS_PLC_ALIVE, (cJSON_bool)s->plc_alive) == NULL))
    {
        cJSON_Delete(root);
        return -1;
    }

    printed = cJSON_PrintPreallocated(root, buf, (int)cap, 0);
    cJSON_Delete(root);
    if (!printed) {
        buf[0] = '\0';
        return -1;
    }
    return 0;
}

// Optional apply callback and status provider (Phase 5 hooks).
static void (*web_api_apply_cb)(const converter_config_t *c) = NULL;
static web_api_status_provider_t web_api_status_provider = NULL;

void web_api_set_apply_callback(void (*apply)(const converter_config_t *c))
{
    web_api_apply_cb = apply;
}

void web_api_set_status_source(web_api_status_provider_t provider)
{
    web_api_status_provider = provider;
}

#if WEB_API_HAVE_HTTPD

// Invoke the optional apply callback with the newly stored configuration.
static void web_api_apply_config(const converter_config_t *c)
{
    if (web_api_apply_cb != NULL) {
        web_api_apply_cb(c);
    }
}

static const char *TAG = "web_api";

// JSON key name for a config_field_t code, or NULL for an out-of-range code
// (used to name the offending field in the 400 reply of POST /api/config).
static const char *web_api_field_name(int field)
{
    switch (field) {
    case CONFIG_FIELD_FLEXEM_BAUD:
        return WEB_API_KEY_FLEXEM_BAUD;
    case CONFIG_FIELD_FLEXEM_PARITY:
        return WEB_API_KEY_FLEXEM_PARITY;
    case CONFIG_FIELD_FLEXEM_STOP:
        return WEB_API_KEY_FLEXEM_STOP;
    case CONFIG_FIELD_FLEXEM_POLL_MS:
        return WEB_API_KEY_FLEXEM_POLL_MS;
    case CONFIG_FIELD_FLEXEM_TIMEOUT_MS:
        return WEB_API_KEY_FLEXEM_TIMEOUT_MS;
    case CONFIG_FIELD_FLEXEM_RETRIES:
        return WEB_API_KEY_FLEXEM_RETRIES;
    case CONFIG_FIELD_FLEXEM_GRACE_MS:
        return WEB_API_KEY_FLEXEM_GRACE_MS;
    case CONFIG_FIELD_MODBUS_SLAVE_ID:
        return WEB_API_KEY_MODBUS_SLAVE_ID;
    case CONFIG_FIELD_MODBUS_TCP_PORT:
        return WEB_API_KEY_MODBUS_TCP_PORT;
    case CONFIG_FIELD_MODBUS_TCP_CLIENTS:
        return WEB_API_KEY_MODBUS_TCP_CLIENTS;
    case CONFIG_FIELD_MODBUS_ADDR_SHIFT:
        return WEB_API_KEY_MODBUS_ADDR_SHIFT;
    case CONFIG_FIELD_MODBUS_UNDEFINED_POLICY:
        return WEB_API_KEY_MODBUS_UNDEFINED_POLICY;
    case CONFIG_FIELD_MODBUS_WORD_ORDER:
        return WEB_API_KEY_MODBUS_WORD_ORDER;
    case CONFIG_FIELD_MODBUS_REG_CO2:
        return WEB_API_KEY_MODBUS_REG_CO2;
    case CONFIG_FIELD_MODBUS_REG_TEMP_ENV:
        return WEB_API_KEY_MODBUS_REG_TEMP_ENV;
    case CONFIG_FIELD_MODBUS_REG_TEMP_CHAMBER:
        return WEB_API_KEY_MODBUS_REG_TEMP_CHAMBER;
    case CONFIG_FIELD_MODBUS_REG_SETPOINT_TEMP:
        return WEB_API_KEY_MODBUS_REG_SETPOINT_TEMP;
    case CONFIG_FIELD_MODBUS_REG_SETPOINT_CO2:
        return WEB_API_KEY_MODBUS_REG_SETPOINT_CO2;
    case CONFIG_FIELD_MODBUS_COIL_BASE:
        return WEB_API_KEY_MODBUS_COIL_BASE;
    case CONFIG_FIELD_MODBUS_DIAG_BASE:
        return WEB_API_KEY_MODBUS_DIAG_BASE;
    case CONFIG_FIELD_ALARM_POLARITY:
        return WEB_API_KEY_ALARM_POLARITY;
    case CONFIG_FIELD_RTU_BAUD:
        return WEB_API_KEY_RTU_BAUD;
    case CONFIG_FIELD_RTU_PARITY:
        return WEB_API_KEY_RTU_PARITY;
    case CONFIG_FIELD_RTU_STOP:
        return WEB_API_KEY_RTU_STOP;
    default:
        return NULL;
    }
}

// Answer 400 with {"error":"invalid_config","field_code":N,"field":"name"}.
static esp_err_t web_api_send_bad_field(httpd_req_t *req, int bad_field)
{
    cJSON *root;
    char buf[WEB_API_JSON_BUF_SIZE];
    const char *name = web_api_field_name(bad_field);

    root = cJSON_CreateObject();
    if (root == NULL) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_FAIL;
    }
    cJSON_AddStringToObject(root, "error", "invalid_config");
    cJSON_AddNumberToObject(root, "field_code", (double)bad_field);
    if (name != NULL) {
        cJSON_AddStringToObject(root, "field", name);
    }
    if (!cJSON_PrintPreallocated(root, buf, (int)sizeof(buf), 0)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "response too large");
        return ESP_FAIL;
    }
    cJSON_Delete(root);

    httpd_resp_set_status(req, "400 Bad Request");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t web_api_config_get_handler(httpd_req_t *req)
{
    converter_config_t cfg;
    char buf[WEB_API_JSON_BUF_SIZE];

    if (nvs_config_load(&cfg) != ESP_OK) {
        config_set_defaults(&cfg);
    }
    if (web_api_config_to_json(&cfg, buf, sizeof(buf)) != 0) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "failed to serialize config");
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t web_api_config_post_handler(httpd_req_t *req)
{
    converter_config_t cfg;
    char buf[WEB_API_JSON_BUF_SIZE];
    int bad_field = CONFIG_FIELD_COUNT;
    int received;

    received = httpd_req_recv(req, buf, sizeof(buf) - 1u);
    if (received <= 0) {
        web_api_send_bad_field(req, CONFIG_FIELD_COUNT);
        return ESP_OK;
    }
    buf[received] = '\0';

    if (nvs_config_load(&cfg) != ESP_OK) {
        config_set_defaults(&cfg);
    }

    if (web_api_json_to_config(buf, &cfg, &bad_field) != 0) {
        web_api_send_bad_field(req, bad_field);
        return ESP_OK;
    }

    if (nvs_config_save(&cfg) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "failed to save config");
        return ESP_FAIL;
    }
    web_api_apply_config(&cfg);

    if (web_api_config_to_json(&cfg, buf, sizeof(buf)) != 0) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "failed to serialize config");
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t web_api_status_get_handler(httpd_req_t *req)
{
    snapshot_t snap;
    flexem_master_status_t st;
    uint32_t uptime = 0u;
    uint16_t version = 0u;
    char buf[WEB_API_JSON_BUF_SIZE];

    memset(&snap, 0, sizeof(snap));
    memset(&st, 0, sizeof(st));
    snap.stale = true;

    if (web_api_status_provider != NULL) {
        web_api_status_provider(&snap, &st, &uptime, &version);
    }

    if (web_api_status_to_json(&snap, &st, uptime, version, buf, sizeof(buf)) != 0) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "failed to serialize status");
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t web_api_reset_post_handler(httpd_req_t *req)
{
    converter_config_t cfg;
    static const char ok_body[] = "{\"ok\":true}";

    if (nvs_config_reset() != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "failed to reset config");
        return ESP_FAIL;
    }
    config_set_defaults(&cfg);
    if (nvs_config_save(&cfg) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "failed to write defaults");
        return ESP_FAIL;
    }
    web_api_apply_config(&cfg);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, ok_body, (int)strlen(ok_body));
    return ESP_OK;
}

static const httpd_uri_t web_api_config_get = {
    .uri = "/api/config",
    .method = HTTP_GET,
    .handler = web_api_config_get_handler,
    .user_ctx = NULL,
};

static const httpd_uri_t web_api_config_post = {
    .uri = "/api/config",
    .method = HTTP_POST,
    .handler = web_api_config_post_handler,
    .user_ctx = NULL,
};

static const httpd_uri_t web_api_status_get = {
    .uri = "/api/status",
    .method = HTTP_GET,
    .handler = web_api_status_get_handler,
    .user_ctx = NULL,
};

static const httpd_uri_t web_api_reset_post = {
    .uri = "/api/reset",
    .method = HTTP_POST,
    .handler = web_api_reset_post_handler,
    .user_ctx = NULL,
};

esp_err_t web_api_register(httpd_handle_t server)
{
    esp_err_t ret;

    if (server == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    ret = http_server_register_uri_handler(server, &web_api_config_get);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to register GET /api/config: %s", esp_err_to_name(ret));
        return ret;
    }
    ret = http_server_register_uri_handler(server, &web_api_config_post);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to register POST /api/config: %s", esp_err_to_name(ret));
        return ret;
    }
    ret = http_server_register_uri_handler(server, &web_api_status_get);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to register GET /api/status: %s", esp_err_to_name(ret));
        return ret;
    }
    ret = http_server_register_uri_handler(server, &web_api_reset_post);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to register POST /api/reset: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "Registered /api/config, /api/status, /api/reset");
    return ESP_OK;
}

#endif // WEB_API_HAVE_HTTPD
