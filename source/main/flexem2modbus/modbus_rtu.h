#ifndef MODBUS_RTU_H
#define MODBUS_RTU_H

#include <stddef.h>
#include <stdint.h>

#include "flexem_master.h"
#include "modbus_map.h"
#include "snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

// Modbus RTU framing for a single read-only slave (flexem2modbus_plan.md §5).
// Pure frame parsing: CRC16, slave addressing and PDU dispatch, no UART timing
// (3.5T, turn-around, DE) — those belong to the real UART driver in Phase 5.

// Negative return codes of modbus_rtu_handle_frame(). These are transport
// errors, not Modbus exceptions: the caller must not answer on the wire.
#define MODBUS_RTU_ERR_ARG    (-1)   // NULL argument or response buffer too small
#define MODBUS_RTU_ERR_SHORT  (-2)   // frame too short to hold addr + fc + CRC
#define MODBUS_RTU_ERR_CRC    (-3)   // CRC16 mismatch

// Minimum RTU frame length: 1 slave address + 1 function code + 2 CRC bytes.
#define MODBUS_RTU_MIN_FRAME_LEN (4)

// Handle one complete RTU request frame and write the complete response frame
// (address + PDU + CRC16) into resp.
//
//   slave_id - this slave's Modbus address.
//   frame    - request ADU: [address][PDU][CRC16 low][CRC16 high].
//   frame_len - number of bytes in frame.
//   resp     - output buffer for the response ADU.
//   resp_cap - size of resp in bytes.
//
// Returns the response frame length (> 0), 0 when there is no response
// (broadcast address 0 or a foreign slave id), or a negative MODBUS_RTU_ERR_*.
int modbus_rtu_handle_frame(uint8_t slave_id, const uint8_t *frame, size_t frame_len,
                            const snapshot_t *snap, const flexem_master_status_t *st,
                            const modbus_map_diag_t *diag, const modbus_map_config_t *cfg,
                            uint8_t *resp, size_t resp_cap);

#ifdef __cplusplus
}
#endif

#endif // MODBUS_RTU_H
