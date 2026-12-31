#include "config.h"

#include <string.h>

// Reflected CRC-32 polynomial (IEEE 802.3, see config.h).
#define CONFIG_CRC32_POLY (0xEDB88320u)

// CRC32 initial and final values.
#define CONFIG_CRC32_INIT (0xFFFFFFFFu)
#define CONFIG_CRC32_XOR  (0xFFFFFFFFu)

// Store/load a little-endian 16/32-bit value at an explicit offset.
static void config_put_u16_le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void config_put_u32_le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint16_t config_get_u16_le(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[1] << 8) | (uint16_t)p[0]);
}

static uint32_t config_get_u32_le(const uint8_t *p)
{
    return ((uint32_t)p[3] << 24) | ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[0];
}

uint32_t config_crc32(const uint8_t *data, size_t len)
{
    uint32_t crc = CONFIG_CRC32_INIT;
    size_t i;

    for (i = 0; i < len; i++) {
        int bit;

        crc ^= data[i];
        for (bit = 0; bit < 8; bit++) {
            uint32_t mask = (uint32_t)(-(int32_t)(crc & 1u));

            crc = (crc >> 1) ^ (CONFIG_CRC32_POLY & mask);
        }
    }
    return crc ^ CONFIG_CRC32_XOR;
}

void config_set_defaults(converter_config_t *c)
{
    if (c == NULL) {
        return;
    }

    c->flexem_baud = CONFIG_DEFAULT_FLEXEM_BAUD;
    c->flexem_parity = CONFIG_DEFAULT_FLEXEM_PARITY;
    c->flexem_stop = CONFIG_DEFAULT_FLEXEM_STOP;
    c->flexem_poll_ms = CONFIG_DEFAULT_FLEXEM_POLL_MS;
    c->flexem_timeout_ms = CONFIG_DEFAULT_FLEXEM_TIMEOUT_MS;
    c->flexem_retries = CONFIG_DEFAULT_FLEXEM_RETRIES;
    c->flexem_grace_ms = CONFIG_DEFAULT_FLEXEM_GRACE_MS;
    c->modbus_slave_id = CONFIG_DEFAULT_MODBUS_SLAVE_ID;
    c->modbus_tcp_port = CONFIG_DEFAULT_MODBUS_TCP_PORT;
    c->modbus_tcp_clients = CONFIG_DEFAULT_MODBUS_TCP_CLIENTS;
    c->modbus_addr_shift = CONFIG_DEFAULT_MODBUS_ADDR_SHIFT;
    c->modbus_undefined_policy = CONFIG_DEFAULT_MODBUS_UNDEFINED_POLICY;
    c->modbus_word_order = CONFIG_DEFAULT_MODBUS_WORD_ORDER;
    c->modbus_reg_co2 = CONFIG_DEFAULT_MODBUS_REG_CO2;
    c->modbus_reg_temp_env = CONFIG_DEFAULT_MODBUS_REG_TEMP_ENV;
    c->modbus_reg_temp_chamber = CONFIG_DEFAULT_MODBUS_REG_TEMP_CHAMBER;
    c->modbus_reg_setpoint_temp = CONFIG_DEFAULT_MODBUS_REG_SETPOINT_TEMP;
    c->modbus_reg_setpoint_co2 = CONFIG_DEFAULT_MODBUS_REG_SETPOINT_CO2;
    c->modbus_coil_base = CONFIG_DEFAULT_MODBUS_COIL_BASE;
    c->modbus_diag_base = CONFIG_DEFAULT_MODBUS_DIAG_BASE;
    c->alarm_polarity = CONFIG_DEFAULT_ALARM_POLARITY;
    c->rtu_baud = CONFIG_DEFAULT_RTU_BAUD;
    c->rtu_parity = CONFIG_DEFAULT_RTU_PARITY;
    c->rtu_stop = CONFIG_DEFAULT_RTU_STOP;
}

int config_validate(const converter_config_t *c, int *bad_field)
{
    if (c == NULL) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_COUNT;
        }
        return -1;
    }

    if ((c->flexem_baud < CONFIG_MIN_FLEXEM_BAUD) || (c->flexem_baud > CONFIG_MAX_FLEXEM_BAUD)) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_FLEXEM_BAUD;
        }
        return -1;
    }
    if (c->flexem_parity > CONFIG_PARITY_ODD) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_FLEXEM_PARITY;
        }
        return -1;
    }
    if ((c->flexem_stop < CONFIG_MIN_FLEXEM_STOP) || (c->flexem_stop > CONFIG_MAX_FLEXEM_STOP)) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_FLEXEM_STOP;
        }
        return -1;
    }
    if ((c->flexem_poll_ms < CONFIG_MIN_FLEXEM_POLL_MS) || (c->flexem_poll_ms > CONFIG_MAX_FLEXEM_POLL_MS)) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_FLEXEM_POLL_MS;
        }
        return -1;
    }
    if ((c->flexem_timeout_ms < CONFIG_MIN_FLEXEM_TIMEOUT_MS) ||
        (c->flexem_timeout_ms > CONFIG_MAX_FLEXEM_TIMEOUT_MS)) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_FLEXEM_TIMEOUT_MS;
        }
        return -1;
    }
    if (c->flexem_retries > CONFIG_MAX_FLEXEM_RETRIES) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_FLEXEM_RETRIES;
        }
        return -1;
    }
    if ((c->flexem_grace_ms < CONFIG_MIN_FLEXEM_GRACE_MS) || (c->flexem_grace_ms > CONFIG_MAX_FLEXEM_GRACE_MS)) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_FLEXEM_GRACE_MS;
        }
        return -1;
    }
    if ((c->modbus_slave_id < CONFIG_MIN_MODBUS_SLAVE_ID) || (c->modbus_slave_id > CONFIG_MAX_MODBUS_SLAVE_ID)) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_MODBUS_SLAVE_ID;
        }
        return -1;
    }
    // The upper bound of a u16 field is enforced by the type (65535).
    if (c->modbus_tcp_port < CONFIG_MIN_MODBUS_TCP_PORT) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_MODBUS_TCP_PORT;
        }
        return -1;
    }
    if ((c->modbus_tcp_clients < CONFIG_MIN_MODBUS_TCP_CLIENTS) ||
        (c->modbus_tcp_clients > CONFIG_MAX_MODBUS_TCP_CLIENTS)) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_MODBUS_TCP_CLIENTS;
        }
        return -1;
    }
    if ((c->modbus_addr_shift < CONFIG_ADDR_SHIFT_MIN) || (c->modbus_addr_shift > CONFIG_ADDR_SHIFT_MAX)) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_MODBUS_ADDR_SHIFT;
        }
        return -1;
    }
    if (c->modbus_undefined_policy > CONFIG_POLICY_ZEROS) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_MODBUS_UNDEFINED_POLICY;
        }
        return -1;
    }
    if (c->modbus_word_order > CONFIG_WORD_ORDER_CDAB) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_MODBUS_WORD_ORDER;
        }
        return -1;
    }
    if (c->modbus_reg_co2 < CONFIG_REG_ADDR_MIN) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_MODBUS_REG_CO2;
        }
        return -1;
    }
    if (c->modbus_reg_temp_env < CONFIG_REG_ADDR_MIN) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_MODBUS_REG_TEMP_ENV;
        }
        return -1;
    }
    if (c->modbus_reg_temp_chamber < CONFIG_REG_ADDR_MIN) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_MODBUS_REG_TEMP_CHAMBER;
        }
        return -1;
    }
    if (c->modbus_reg_setpoint_temp < CONFIG_REG_ADDR_MIN) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_MODBUS_REG_SETPOINT_TEMP;
        }
        return -1;
    }
    if (c->modbus_reg_setpoint_co2 < CONFIG_REG_ADDR_MIN) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_MODBUS_REG_SETPOINT_CO2;
        }
        return -1;
    }
    if (c->modbus_coil_base < CONFIG_REG_ADDR_MIN) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_MODBUS_COIL_BASE;
        }
        return -1;
    }
    if (c->modbus_diag_base < CONFIG_REG_ADDR_MIN) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_MODBUS_DIAG_BASE;
        }
        return -1;
    }
    if (c->alarm_polarity > CONFIG_POLARITY_INVERTED) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_ALARM_POLARITY;
        }
        return -1;
    }
    if ((c->rtu_baud < CONFIG_MIN_RTU_BAUD) || (c->rtu_baud > CONFIG_MAX_RTU_BAUD)) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_RTU_BAUD;
        }
        return -1;
    }
    if (c->rtu_parity > CONFIG_PARITY_ODD) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_RTU_PARITY;
        }
        return -1;
    }
    if ((c->rtu_stop < CONFIG_MIN_RTU_STOP) || (c->rtu_stop > CONFIG_MAX_RTU_STOP)) {
        if (bad_field != NULL) {
            *bad_field = CONFIG_FIELD_RTU_STOP;
        }
        return -1;
    }

    return 0;
}

int config_serialize(const converter_config_t *c, uint8_t *blob, size_t *blob_len, size_t blob_cap)
{
    uint8_t *payload;
    uint32_t crc;

    if ((c == NULL) || (blob == NULL) || (blob_len == NULL)) {
        return -1;
    }
    if (blob_cap < CONFIG_BLOB_SIZE) {
        *blob_len = CONFIG_BLOB_SIZE;
        return -1;
    }
    if (config_validate(c, NULL) != 0) {
        return -1;
    }

    blob[0] = CONFIG_BLOB_MAGIC_0;
    blob[1] = CONFIG_BLOB_MAGIC_1;
    blob[2] = CONFIG_BLOB_MAGIC_2;
    blob[3] = CONFIG_BLOB_VERSION;

    payload = blob + CONFIG_BLOB_HEADER_LEN;
    config_put_u32_le(payload + CONFIG_OFF_FLEXEM_BAUD, c->flexem_baud);
    payload[CONFIG_OFF_FLEXEM_PARITY] = c->flexem_parity;
    payload[CONFIG_OFF_FLEXEM_STOP] = c->flexem_stop;
    config_put_u32_le(payload + CONFIG_OFF_FLEXEM_POLL_MS, c->flexem_poll_ms);
    config_put_u32_le(payload + CONFIG_OFF_FLEXEM_TIMEOUT_MS, c->flexem_timeout_ms);
    payload[CONFIG_OFF_FLEXEM_RETRIES] = c->flexem_retries;
    config_put_u32_le(payload + CONFIG_OFF_FLEXEM_GRACE_MS, c->flexem_grace_ms);
    payload[CONFIG_OFF_MODBUS_SLAVE_ID] = c->modbus_slave_id;
    config_put_u16_le(payload + CONFIG_OFF_MODBUS_TCP_PORT, c->modbus_tcp_port);
    payload[CONFIG_OFF_MODBUS_TCP_CLIENTS] = c->modbus_tcp_clients;
    payload[CONFIG_OFF_MODBUS_ADDR_SHIFT] = (uint8_t)c->modbus_addr_shift;
    payload[CONFIG_OFF_MODBUS_UNDEFINED_POLICY] = c->modbus_undefined_policy;
    payload[CONFIG_OFF_MODBUS_WORD_ORDER] = c->modbus_word_order;
    config_put_u16_le(payload + CONFIG_OFF_MODBUS_REG_CO2, c->modbus_reg_co2);
    config_put_u16_le(payload + CONFIG_OFF_MODBUS_REG_TEMP_ENV, c->modbus_reg_temp_env);
    config_put_u16_le(payload + CONFIG_OFF_MODBUS_REG_TEMP_CHAMBER, c->modbus_reg_temp_chamber);
    config_put_u16_le(payload + CONFIG_OFF_MODBUS_REG_SETPOINT_TEMP, c->modbus_reg_setpoint_temp);
    config_put_u16_le(payload + CONFIG_OFF_MODBUS_REG_SETPOINT_CO2, c->modbus_reg_setpoint_co2);
    config_put_u16_le(payload + CONFIG_OFF_MODBUS_COIL_BASE, c->modbus_coil_base);
    config_put_u16_le(payload + CONFIG_OFF_MODBUS_DIAG_BASE, c->modbus_diag_base);
    payload[CONFIG_OFF_ALARM_POLARITY] = c->alarm_polarity;
    config_put_u32_le(payload + CONFIG_OFF_RTU_BAUD, c->rtu_baud);
    payload[CONFIG_OFF_RTU_PARITY] = c->rtu_parity;
    payload[CONFIG_OFF_RTU_STOP] = c->rtu_stop;

    crc = config_crc32(blob, CONFIG_BLOB_CRC_OFFSET);
    config_put_u32_le(blob + CONFIG_BLOB_CRC_OFFSET, crc);

    *blob_len = CONFIG_BLOB_SIZE;
    return 0;
}

int config_parse(const uint8_t *blob, size_t blob_len, converter_config_t *c)
{
    const uint8_t *payload;
    uint32_t stored_crc;
    uint32_t computed_crc;
    converter_config_t tmp;
    size_t payload_len;
    size_t crc_offset;

    if ((blob == NULL) || (c == NULL)) {
        return -1;
    }
    if (blob_len < (CONFIG_BLOB_HEADER_LEN + CONFIG_BLOB_CRC_LEN)) {
        return -1;
    }
    if ((blob[0] != CONFIG_BLOB_MAGIC_0) || (blob[1] != CONFIG_BLOB_MAGIC_1) ||
        (blob[2] != CONFIG_BLOB_MAGIC_2)) {
        return -1;
    }
    if (blob[3] == CONFIG_BLOB_VERSION_V1) {
        payload_len = CONFIG_BLOB_PAYLOAD_LEN_V1;
    } else if (blob[3] == CONFIG_BLOB_VERSION) {
        payload_len = CONFIG_BLOB_PAYLOAD_LEN;
    } else {
        return -1;
    }
    crc_offset = CONFIG_BLOB_HEADER_LEN + payload_len;
    if (blob_len < (crc_offset + CONFIG_BLOB_CRC_LEN)) {
        return -1;
    }

    stored_crc = config_get_u32_le(blob + crc_offset);
    computed_crc = config_crc32(blob, crc_offset);
    if (stored_crc != computed_crc) {
        return -1;
    }

    // Defaults first so a version 1 blob keeps the RTU line defaults; every field
    // that the blob does store is overwritten below.
    config_set_defaults(&tmp);
    payload = blob + CONFIG_BLOB_HEADER_LEN;
    tmp.flexem_baud = config_get_u32_le(payload + CONFIG_OFF_FLEXEM_BAUD);
    tmp.flexem_parity = payload[CONFIG_OFF_FLEXEM_PARITY];
    tmp.flexem_stop = payload[CONFIG_OFF_FLEXEM_STOP];
    tmp.flexem_poll_ms = config_get_u32_le(payload + CONFIG_OFF_FLEXEM_POLL_MS);
    tmp.flexem_timeout_ms = config_get_u32_le(payload + CONFIG_OFF_FLEXEM_TIMEOUT_MS);
    tmp.flexem_retries = payload[CONFIG_OFF_FLEXEM_RETRIES];
    tmp.flexem_grace_ms = config_get_u32_le(payload + CONFIG_OFF_FLEXEM_GRACE_MS);
    tmp.modbus_slave_id = payload[CONFIG_OFF_MODBUS_SLAVE_ID];
    tmp.modbus_tcp_port = config_get_u16_le(payload + CONFIG_OFF_MODBUS_TCP_PORT);
    tmp.modbus_tcp_clients = payload[CONFIG_OFF_MODBUS_TCP_CLIENTS];
    tmp.modbus_addr_shift = (int8_t)payload[CONFIG_OFF_MODBUS_ADDR_SHIFT];
    tmp.modbus_undefined_policy = payload[CONFIG_OFF_MODBUS_UNDEFINED_POLICY];
    tmp.modbus_word_order = payload[CONFIG_OFF_MODBUS_WORD_ORDER];
    tmp.modbus_reg_co2 = config_get_u16_le(payload + CONFIG_OFF_MODBUS_REG_CO2);
    tmp.modbus_reg_temp_env = config_get_u16_le(payload + CONFIG_OFF_MODBUS_REG_TEMP_ENV);
    tmp.modbus_reg_temp_chamber = config_get_u16_le(payload + CONFIG_OFF_MODBUS_REG_TEMP_CHAMBER);
    tmp.modbus_reg_setpoint_temp = config_get_u16_le(payload + CONFIG_OFF_MODBUS_REG_SETPOINT_TEMP);
    tmp.modbus_reg_setpoint_co2 = config_get_u16_le(payload + CONFIG_OFF_MODBUS_REG_SETPOINT_CO2);
    tmp.modbus_coil_base = config_get_u16_le(payload + CONFIG_OFF_MODBUS_COIL_BASE);
    tmp.modbus_diag_base = config_get_u16_le(payload + CONFIG_OFF_MODBUS_DIAG_BASE);
    tmp.alarm_polarity = payload[CONFIG_OFF_ALARM_POLARITY];
    if (blob[3] == CONFIG_BLOB_VERSION) {
        tmp.rtu_baud = config_get_u32_le(payload + CONFIG_OFF_RTU_BAUD);
        tmp.rtu_parity = payload[CONFIG_OFF_RTU_PARITY];
        tmp.rtu_stop = payload[CONFIG_OFF_RTU_STOP];
    }

    if (config_validate(&tmp, NULL) != 0) {
        return -1;
    }

    *c = tmp;
    return 0;
}
