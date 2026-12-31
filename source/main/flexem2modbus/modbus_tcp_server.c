#include "modbus_tcp_server.h"

#include "modbus_slave.h"

// Modbus TCP/MBAP framing. Reuses the PDU logic in modbus_slave.c and mirrors
// the stock MBAP wire format (main/bridge/modbus_helpers.h): the header is
// transaction id (2) + protocol id (2) + length (2) + unit id (1), the length
// field counts from the unit id byte (so it equals 1 + PDU length), and the
// protocol id is always 0. The parsing is kept local here because
// main/bridge/modbus_helpers.h pulls <esp_err.h> (ESP-IDF) and the host unit
// test links only the platform-neutral modules; the byte layout is identical to
// the stock mb_tcp_header_t.

// MBAP header length: transaction id (2) + protocol id (2) + length (2) + unit
// id (1). The PDU (function code first) starts at this offset.
#define MODBUS_TCP_MBAP_HEADER_LEN (7u)
// Offset of the unit id byte inside the header: the MBAP length field counts
// from here, so total wire length = MODBUS_TCP_MBAP_LEN_OFFSET + mbap_len.
#define MODBUS_TCP_MBAP_LEN_OFFSET (6u)
// Minimum complete request: the MBAP header plus one function-code byte.
#define MODBUS_TCP_MIN_FRAME_LEN   (MODBUS_TCP_MBAP_HEADER_LEN + 1u)
// Canonical Modbus TCP protocol id.
#define MODBUS_TCP_PROTOCOL_ID     (0x0000u)

// Write the MBAP header (echoed transaction id, protocol id 0, length, echoed
// unit id) into resp. `payload_len` is the PDU length (function byte first), so
// the MBAP length field is payload_len + 1 (the unit id byte).
static void modbus_tcp_write_header(uint8_t *resp, uint16_t tx_id, uint8_t unit_id, size_t payload_len)
{
    uint16_t mbap_len = (uint16_t)(payload_len + 1u);

    resp[0] = (uint8_t)(tx_id >> 8);
    resp[1] = (uint8_t)(tx_id & 0xFFu);
    resp[2] = (uint8_t)(MODBUS_TCP_PROTOCOL_ID >> 8);
    resp[3] = (uint8_t)(MODBUS_TCP_PROTOCOL_ID & 0xFFu);
    resp[4] = (uint8_t)(mbap_len >> 8);
    resp[5] = (uint8_t)(mbap_len & 0xFFu);
    resp[6] = unit_id;
}

void modbus_tcp_init_defaults(modbus_tcp_config_t *c)
{
    if (c == NULL) {
        return;
    }
    c->port = MODBUS_TCP_DEFAULT_PORT;
    c->max_clients = MODBUS_TCP_DEFAULT_MAX_CLIENTS;
}

int modbus_tcp_handle_mbap(const uint8_t *frame, size_t frame_len,
                           const snapshot_t *snap, const flexem_master_status_t *st,
                           const modbus_map_diag_t *diag, const modbus_map_config_t *cfg,
                           uint8_t slave_id, uint8_t *resp, size_t resp_cap)
{
    uint16_t tx_id;
    uint16_t proto;
    uint16_t mbap_len;
    uint8_t unit_id;
    uint8_t fc;
    const uint8_t *req;
    size_t req_len;
    uint8_t *pdu;
    size_t pdu_cap;
    int pdu_len;

    if ((frame == NULL) || (snap == NULL) || (st == NULL) || (diag == NULL) || (cfg == NULL)
        || (resp == NULL)) {
        return MODBUS_TCP_ERR_ARG;
    }
    if (frame_len < MODBUS_TCP_MIN_FRAME_LEN) {
        return MODBUS_TCP_ERR_SHORT;
    }

    tx_id = (uint16_t)(((uint16_t)frame[0] << 8) | frame[1]);
    proto = (uint16_t)(((uint16_t)frame[2] << 8) | frame[3]);
    mbap_len = (uint16_t)(((uint16_t)frame[4] << 8) | frame[5]);
    unit_id = frame[6];

    if (proto != MODBUS_TCP_PROTOCOL_ID) {
        return MODBUS_TCP_ERR_PROTO;
    }
    if ((size_t)mbap_len + MODBUS_TCP_MBAP_LEN_OFFSET != frame_len) {
        return MODBUS_TCP_ERR_LEN;
    }

    if ((unit_id == 0u) || (unit_id != slave_id)) {
        // Broadcast (0) and frames for a foreign unit id are silently ignored:
        // no wire answer (the caller sends nothing when the result is 0).
        return 0;
    }

    fc = frame[MODBUS_TCP_MBAP_HEADER_LEN];
    req = &frame[MODBUS_TCP_MBAP_HEADER_LEN + 1u];
    req_len = frame_len - MODBUS_TCP_MBAP_HEADER_LEN - 1u;

    // Leave the first MODBUS_TCP_MBAP_HEADER_LEN bytes of resp free for the
    // MBAP header; the PDU goes right after it.
    pdu = &resp[MODBUS_TCP_MBAP_HEADER_LEN];
    pdu_cap = (resp_cap > MODBUS_TCP_MBAP_HEADER_LEN) ? (resp_cap - MODBUS_TCP_MBAP_HEADER_LEN) : 0u;
    pdu_len = modbus_slave_handle_request(fc, req, req_len, snap, st, diag, cfg, pdu, pdu_cap);

    if (pdu_len > 0) {
        if (resp_cap < (MODBUS_TCP_MBAP_HEADER_LEN + (size_t)pdu_len)) {
            return MODBUS_TCP_ERR_ARG;
        }
        modbus_tcp_write_header(resp, tx_id, unit_id, (size_t)pdu_len);
        return (int)(MODBUS_TCP_MBAP_HEADER_LEN + (size_t)pdu_len);
    }

    if ((pdu_len == MODBUS_SLAVE_EXC_ILLEGAL_FUNCTION)
        || (pdu_len == MODBUS_SLAVE_EXC_ILLEGAL_ADDRESS)
        || (pdu_len == MODBUS_SLAVE_EXC_ILLEGAL_DATA_VALUE)) {
        if (resp_cap < (MODBUS_TCP_MBAP_HEADER_LEN + 2u)) {
            return MODBUS_TCP_ERR_ARG;
        }
        modbus_tcp_write_header(resp, tx_id, unit_id, 2u);
        resp[MODBUS_TCP_MBAP_HEADER_LEN] = (uint8_t)(fc | 0x80u);
        resp[MODBUS_TCP_MBAP_HEADER_LEN + 1u] = (uint8_t)(-pdu_len);
        return (int)(MODBUS_TCP_MBAP_HEADER_LEN + 2u);
    }

    // MODBUS_SLAVE_ERR_ARG or any other internal error: no wire answer.
    return MODBUS_TCP_ERR_ARG;
}
