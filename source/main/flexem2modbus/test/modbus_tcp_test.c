// Host unit test for the Modbus TCP/MBAP framing and dispatch (Phase 3.3).
// Build and run from main/flexem2modbus:
//
//   gcc -std=c11 -Wall -Wextra -Werror -O2 -I. modbus_tcp_server.c modbus_slave.c modbus_rtu.c modbus_map.c test/modbus_tcp_test.c -o test/modbus_tcp_test
//   test/modbus_tcp_test
//
// Links only the platform-neutral modules (modbus_rtu.c is linked per the task
// spec even though the TCP path does not call it; snapshot.c is not needed: the
// fixture zero-inits snapshot_t directly).

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "modbus_map.h"
#include "modbus_tcp_server.h"

static int g_failures;

static void check_int(int actual, int expected, const char *name)
{
    if (actual == expected) {
        printf("ok:   %s\n", name);
    } else {
        printf("FAIL: %s (got %d, want %d)\n", name, actual, expected);
        g_failures++;
    }
}

static void check_u16(uint16_t actual, uint16_t expected, const char *name)
{
    if (actual == expected) {
        printf("ok:   %s\n", name);
    } else {
        printf("FAIL: %s (got %u, want %u)\n", name, (unsigned)actual, (unsigned)expected);
        g_failures++;
    }
}

static void check_mem(const uint8_t *actual, const uint8_t *expected, size_t n, const char *name)
{
    if (memcmp(actual, expected, n) == 0) {
        printf("ok:   %s\n", name);
    } else {
        size_t i;

        printf("FAIL: %s\n      got:", name);
        for (i = 0; i < n; i++) {
            printf(" %02X", actual[i]);
        }
        printf("\n     want:");
        for (i = 0; i < n; i++) {
            printf(" %02X", expected[i]);
        }
        printf("\n");
        g_failures++;
    }
}

// Build a complete MBAP request frame:
// [tx_id 2][proto 2][len 2][unit_id 1][fc 1][pdu..], with the length field set
// from the actual payload (unit id + fc + pdu). Returns the total frame length.
static size_t test_build_mbap(uint8_t *out, uint16_t tx_id, uint16_t proto, uint8_t unit_id,
                              uint8_t fc, const uint8_t *pdu, size_t pdu_len)
{
    uint16_t mbap_len = (uint16_t)(1u + 1u + pdu_len);  // unit id + fc + body

    out[0] = (uint8_t)(tx_id >> 8);
    out[1] = (uint8_t)(tx_id & 0xFFu);
    out[2] = (uint8_t)(proto >> 8);
    out[3] = (uint8_t)(proto & 0xFFu);
    out[4] = (uint8_t)(mbap_len >> 8);
    out[5] = (uint8_t)(mbap_len & 0xFFu);
    out[6] = unit_id;
    out[7] = fc;
    if (pdu_len > 0u) {
        memcpy(&out[8], pdu, pdu_len);
    }
    return 8u + pdu_len;
}

// Build a 4-byte read-request body [start_hi][start_lo][qty_hi][qty_lo].
static void test_read_req(uint8_t *out, uint16_t start, uint16_t qty)
{
    out[0] = (uint8_t)(start >> 8);
    out[1] = (uint8_t)(start & 0xFFu);
    out[2] = (uint8_t)(qty >> 8);
    out[3] = (uint8_t)(qty & 0xFFu);
}

typedef struct {
    snapshot_t snap;
    flexem_master_status_t st;
    modbus_map_diag_t diag;
    modbus_map_config_t cfg;
} fixture_t;

static void fixture_fill_valid(fixture_t *f)
{
    memset(&f->snap, 0, sizeof(f->snap));
    memset(&f->st, 0, sizeof(f->st));
    memset(&f->diag, 0, sizeof(f->diag));
    modbus_map_init_defaults(&f->cfg);

    f->snap.co2_pct = 2.5f;
    f->snap.env_temp = 21.2f;
    f->snap.chamber_temp = 37.0f;
    f->snap.setpoint_temp = 37.0f;
    f->snap.setpoint_co2 = 5.0f;
    f->snap.alarms = 0xFFFFu;
    f->snap.door_open = true;
    f->snap.plc_alive = true;
    f->snap.stale = false;

    f->st.poll_fail = 0x00025678u;
    f->st.last_error = FLEXEM_MASTER_ERR_NONE;
    f->st.sec_since_last_ok = 0;

    f->diag.uptime_seconds = 0x0001ABCDu;
    f->diag.version_code = 0x0104u;
    f->diag.mio_not_disabled = false;
    f->diag.config_invalid = false;
}

static void test_config_defaults(void)
{
    modbus_tcp_config_t c;

    modbus_tcp_init_defaults(&c);
    check_u16(c.port, MODBUS_TCP_DEFAULT_PORT, "default port");
    check_int(c.max_clients, MODBUS_TCP_DEFAULT_MAX_CLIENTS, "default max_clients");
    check_u16(MODBUS_TCP_DEFAULT_PORT, 1502u, "default port == 1502");
}

// FC03 25x2 = CO2 float (0x40200000) in ABCD order. Verifies the echoed tx_id,
// the protocol id, the length field and the echoed unit id.
static void test_fc03_co2(fixture_t *f)
{
    uint8_t pdu[4];
    uint8_t frame[32];
    uint8_t resp[256];
    size_t flen;
    int n;
    const uint8_t want[13] = {
        0x12, 0x34,       // tx_id echoed
        0x00, 0x00,       // proto 0
        0x00, 0x07,       // len = unit(1) + PDU(6) = 7
        0x01,             // unit id echoed
        0x03, 0x04, 0x40, 0x20, 0x00, 0x00,
    };

    test_read_req(pdu, 25, 2);
    flen = test_build_mbap(frame, 0x1234, 0x0000, 0x01, 0x03, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, 13, "mbap fc03 25x2 length");
    check_mem(resp, want, sizeof(want), "mbap fc03 25x2 bytes");
}

// FC01 reads an alarm coil; FC04/FC02 are aliases of FC03/FC01.
static void test_fc01_fc04_fc02(fixture_t *f)
{
    uint8_t pdu[4];
    uint8_t frame[32];
    uint8_t resp[256];
    size_t flen;
    int n;

    test_read_req(pdu, 2301, 1);
    flen = test_build_mbap(frame, 0x0001, 0x0000, 0x01, 0x01, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, 10, "mbap fc01 2301x1 length");
    check_mem(&resp[7], (const uint8_t[]){ 0x01, 0x01, 0x01 }, 3, "mbap fc01 2301 = 1");

    test_read_req(pdu, 25, 2);
    flen = test_build_mbap(frame, 0x0002, 0x0000, 0x01, 0x04, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, 13, "mbap fc04 25x2 length");
    check_u16(resp[7], 0x04, "mbap fc04 echoes fc");
    check_mem(&resp[9], (const uint8_t[]){ 0x40, 0x20, 0x00, 0x00 }, 4, "mbap fc04 co2");

    test_read_req(pdu, 2301, 1);
    flen = test_build_mbap(frame, 0x0003, 0x0000, 0x01, 0x02, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, 10, "mbap fc02 2301x1 length");
    check_mem(&resp[7], (const uint8_t[]){ 0x02, 0x01, 0x01 }, 3, "mbap fc02 2301 = 1");
}

// FC05/06/15/16 are read-only forbidden writes: exception 0x01 in the MBAP PDU.
static void test_write_illegal_function(fixture_t *f)
{
    uint8_t pdu[4] = { 0x00, 0x00, 0xFF, 0x00 };
    uint8_t frame[32];
    uint8_t resp[256];
    size_t flen;
    int n;
    uint8_t fc;
    const uint8_t fcs[4] = { 0x05, 0x06, 0x0F, 0x10 };

    for (fc = 0; fc < 4; fc++) {
        uint8_t want_exc = (uint8_t)(fcs[fc] | 0x80u);

        flen = test_build_mbap(frame, 0x0A0B, 0x0000, 0x01, fcs[fc], pdu, sizeof(pdu));
        n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                                   resp, sizeof(resp));
        check_int(n, 9, "mbap write exception length");
        check_mem(resp, (const uint8_t[]){
                      0x0A, 0x0B, 0x00, 0x00, 0x00, 0x03, 0x01, want_exc, 0x01,
                  }, 9, "mbap write exception 0x01 frame");
    }
}

// strict: an undefined address yields exception 0x02.
static void test_undefined_address(fixture_t *f)
{
    uint8_t pdu[4];
    uint8_t frame[32];
    uint8_t resp[256];
    size_t flen;
    int n;

    test_read_req(pdu, 27, 1);
    flen = test_build_mbap(frame, 0x0001, 0x0000, 0x01, 0x03, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, 9, "mbap strict reg 27 length");
    check_mem(resp, (const uint8_t[]){
                  0x00, 0x01, 0x00, 0x00, 0x00, 0x03, 0x01, 0x83, 0x02,
              }, 9, "mbap strict reg 27 -> 0x02");

    f->cfg.strict = false;
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, 11, "mbap zeros reg 27 length");
    check_mem(&resp[7], (const uint8_t[]){ 0x03, 0x02, 0x00, 0x00 }, 4, "mbap zeros reg 27 = 0");
    f->cfg.strict = true;
}

// Out-of-range quantity yields exception 0x03.
static void test_qty_out_of_range(fixture_t *f)
{
    uint8_t pdu[4];
    uint8_t frame[32];
    uint8_t resp[256];
    size_t flen;
    int n;

    test_read_req(pdu, 25, 0);
    flen = test_build_mbap(frame, 0x0001, 0x0000, 0x01, 0x03, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, 9, "mbap qty 0 length");
    check_mem(resp, (const uint8_t[]){
                  0x00, 0x01, 0x00, 0x00, 0x00, 0x03, 0x01, 0x83, 0x03,
              }, 9, "mbap qty 0 -> 0x03");

    test_read_req(pdu, 25, 126);
    flen = test_build_mbap(frame, 0x0001, 0x0000, 0x01, 0x03, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, 9, "mbap qty 126 length");
    check_mem(&resp[8], (const uint8_t[]){ 0x03 }, 1, "mbap qty 126 -> 0x03");
}

// Framing errors produce a negative return code and no wire answer.
static void test_framing_errors(fixture_t *f)
{
    uint8_t pdu[4];
    uint8_t frame[32];
    uint8_t resp[256];
    size_t flen;
    int n;

    test_read_req(pdu, 25, 2);

    // Header present but no function-code byte (7 bytes).
    flen = test_build_mbap(frame, 0x0001, 0x0000, 0x01, 0x03, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, 7u, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, MODBUS_TCP_ERR_SHORT, "mbap 7-byte frame -> ERR_SHORT");

    // Non-zero protocol id.
    flen = test_build_mbap(frame, 0x0001, 0x0001, 0x01, 0x03, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, MODBUS_TCP_ERR_PROTO, "mbap proto 1 -> ERR_PROTO");

    // Length field disagrees with the actual frame length (one extra byte).
    flen = test_build_mbap(frame, 0x0001, 0x0000, 0x01, 0x03, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen + 1u, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, MODBUS_TCP_ERR_LEN, "mbap len+1 -> ERR_LEN");

    // Length field declares more than the frame holds.
    flen = test_build_mbap(frame, 0x0001, 0x0000, 0x01, 0x03, pdu, sizeof(pdu));
    frame[4] = 0x00;
    frame[5] = 0x08;
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, MODBUS_TCP_ERR_LEN, "mbap len short -> ERR_LEN");
}

// Unit id filtering: only the configured slave id answers; any other id (and
// unit id 0, a broadcast) is silently ignored with no wire answer.
static void test_unit_id_filter(fixture_t *f)
{
    uint8_t pdu[4];
    uint8_t frame[32];
    uint8_t resp[256];
    size_t flen;
    int n;

    test_read_req(pdu, 25, 2);

    // slave_id = 1 (the fixture default): id 1 answers, 2/247/0 do not.
    flen = test_build_mbap(frame, 0x0011, 0x0000, 0x01, 0x03, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, 13, "mbap unit_id 1 answers (slave_id 1)");
    check_int(resp[6], 0x01, "mbap unit_id 1 echoed");

    flen = test_build_mbap(frame, 0x0012, 0x0000, 0x02, 0x03, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, 0, "mbap unit_id 2 -> no answer");

    flen = test_build_mbap(frame, 0x0013, 0x0000, 0xF7, 0x03, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, 0, "mbap unit_id 247 -> no answer");

    flen = test_build_mbap(frame, 0x0014, 0x0000, 0x00, 0x03, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 1u,
                               resp, sizeof(resp));
    check_int(n, 0, "mbap unit_id 0 (broadcast) -> no answer");

    // Configurable slave id: slave_id = 5 answers id 5, ignores id 1.
    flen = test_build_mbap(frame, 0x0015, 0x0000, 0x05, 0x03, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 5u,
                               resp, sizeof(resp));
    check_int(n, 13, "mbap unit_id 5 answers (slave_id 5)");
    check_int(resp[6], 0x05, "mbap unit_id 5 echoed");

    flen = test_build_mbap(frame, 0x0016, 0x0000, 0x01, 0x03, pdu, sizeof(pdu));
    n = modbus_tcp_handle_mbap(frame, flen, &f->snap, &f->st, &f->diag, &f->cfg, 5u,
                               resp, sizeof(resp));
    check_int(n, 0, "mbap unit_id 1 -> no answer (slave_id 5)");
}

int main(void)
{
    fixture_t f;

    g_failures = 0;
    fixture_fill_valid(&f);

    test_config_defaults();
    test_fc03_co2(&f);
    test_fc01_fc04_fc02(&f);
    test_write_illegal_function(&f);
    test_undefined_address(&f);
    test_qty_out_of_range(&f);
    test_framing_errors(&f);
    test_unit_id_filter(&f);

    if (g_failures == 0) {
        printf("\nRESULT: PASS\n");
        return 0;
    }
    printf("\nRESULT: FAIL (%d check(s) failed)\n", g_failures);
    return 1;
}
