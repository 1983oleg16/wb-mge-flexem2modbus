#ifndef FLEXEM_MASTER_H
#define FLEXEM_MASTER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

// Flexem master: drives the poll loop over the Flexem ASCII bus (RS485-1),
// updates the snapshot and runs the alive/stale/grace state machine.
//
// Platform-neutral core: the UART is injected through callbacks, so the module
// runs unchanged on the host (unit tests) and on the target (Phase 5 wires a
// real UART driver and a FreeRTOS task). See flexem2modbus_plan.md §4, §5.1
// and §12 for the poll map, diagnostics and error policy.

// Default poll timings (flexem2modbus_plan.md §4 / §11).
#define FLEXEM_MASTER_DEFAULT_TIMEOUT_MS (300U)
#define FLEXEM_MASTER_DEFAULT_RETRIES    (3U)
#define FLEXEM_MASTER_DEFAULT_GRACE_MS   (5000U)

// Master-level error codes, stored in flexem_master_status_t.last_error.
// Values match flexem2modbus_plan.md §5.1 (Flexem error code).
#define FLEXEM_MASTER_ERR_NONE         (0)
#define FLEXEM_MASTER_ERR_NO_RESPONSE  (1)
#define FLEXEM_MASTER_ERR_BAD_CHECKSUM (2)
#define FLEXEM_MASTER_ERR_BAD_FRAME    (3)
#define FLEXEM_MASTER_ERR_OVERFLOW     (4)

// Sentinel for sec_since_last_ok when no poll cycle has ever succeeded.
#define FLEXEM_MASTER_NEVER_OK_SEC (0xFFFFFFFFu)

// Return codes of flexem_master_poll().
#define FLEXEM_MASTER_OK    (0)
#define FLEXEM_MASTER_ERR_ARG   (-1)
#define FLEXEM_MASTER_ERR_CYCLE (-2)

// UART transport callbacks.
//   write: returns len when every byte was accepted, or a negative value on error.
//   read:  returns the number of bytes received (> 0), 0 on timeout, or a
//          negative value on error.
typedef struct {
    int (*write)(const uint8_t *data, size_t len);
    int (*read)(uint8_t *buf, size_t cap, uint32_t timeout_ms);
} flexem_uart_t;

// Master configuration and runtime state.
//
// Zero-initialize the struct, then call flexem_master_init_defaults() to fill
// the defaults below; override individual fields afterwards if needed. The
// `last_success_ms` / `has_success` fields are private bookkeeping owned by the
// master and must not be written by the caller between polls.
typedef struct {
    uint32_t timeout_ms;              // per-request read timeout, default 300 ms
    uint32_t retries;                 // retries per batch, default 3
    uint32_t grace_ms;                // hold-last-values window, default 5000 ms
    void (*feed_watchdog)(void);      // optional watchdog feed, may be NULL
    uint32_t (*now_ms)(void);         // monotonic ms clock; NULL = internal call counter

    // Private runtime state (caller must leave zero-initialized).
    uint32_t last_success_ms;         // clock value at the last fully successful cycle
    bool has_success;                 // whether any full cycle has ever succeeded
} flexem_master_config_t;

// Diagnostic counters. poll_ok / poll_fail count whole cycles; timeouts and
// checksum_errors count individual failed read attempts.
typedef struct {
    uint32_t poll_ok;
    uint32_t poll_fail;
    uint32_t timeouts;
    uint32_t checksum_errors;
    int last_error;                   // FLEXEM_MASTER_ERR_* (0..4)
    uint32_t sec_since_last_ok;       // seconds since last successful cycle
} flexem_master_status_t;

// Fill default timings into cfg and reset status counters plus runtime state.
// feed_watchdog and now_ms are left untouched so the caller can inject them.
void flexem_master_init_defaults(flexem_master_config_t *cfg, flexem_master_status_t *st);

// Run one poll cycle: feed the watchdog (if set), then read the three blocks
// (measure 0x4030x28, setpoint 0x41A4x20, alarm 0x0019x26) with per-batch
// retries and apply them to the snapshot. Updates the alive/stale/grace state
// and the status counters.
//
// Returns FLEXEM_MASTER_OK on a fully successful cycle, FLEXEM_MASTER_ERR_ARG
// on invalid arguments, or FLEXEM_MASTER_ERR_CYCLE when any batch failed.
int flexem_master_poll(snapshot_t *snap, const flexem_uart_t *uart,
                       flexem_master_config_t *cfg, flexem_master_status_t *st);

#ifdef __cplusplus
}
#endif

#endif // FLEXEM_MASTER_H
