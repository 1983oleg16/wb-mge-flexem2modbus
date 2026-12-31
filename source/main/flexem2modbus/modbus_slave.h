#ifndef MODBUS_SLAVE_H
#define MODBUS_SLAVE_H

#include <stddef.h>
#include <stdint.h>

#include "flexem_master.h"
#include "modbus_map.h"
#include "snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

// Modbus read-only slave PDU dispatcher (flexem2modbus_plan.md §5, §5.3 and
// §12). Platform-neutral: no UART/TCP. Both the RTU framing layer (P3.2) and
// the TCP server (P3.3) call this module and turn its return code into an
// exception PDU when it is negative.

// Negative return codes of modbus_slave_handle_request(). They are the negated
// Modbus exception codes, so the caller builds the exception PDU as
// [fc | 0x80, -code] (e.g. -2 -> exception 0x02).
#define MODBUS_SLAVE_EXC_ILLEGAL_FUNCTION    (-1)   // 0x01
#define MODBUS_SLAVE_EXC_ILLEGAL_ADDRESS     (-2)   // 0x02
#define MODBUS_SLAVE_EXC_ILLEGAL_DATA_VALUE  (-3)   // 0x03

// Internal error: NULL argument or a response buffer too small for the PDU.
// This is a caller bug, never a wire condition; it is not a Modbus exception.
#define MODBUS_SLAVE_ERR_ARG                 (-100)

// Handle one Modbus request PDU and write the response PDU (function byte
// first) into resp.
//
//   fc      - request function code (the first PDU byte).
//   req     - request bytes after the function code; req[0] is start_hi.
//   req_len - number of bytes in req.
//   resp    - output buffer for the response PDU (starts with the function
//             byte on success).
//   resp_cap - size of resp in bytes.
//
// Returns the response PDU length (> 0, function byte included) or a negative
// exception code (MODBUS_SLAVE_EXC_*). The function never writes an exception
// PDU itself: the caller builds [fc | 0x80, code] from the negative result.
int modbus_slave_handle_request(uint8_t fc, const uint8_t *req, size_t req_len,
                                const snapshot_t *snap, const flexem_master_status_t *st,
                                const modbus_map_diag_t *diag, const modbus_map_config_t *cfg,
                                uint8_t *resp, size_t resp_cap);

#ifdef __cplusplus
}
#endif

#endif // MODBUS_SLAVE_H
