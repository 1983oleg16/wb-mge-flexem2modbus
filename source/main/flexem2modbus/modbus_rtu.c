#include "modbus_rtu.h"

#include "modbus_slave.h"

// Modbus RTU framing. Reuses the PDU logic in modbus_slave and the CRC16 wire
// format of the stock modbus_crc16() (main/bridge/modbus_helpers.c): the value
// is returned in big-endian form and the two CRC bytes are appended low byte
// first. The CRC is kept local here because main/bridge/modbus_helpers.h pulls
// <esp_err.h> (ESP-IDF) and the host unit test links only the platform-neutral
// modules; the algorithm is byte-for-byte identical to the stock one.

// CRC16 polynomial and initial value (Modbus RTU).
#define MODBUS_RTU_CRC_POLY (0xA001u)
#define MODBUS_RTU_CRC_INIT (0xFFFFu)
// RTU frame overhead: 1 address + 2 CRC bytes.
#define MODBUS_RTU_CRC_LEN (2u)

static uint16_t modbus_rtu_crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = MODBUS_RTU_CRC_INIT;
    size_t pos;

    for (pos = 0; pos < len; pos++) {
        int bit;

        crc ^= (uint16_t)data[pos];
        for (bit = 0; bit < 8; bit++) {
            if ((crc & 0x0001u) != 0u) {
                crc = (uint16_t)((crc >> 1) ^ MODBUS_RTU_CRC_POLY);
            } else {
                crc >>= 1;
            }
        }
    }
    return crc;
}

// Append the two CRC bytes (low first) after `len` bytes and return the new
// total length.
static size_t modbus_rtu_append_crc(uint8_t *buf, size_t len)
{
    uint16_t crc = modbus_rtu_crc16(buf, len);

    buf[len] = (uint8_t)(crc & 0xFFu);
    buf[len + 1u] = (uint8_t)(crc >> 8);
    return len + MODBUS_RTU_CRC_LEN;
}

// Read the two CRC bytes (low first) back into a native value.
static uint16_t modbus_rtu_packet_crc(const uint8_t *frame, size_t frame_len)
{
    return (uint16_t)(((uint16_t)frame[frame_len - 1u] << 8) | frame[frame_len - 2u]);
}

int modbus_rtu_handle_frame(uint8_t slave_id, const uint8_t *frame, size_t frame_len,
                            const snapshot_t *snap, const flexem_master_status_t *st,
                            const modbus_map_diag_t *diag, const modbus_map_config_t *cfg,
                            uint8_t *resp, size_t resp_cap)
{
    uint8_t addr;
    uint8_t fc;
    const uint8_t *req;
    size_t req_len;
    uint8_t *pdu;
    size_t pdu_cap;
    int pdu_len;

    if ((frame == NULL) || (snap == NULL) || (st == NULL) || (diag == NULL) || (cfg == NULL)
        || (resp == NULL)) {
        return MODBUS_RTU_ERR_ARG;
    }
    if (frame_len < MODBUS_RTU_MIN_FRAME_LEN) {
        return MODBUS_RTU_ERR_SHORT;
    }

    addr = frame[0];
    if ((addr == 0) || (addr != slave_id)) {
        // Broadcast (0) and frames for a foreign slave are silently ignored.
        return 0;
    }

    if (modbus_rtu_crc16(frame, frame_len - MODBUS_RTU_CRC_LEN) != modbus_rtu_packet_crc(frame, frame_len)) {
        return MODBUS_RTU_ERR_CRC;
    }

    fc = frame[1];
    req = &frame[2];
    req_len = frame_len - MODBUS_RTU_MIN_FRAME_LEN;

    // Leave resp[0] free for the slave address; the PDU goes right after it.
    pdu = &resp[1];
    pdu_cap = (resp_cap > 0u) ? (resp_cap - 1u) : 0u;
    pdu_len = modbus_slave_handle_request(fc, req, req_len, snap, st, diag, cfg, pdu, pdu_cap);

    if (pdu_len > 0) {
        if (resp_cap < ((size_t)pdu_len + 1u + MODBUS_RTU_CRC_LEN)) {
            return MODBUS_RTU_ERR_ARG;
        }
        resp[0] = addr;
        return (int)modbus_rtu_append_crc(resp, (size_t)pdu_len + 1u);
    }

    if ((pdu_len == MODBUS_SLAVE_EXC_ILLEGAL_FUNCTION)
        || (pdu_len == MODBUS_SLAVE_EXC_ILLEGAL_ADDRESS)
        || (pdu_len == MODBUS_SLAVE_EXC_ILLEGAL_DATA_VALUE)) {
        if (resp_cap < (1u + 2u + MODBUS_RTU_CRC_LEN)) {
            return MODBUS_RTU_ERR_ARG;
        }
        resp[0] = addr;
        resp[1] = (uint8_t)(fc | 0x80u);
        resp[2] = (uint8_t)(-pdu_len);
        return (int)modbus_rtu_append_crc(resp, 3u);
    }

    // MODBUS_SLAVE_ERR_ARG or any other internal error: no wire answer.
    return MODBUS_RTU_ERR_ARG;
}
