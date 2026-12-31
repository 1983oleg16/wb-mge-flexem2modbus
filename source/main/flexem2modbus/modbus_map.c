#include "modbus_map.h"

#include <string.h>

// The 16 alarm coils, in the same bit order as snapshot_t.alarms (bit i is coil
// i; flexem2modbus_plan.md §4: coil -> M-bit, where M = coil - 2001).
static const uint16_t modbus_map_coil_addrs[MODBUS_MAP_COIL_COUNT] = {
    2301, 2305, 2311, 2312, 2321, 2332, 2333, 2334,
    2342, 2343, 2344, 2361, 2363, 2364, 2401, 2403,
};

// Apply the address shift: the incoming address is reduced by addr_shift before
// the map lookup. addr_shift == 0 keeps the documented addresses (25 == 25);
// addr_shift == 1 implements the "-1" fallback from flexem2modbus_plan.md §11
// for a 1-based client. uint32 arithmetic keeps the subtraction well-defined
// even when the shift exceeds the address.
static uint16_t modbus_map_effective_addr(uint16_t addr, const modbus_map_config_t *cfg)
{
    return (uint16_t)((uint32_t)addr - (uint32_t)cfg->addr_shift);
}

// Extract the high or low 16-bit word of a float32. When the snapshot is stale
// the value is not trustworthy, so it reads as zero (flexem2modbus_plan.md §12).
// A config-invalid condition alone does NOT zero the data (the values are still
// fresh); it only raises the data-invalid flag (bit 7 / register 106).
static uint16_t modbus_map_float_word(const snapshot_t *snap, float value, bool high)
{
    uint32_t raw = 0;

    if (!snap->stale) {
        memcpy(&raw, &value, sizeof(raw));
    }
    if (high) {
        return (uint16_t)((raw >> 16) & 0xFFFFu);
    }
    return (uint16_t)(raw & 0xFFFFu);
}

// Aggregate "data cannot be trusted" flag (status bit 7 / register 106):
// stale OR invalid configuration (flexem2modbus_plan.md §5.1 line 281).
static bool modbus_map_data_invalid(const snapshot_t *snap, const modbus_map_diag_t *diag)
{
    return (snap->stale || diag->config_invalid);
}

// Status word (register 100) from the snapshot flags, the last error code and
// the firmware diagnostics.
static uint16_t modbus_map_status_word(const snapshot_t *snap, const flexem_master_status_t *st,
                                       const modbus_map_diag_t *diag)
{
    uint16_t status = 0;

    if (snap->plc_alive) {
        status |= MODBUS_MAP_STATUS_BIT_PLC_CONNECTED;
    }
    if (snap->stale) {
        status |= MODBUS_MAP_STATUS_BIT_STALE;
    }
    if (st->last_error == FLEXEM_MASTER_ERR_NO_RESPONSE) {
        status |= MODBUS_MAP_STATUS_BIT_TIMEOUT;
    }
    if ((st->last_error == FLEXEM_MASTER_ERR_BAD_CHECKSUM)
        || (st->last_error == FLEXEM_MASTER_ERR_BAD_FRAME)
        || (st->last_error == FLEXEM_MASTER_ERR_OVERFLOW)) {
        status |= MODBUS_MAP_STATUS_BIT_CHECKSUM;
    }
    if (diag->mio_not_disabled) {
        status |= MODBUS_MAP_STATUS_BIT_MIO_NOT_DISABLED;
    }
    if (diag->config_invalid) {
        status |= MODBUS_MAP_STATUS_BIT_CONFIG_INVALID;
    }
    if (modbus_map_data_invalid(snap, diag)) {
        status |= MODBUS_MAP_STATUS_BIT_DATA_INVALID;
    }
    return status;
}

// Clamp the master error code to the documented 0..4 range before exposing it.
static uint16_t modbus_map_clamp_error(int last_error)
{
    if ((last_error < FLEXEM_MASTER_ERR_NONE) || (last_error > FLEXEM_MASTER_ERR_OVERFLOW)) {
        return (uint16_t)FLEXEM_MASTER_ERR_NONE;
    }
    return (uint16_t)last_error;
}

// Resolve a float register address to its word. `base` is the float's first
// register and `value` is the field holding its current value.
static int modbus_map_read_float_word(const snapshot_t *snap, const modbus_map_config_t *cfg,
                                      uint16_t addr, uint16_t base, float value, uint16_t *out)
{
    bool high;

    if ((addr != base) && (addr != (uint16_t)(base + 1u))) {
        return MODBUS_MAP_ERR_ILLEGAL_DATA_ADDRESS;
    }
    // ABCD (word_swap=false): base holds the high word. CDAB: base holds the low word.
    high = cfg->word_swap ? (addr != base) : (addr == base);
    *out = modbus_map_float_word(snap, value, high);
    return MODBUS_MAP_OK;
}

// Resolve one diagnostics holding register (100..107).
static int modbus_map_read_diag(const snapshot_t *snap, const flexem_master_status_t *st,
                                const modbus_map_diag_t *diag, uint16_t addr, uint16_t *out)
{
    bool invalid = modbus_map_data_invalid(snap, diag);

    switch (addr) {
    case MODBUS_MAP_DIAG_STATUS:
        *out = modbus_map_status_word(snap, st, diag);
        return MODBUS_MAP_OK;
    case MODBUS_MAP_DIAG_ERROR:
        *out = modbus_map_clamp_error(st->last_error);
        return MODBUS_MAP_OK;
    case MODBUS_MAP_DIAG_POLL_FAIL:
        *out = (uint16_t)(st->poll_fail & 0xFFFFu);
        return MODBUS_MAP_OK;
    case MODBUS_MAP_DIAG_SEC_SINCE:
        *out = (uint16_t)(st->sec_since_last_ok & 0xFFFFu);
        return MODBUS_MAP_OK;
    case MODBUS_MAP_DIAG_UPTIME:
        *out = (uint16_t)(diag->uptime_seconds & 0xFFFFu);
        return MODBUS_MAP_OK;
    case MODBUS_MAP_DIAG_VERSION:
        *out = diag->version_code;
        return MODBUS_MAP_OK;
    case MODBUS_MAP_DIAG_DATA_INVALID:
        *out = invalid ? 1u : 0u;
        return MODBUS_MAP_OK;
    case MODBUS_MAP_DIAG_DOOR:
        // The door flag drops only when the data is stale (loss of PLC); a
        // config-invalid condition leaves the door value as-is.
        *out = snap->stale ? 0u : (snap->door_open ? 1u : 0u);
        return MODBUS_MAP_OK;
    default:
        return MODBUS_MAP_ERR_ILLEGAL_DATA_ADDRESS;
    }
}

void modbus_map_init_defaults(modbus_map_config_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    cfg->strict = true;
    cfg->word_swap = false;
    cfg->addr_shift = 0;
}

int modbus_map_read_holding(const snapshot_t *snap, const flexem_master_status_t *st,
                            const modbus_map_diag_t *diag, const modbus_map_config_t *cfg,
                            uint16_t addr, uint16_t *out)
{
    uint16_t a;

    if ((snap == NULL) || (st == NULL) || (diag == NULL) || (cfg == NULL) || (out == NULL)) {
        return MODBUS_MAP_ERR_ARG;
    }

    a = modbus_map_effective_addr(addr, cfg);

    if ((a == MODBUS_MAP_REG_CO2) || (a == (uint16_t)(MODBUS_MAP_REG_CO2 + 1u))) {
        return modbus_map_read_float_word(snap, cfg, a, MODBUS_MAP_REG_CO2, snap->co2_pct, out);
    }
    if ((a == MODBUS_MAP_REG_ENV_TEMP) || (a == (uint16_t)(MODBUS_MAP_REG_ENV_TEMP + 1u))) {
        return modbus_map_read_float_word(snap, cfg, a, MODBUS_MAP_REG_ENV_TEMP, snap->env_temp, out);
    }
    if ((a == MODBUS_MAP_REG_CHAMBER_TEMP) || (a == (uint16_t)(MODBUS_MAP_REG_CHAMBER_TEMP + 1u))) {
        return modbus_map_read_float_word(snap, cfg, a, MODBUS_MAP_REG_CHAMBER_TEMP, snap->chamber_temp, out);
    }
    if ((a == MODBUS_MAP_REG_SETPOINT_TEMP) || (a == (uint16_t)(MODBUS_MAP_REG_SETPOINT_TEMP + 1u))) {
        return modbus_map_read_float_word(snap, cfg, a, MODBUS_MAP_REG_SETPOINT_TEMP, snap->setpoint_temp, out);
    }
    if ((a == MODBUS_MAP_REG_SETPOINT_CO2) || (a == (uint16_t)(MODBUS_MAP_REG_SETPOINT_CO2 + 1u))) {
        return modbus_map_read_float_word(snap, cfg, a, MODBUS_MAP_REG_SETPOINT_CO2, snap->setpoint_co2, out);
    }
    if ((a >= MODBUS_MAP_DIAG_BASE) && (a <= MODBUS_MAP_DIAG_END)) {
        return modbus_map_read_diag(snap, st, diag, a, out);
    }

    if (cfg->strict) {
        return MODBUS_MAP_ERR_ILLEGAL_DATA_ADDRESS;
    }
    *out = 0;
    return MODBUS_MAP_OK;
}

int modbus_map_read_coil(const snapshot_t *snap, const modbus_map_config_t *cfg,
                         uint16_t addr, bool *out)
{
    uint16_t a;
    int i;

    if ((snap == NULL) || (cfg == NULL) || (out == NULL)) {
        return MODBUS_MAP_ERR_ARG;
    }

    a = modbus_map_effective_addr(addr, cfg);

    for (i = 0; i < MODBUS_MAP_COIL_COUNT; i++) {
        if (a == modbus_map_coil_addrs[i]) {
            *out = (!snap->stale) && (((snap->alarms >> i) & 1u) != 0u);
            return MODBUS_MAP_OK;
        }
    }

    if (cfg->strict) {
        return MODBUS_MAP_ERR_ILLEGAL_DATA_ADDRESS;
    }
    *out = false;
    return MODBUS_MAP_OK;
}

int modbus_map_is_writable_function(uint8_t fc)
{
    switch (fc) {
    case MODBUS_MAP_FC_WRITE_SINGLE_COIL:
    case MODBUS_MAP_FC_WRITE_SINGLE_REGISTER:
    case MODBUS_MAP_FC_WRITE_MULTIPLE_COILS:
    case MODBUS_MAP_FC_WRITE_MULTIPLE_REGS:
        return 1;
    default:
        return 0;
    }
}
