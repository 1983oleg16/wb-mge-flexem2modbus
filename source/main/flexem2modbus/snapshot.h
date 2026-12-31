#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Snapshot of incubator values decoded from the Flexem PLC.
// Producer: flexem_master. Consumers: modbus map and web UI.

// Flexem byte address and length of each polled block (flexem2modbus_plan.md §4).
#define SNAPSHOT_BLOCK_MEASURE_ADDR    0x4030
#define SNAPSHOT_BLOCK_MEASURE_LEN     28
#define SNAPSHOT_BLOCK_SETPOINT_ADDR   0x41A4
#define SNAPSHOT_BLOCK_SETPOINT_LEN    20
#define SNAPSHOT_BLOCK_ALARM_ADDR      0x0019
#define SNAPSHOT_BLOCK_ALARM_LEN       26

// Field offsets inside the decoded block data (bytes from the block start).
#define SNAPSHOT_OFF_CO2               0x00
#define SNAPSHOT_OFF_ENV_TEMP          0x14
#define SNAPSHOT_OFF_CHAMBER_TEMP      0x18
#define SNAPSHOT_OFF_SETPOINT_TEMP     0x00
#define SNAPSHOT_OFF_SETPOINT_CO2      0x10

// Number of alarms packed into snapshot_t.alarms.
#define SNAPSHOT_ALARM_COUNT           16

// Decoded incubator snapshot.
//   co2_pct       - CO2 concentration, percent (PLC D24)
//   env_temp      - environment temperature, Celsius (PLC D34)
//   chamber_temp  - chamber temperature, Celsius (PLC D36)
//   setpoint_temp - temperature setpoint, Celsius (PLC D210)
//   setpoint_co2  - CO2 setpoint, percent (PLC D218)
//   alarms        - bit i is alarm i (coil order, see snapshot.c)
//   door_open     - door is open (PLC M200)
//   plc_alive     - last poll cycle got a valid PLC response
//   stale         - data is older than the grace period
typedef struct {
    float co2_pct;
    float env_temp;
    float chamber_temp;
    float setpoint_temp;
    float setpoint_co2;
    uint16_t alarms;
    bool door_open;
    bool plc_alive;
    bool stale;
} snapshot_t;

// Reset the snapshot: all values zero, plc_alive false and stale true
// (data is not trustworthy until the first successful poll clears stale).
void snapshot_init(snapshot_t *s);

// Decode a little-endian float32 from four bytes. Returns 0 on success, -1 on NULL argument.
int snapshot_decode_float_le(const uint8_t *p, float *out);

// Apply one decoded Flexem block to the snapshot by its start address.
// Returns 0 on success, -1 on NULL argument, unknown address or short block.
int snapshot_apply_block(snapshot_t *s, uint16_t start_addr, const uint8_t *data, size_t len);

// Set the "PLC answered in the last cycle" flag.
void snapshot_set_alive(snapshot_t *s, bool alive);

// Set the "data is older than the grace period" flag.
void snapshot_set_stale(snapshot_t *s, bool stale);
