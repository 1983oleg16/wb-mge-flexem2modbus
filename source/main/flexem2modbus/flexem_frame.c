#include "flexem_frame.h"

// Frame layout constants (byte counts and offsets).
#define FLEXEM_FRAME_CHECKSUM_LEN    (2)
#define FLEXEM_FRAME_ADDR_HEX_LEN    (6)
#define FLEXEM_FRAME_COUNT_HEX_LEN   (2)
#define FLEXEM_FRAME_READ_BODY_LEN   (1 + FLEXEM_FRAME_ADDR_HEX_LEN + FLEXEM_FRAME_COUNT_HEX_LEN)
#define FLEXEM_FRAME_OVERHEAD_LEN    (1 + 1 + FLEXEM_FRAME_CHECKSUM_LEN)
#define FLEXEM_FRAME_MIN_RESP_LEN    (FLEXEM_FRAME_OVERHEAD_LEN + 2)

// Converts a 4-bit nibble (0..15) to an uppercase ASCII hex char.
static uint8_t flexem_frame_nibble_to_hex(uint8_t nibble)
{
    if (nibble < 10U) {
        return (uint8_t)('0' + nibble);
    }
    return (uint8_t)('A' + (nibble - 10U));
}

// Converts an ASCII hex char (upper or lower case) to a nibble, or -1.
static int flexem_frame_hex_to_nibble(uint8_t c)
{
    if ((c >= '0') && (c <= '9')) {
        return (int)(c - '0');
    }
    if ((c >= 'A') && (c <= 'F')) {
        return (int)(c - 'A') + 10;
    }
    if ((c >= 'a') && (c <= 'f')) {
        return (int)(c - 'a') + 10;
    }
    return -1;
}

uint8_t flexem_frame_checksum(const uint8_t *body, size_t len)
{
    uint32_t sum = 0U;
    size_t i;

    for (i = 0U; i < len; i++) {
        sum += body[i];
    }
    return (uint8_t)((sum + 3U) % 256U);
}

int flexem_frame_build_read(uint16_t addr, uint8_t count, uint8_t *out, size_t out_cap)
{
    uint32_t addr32 = (uint32_t)addr;
    uint8_t cs;
    size_t i;

    if (count > FLEXEM_MAX_READ_COUNT) {
        return FLEXEM_FRAME_ERR_BAD_COUNT;
    }
    if ((out == NULL) || (out_cap < FLEXEM_READ_FRAME_LEN)) {
        return FLEXEM_FRAME_ERR_OVERFLOW;
    }

    out[0] = (uint8_t)FLEXEM_STX;
    out[1] = (uint8_t)'E';
    for (i = 0U; i < FLEXEM_FRAME_ADDR_HEX_LEN; i++) {
        uint8_t shift = (uint8_t)(4U * (FLEXEM_FRAME_ADDR_HEX_LEN - 1U - i));

        out[2U + i] = flexem_frame_nibble_to_hex((uint8_t)((addr32 >> shift) & 0x0FU));
    }
    out[2U + FLEXEM_FRAME_ADDR_HEX_LEN] = flexem_frame_nibble_to_hex((uint8_t)((count >> 4) & 0x0FU));
    out[3U + FLEXEM_FRAME_ADDR_HEX_LEN] = flexem_frame_nibble_to_hex((uint8_t)(count & 0x0FU));

    cs = flexem_frame_checksum(out + 1, FLEXEM_FRAME_READ_BODY_LEN);

    out[1U + FLEXEM_FRAME_READ_BODY_LEN] = (uint8_t)FLEXEM_ETX;
    out[2U + FLEXEM_FRAME_READ_BODY_LEN] = flexem_frame_nibble_to_hex((uint8_t)((cs >> 4) & 0x0FU));
    out[3U + FLEXEM_FRAME_READ_BODY_LEN] = flexem_frame_nibble_to_hex((uint8_t)(cs & 0x0FU));

    return FLEXEM_READ_FRAME_LEN;
}

int flexem_frame_parse_response(const uint8_t *buf, size_t len, uint8_t *data, size_t data_cap)
{
    size_t body_len;
    size_t data_len;
    size_t i;
    int hi;
    int lo;
    uint8_t cs_expected;

    if ((buf == NULL) || (len < FLEXEM_FRAME_MIN_RESP_LEN)) {
        return FLEXEM_FRAME_ERR_SHORT;
    }
    if (buf[0] != FLEXEM_STX) {
        return FLEXEM_FRAME_ERR_BAD_STX;
    }
    if (buf[len - 3U] != FLEXEM_ETX) {
        return FLEXEM_FRAME_ERR_BAD_ETX;
    }

    body_len = len - FLEXEM_FRAME_OVERHEAD_LEN;
    if ((body_len % 2U) != 0U) {
        return FLEXEM_FRAME_ERR_BAD_BODY;
    }
    data_len = body_len / 2U;

    hi = flexem_frame_hex_to_nibble(buf[len - 2U]);
    lo = flexem_frame_hex_to_nibble(buf[len - 1U]);
    if ((hi < 0) || (lo < 0)) {
        return FLEXEM_FRAME_ERR_BAD_CHECKSUM;
    }
    cs_expected = (uint8_t)(((uint8_t)hi << 4) | (uint8_t)lo);
    if (flexem_frame_checksum(buf + 1, body_len) != cs_expected) {
        return FLEXEM_FRAME_ERR_BAD_CHECKSUM;
    }

    if ((data_len > data_cap) || ((data == NULL) && (data_len > 0U))) {
        return FLEXEM_FRAME_ERR_OVERFLOW;
    }

    for (i = 0U; i < data_len; i++) {
        hi = flexem_frame_hex_to_nibble(buf[1U + (2U * i)]);
        lo = flexem_frame_hex_to_nibble(buf[2U + (2U * i)]);
        if ((hi < 0) || (lo < 0)) {
            return FLEXEM_FRAME_ERR_BAD_BODY;
        }
        data[i] = (uint8_t)(((uint8_t)hi << 4) | (uint8_t)lo);
    }

    return (int)data_len;
}
