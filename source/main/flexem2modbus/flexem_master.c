#include "flexem_master.h"

#include <string.h>

#include "flexem_frame.h"

// Response buffer sizing: the largest block is FLEXEM_MAX_READ_COUNT (28) data
// bytes, answered as 2 hex chars per byte plus STX + ETX + 2 checksum chars.
#define FLEXEM_MASTER_RX_CAP   ((2U * FLEXEM_MAX_READ_COUNT) + 4U)
#define FLEXEM_MASTER_DATA_CAP (FLEXEM_MAX_READ_COUNT)

// Milliseconds per second, used to derive sec_since_last_ok from the clock.
#define FLEXEM_MASTER_MS_PER_SEC (1000U)

// Fallback monotonic clock used when cfg->now_ms is NULL: a simple call
// counter. One flexem_master_poll() call advances it by one, so in isolation
// the grace window is expressed in poll counts. The firmware always injects a
// real clock in Phase 5; this keeps the core runnable on its own.
static uint32_t flexem_master_internal_clock;

// One polled block: start address and byte count, in poll order.
typedef struct {
    uint16_t addr;
    uint8_t count;
} flexem_master_block_t;

static const flexem_master_block_t flexem_master_blocks[] = {
    { SNAPSHOT_BLOCK_MEASURE_ADDR, (uint8_t)SNAPSHOT_BLOCK_MEASURE_LEN },
    { SNAPSHOT_BLOCK_SETPOINT_ADDR, (uint8_t)SNAPSHOT_BLOCK_SETPOINT_LEN },
    { SNAPSHOT_BLOCK_ALARM_ADDR, (uint8_t)SNAPSHOT_BLOCK_ALARM_LEN },
};

#define FLEXEM_MASTER_BLOCK_COUNT (sizeof(flexem_master_blocks) / sizeof(flexem_master_blocks[0]))

static uint32_t flexem_master_now_ms(const flexem_master_config_t *cfg)
{
    if (cfg->now_ms != NULL) {
        return cfg->now_ms();
    }
    return flexem_master_internal_clock++;
}

// Map a negative flexem_frame_err_t value to a positive master error code.
static int flexem_master_map_frame_err(int frame_err)
{
    switch (frame_err) {
    case FLEXEM_FRAME_ERR_BAD_CHECKSUM:
        return FLEXEM_MASTER_ERR_BAD_CHECKSUM;
    case FLEXEM_FRAME_ERR_OVERFLOW:
        return FLEXEM_MASTER_ERR_OVERFLOW;
    default:
        return FLEXEM_MASTER_ERR_BAD_FRAME;
    }
}

// Perform one build -> write -> read -> parse exchange for a block. On success
// writes the decoded byte count to *data_len and returns FLEXEM_MASTER_ERR_NONE;
// otherwise returns a FLEXEM_MASTER_ERR_* code.
static int flexem_master_exchange(const flexem_uart_t *uart, const flexem_master_config_t *cfg,
                                  uint16_t addr, uint8_t count,
                                  uint8_t *data, size_t data_cap, size_t *data_len)
{
    uint8_t tx[FLEXEM_READ_FRAME_LEN];
    uint8_t rx[FLEXEM_MASTER_RX_CAP];
    int built;
    int written;
    int rd;
    int parsed;

    built = flexem_frame_build_read(addr, count, tx, sizeof(tx));
    if (built < 0) {
        return FLEXEM_MASTER_ERR_OVERFLOW;
    }

    written = uart->write(tx, (size_t)built);
    if (written != built) {
        return FLEXEM_MASTER_ERR_NO_RESPONSE;
    }

    rd = uart->read(rx, sizeof(rx), cfg->timeout_ms);
    if (rd <= 0) {
        return FLEXEM_MASTER_ERR_NO_RESPONSE;
    }

    parsed = flexem_frame_parse_response(rx, (size_t)rd, data, data_cap);
    if (parsed < 0) {
        return flexem_master_map_frame_err(parsed);
    }

    if ((size_t)parsed < (size_t)count) {
        return FLEXEM_MASTER_ERR_BAD_FRAME;
    }

    *data_len = (size_t)parsed;
    return FLEXEM_MASTER_ERR_NONE;
}

// Poll one block with retries. On success sets *data_len and returns
// FLEXEM_MASTER_ERR_NONE; otherwise returns the last attempt's error code and
// counts per-attempt timeouts / checksum errors into the status.
static int flexem_master_poll_block(const flexem_uart_t *uart, const flexem_master_config_t *cfg,
                                    flexem_master_status_t *st,
                                    uint16_t addr, uint8_t count,
                                    uint8_t *data, size_t data_cap, size_t *data_len)
{
    uint32_t attempts = cfg->retries + 1U;
    uint32_t attempt;
    int err = FLEXEM_MASTER_ERR_NONE;

    for (attempt = 0U; attempt < attempts; attempt++) {
        err = flexem_master_exchange(uart, cfg, addr, count, data, data_cap, data_len);
        if (err == FLEXEM_MASTER_ERR_NONE) {
            return FLEXEM_MASTER_ERR_NONE;
        }
        if (err == FLEXEM_MASTER_ERR_NO_RESPONSE) {
            st->timeouts++;
        } else if (err == FLEXEM_MASTER_ERR_BAD_CHECKSUM) {
            st->checksum_errors++;
        }
    }
    return err;
}

void flexem_master_init_defaults(flexem_master_config_t *cfg, flexem_master_status_t *st)
{
    if (cfg != NULL) {
        cfg->timeout_ms = FLEXEM_MASTER_DEFAULT_TIMEOUT_MS;
        cfg->retries = FLEXEM_MASTER_DEFAULT_RETRIES;
        cfg->grace_ms = FLEXEM_MASTER_DEFAULT_GRACE_MS;
        cfg->last_success_ms = 0U;
        cfg->has_success = false;
    }
    if (st != NULL) {
        memset(st, 0, sizeof(*st));
        st->last_error = FLEXEM_MASTER_ERR_NONE;
    }
}

int flexem_master_poll(snapshot_t *snap, const flexem_uart_t *uart,
                       flexem_master_config_t *cfg, flexem_master_status_t *st)
{
    snapshot_t work;
    uint32_t now;
    size_t i;
    bool cycle_ok = true;

    if ((snap == NULL) || (uart == NULL) || (cfg == NULL) || (st == NULL)) {
        return FLEXEM_MASTER_ERR_ARG;
    }
    if ((uart->write == NULL) || (uart->read == NULL)) {
        return FLEXEM_MASTER_ERR_ARG;
    }

    if (cfg->feed_watchdog != NULL) {
        cfg->feed_watchdog();
    }

    now = flexem_master_now_ms(cfg);

    // Build the new values into a scratch copy and commit them only when the
    // whole cycle succeeds, so a partial failure never leaves a half-updated
    // snapshot (the policy says "hold last values" on any batch failure).
    work = *snap;

    for (i = 0U; i < FLEXEM_MASTER_BLOCK_COUNT; i++) {
        uint8_t data[FLEXEM_MASTER_DATA_CAP];
        size_t data_len = 0U;
        int err;

        err = flexem_master_poll_block(uart, cfg, st, flexem_master_blocks[i].addr,
                                       flexem_master_blocks[i].count, data, sizeof(data), &data_len);
        if (err == FLEXEM_MASTER_ERR_NONE) {
            (void)snapshot_apply_block(&work, flexem_master_blocks[i].addr, data, data_len);
        } else {
            cycle_ok = false;
            st->last_error = err;
        }
    }

    if (cycle_ok) {
        snapshot_set_alive(&work, true);
        snapshot_set_stale(&work, false);
        *snap = work;
        cfg->last_success_ms = now;
        cfg->has_success = true;
        st->poll_ok++;
        st->last_error = FLEXEM_MASTER_ERR_NONE;
        st->sec_since_last_ok = 0U;
        return FLEXEM_MASTER_OK;
    }

    st->poll_fail++;
    snapshot_set_alive(snap, false);

    if (cfg->has_success) {
        st->sec_since_last_ok = (now - cfg->last_success_ms) / FLEXEM_MASTER_MS_PER_SEC;
    } else {
        st->sec_since_last_ok = FLEXEM_MASTER_NEVER_OK_SEC;
    }

    if (cfg->has_success && ((now - cfg->last_success_ms) <= cfg->grace_ms)) {
        // Within grace: keep the last known values and mark them trustworthy.
        snapshot_set_stale(snap, false);
    } else {
        // Grace expired, or no successful cycle yet: drop values, flag stale.
        snapshot_init(snap);
    }

    return FLEXEM_MASTER_ERR_CYCLE;
}
