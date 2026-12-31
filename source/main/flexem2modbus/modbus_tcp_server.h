#ifndef MODBUS_TCP_SERVER_H
#define MODBUS_TCP_SERVER_H

#include <stddef.h>
#include <stdint.h>

#include "flexem_master.h"
#include "modbus_map.h"
#include "snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

// Modbus TCP/MBAP framing plus PDU dispatch for a single read-only slave
// (flexem2modbus_plan.md §1, §5 and §12). Platform-neutral: no sockets, no
// accept/recv — the real TCP server in Phase 5 (based on the stock
// main/bridge/tcp_server.c and mbtcp_reasm.c) feeds one complete MBAP frame at a
// time and calls this module. The PDU logic lives in modbus_slave.c (P3.2) and is
// reused, not duplicated.

// Default listen parameters (flexem2modbus_plan.md §11).
#define MODBUS_TCP_DEFAULT_PORT         (1502u)
#define MODBUS_TCP_DEFAULT_MAX_CLIENTS  (4u)

// Modbus TCP server configuration.
typedef struct {
    uint16_t port;        // TCP listen port, default MODBUS_TCP_DEFAULT_PORT
    uint8_t max_clients;  // max concurrent clients, default MODBUS_TCP_DEFAULT_MAX_CLIENTS
} modbus_tcp_config_t;

// Negative return codes of modbus_tcp_handle_mbap(). These are transport /
// framing errors, not Modbus exceptions: the caller must not answer on the wire.
#define MODBUS_TCP_ERR_ARG    (-1)   // NULL argument or response buffer too small
#define MODBUS_TCP_ERR_SHORT  (-2)   // frame shorter than MBAP header + function code
#define MODBUS_TCP_ERR_PROTO  (-3)   // protocol id != 0
#define MODBUS_TCP_ERR_LEN    (-4)   // MBAP length field inconsistent with frame_len

// Fill the default configuration: port MODBUS_TCP_DEFAULT_PORT, up to
// MODBUS_TCP_DEFAULT_MAX_CLIENTS clients.
void modbus_tcp_init_defaults(modbus_tcp_config_t *c);

// Handle one complete MBAP request frame and write the complete MBAP response
// frame (or a Modbus exception ADU) into resp.
//
//   frame     - request ADU: [tx_id 2][proto 2][len 2][unit_id 1][PDU].
//   frame_len - number of bytes in frame.
//   snap/st/diag/cfg - passed through to modbus_slave_handle_request().
//   slave_id  - the slave's own Modbus unit id; a frame for any other id (or
//               unit id 0, treated as a broadcast like in RTU) returns 0.
//   resp      - output buffer for the response ADU (MBAP header first).
//   resp_cap  - size of resp in bytes.
//
// Returns the response frame length (> 0) or a negative MODBUS_TCP_ERR_*. A
// frame for another unit id (or unit id 0) returns 0: no wire answer, the
// caller sends nothing. On a matching unit id the id is echoed as-is. Framing
// errors (short frame, non-zero protocol id, length mismatch) produce no wire
// answer.
int modbus_tcp_handle_mbap(const uint8_t *frame, size_t frame_len,
                           const snapshot_t *snap, const flexem_master_status_t *st,
                           const modbus_map_diag_t *diag, const modbus_map_config_t *cfg,
                           uint8_t slave_id, uint8_t *resp, size_t resp_cap);

#ifdef __cplusplus
}
#endif

#endif // MODBUS_TCP_SERVER_H
