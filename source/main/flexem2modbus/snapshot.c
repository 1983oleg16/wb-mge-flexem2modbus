#include "snapshot.h"

#include <string.h>

// 16 alarms mapped from MCO-170I coil to PLC M-bit, in bit order of snapshot_t.alarms.
// coil -> M-bit -> PLC byte.bit (flexem2modbus_plan.md §4):
//   2301 -> M300 (0x25.4), 2305 -> M304 (0x26.0), 2311 -> M310 (0x26.6), 2312 -> M311 (0x26.7),
//   2321 -> M320 (0x28.0), 2332 -> M331 (0x29.3), 2333 -> M332 (0x29.4), 2334 -> M333 (0x29.5),
//   2342 -> M341 (0x2A.5), 2343 -> M342 (0x2A.6), 2344 -> M343 (0x2A.7), 2361 -> M360 (0x2D.0),
//   2363 -> M362 (0x2D.2), 2364 -> M363 (0x2D.3), 2401 -> M400 (0x32.0), 2403 -> M402 (0x32.2).
static const uint16_t snapshot_alarm_m_bits[SNAPSHOT_ALARM_COUNT] = {
    300, 304, 310, 311, 320, 331, 332, 333,
    341, 342, 343, 360, 362, 363, 400, 402,
};

// Door-open flag lives on PLC M200: byte 0x19, bit 0 of the alarm block.
#define SNAPSHOT_DOOR_M_BIT 200

// Read one PLC M-bit from the alarm block. The block data starts at SNAPSHOT_BLOCK_ALARM_ADDR.
static bool snapshot_read_m_bit(const uint8_t *data, size_t len, uint16_t m_bit)
{
    size_t byte_off = (size_t)(m_bit / 8u) - (size_t)SNAPSHOT_BLOCK_ALARM_ADDR;
    uint8_t bit = (uint8_t)(m_bit % 8u);

    if (byte_off >= len) {
        return false;
    }
    return ((data[byte_off] >> bit) & 0x01u) != 0;
}

static void snapshot_apply_alarm_block(snapshot_t *s, const uint8_t *data, size_t len)
{
    int i;

    s->alarms = 0;
    s->door_open = snapshot_read_m_bit(data, len, SNAPSHOT_DOOR_M_BIT);
    for (i = 0; i < SNAPSHOT_ALARM_COUNT; i++) {
        if (snapshot_read_m_bit(data, len, snapshot_alarm_m_bits[i])) {
            s->alarms |= (uint16_t)((uint16_t)1u << i);
        }
    }
}

void snapshot_init(snapshot_t *s)
{
    if (s == NULL) {
        return;
    }
    memset(s, 0, sizeof(*s));
    s->plc_alive = false;
    s->stale = true;
}

int snapshot_decode_float_le(const uint8_t *p, float *out)
{
    uint32_t raw;

    if ((p == NULL) || (out == NULL)) {
        return -1;
    }
    raw = ((uint32_t)p[0]) | (((uint32_t)p[1]) << 8) | (((uint32_t)p[2]) << 16) | (((uint32_t)p[3]) << 24);
    memcpy(out, &raw, sizeof(*out));
    return 0;
}

int snapshot_apply_block(snapshot_t *s, uint16_t start_addr, const uint8_t *data, size_t len)
{
    if ((s == NULL) || (data == NULL)) {
        return -1;
    }

    switch (start_addr) {
    case SNAPSHOT_BLOCK_MEASURE_ADDR:
        if (len < SNAPSHOT_BLOCK_MEASURE_LEN) {
            return -1;
        }
        snapshot_decode_float_le(&data[SNAPSHOT_OFF_CO2], &s->co2_pct);
        snapshot_decode_float_le(&data[SNAPSHOT_OFF_ENV_TEMP], &s->env_temp);
        snapshot_decode_float_le(&data[SNAPSHOT_OFF_CHAMBER_TEMP], &s->chamber_temp);
        return 0;

    case SNAPSHOT_BLOCK_SETPOINT_ADDR:
        if (len < SNAPSHOT_BLOCK_SETPOINT_LEN) {
            return -1;
        }
        snapshot_decode_float_le(&data[SNAPSHOT_OFF_SETPOINT_TEMP], &s->setpoint_temp);
        snapshot_decode_float_le(&data[SNAPSHOT_OFF_SETPOINT_CO2], &s->setpoint_co2);
        return 0;

    case SNAPSHOT_BLOCK_ALARM_ADDR:
        if (len < SNAPSHOT_BLOCK_ALARM_LEN) {
            return -1;
        }
        snapshot_apply_alarm_block(s, data, len);
        return 0;

    default:
        return -1;
    }
}

void snapshot_set_alive(snapshot_t *s, bool alive)
{
    if (s == NULL) {
        return;
    }
    s->plc_alive = alive;
}

void snapshot_set_stale(snapshot_t *s, bool stale)
{
    if (s == NULL) {
        return;
    }
    s->stale = stale;
}
