#ifndef FLEXEM_FRAME_H
#define FLEXEM_FRAME_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Flexem ASCII frame delimiters. A frame is:
//   STX(0x02) + ASCII body + ETX(0x03) + 2 uppercase hex checksum chars.
#define FLEXEM_STX            (0x02)
#define FLEXEM_ETX            (0x03)

// Maximum number of bytes a single read request may ask the PLC for.
#define FLEXEM_MAX_READ_COUNT (0x1C)

// Full length of a read request frame: STX + "E" + 6 hex addr + 2 hex count
// + ETX + 2 hex checksum = 13 bytes.
#define FLEXEM_READ_FRAME_LEN (13)

// Error codes returned by the frame builder/parser. All values are negative;
// a non-negative return value is a byte count.
typedef enum {
    FLEXEM_FRAME_ERR_BAD_STX = -1,
    FLEXEM_FRAME_ERR_BAD_ETX = -2,
    FLEXEM_FRAME_ERR_BAD_CHECKSUM = -3,
    FLEXEM_FRAME_ERR_SHORT = -4,
    FLEXEM_FRAME_ERR_OVERFLOW = -5,
    FLEXEM_FRAME_ERR_BAD_COUNT = -6,
    FLEXEM_FRAME_ERR_BAD_BODY = -7,
} flexem_frame_err_t;

// Checksum of a frame body: (sum of body bytes + 3) mod 256.
// `body` must be non-NULL when `len` is non-zero.
uint8_t flexem_frame_checksum(const uint8_t *body, size_t len);

// Builds a read request frame "E" + 6 hex addr + 2 hex count.
// Returns the full frame length (FLEXEM_READ_FRAME_LEN) on success, or a
// negative flexem_frame_err_t value (buffer overflow / count too large).
int flexem_frame_build_read(uint16_t addr, uint8_t count, uint8_t *out, size_t out_cap);

// Parses a response frame: STX + ASCII-hex data + ETX + 2 hex checksum.
// Verifies STX/ETX/checksum and decodes data bytes into `data`.
// Returns the number of data bytes (>= 0) on success, or a negative
// flexem_frame_err_t value.
int flexem_frame_parse_response(const uint8_t *buf, size_t len, uint8_t *data, size_t data_cap);

#ifdef __cplusplus
}
#endif

#endif // FLEXEM_FRAME_H
