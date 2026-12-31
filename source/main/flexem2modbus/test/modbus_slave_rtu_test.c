// Host unit test for the modbus_slave PDU dispatcher and the modbus_rtu
// framing (Phase 3.2). Build and run from main/flexem2modbus:
//
//   gcc -std=c11 -Wall -Wextra -Werror -O2 -I. modbus_slave.c modbus_rtu.c modbus_map.c test/modbus_slave_rtu_test.c -o test/modbus_slave_rtu_test
//   test/modbus_slave_rtu_test
//
// Links only the platform-neutral modules plus modbus_map.c (snapshot.c is not
// needed: the fixture zero-inits snapshot_t directly).

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "modbus_map.h"
#include "modbus_rtu.h"
#include "modbus_slave.h"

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
        printf("FAIL: %s (got 0x%04X, want 0x%04X)\n", name, (unsigned)actual, (unsigned)expected);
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

// Independent reference CRC16 (Modbus RTU), used only to build request frames.
static uint16_t test_crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFu;
    size_t pos;

    for (pos = 0; pos < len; pos++) {
        int bit;

        crc ^= (uint16_t)data[pos];
        for (bit = 0; bit < 8; bit++) {
            if ((crc & 0x0001u) != 0u) {
                crc = (uint16_t)((crc >> 1) ^ 0xA001u);
            } else {
                crc >>= 1;
            }
        }
    }
    return crc;
}

// Build a full RTU request ADU: [addr][fc][pdu..][crc lo][crc hi].
static size_t test_build_rtu(uint8_t *out, uint8_t addr, uint8_t fc, const uint8_t *pdu, size_t pdu_len)
{
    size_t n;

    out[0] = addr;
    out[1] = fc;
    if (pdu_len > 0u) {
        memcpy(&out[2], pdu, pdu_len);
    }
    n = 2u + pdu_len;
    {
        uint16_t crc = test_crc16(out, n);

        out[n] = (uint8_t)(crc & 0xFFu);
        out[n + 1u] = (uint8_t)(crc >> 8);
    }
    return n + 2u;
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

// FC03 25x2 = CO2 float (0x40200000) in ABCD order: hi word then lo word.
static void test_fc03_co2(fixture_t *f)
{
    uint8_t req[4];
    uint8_t resp[256];
    int n;
    const uint8_t want[6] = { 0x03, 0x04, 0x40, 0x20, 0x00, 0x00 };

    test_read_req(req, 25, 2);
    n = modbus_slave_handle_request(0x03, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                    resp, sizeof(resp));
    check_int(n, 6, "fc03 25x2 length");
    check_mem(resp, want, sizeof(want), "fc03 25x2 bytes");
}

static void test_fc03_other_floats(fixture_t *f)
{
    uint8_t req[4];
    uint8_t resp[256];
    int n;

    test_read_req(req, 35, 2);
    n = modbus_slave_handle_request(0x03, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                    resp, sizeof(resp));
    check_int(n, 6, "fc03 35x2 length");
    check_mem(&resp[2], (const uint8_t[]){ 0x41, 0xA9, 0x99, 0x9A }, 4, "fc03 35x2 env 21.2");

    test_read_req(req, 37, 2);
    n = modbus_slave_handle_request(0x03, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                    resp, sizeof(resp));
    check_int(n, 6, "fc03 37x2 length");
    check_mem(&resp[2], (const uint8_t[]){ 0x42, 0x14, 0x00, 0x00 }, 4, "fc03 37x2 chamber 37.0");

    test_read_req(req, 39, 2);
    n = modbus_slave_handle_request(0x03, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                    resp, sizeof(resp));
    check_int(n, 6, "fc03 39x2 length");
    check_mem(&resp[2], (const uint8_t[]){ 0x42, 0x14, 0x00, 0x00 }, 4, "fc03 39x2 setpoint temp");

    test_read_req(req, 41, 2);
    n = modbus_slave_handle_request(0x03, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                    resp, sizeof(resp));
    check_int(n, 6, "fc03 41x2 length");
    check_mem(&resp[2], (const uint8_t[]){ 0x40, 0xA0, 0x00, 0x00 }, 4, "fc03 41x2 setpoint co2");
}

// FC03 diagnostics 100..107 in one request.
static void test_fc03_diag(fixture_t *f)
{
    uint8_t req[4];
    uint8_t resp[256];
    int n;
    const uint8_t want[18] = {
        0x03, 0x10,
        0x00, 0x01,  // 100 status (alive only)
        0x00, 0x00,  // 101 error
        0x56, 0x78,  // 102 poll_fail low16
        0x00, 0x00,  // 103 sec_since
        0xAB, 0xCD,  // 104 uptime low16
        0x01, 0x04,  // 105 version
        0x00, 0x00,  // 106 data_invalid
        0x00, 0x01,  // 107 door
    };

    test_read_req(req, 100, 8);
    n = modbus_slave_handle_request(0x03, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                    resp, sizeof(resp));
    check_int(n, 18, "fc03 diag 100x8 length");
    check_mem(resp, want, sizeof(want), "fc03 diag 100x8 bytes");
}

// FC04 is an alias of FC03 on the same holding data.
static void test_fc04_alias(fixture_t *f)
{
    uint8_t req[4];
    uint8_t resp[256];
    int n;

    test_read_req(req, 25, 2);
    n = modbus_slave_handle_request(0x04, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                    resp, sizeof(resp));
    check_int(n, 6, "fc04 25x2 length");
    check_u16(resp[0], 0x04, "fc04 echoes fc");
    check_mem(&resp[2], (const uint8_t[]){ 0x40, 0x20, 0x00, 0x00 }, 4, "fc04 25x2 co2");
}

// FC01 reads alarm coils; FC02 is its alias.
static void test_fc01_alarms(fixture_t *f)
{
    uint8_t req[4];
    uint8_t resp[256];
    int n;

    test_read_req(req, 2301, 1);
    n = modbus_slave_handle_request(0x01, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                    resp, sizeof(resp));
    check_int(n, 3, "fc01 coil 2301 length");
    check_mem(resp, (const uint8_t[]){ 0x01, 0x01, 0x01 }, 3, "fc01 coil 2301 = 1");

    test_read_req(req, 2403, 1);
    n = modbus_slave_handle_request(0x01, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                    resp, sizeof(resp));
    check_int(n, 3, "fc01 coil 2403 length");
    check_mem(resp, (const uint8_t[]){ 0x01, 0x01, 0x01 }, 3, "fc01 coil 2403 = 1");

    // FC02 alias on the same coil data.
    test_read_req(req, 2301, 1);
    n = modbus_slave_handle_request(0x02, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                    resp, sizeof(resp));
    check_int(n, 3, "fc02 coil 2301 length");
    check_mem(resp, (const uint8_t[]){ 0x02, 0x01, 0x01 }, 3, "fc02 coil 2301 = 1");
}

static void test_write_illegal_function(fixture_t *f)
{
    uint8_t req[4] = { 0 };
    uint8_t resp[256];

    check_int(modbus_slave_handle_request(0x05, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                          resp, sizeof(resp)),
              MODBUS_SLAVE_EXC_ILLEGAL_FUNCTION, "fc05 -> 0x01");
    check_int(modbus_slave_handle_request(0x06, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                          resp, sizeof(resp)),
              MODBUS_SLAVE_EXC_ILLEGAL_FUNCTION, "fc06 -> 0x01");
    check_int(modbus_slave_handle_request(0x0F, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                          resp, sizeof(resp)),
              MODBUS_SLAVE_EXC_ILLEGAL_FUNCTION, "fc15 -> 0x01");
    check_int(modbus_slave_handle_request(0x10, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                          resp, sizeof(resp)),
              MODBUS_SLAVE_EXC_ILLEGAL_FUNCTION, "fc16 -> 0x01");
    check_int(modbus_slave_handle_request(0x2B, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                          resp, sizeof(resp)),
              MODBUS_SLAVE_EXC_ILLEGAL_FUNCTION, "unknown fc -> 0x01");
}

static void test_undefined_address(fixture_t *f)
{
    uint8_t req[4];
    uint8_t resp[256];
    int n;

    test_read_req(req, 27, 1);
    check_int(modbus_slave_handle_request(0x03, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                          resp, sizeof(resp)),
              MODBUS_SLAVE_EXC_ILLEGAL_ADDRESS, "strict reg 27 -> 0x02");
    test_read_req(req, 0, 1);
    check_int(modbus_slave_handle_request(0x03, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                          resp, sizeof(resp)),
              MODBUS_SLAVE_EXC_ILLEGAL_ADDRESS, "strict reg 0 -> 0x02");

    f->cfg.strict = false;
    test_read_req(req, 27, 1);
    n = modbus_slave_handle_request(0x03, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                    resp, sizeof(resp));
    check_int(n, 4, "zeros reg 27 length");
    check_mem(resp, (const uint8_t[]){ 0x03, 0x02, 0x00, 0x00 }, 4, "zeros reg 27 = 0");

    // Coil undefined: strict -> 0x02, zeros -> 0.
    f->cfg.strict = true;
    test_read_req(req, 2302, 1);
    check_int(modbus_slave_handle_request(0x01, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                          resp, sizeof(resp)),
              MODBUS_SLAVE_EXC_ILLEGAL_ADDRESS, "strict coil 2302 -> 0x02");
    f->cfg.strict = false;
    test_read_req(req, 2302, 1);
    n = modbus_slave_handle_request(0x01, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                    resp, sizeof(resp));
    check_int(n, 3, "zeros coil 2302 length");
    check_mem(resp, (const uint8_t[]){ 0x01, 0x01, 0x00 }, 3, "zeros coil 2302 = 0");

    f->cfg.strict = true;
}

static void test_qty_out_of_range(fixture_t *f)
{
    uint8_t req[4];
    uint8_t resp[256];

    test_read_req(req, 25, 0);
    check_int(modbus_slave_handle_request(0x03, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                          resp, sizeof(resp)),
              MODBUS_SLAVE_EXC_ILLEGAL_DATA_VALUE, "fc03 qty 0 -> 0x03");
    test_read_req(req, 25, 126);
    check_int(modbus_slave_handle_request(0x03, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                          resp, sizeof(resp)),
              MODBUS_SLAVE_EXC_ILLEGAL_DATA_VALUE, "fc03 qty 126 -> 0x03");
    test_read_req(req, 2301, 0);
    check_int(modbus_slave_handle_request(0x01, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                          resp, sizeof(resp)),
              MODBUS_SLAVE_EXC_ILLEGAL_DATA_VALUE, "fc01 qty 0 -> 0x03");
    test_read_req(req, 2301, 2001);
    check_int(modbus_slave_handle_request(0x01, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                          resp, sizeof(resp)),
              MODBUS_SLAVE_EXC_ILLEGAL_DATA_VALUE, "fc01 qty 2001 -> 0x03");
}

static void test_short_request(fixture_t *f)
{
    uint8_t req[3] = { 0x00, 0x19, 0x00 };
    uint8_t resp[256];

    check_int(modbus_slave_handle_request(0x03, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                          resp, sizeof(resp)),
              MODBUS_SLAVE_EXC_ILLEGAL_DATA_VALUE, "fc03 short req -> 0x03");
    check_int(modbus_slave_handle_request(0x01, req, sizeof(req), &f->snap, &f->st, &f->diag, &f->cfg,
                                          resp, sizeof(resp)),
              MODBUS_SLAVE_EXC_ILLEGAL_DATA_VALUE, "fc01 short req -> 0x03");
}

static void test_crc_reference(void)
{
    const uint8_t canon[6] = { 0x01, 0x03, 0x00, 0x00, 0x00, 0x0A };

    check_u16(test_crc16(canon, sizeof(canon)), 0xCDC5u, "reference crc16 canonical");
}

// Valid RTU frame (correct CRC) gets a data response with a valid CRC back.
static void test_rtu_valid_read(fixture_t *f)
{
    uint8_t frame[8];
    uint8_t resp[256];
    uint8_t pdu[4];
    int n;
    const uint8_t want_prefix[7] = { 0x01, 0x03, 0x04, 0x40, 0x20, 0x00, 0x00 };

    test_read_req(pdu, 25, 2);
    test_build_rtu(frame, 0x01, 0x03, pdu, sizeof(pdu));
    n = modbus_rtu_handle_frame(1, frame, sizeof(frame), &f->snap, &f->st, &f->diag, &f->cfg,
                                resp, sizeof(resp));
    check_int(n, 9, "rtu valid read length");
    check_mem(resp, want_prefix, sizeof(want_prefix), "rtu valid read addr+fc+data");
    // Re-verify the response CRC with the independent reference.
    check_u16((uint16_t)(((uint16_t)resp[8] << 8) | resp[7]), test_crc16(resp, 7), "rtu valid read crc");
}

// The canonical Modbus example frame (01 03 0000 000A C5 CD) must be accepted:
// this independently pins the CRC implementation to the known-good vector.
static void test_rtu_canonical(fixture_t *f)
{
    const uint8_t frame[8] = { 0x01, 0x03, 0x00, 0x00, 0x00, 0x0A, 0xC5, 0xCD };
    uint8_t resp[256];
    int n;

    // start 0 is undefined -> strict mode answers exception 0x02.
    n = modbus_rtu_handle_frame(1, frame, sizeof(frame), &f->snap, &f->st, &f->diag, &f->cfg,
                                resp, sizeof(resp));
    check_int(n, 5, "rtu canonical length");
    check_mem(resp, (const uint8_t[]){ 0x01, 0x83, 0x02 }, 3, "rtu canonical exception 0x02");
    check_u16((uint16_t)(((uint16_t)resp[4] << 8) | resp[3]), test_crc16(resp, 3), "rtu canonical crc");
}

static void test_rtu_bad_crc(fixture_t *f)
{
    uint8_t frame[8];
    uint8_t resp[256];
    uint8_t pdu[4];

    test_read_req(pdu, 25, 2);
    test_build_rtu(frame, 0x01, 0x03, pdu, sizeof(pdu));
    frame[2] ^= 0x01; // corrupt the start address byte, CRC no longer matches
    check_int(modbus_rtu_handle_frame(1, frame, sizeof(frame), &f->snap, &f->st, &f->diag, &f->cfg,
                                      resp, sizeof(resp)),
              MODBUS_RTU_ERR_CRC, "rtu bad crc -> ERR_CRC");
}

static void test_rtu_addressing(fixture_t *f)
{
    uint8_t frame[8];
    uint8_t resp[256];
    uint8_t pdu[4];

    test_read_req(pdu, 25, 2);

    // Broadcast address 0 -> no response.
    test_build_rtu(frame, 0x00, 0x03, pdu, sizeof(pdu));
    check_int(modbus_rtu_handle_frame(1, frame, sizeof(frame), &f->snap, &f->st, &f->diag, &f->cfg,
                                      resp, sizeof(resp)),
              0, "rtu broadcast addr 0 -> 0");

    // Foreign slave id -> no response.
    test_build_rtu(frame, 0x02, 0x03, pdu, sizeof(pdu));
    check_int(modbus_rtu_handle_frame(1, frame, sizeof(frame), &f->snap, &f->st, &f->diag, &f->cfg,
                                      resp, sizeof(resp)),
              0, "rtu foreign slave id -> 0");

    // Own id -> response (positive length).
    test_build_rtu(frame, 0x01, 0x03, pdu, sizeof(pdu));
    check_int(modbus_rtu_handle_frame(1, frame, sizeof(frame), &f->snap, &f->st, &f->diag, &f->cfg,
                                      resp, sizeof(resp)),
              9, "rtu own slave id -> response");
}

static void test_rtu_short(fixture_t *f)
{
    uint8_t resp[256];

    check_int(modbus_rtu_handle_frame(1, (const uint8_t[]){ 0x01, 0x03, 0x00 }, 3,
                                      &f->snap, &f->st, &f->diag, &f->cfg, resp, sizeof(resp)),
              MODBUS_RTU_ERR_SHORT, "rtu short frame -> ERR_SHORT");
}

// A write function over RTU yields an exception PDU (0x01).
static void test_rtu_write(fixture_t *f)
{
    uint8_t frame[8];
    uint8_t resp[256];
    uint8_t pdu[4] = { 0x00, 0x00, 0xFF, 0x00 };
    int n;

    test_build_rtu(frame, 0x01, 0x05, pdu, sizeof(pdu));
    n = modbus_rtu_handle_frame(1, frame, sizeof(frame), &f->snap, &f->st, &f->diag, &f->cfg,
                                resp, sizeof(resp));
    check_int(n, 5, "rtu fc05 length");
    check_mem(resp, (const uint8_t[]){ 0x01, 0x85, 0x01 }, 3, "rtu fc05 exception 0x01");
}

int main(void)
{
    fixture_t f;

    g_failures = 0;
    fixture_fill_valid(&f);

    test_crc_reference();
    test_fc03_co2(&f);
    test_fc03_other_floats(&f);
    test_fc03_diag(&f);
    test_fc04_alias(&f);
    test_fc01_alarms(&f);
    test_write_illegal_function(&f);
    test_undefined_address(&f);
    test_qty_out_of_range(&f);
    test_short_request(&f);
    test_rtu_valid_read(&f);
    test_rtu_canonical(&f);
    test_rtu_bad_crc(&f);
    test_rtu_addressing(&f);
    test_rtu_short(&f);
    test_rtu_write(&f);

    if (g_failures == 0) {
        printf("\nRESULT: PASS\n");
        return 0;
    }
    printf("\nRESULT: FAIL (%d check(s) failed)\n", g_failures);
    return 1;
}
