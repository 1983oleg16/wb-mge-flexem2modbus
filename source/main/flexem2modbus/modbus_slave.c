#include "modbus_slave.h"

// Read-only Modbus slave PDU dispatcher. Reuses modbus_map for the per-address
// lookup and the strict/zeros policy: modbus_map_read_holding()/read_coil()
// already return MODBUS_MAP_ERR_ILLEGAL_DATA_ADDRESS (-2) for an undefined
// address in strict mode and a zeroed value in zeros mode, so this module only
// walks the requested range and propagates that result.

// Read-request body length: start (2 bytes) + quantity (2 bytes).
#define MODBUS_SLAVE_READ_REQ_LEN    (4)
// Max register/coil quantities per Modbus request.
#define MODBUS_SLAVE_MAX_REGISTERS   (125)
#define MODBUS_SLAVE_MAX_COILS       (2000)

// Parsed big-endian read request: start address and quantity. Mirrors the stock
// modbus_pdu_parse_read_request() semantics from main/bridge/modbus_helpers.h.
typedef struct {
    uint16_t start;
    uint16_t count;
} modbus_slave_read_request_t;

static int modbus_slave_parse_read_request(const uint8_t *req, modbus_slave_read_request_t *out)
{
    out->start = ((uint16_t)req[0] << 8) | req[1];
    out->count = ((uint16_t)req[2] << 8) | req[3];
    return 0;
}

// FC03/FC04: read one or more holding registers as big-endian 16-bit words.
// Returns the response PDU length or a negative exception code.
static int modbus_slave_read_holding(uint8_t fc, const uint8_t *req, size_t req_len,
                                     const snapshot_t *snap, const flexem_master_status_t *st,
                                     const modbus_map_diag_t *diag, const modbus_map_config_t *cfg,
                                     uint8_t *resp, size_t resp_cap)
{
    modbus_slave_read_request_t rq;
    size_t byte_count;
    uint16_t i;

    if (req_len < MODBUS_SLAVE_READ_REQ_LEN) {
        return MODBUS_SLAVE_EXC_ILLEGAL_DATA_VALUE;
    }
    modbus_slave_parse_read_request(req, &rq);
    if ((rq.count == 0) || (rq.count > MODBUS_SLAVE_MAX_REGISTERS)) {
        return MODBUS_SLAVE_EXC_ILLEGAL_DATA_VALUE;
    }

    byte_count = (size_t)rq.count * 2u;
    if (resp_cap < (2u + byte_count)) {
        return MODBUS_SLAVE_ERR_ARG;
    }

    resp[0] = fc;
    resp[1] = (uint8_t)byte_count;
    for (i = 0; i < rq.count; i++) {
        uint16_t value = 0;
        int rc = modbus_map_read_holding(snap, st, diag, cfg, (uint16_t)(rq.start + i), &value);
        if (rc != MODBUS_MAP_OK) {
            return rc;
        }
        resp[2u + (i * 2u)] = (uint8_t)(value >> 8);
        resp[3u + (i * 2u)] = (uint8_t)(value & 0xFFu);
    }
    return (int)(2u + byte_count);
}

// FC01/FC02: read one or more coils, packed LSB-first, 8 coils per byte.
// Returns the response PDU length or a negative exception code.
static int modbus_slave_read_coils(uint8_t fc, const uint8_t *req, size_t req_len,
                                   const snapshot_t *snap, const modbus_map_config_t *cfg,
                                   uint8_t *resp, size_t resp_cap)
{
    modbus_slave_read_request_t rq;
    size_t byte_count;
    uint16_t i;

    if (req_len < MODBUS_SLAVE_READ_REQ_LEN) {
        return MODBUS_SLAVE_EXC_ILLEGAL_DATA_VALUE;
    }
    modbus_slave_parse_read_request(req, &rq);
    if ((rq.count == 0) || (rq.count > MODBUS_SLAVE_MAX_COILS)) {
        return MODBUS_SLAVE_EXC_ILLEGAL_DATA_VALUE;
    }

    byte_count = ((size_t)rq.count + 7u) / 8u;
    if (resp_cap < (2u + byte_count)) {
        return MODBUS_SLAVE_ERR_ARG;
    }

    resp[0] = fc;
    resp[1] = (uint8_t)byte_count;
    for (i = 2u; i < (2u + byte_count); i++) {
        resp[i] = 0;
    }
    for (i = 0; i < rq.count; i++) {
        bool bit = false;
        int rc = modbus_map_read_coil(snap, cfg, (uint16_t)(rq.start + i), &bit);
        if (rc != MODBUS_MAP_OK) {
            return rc;
        }
        if (bit) {
            resp[2u + (i / 8u)] |= (uint8_t)(1u << (i % 8u));
        }
    }
    return (int)(2u + byte_count);
}

int modbus_slave_handle_request(uint8_t fc, const uint8_t *req, size_t req_len,
                                const snapshot_t *snap, const flexem_master_status_t *st,
                                const modbus_map_diag_t *diag, const modbus_map_config_t *cfg,
                                uint8_t *resp, size_t resp_cap)
{
    if ((req == NULL) || (snap == NULL) || (st == NULL) || (diag == NULL) || (cfg == NULL)
        || (resp == NULL)) {
        return MODBUS_SLAVE_ERR_ARG;
    }

    if (modbus_map_is_writable_function(fc)) {
        // FC05/06/15/16: writing is forbidden, this is a read-only slave.
        return MODBUS_SLAVE_EXC_ILLEGAL_FUNCTION;
    }

    switch (fc) {
    case MODBUS_MAP_FC_READ_HOLDING:
    case MODBUS_MAP_FC_READ_INPUT:
        return modbus_slave_read_holding(fc, req, req_len, snap, st, diag, cfg, resp, resp_cap);
    case MODBUS_MAP_FC_READ_COILS:
    case MODBUS_MAP_FC_READ_DISCRETE_INPUTS:
        return modbus_slave_read_coils(fc, req, req_len, snap, cfg, resp, resp_cap);
    default:
        break;
    }
    // Any other (unknown) function is not supported.
    return MODBUS_SLAVE_EXC_ILLEGAL_FUNCTION;
}
