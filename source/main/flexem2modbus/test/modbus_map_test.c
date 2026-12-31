#include "modbus_map.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

// Host unit test for the modbus_map module. Build and run (from main/flexem2modbus):
//     gcc -std=c11 -Wall -Wextra -Werror -I. modbus_map.c test/modbus_map_test.c -o test/modbus_map_test
//     test/modbus_map_test

static int g_failures;

static void check(bool cond, const char *name)
{
    if (cond) {
        printf("ok:   %s\n", name);
    } else {
        printf("FAIL: %s\n", name);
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

static void check_ret(int actual, int expected, const char *name)
{
    if (actual == expected) {
        printf("ok:   %s\n", name);
    } else {
        printf("FAIL: %s (got %d, want %d)\n", name, actual, expected);
        g_failures++;
    }
}

// Expected float words (big-endian value bits), independent of the module code.
// CO2=2.5 (0x40200000), env=21.2 (0x41A9999A), chamber/setpoint_temp=37.0 (0x42140000),
// setpoint_co2=5.0 (0x40A00000).
typedef struct {
    uint16_t base;
    uint16_t hi;
    uint16_t lo;
    const char *name;
} float_vector_t;

static const float_vector_t k_floats[5] = {
    { 25, 0x4020, 0x0000, "co2" },
    { 35, 0x41A9, 0x999A, "env" },
    { 37, 0x4214, 0x0000, "chamber" },
    { 39, 0x4214, 0x0000, "setpoint_temp" },
    { 41, 0x40A0, 0x0000, "setpoint_co2" },
};

// The 16 alarm coils (flexem2modbus_plan.md §4).
static const uint16_t k_coils[16] = {
    2301, 2305, 2311, 2312, 2321, 2332, 2333, 2334,
    2342, 2343, 2344, 2361, 2363, 2364, 2401, 2403,
};

typedef struct {
    snapshot_t snap;
    flexem_master_status_t st;
    modbus_map_diag_t diag;
    modbus_map_config_t cfg;
} fixture_t;

static void fixture_fill_valid(fixture_t *f)
{
    // Zero-init directly so the test links against modbus_map.c only (the sibling
    // snapshot/flexem_master modules are covered by their own unit tests).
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

    f->diag.uptime_seconds = 0x0001ABCDu; // low 16 = 0xABCD
    f->diag.version_code = 0x0104u;
    f->diag.mio_not_disabled = false;
    f->diag.config_invalid = false;
}

static void test_defaults(void)
{
    modbus_map_config_t cfg;

    memset(&cfg, 0xFF, sizeof(cfg));
    modbus_map_init_defaults(&cfg);
    check(cfg.strict == true, "default strict true");
    check(cfg.word_swap == false, "default word_swap false (ABCD)");
    check(cfg.addr_shift == 0, "default addr_shift 0");

    modbus_map_init_defaults(NULL); // must not crash
    check(true, "defaults NULL ok");
}

static void test_floats_abcd(fixture_t *f)
{
    int i;

    f->cfg.word_swap = false;
    for (i = 0; i < 5; i++) {
        uint16_t out = 0;
        char name[64];

        snprintf(name, sizeof(name), "abcd %s reg %u hi", k_floats[i].name, (unsigned)k_floats[i].base);
        check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, k_floats[i].base, &out),
                  MODBUS_MAP_OK, name);
        check_u16(out, k_floats[i].hi, name);

        snprintf(name, sizeof(name), "abcd %s reg %u lo", k_floats[i].name, (unsigned)(k_floats[i].base + 1));
        check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg,
                                          (uint16_t)(k_floats[i].base + 1), &out),
                  MODBUS_MAP_OK, name);
        check_u16(out, k_floats[i].lo, name);
    }
}

static void test_floats_cdab(fixture_t *f)
{
    int i;

    f->cfg.word_swap = true;
    for (i = 0; i < 5; i++) {
        uint16_t out = 0;
        char name[64];

        snprintf(name, sizeof(name), "cdab %s reg %u lo", k_floats[i].name, (unsigned)k_floats[i].base);
        check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, k_floats[i].base, &out),
                  MODBUS_MAP_OK, name);
        check_u16(out, k_floats[i].lo, name);

        snprintf(name, sizeof(name), "cdab %s reg %u hi", k_floats[i].name, (unsigned)(k_floats[i].base + 1));
        check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg,
                                          (uint16_t)(k_floats[i].base + 1), &out),
                  MODBUS_MAP_OK, name);
        check_u16(out, k_floats[i].hi, name);
    }
}

static void test_diag_valid(fixture_t *f)
{
    uint16_t out = 0;

    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 100, &out), MODBUS_MAP_OK, "diag 100 ok");
    check_u16(out, 0x0001, "status alive-only = 0x0001");

    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 101, &out), MODBUS_MAP_OK, "diag 101 ok");
    check_u16(out, 0, "err 101 = 0");

    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 102, &out), MODBUS_MAP_OK, "diag 102 ok");
    check_u16(out, 0x5678, "poll_fail low16 = 0x5678");

    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 103, &out), MODBUS_MAP_OK, "diag 103 ok");
    check_u16(out, 0, "sec_since = 0");

    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 104, &out), MODBUS_MAP_OK, "diag 104 ok");
    check_u16(out, 0xABCD, "uptime low16 = 0xABCD");

    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 105, &out), MODBUS_MAP_OK, "diag 105 ok");
    check_u16(out, 0x0104, "version = 0x0104");

    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 106, &out), MODBUS_MAP_OK, "diag 106 ok");
    check_u16(out, 0, "data_invalid 106 = 0");

    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 107, &out), MODBUS_MAP_OK, "diag 107 ok");
    check_u16(out, 1, "door 107 = 1");
}

static void test_diag_stale(fixture_t *f)
{
    uint16_t out = 0;

    f->cfg.word_swap = false;
    f->snap.stale = true;
    f->snap.plc_alive = false;
    f->st.last_error = FLEXEM_MASTER_ERR_NO_RESPONSE;

    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 100, &out), MODBUS_MAP_OK, "stale 100 ok");
    check_u16(out, 0x0086, "status stale+timeout+invalid = 0x0086");

    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 101, &out), MODBUS_MAP_OK, "stale 101 ok");
    check_u16(out, FLEXEM_MASTER_ERR_NO_RESPONSE, "err 101 = no response (1)");

    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 106, &out), MODBUS_MAP_OK, "stale 106 ok");
    check_u16(out, 1, "data_invalid 106 = 1");

    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 107, &out), MODBUS_MAP_OK, "stale 107 ok");
    check_u16(out, 0, "door 107 = 0 when stale");

    // Floats and coils must read zero when stale.
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 25, &out), MODBUS_MAP_OK, "stale co2 25 ok");
    check_u16(out, 0, "stale co2 hi = 0");
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 26, &out), MODBUS_MAP_OK, "stale co2 26 ok");
    check_u16(out, 0, "stale co2 lo = 0");
}

static void test_status_checksum_bits(fixture_t *f)
{
    uint16_t out = 0;

    f->snap.stale = false;
    f->snap.plc_alive = true;
    f->diag.mio_not_disabled = false;
    f->diag.config_invalid = false;
    f->st.last_error = FLEXEM_MASTER_ERR_BAD_CHECKSUM;
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 100, &out), MODBUS_MAP_OK, "chk 100 ok");
    check_u16(out, 0x0009, "status alive+checksum = 0x0009");

    f->st.last_error = FLEXEM_MASTER_ERR_BAD_FRAME;
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 100, &out), MODBUS_MAP_OK, "frame 100 ok");
    check_u16(out, 0x0009, "status alive+bad_frame = 0x0009");

    f->st.last_error = FLEXEM_MASTER_ERR_OVERFLOW;
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 100, &out), MODBUS_MAP_OK, "overflow 100 ok");
    check_u16(out, 0x0009, "status alive+overflow = 0x0009");
}

static void test_status_mio_config(fixture_t *f)
{
    uint16_t out = 0;

    f->snap.stale = false;
    f->snap.plc_alive = true;
    f->st.last_error = FLEXEM_MASTER_ERR_NONE;
    f->diag.config_invalid = false;

    f->diag.mio_not_disabled = true;
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 100, &out), MODBUS_MAP_OK, "mio 100 ok");
    check_u16(out, 0x0011, "status alive+mio = 0x0011");

    f->diag.mio_not_disabled = false;
    f->diag.config_invalid = true;
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 100, &out), MODBUS_MAP_OK, "config 100 ok");
    check_u16(out, 0x00A1, "status alive+config+invalid = 0x00A1");
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 106, &out), MODBUS_MAP_OK, "config 106 ok");
    check_u16(out, 1, "data_invalid 106 = 1 (config)");
}

static void test_config_invalid_keeps_data(fixture_t *f)
{
    uint16_t out = 0;

    f->snap.stale = false;
    f->snap.plc_alive = true;
    f->snap.door_open = true;
    f->st.last_error = FLEXEM_MASTER_ERR_NONE;
    f->diag.mio_not_disabled = false;
    f->diag.config_invalid = true;
    f->cfg.word_swap = false;

    // config_invalid raises bit7 / register 106 but does NOT zero the fresh data.
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 25, &out), MODBUS_MAP_OK, "config co2 25 ok");
    check_u16(out, 0x4020, "config keeps co2 hi = 0x4020");
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 107, &out), MODBUS_MAP_OK, "config 107 ok");
    check_u16(out, 1, "config keeps door 107 = 1");
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 106, &out), MODBUS_MAP_OK, "config 106 ok");
    check_u16(out, 1, "config data_invalid 106 = 1");
}

static void test_sec_since(fixture_t *f)
{
    uint16_t out = 0;

    f->st.sec_since_last_ok = 0;
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 103, &out), MODBUS_MAP_OK, "sec 103 zero ok");
    check_u16(out, 0, "sec_since 0");

    f->st.sec_since_last_ok = 1234u;
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 103, &out), MODBUS_MAP_OK, "sec 103 grow ok");
    check_u16(out, 1234u, "sec_since 1234");

    f->st.sec_since_last_ok = FLEXEM_MASTER_NEVER_OK_SEC;
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 103, &out), MODBUS_MAP_OK, "sec 103 never ok");
    check_u16(out, 0xFFFFu, "sec_since never = 0xFFFF");
}

static void test_coils(fixture_t *f)
{
    int i;

    f->snap.stale = false;
    f->snap.alarms = 0xFFFFu;

    for (i = 0; i < 16; i++) {
        bool out = false;
        char name[64];

        snprintf(name, sizeof(name), "coil %u true", (unsigned)k_coils[i]);
        check_ret(modbus_map_read_coil(&f->snap, &f->cfg, k_coils[i], &out), MODBUS_MAP_OK, name);
        check(out == true, name);
    }
}

static void test_coil_bits(fixture_t *f)
{
    bool out = true;

    f->snap.stale = false;
    f->snap.alarms = 0x0001u; // only coil 2301 (door alarm) active

    check_ret(modbus_map_read_coil(&f->snap, &f->cfg, 2301, &out), MODBUS_MAP_OK, "coil 2301 ok");
    check(out == true, "coil 2301 = 1");
    check_ret(modbus_map_read_coil(&f->snap, &f->cfg, 2305, &out), MODBUS_MAP_OK, "coil 2305 ok");
    check(out == false, "coil 2305 = 0");

    // The door-open flag (register 107) is independent of the door-alarm coil 2301.
    f->snap.alarms = 0x0000u;
    f->snap.door_open = true;
    check_ret(modbus_map_read_coil(&f->snap, &f->cfg, 2301, &out), MODBUS_MAP_OK, "coil 2301 no-alarm ok");
    check(out == false, "coil 2301 = 0 when no alarm");
}

static void test_undefined(fixture_t *f)
{
    uint16_t out = 0xFFFFu;
    bool b = true;

    f->cfg.strict = true;
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 27, &out), MODBUS_MAP_ERR_ILLEGAL_DATA_ADDRESS,
              "strict reg 27 -> 0x02");
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 43, &out), MODBUS_MAP_ERR_ILLEGAL_DATA_ADDRESS,
              "strict reg 43 -> 0x02");
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 0, &out), MODBUS_MAP_ERR_ILLEGAL_DATA_ADDRESS,
              "strict reg 0 -> 0x02");
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 108, &out), MODBUS_MAP_ERR_ILLEGAL_DATA_ADDRESS,
              "strict reg 108 -> 0x02");
    check_ret(modbus_map_read_coil(&f->snap, &f->cfg, 2302, &b), MODBUS_MAP_ERR_ILLEGAL_DATA_ADDRESS,
              "strict coil 2302 -> 0x02");

    f->cfg.strict = false;
    out = 0xFFFFu;
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 27, &out), MODBUS_MAP_OK, "zeros reg 27 ok");
    check_u16(out, 0, "zeros reg 27 = 0");
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 108, &out), MODBUS_MAP_OK, "zeros reg 108 ok");
    check_u16(out, 0, "zeros reg 108 = 0");
    b = true;
    check_ret(modbus_map_read_coil(&f->snap, &f->cfg, 2302, &b), MODBUS_MAP_OK, "zeros coil 2302 ok");
    check(b == false, "zeros coil 2302 = 0");
}

static void test_addr_shift(fixture_t *f)
{
    uint16_t out = 0;
    bool b = false;

    f->snap.stale = false;
    f->snap.alarms = 0xFFFFu;
    f->cfg.strict = true;
    f->cfg.word_swap = false;
    f->cfg.addr_shift = 1;

    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 26, &out), MODBUS_MAP_OK, "shift 26 -> 25 ok");
    check_u16(out, 0x4020, "shift 26 = co2 hi");
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 27, &out), MODBUS_MAP_OK, "shift 27 -> 26 ok");
    check_u16(out, 0x0000, "shift 27 = co2 lo");
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 25, &out), MODBUS_MAP_ERR_ILLEGAL_DATA_ADDRESS,
              "shift 25 -> 24 undefined");
    check_ret(modbus_map_read_coil(&f->snap, &f->cfg, 2302, &b), MODBUS_MAP_OK, "shift coil 2302 -> 2301 ok");
    check(b == true, "shift coil 2302 = alarm 2301");

    f->cfg.addr_shift = 0;
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 25, &out), MODBUS_MAP_OK, "no shift 25 ok");
    check_u16(out, 0x4020, "no shift 25 = co2 hi");
}

static void test_is_writable(void)
{
    check(modbus_map_is_writable_function(0x05) == 1, "FC05 writable");
    check(modbus_map_is_writable_function(0x06) == 1, "FC06 writable");
    check(modbus_map_is_writable_function(0x0F) == 1, "FC15 writable");
    check(modbus_map_is_writable_function(0x10) == 1, "FC16 writable");
    check(modbus_map_is_writable_function(0x01) == 0, "FC01 read-only");
    check(modbus_map_is_writable_function(0x02) == 0, "FC02 read-only");
    check(modbus_map_is_writable_function(0x03) == 0, "FC03 read-only");
    check(modbus_map_is_writable_function(0x04) == 0, "FC04 read-only");
}

static void test_args(fixture_t *f)
{
    uint16_t out = 0;
    bool b = false;

    check_ret(modbus_map_read_holding(NULL, &f->st, &f->diag, &f->cfg, 25, &out), MODBUS_MAP_ERR_ARG, "holding NULL snap");
    check_ret(modbus_map_read_holding(&f->snap, NULL, &f->diag, &f->cfg, 25, &out), MODBUS_MAP_ERR_ARG, "holding NULL st");
    check_ret(modbus_map_read_holding(&f->snap, &f->st, NULL, &f->cfg, 25, &out), MODBUS_MAP_ERR_ARG, "holding NULL diag");
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, NULL, 25, &out), MODBUS_MAP_ERR_ARG, "holding NULL cfg");
    check_ret(modbus_map_read_holding(&f->snap, &f->st, &f->diag, &f->cfg, 25, NULL), MODBUS_MAP_ERR_ARG, "holding NULL out");
    check_ret(modbus_map_read_coil(NULL, &f->cfg, 2301, &b), MODBUS_MAP_ERR_ARG, "coil NULL snap");
    check_ret(modbus_map_read_coil(&f->snap, NULL, 2301, &b), MODBUS_MAP_ERR_ARG, "coil NULL cfg");
    check_ret(modbus_map_read_coil(&f->snap, &f->cfg, 2301, NULL), MODBUS_MAP_ERR_ARG, "coil NULL out");
}

int main(void)
{
    fixture_t f;

    g_failures = 0;
    fixture_fill_valid(&f);

    test_defaults();
    test_floats_abcd(&f);
    test_floats_cdab(&f);
    test_diag_valid(&f);
    test_diag_stale(&f);
    test_status_checksum_bits(&f);
    test_status_mio_config(&f);
    test_config_invalid_keeps_data(&f);
    test_sec_since(&f);
    test_coils(&f);
    test_coil_bits(&f);
    test_undefined(&f);
    test_addr_shift(&f);
    test_is_writable();
    test_args(&f);

    if (g_failures == 0) {
        printf("\nRESULT: PASS\n");
        return 0;
    }
    printf("\nRESULT: FAIL (%d check(s) failed)\n", g_failures);
    return 1;
}
