#include "snapshot.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

// Host unit test for the snapshot module. Build and run (from main/flexem2modbus):
//     gcc -std=c11 -Wall -Wextra -I. snapshot.c test/snapshot_test.c -o test/snapshot_test
//     test/snapshot_test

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

static void check_float(float actual, float expected, float eps, const char *name)
{
    float d = actual - expected;

    if (d < 0.0f) {
        d = -d;
    }
    if (d <= eps) {
        printf("ok:   %s\n", name);
    } else {
        printf("FAIL: %s (got %.6f, want %.6f)\n", name, (double)actual, (double)expected);
        g_failures++;
    }
}

// Pack a float32 little-endian into four bytes.
static void pack_float_le(uint8_t *p, float v)
{
    uint32_t raw;

    memcpy(&raw, &v, sizeof(raw));
    p[0] = (uint8_t)(raw & 0xFFu);
    p[1] = (uint8_t)((raw >> 8) & 0xFFu);
    p[2] = (uint8_t)((raw >> 16) & 0xFFu);
    p[3] = (uint8_t)((raw >> 24) & 0xFFu);
}

// Expected alarm mapping (MCO-170I coil -> byte index within the 0x0019 block, bit),
// taken from flexem2modbus_plan.md §4 independently of the module's own table.
struct alarm_map_entry {
    uint16_t coil;
    size_t byte_idx;
    uint8_t bit;
};

static const struct alarm_map_entry k_alarm_map[SNAPSHOT_ALARM_COUNT] = {
    { 2301, 12, 4 },
    { 2305, 13, 0 },
    { 2311, 13, 6 },
    { 2312, 13, 7 },
    { 2321, 15, 0 },
    { 2332, 16, 3 },
    { 2333, 16, 4 },
    { 2334, 16, 5 },
    { 2342, 17, 5 },
    { 2343, 17, 6 },
    { 2344, 17, 7 },
    { 2361, 20, 0 },
    { 2363, 20, 2 },
    { 2364, 20, 3 },
    { 2401, 25, 0 },
    { 2403, 25, 2 },
};

static void test_decode_float_le(void)
{
    uint8_t buf[4];
    float out = 0.0f;

    pack_float_le(buf, 21.2f);
    check(snapshot_decode_float_le(buf, &out) == 0, "decode_float_le returns 0");
    check_float(out, 21.2f, 1e-4f, "decode_float_le 21.2");
    check(snapshot_decode_float_le(NULL, &out) == -1, "decode_float_le NULL p");
    check(snapshot_decode_float_le(buf, NULL) == -1, "decode_float_le NULL out");
}

static void test_init(void)
{
    snapshot_t s;

    memset(&s, 0xFF, sizeof(s));
    snapshot_init(&s);
    check(s.co2_pct == 0.0f, "init co2 zero");
    check(s.env_temp == 0.0f, "init env zero");
    check(s.chamber_temp == 0.0f, "init chamber zero");
    check(s.setpoint_temp == 0.0f, "init setpoint temp zero");
    check(s.setpoint_co2 == 0.0f, "init setpoint co2 zero");
    check(s.alarms == 0, "init alarms zero");
    check(s.door_open == false, "init door closed");
    check(s.plc_alive == false, "init plc_alive false");
    check(s.stale == true, "init stale true");
}

static void test_apply_measure_block(void)
{
    uint8_t buf[SNAPSHOT_BLOCK_MEASURE_LEN];
    snapshot_t s;

    memset(buf, 0, sizeof(buf));
    pack_float_le(&buf[SNAPSHOT_OFF_CO2], 0.08f);
    pack_float_le(&buf[SNAPSHOT_OFF_ENV_TEMP], 21.2f);
    pack_float_le(&buf[SNAPSHOT_OFF_CHAMBER_TEMP], 37.0f);

    snapshot_init(&s);
    check(snapshot_apply_block(&s, SNAPSHOT_BLOCK_MEASURE_ADDR, buf, sizeof(buf)) == 0, "measure apply ok");
    check_float(s.co2_pct, 0.08f, 1e-4f, "measure co2");
    check_float(s.env_temp, 21.2f, 1e-4f, "measure env");
    check_float(s.chamber_temp, 37.0f, 1e-4f, "measure chamber");
    check(s.setpoint_temp == 0.0f, "measure leaves setpoint untouched");
}

static void test_apply_setpoint_block(void)
{
    uint8_t buf[SNAPSHOT_BLOCK_SETPOINT_LEN];
    snapshot_t s;

    memset(buf, 0, sizeof(buf));
    pack_float_le(&buf[SNAPSHOT_OFF_SETPOINT_TEMP], 37.0f);
    pack_float_le(&buf[SNAPSHOT_OFF_SETPOINT_CO2], 5.0f);

    snapshot_init(&s);
    check(snapshot_apply_block(&s, SNAPSHOT_BLOCK_SETPOINT_ADDR, buf, sizeof(buf)) == 0, "setpoint apply ok");
    check_float(s.setpoint_temp, 37.0f, 1e-4f, "setpoint temp");
    check_float(s.setpoint_co2, 5.0f, 1e-4f, "setpoint co2");
}

static void test_door_bit(void)
{
    uint8_t buf[SNAPSHOT_BLOCK_ALARM_LEN];
    snapshot_t s;

    memset(buf, 0, sizeof(buf));
    buf[0] |= (uint8_t)(1u << 0); // M200

    snapshot_init(&s);
    check(snapshot_apply_block(&s, SNAPSHOT_BLOCK_ALARM_ADDR, buf, sizeof(buf)) == 0, "alarm apply ok");
    check(s.door_open == true, "door open");
    check(s.alarms == 0, "door only, no alarms");
}

static void test_each_alarm_bit(void)
{
    int i;

    for (i = 0; i < SNAPSHOT_ALARM_COUNT; i++) {
        uint8_t buf[SNAPSHOT_BLOCK_ALARM_LEN];
        snapshot_t s;
        char name[64];
        uint16_t expected = (uint16_t)((uint16_t)1u << i);

        memset(buf, 0, sizeof(buf));
        buf[k_alarm_map[i].byte_idx] |= (uint8_t)(1u << k_alarm_map[i].bit);

        snapshot_init(&s);
        snapshot_apply_block(&s, SNAPSHOT_BLOCK_ALARM_ADDR, buf, sizeof(buf));
        snprintf(name, sizeof(name), "alarm coil %u", (unsigned)k_alarm_map[i].coil);
        check(s.alarms == expected, name);
    }
}

static void test_all_alarms_and_door(void)
{
    uint8_t buf[SNAPSHOT_BLOCK_ALARM_LEN];
    snapshot_t s;
    int i;

    memset(buf, 0, sizeof(buf));
    buf[0] |= (uint8_t)(1u << 0); // M200 door
    for (i = 0; i < SNAPSHOT_ALARM_COUNT; i++) {
        buf[k_alarm_map[i].byte_idx] |= (uint8_t)(1u << k_alarm_map[i].bit);
    }

    snapshot_init(&s);
    snapshot_apply_block(&s, SNAPSHOT_BLOCK_ALARM_ADDR, buf, sizeof(buf));
    check(s.door_open == true, "all: door open");
    check(s.alarms == 0xFFFFu, "all: 16 alarms set");
}

static void test_flags(void)
{
    snapshot_t s;

    snapshot_init(&s);
    snapshot_set_alive(&s, true);
    check(s.plc_alive == true, "set_alive true");
    snapshot_set_alive(&s, false);
    check(s.plc_alive == false, "set_alive false");
    snapshot_set_stale(&s, true);
    check(s.stale == true, "set_stale true");
    snapshot_set_stale(&s, false);
    check(s.stale == false, "set_stale false");
}

static void test_error_returns(void)
{
    uint8_t buf[SNAPSHOT_BLOCK_MEASURE_LEN];
    snapshot_t s;

    memset(buf, 0, sizeof(buf));
    snapshot_init(&s);
    check(snapshot_apply_block(NULL, SNAPSHOT_BLOCK_MEASURE_ADDR, buf, sizeof(buf)) == -1, "apply NULL s");
    check(snapshot_apply_block(&s, SNAPSHOT_BLOCK_MEASURE_ADDR, NULL, sizeof(buf)) == -1, "apply NULL data");
    check(snapshot_apply_block(&s, 0x7777, buf, sizeof(buf)) == -1, "apply unknown addr");
    check(snapshot_apply_block(&s, SNAPSHOT_BLOCK_MEASURE_ADDR, buf, 10) == -1, "apply short block");
}

int main(void)
{
    g_failures = 0;

    test_decode_float_le();
    test_init();
    test_apply_measure_block();
    test_apply_setpoint_block();
    test_door_bit();
    test_each_alarm_bit();
    test_all_alarms_and_door();
    test_flags();
    test_error_returns();

    if (g_failures == 0) {
        printf("\nRESULT: PASS\n");
        return 0;
    }
    printf("\nRESULT: FAIL (%d check(s) failed)\n", g_failures);
    return 1;
}
