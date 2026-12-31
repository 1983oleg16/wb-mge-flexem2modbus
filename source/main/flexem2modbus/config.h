#ifndef CONFIG_H
#define CONFIG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Converter configuration (flexem2modbus_plan.md §11): the converter-specific
// keys, packed into one NVS blob with a magic/version header and a CRC32 tail.
//
// The line parameters of both RS-485 ports belong to the converter: flexem_* for
// RS-485-1 (the Flexem master link) and rtu_* for RS-485-2 (the Modbus RTU slave).
// The stock /settings (rs485_1/rs485_2) still hold the hardware switches
// (terminator, failsafe bias) and legacy line fields the converter ignores.
// Ethernet/Wi-Fi stay in /settings as well.
//
// Pure logic, no ESP-IDF: this module compiles and runs on the host (unit tests
// link config.c only) and on the target (nvs_config.c serializes this struct).

// Flexem parity codes.
#define CONFIG_PARITY_NONE    (0u)
#define CONFIG_PARITY_EVEN    (1u)
#define CONFIG_PARITY_ODD     (2u)

// modbus_undefined_policy codes.
#define CONFIG_POLICY_STRICT  (0u)
#define CONFIG_POLICY_ZEROS   (1u)

// modbus_word_order codes.
#define CONFIG_WORD_ORDER_ABCD (0u)
#define CONFIG_WORD_ORDER_CDAB (1u)

// alarm_polarity codes.
#define CONFIG_POLARITY_NORMAL   (0u)
#define CONFIG_POLARITY_INVERTED (1u)

// Defaults (flexem2modbus_plan.md §1.5 / §11). modbus_tcp_port is 1502, not the
// outdated 502 that the plan still lists: the converter avoids the well-known
// Modbus port to keep the stock TCP bridge free.
#define CONFIG_DEFAULT_FLEXEM_BAUD              (9600u)
#define CONFIG_DEFAULT_FLEXEM_PARITY            (CONFIG_PARITY_NONE)
#define CONFIG_DEFAULT_FLEXEM_STOP              (1u)
#define CONFIG_DEFAULT_FLEXEM_POLL_MS           (1000u)
#define CONFIG_DEFAULT_FLEXEM_TIMEOUT_MS        (300u)
#define CONFIG_DEFAULT_FLEXEM_RETRIES           (3u)
#define CONFIG_DEFAULT_FLEXEM_GRACE_MS          (5000u)
#define CONFIG_DEFAULT_MODBUS_SLAVE_ID          (1u)
#define CONFIG_DEFAULT_MODBUS_TCP_PORT          (1502u)
#define CONFIG_DEFAULT_MODBUS_TCP_CLIENTS       (4u)
#define CONFIG_DEFAULT_MODBUS_ADDR_SHIFT        (0)
#define CONFIG_DEFAULT_MODBUS_UNDEFINED_POLICY  (CONFIG_POLICY_STRICT)
#define CONFIG_DEFAULT_MODBUS_WORD_ORDER        (CONFIG_WORD_ORDER_ABCD)
#define CONFIG_DEFAULT_MODBUS_REG_CO2           (25u)
#define CONFIG_DEFAULT_MODBUS_REG_TEMP_ENV      (35u)
#define CONFIG_DEFAULT_MODBUS_REG_TEMP_CHAMBER  (37u)
#define CONFIG_DEFAULT_MODBUS_REG_SETPOINT_TEMP (39u)
#define CONFIG_DEFAULT_MODBUS_REG_SETPOINT_CO2  (41u)
#define CONFIG_DEFAULT_MODBUS_COIL_BASE         (2301u)
#define CONFIG_DEFAULT_MODBUS_DIAG_BASE         (100u)
#define CONFIG_DEFAULT_ALARM_POLARITY           (CONFIG_POLARITY_NORMAL)
#define CONFIG_DEFAULT_RTU_BAUD                 (9600u)
#define CONFIG_DEFAULT_RTU_PARITY               (CONFIG_PARITY_NONE)
#define CONFIG_DEFAULT_RTU_STOP                 (1u)

// Validation ranges. Modbus register/coil/diag base addresses are 1-based, so 0
// is rejected; the upper bound of the u16 fields is 65535 and is enforced by the
// field type itself.
#define CONFIG_MIN_FLEXEM_BAUD           (1200u)
#define CONFIG_MAX_FLEXEM_BAUD           (115200u)
#define CONFIG_MIN_FLEXEM_STOP           (1u)
#define CONFIG_MAX_FLEXEM_STOP           (2u)
#define CONFIG_MIN_RTU_BAUD              (1200u)
#define CONFIG_MAX_RTU_BAUD              (115200u)
#define CONFIG_MIN_RTU_STOP              (1u)
#define CONFIG_MAX_RTU_STOP              (2u)
#define CONFIG_MIN_FLEXEM_POLL_MS        (200u)
#define CONFIG_MAX_FLEXEM_POLL_MS        (60000u)
#define CONFIG_MIN_FLEXEM_TIMEOUT_MS     (50u)
#define CONFIG_MAX_FLEXEM_TIMEOUT_MS     (5000u)
#define CONFIG_MAX_FLEXEM_RETRIES        (5u)
#define CONFIG_MIN_FLEXEM_GRACE_MS       (1000u)
#define CONFIG_MAX_FLEXEM_GRACE_MS       (60000u)
#define CONFIG_MIN_MODBUS_SLAVE_ID       (1u)
#define CONFIG_MAX_MODBUS_SLAVE_ID       (247u)
#define CONFIG_MIN_MODBUS_TCP_PORT       (1u)
#define CONFIG_MIN_MODBUS_TCP_CLIENTS    (1u)
#define CONFIG_MAX_MODBUS_TCP_CLIENTS    (8u)
#define CONFIG_ADDR_SHIFT_MIN            (-1)
#define CONFIG_ADDR_SHIFT_MAX            (0)
#define CONFIG_REG_ADDR_MIN              (1u)

// Converter configuration fields, in wire (serialization) order.
typedef struct {
    uint32_t flexem_baud;              // Flexem link baud rate, 1200..115200
    uint8_t flexem_parity;             // CONFIG_PARITY_* (N/E/O)
    uint8_t flexem_stop;               // stop bits, 1..2
    uint32_t flexem_poll_ms;           // poll period, 200..60000 ms
    uint32_t flexem_timeout_ms;        // per-request timeout, 50..5000 ms
    uint8_t flexem_retries;            // retries per batch, 0..5
    uint32_t flexem_grace_ms;          // hold-last-values window, 1000..60000 ms
    uint8_t modbus_slave_id;           // Modbus RTU slave id, 1..247
    uint16_t modbus_tcp_port;          // Modbus TCP port, 1..65535
    uint8_t modbus_tcp_clients;        // max TCP clients, 1..8
    int8_t modbus_addr_shift;          // address shift, 0 or -1
    uint8_t modbus_undefined_policy;   // CONFIG_POLICY_* (strict/zeros)
    uint8_t modbus_word_order;         // CONFIG_WORD_ORDER_* (ABCD/CDAB)
    uint16_t modbus_reg_co2;           // CO2 holding register, default 25
    uint16_t modbus_reg_temp_env;      // env temp register, default 35
    uint16_t modbus_reg_temp_chamber;  // chamber temp register, default 37
    uint16_t modbus_reg_setpoint_temp; // setpoint temp register, default 39
    uint16_t modbus_reg_setpoint_co2;  // setpoint CO2 register, default 41
    uint16_t modbus_coil_base;         // alarm coil base, default 2301
    uint16_t modbus_diag_base;         // diagnostics register base, default 100
    uint8_t alarm_polarity;            // CONFIG_POLARITY_* (normal/inverted)
    uint32_t rtu_baud;                 // RS-485-2 (Modbus RTU slave) baud rate, 1200..115200
    uint8_t rtu_parity;                // CONFIG_PARITY_* (N/E/O)
    uint8_t rtu_stop;                  // stop bits, 1..2
} converter_config_t;

// Field codes reported through config_validate()'s bad_field output. The values
// follow the struct member order and are stable across builds (they are part of
// the API surface for web_api/P4.2).
typedef enum {
    CONFIG_FIELD_FLEXEM_BAUD = 0,
    CONFIG_FIELD_FLEXEM_PARITY,
    CONFIG_FIELD_FLEXEM_STOP,
    CONFIG_FIELD_FLEXEM_POLL_MS,
    CONFIG_FIELD_FLEXEM_TIMEOUT_MS,
    CONFIG_FIELD_FLEXEM_RETRIES,
    CONFIG_FIELD_FLEXEM_GRACE_MS,
    CONFIG_FIELD_MODBUS_SLAVE_ID,
    CONFIG_FIELD_MODBUS_TCP_PORT,
    CONFIG_FIELD_MODBUS_TCP_CLIENTS,
    CONFIG_FIELD_MODBUS_ADDR_SHIFT,
    CONFIG_FIELD_MODBUS_UNDEFINED_POLICY,
    CONFIG_FIELD_MODBUS_WORD_ORDER,
    CONFIG_FIELD_MODBUS_REG_CO2,
    CONFIG_FIELD_MODBUS_REG_TEMP_ENV,
    CONFIG_FIELD_MODBUS_REG_TEMP_CHAMBER,
    CONFIG_FIELD_MODBUS_REG_SETPOINT_TEMP,
    CONFIG_FIELD_MODBUS_REG_SETPOINT_CO2,
    CONFIG_FIELD_MODBUS_COIL_BASE,
    CONFIG_FIELD_MODBUS_DIAG_BASE,
    CONFIG_FIELD_ALARM_POLARITY,
    CONFIG_FIELD_RTU_BAUD,
    CONFIG_FIELD_RTU_PARITY,
    CONFIG_FIELD_RTU_STOP,
    CONFIG_FIELD_COUNT
} config_field_t;

// Serialized blob layout: 4-byte header {'F','2','M',version}, then the payload
// fields little-endian, then a 4-byte CRC32 over header + payload (little-endian).
#define CONFIG_BLOB_HEADER_LEN  (4u)
#define CONFIG_BLOB_CRC_LEN     (4u)
#define CONFIG_BLOB_MAGIC_0     ('F')
#define CONFIG_BLOB_MAGIC_1     ('2')
#define CONFIG_BLOB_MAGIC_2     ('M')
#define CONFIG_BLOB_VERSION     (2u)
// Version 1 stores the 21 fields up to alarm_polarity only; it is still accepted
// on load so an upgraded device keeps its settings and just gains the RTU line
// defaults, which are written back in the current format.
#define CONFIG_BLOB_VERSION_V1  (1u)

// Payload field offsets (bytes from the payload start, i.e. after the header).
#define CONFIG_OFF_FLEXEM_BAUD            (0u)
#define CONFIG_OFF_FLEXEM_PARITY          (4u)
#define CONFIG_OFF_FLEXEM_STOP            (5u)
#define CONFIG_OFF_FLEXEM_POLL_MS         (6u)
#define CONFIG_OFF_FLEXEM_TIMEOUT_MS      (10u)
#define CONFIG_OFF_FLEXEM_RETRIES         (14u)
#define CONFIG_OFF_FLEXEM_GRACE_MS        (15u)
#define CONFIG_OFF_MODBUS_SLAVE_ID        (19u)
#define CONFIG_OFF_MODBUS_TCP_PORT        (20u)
#define CONFIG_OFF_MODBUS_TCP_CLIENTS     (22u)
#define CONFIG_OFF_MODBUS_ADDR_SHIFT      (23u)
#define CONFIG_OFF_MODBUS_UNDEFINED_POLICY (24u)
#define CONFIG_OFF_MODBUS_WORD_ORDER      (25u)
#define CONFIG_OFF_MODBUS_REG_CO2         (26u)
#define CONFIG_OFF_MODBUS_REG_TEMP_ENV    (28u)
#define CONFIG_OFF_MODBUS_REG_TEMP_CHAMBER (30u)
#define CONFIG_OFF_MODBUS_REG_SETPOINT_TEMP (32u)
#define CONFIG_OFF_MODBUS_REG_SETPOINT_CO2 (34u)
#define CONFIG_OFF_MODBUS_COIL_BASE       (36u)
#define CONFIG_OFF_MODBUS_DIAG_BASE       (38u)
#define CONFIG_OFF_ALARM_POLARITY         (40u)
#define CONFIG_OFF_RTU_BAUD               (41u)
#define CONFIG_OFF_RTU_PARITY             (45u)
#define CONFIG_OFF_RTU_STOP               (46u)

#define CONFIG_BLOB_PAYLOAD_LEN_V1 (41u)
#define CONFIG_BLOB_PAYLOAD_LEN (47u)
#define CONFIG_BLOB_CRC_OFFSET  (CONFIG_BLOB_HEADER_LEN + CONFIG_BLOB_PAYLOAD_LEN)
#define CONFIG_BLOB_SIZE        (CONFIG_BLOB_CRC_OFFSET + CONFIG_BLOB_CRC_LEN)
#define CONFIG_BLOB_CRC_OFFSET_V1 (CONFIG_BLOB_HEADER_LEN + CONFIG_BLOB_PAYLOAD_LEN_V1)
#define CONFIG_BLOB_SIZE_V1     (CONFIG_BLOB_CRC_OFFSET_V1 + CONFIG_BLOB_CRC_LEN)

// Fill the default converter configuration.
void config_set_defaults(converter_config_t *c);

// Validate a configuration. Returns 0 when valid, -1 otherwise. On failure and
// when bad_field is non-NULL, *bad_field is set to the offending config_field_t
// code. A NULL `c` returns -1 (and, if bad_field is non-NULL, CONFIG_FIELD_COUNT).
int config_validate(const converter_config_t *c, int *bad_field);

// Pack `c` into a blob: header, little-endian payload, CRC32 tail. Returns 0 on
// success and writes the total size to *blob_len. Returns -1 when the arguments
// are NULL, `c` is invalid, or blob_cap is too small (in that case *blob_len is
// set to the required size CONFIG_BLOB_SIZE).
int config_serialize(const converter_config_t *c, uint8_t *blob, size_t *blob_len, size_t blob_cap);

// Parse a blob into `c`. Verifies the header magic/version, the CRC32 and the
// field ranges. Returns 0 on success. On any failure (short blob, bad magic,
// wrong version, CRC mismatch, out-of-range field) returns -1 and leaves `c`
// untouched.
int config_parse(const uint8_t *blob, size_t blob_len, converter_config_t *c);

// Standard CRC-32 (IEEE 802.3): reflected polynomial 0xEDB88320, initial value
// 0xFFFFFFFF, final XOR 0xFFFFFFFF. This is the same variant as zlib crc32 and
// POSIX cksum: "123456789" hashes to 0xCBF43926. serialize/parse use it for the
// blob tail, so any inconsistency in the CRC constant is caught by the round-trip
// and by the known-vector unit test.
uint32_t config_crc32(const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif // CONFIG_H
