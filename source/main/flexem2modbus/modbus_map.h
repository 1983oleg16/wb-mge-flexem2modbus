#ifndef MODBUS_MAP_H
#define MODBUS_MAP_H

#include <stdbool.h>
#include <stdint.h>

#include "flexem_master.h"

#ifdef __cplusplus
extern "C" {
#endif

// Modbus map: maps the polled Flexem snapshot plus the master diagnostics onto
// the read-only MCO-170I register/coil map (flexem2modbus_plan.md §5, §5.1 and
// §5.3). Pure logic, no UART/TCP: the RTU slave (P3.2) and TCP server (P3.3)
// drive this module and turn its return codes into exception PDUs.

// Per-request map behaviour.
typedef struct {
    bool strict;          // undefined address -> illegal data address (0x02); false -> zeros
    bool word_swap;       // float word order: false = ABCD (high word first), true = CDAB
    uint16_t addr_shift;  // subtracted from the incoming address before the lookup; 0 = no shift
} modbus_map_config_t;

// Extra diagnostics fed by the firmware (not present in flexem_master_status_t),
// used for the status word bits 4/5 and registers 104/105.
typedef struct {
    uint32_t uptime_seconds;  // gateway uptime, seconds (register 104)
    uint16_t version_code;    // firmware version code (register 105)
    bool mio_not_disabled;    // MIO is not disabled (self-check, status bit 4)
    bool config_invalid;      // invalid converter configuration (status bit 5)
} modbus_map_diag_t;

// Float holding-register base addresses. The values are the 1-based addresses
// from the MCO-170I document, used directly as Modbus PDU addresses
// (flexem2modbus_plan.md §5). Each float spans two 16-bit registers.
#define MODBUS_MAP_REG_CO2              (25)
#define MODBUS_MAP_REG_ENV_TEMP         (35)
#define MODBUS_MAP_REG_CHAMBER_TEMP     (37)
#define MODBUS_MAP_REG_SETPOINT_TEMP    (39)
#define MODBUS_MAP_REG_SETPOINT_CO2     (41)
#define MODBUS_MAP_FLOAT_REG_COUNT      (2)

// Diagnostics holding-register block (flexem2modbus_plan.md §5.1).
#define MODBUS_MAP_DIAG_BASE            (100)
#define MODBUS_MAP_DIAG_STATUS          (100)
#define MODBUS_MAP_DIAG_ERROR           (101)
#define MODBUS_MAP_DIAG_POLL_FAIL       (102)
#define MODBUS_MAP_DIAG_SEC_SINCE       (103)
#define MODBUS_MAP_DIAG_UPTIME          (104)
#define MODBUS_MAP_DIAG_VERSION         (105)
#define MODBUS_MAP_DIAG_DATA_INVALID    (106)
#define MODBUS_MAP_DIAG_DOOR            (107)
#define MODBUS_MAP_DIAG_END             (107)

// Number of alarm coils (non-contiguous, flexem2modbus_plan.md §4/§5).
#define MODBUS_MAP_COIL_COUNT           (16)

// Status word bits (flexem2modbus_plan.md §5.1). Bit 6 is reserved and reads 0.
#define MODBUS_MAP_STATUS_BIT_PLC_CONNECTED    (1u << 0)
#define MODBUS_MAP_STATUS_BIT_STALE            (1u << 1)
#define MODBUS_MAP_STATUS_BIT_TIMEOUT          (1u << 2)
#define MODBUS_MAP_STATUS_BIT_CHECKSUM         (1u << 3)
#define MODBUS_MAP_STATUS_BIT_MIO_NOT_DISABLED (1u << 4)
#define MODBUS_MAP_STATUS_BIT_CONFIG_INVALID   (1u << 5)
#define MODBUS_MAP_STATUS_BIT_DATA_INVALID     (1u << 7)

// Modbus function codes, exposed for the slave layers and tests.
#define MODBUS_MAP_FC_READ_COILS              (0x01)
#define MODBUS_MAP_FC_READ_DISCRETE_INPUTS    (0x02)
#define MODBUS_MAP_FC_READ_HOLDING            (0x03)
#define MODBUS_MAP_FC_READ_INPUT              (0x04)
#define MODBUS_MAP_FC_WRITE_SINGLE_COIL       (0x05)
#define MODBUS_MAP_FC_WRITE_SINGLE_REGISTER   (0x06)
#define MODBUS_MAP_FC_WRITE_MULTIPLE_COILS    (0x0F)
#define MODBUS_MAP_FC_WRITE_MULTIPLE_REGS     (0x10)

// Return codes. MODBUS_MAP_OK (0) means success; the negative values are the
// Modbus exception codes, so the slave layer can negate them to build an
// exception PDU (e.g. -2 -> exception 0x02).
#define MODBUS_MAP_OK                       (0)
#define MODBUS_MAP_ERR_ILLEGAL_FUNCTION     (-1)    // 0x01
#define MODBUS_MAP_ERR_ILLEGAL_DATA_ADDRESS (-2)    // 0x02
#define MODBUS_MAP_ERR_GATEWAY_BUSY         (-11)   // 0x0B, reserved for the slave layer
#define MODBUS_MAP_ERR_ARG                  (-100)  // internal: NULL argument

// Fill the default map configuration: strict, ABCD word order, no address shift.
void modbus_map_init_defaults(modbus_map_config_t *cfg);

// Read a single holding register at `addr` (after applying addr_shift). Returns
// MODBUS_MAP_OK and writes the 16-bit value to *out, or a negative exception code.
int modbus_map_read_holding(const snapshot_t *snap, const flexem_master_status_t *st,
                            const modbus_map_diag_t *diag, const modbus_map_config_t *cfg,
                            uint16_t addr, uint16_t *out);

// Read a single coil at `addr` (after applying addr_shift). Returns MODBUS_MAP_OK
// and writes the bool to *out, or a negative exception code.
int modbus_map_read_coil(const snapshot_t *snap, const modbus_map_config_t *cfg,
                         uint16_t addr, bool *out);

// Returns 1 when the function code is a write function (FC05/06/15/16), so the
// slave layer can answer 0x01 (Illegal Function); returns 0 otherwise.
int modbus_map_is_writable_function(uint8_t fc);

#ifdef __cplusplus
}
#endif

#endif // MODBUS_MAP_H
