import { describe, expect, it } from 'vitest';
import {
  ALARMS,
  ALARM_COUNT,
  CONFIG_FIELDS,
  CONFIG_KEYS,
  CONFIG_GROUPS,
  SERIAL_LINE_FIELDS,
  SERIAL_LINE_KEYS,
  STATUS_BITS,
  activeAlarmCount,
  activeStatusBits,
  formatConverterVersion,
  formatHexWord,
  formatReading,
  formatUptime,
  isDataValid,
  normalizeAlarms,
  unknownStatusBits,
  validSecSince,
} from '@/common/converter';

describe('converter alarm map', () => {
  it('keeps the 16 alarms of plc_monitor_v2.py in order with their coils', () => {
    expect(ALARM_COUNT).toBe(16);
    expect(ALARMS.map((alarm) => alarm.coil)).toEqual([
      2301, 2305, 2311, 2312, 2321, 2332, 2333, 2334,
      2342, 2343, 2344, 2361, 2363, 2364, 2401, 2403,
    ]);
    expect(ALARMS[0].key).toBe('alarm_door');
    expect(ALARMS[15].key).toBe('alarm_co2_high');
  });

  it('pads a short or broken alarms array to 16 booleans', () => {
    expect(normalizeAlarms([true, false, true])).toEqual([
      true, false, true, false, false, false, false, false,
      false, false, false, false, false, false, false, false,
    ]);
    expect(normalizeAlarms(undefined)).toEqual(new Array(16).fill(false));
    expect(normalizeAlarms('nope')).toHaveLength(16);
  });

  it('counts only active alarms', () => {
    const alarms = new Array(16).fill(false);
    alarms[0] = true;
    alarms[10] = true;
    alarms[15] = true;
    expect(activeAlarmCount(alarms)).toBe(3);
    expect(activeAlarmCount([])).toBe(0);
  });
});

describe('converter data validity', () => {
  const healthy = { plc_alive: true, stale: false, status_word: 0x0001 };

  it('is valid only with a live PLC, fresh data and bit 7 clear', () => {
    expect(isDataValid(healthy)).toBe(true);
    expect(isDataValid({ ...healthy, plc_alive: false })).toBe(false);
    expect(isDataValid({ ...healthy, stale: true })).toBe(false);
    expect(isDataValid({ ...healthy, status_word: 0x0081 })).toBe(false);
  });

  it('decodes the status word bits', () => {
    expect(STATUS_BITS.map((item) => item.bit)).toEqual([0, 1, 2, 3, 4, 5, 7]);
    // bit 0 (PLC), bit 2 (timeout), bit 5 (config) and bit 7 (data invalid)
    expect(activeStatusBits(0x00a5).map((item) => item.key)).toEqual([
      'bit_plc_connected', 'bit_timeout', 'bit_config_invalid', 'bit_data_invalid',
    ]);
    expect(activeStatusBits(0)).toEqual([]);
  });

  it('reports bits that are set but not documented', () => {
    expect(unknownStatusBits(0x0001)).toEqual([]);
    expect(unknownStatusBits(0x0041)).toEqual([6]);
    expect(unknownStatusBits(0xffff)).toEqual([6, 8, 9, 10, 11, 12, 13, 14, 15]);
  });

  it('formats the version from its BCD-like pair of bytes', () => {
    expect(formatConverterVersion(0x0104)).toBe('1.4');
    expect(formatConverterVersion(0x010a)).toBe('1.10');
    expect(formatConverterVersion(0x0200)).toBe('2.0');
    expect(formatConverterVersion(0)).toBe('—');
    expect(formatConverterVersion(0xffff)).toBe('—');
    expect(formatConverterVersion(Number.NaN)).toBe('—');
  });

  it('formats uptime compactly', () => {
    expect(formatUptime(0)).toBe('00:00:00');
    expect(formatUptime(3661)).toBe('01:01:01');
    expect(formatUptime(90061)).toBe('1d 01:01:01');
    expect(formatUptime(-1)).toBe('—');
    expect(formatUptime(Number.NaN)).toBe('—');
  });

  it('treats the sec_since sentinels as unknown', () => {
    expect(validSecSince(0)).toBe(0);
    expect(validSecSince(7)).toBe(7);
    expect(validSecSince(0xffff)).toBeNull();
    expect(validSecSince(0xffffffff)).toBeNull();
    expect(validSecSince(Number.NaN)).toBeNull();
  });

  it('formats readings and hex words', () => {
    expect(formatReading(5, 2)).toBe('5.00');
    expect(formatReading(36.25, 1)).toBe('36.3');
    expect(formatReading(Number.NaN, 1)).toBe('—');
    expect(formatHexWord(0x00a5)).toBe('0x00A5');
    expect(formatHexWord(0)).toBe('0x0000');
  });
});

describe('converter config metadata', () => {
  it('lists all 18 form keys exactly once', () => {
    expect(CONFIG_FIELDS).toHaveLength(18);
    expect(new Set(CONFIG_KEYS).size).toBe(18);
    expect(CONFIG_GROUPS.flatMap((group) => group.fields)).toHaveLength(18);
    expect(CONFIG_KEYS).toContain('flexem_grace_ms');
    expect(CONFIG_KEYS).toContain('alarm_polarity');
    for (const key of SERIAL_LINE_KEYS) {
      expect(CONFIG_KEYS, key).not.toContain(key);
    }
  });

  it('maps both serial ports to their converter line fields', () => {
    expect(SERIAL_LINE_FIELDS.rs485_1).toEqual({
      baud: 'flexem_baud', parity: 'flexem_parity', stop: 'flexem_stop',
    });
    expect(SERIAL_LINE_FIELDS.rs485_2).toEqual({
      baud: 'rtu_baud', parity: 'rtu_parity', stop: 'rtu_stop',
    });
    expect(SERIAL_LINE_KEYS).toEqual([
      'flexem_baud', 'flexem_parity', 'flexem_stop', 'rtu_baud', 'rtu_parity', 'rtu_stop',
    ]);
  });

  it('carries the ranges of config.h / web_api.c', () => {
    const field = (key: string) => CONFIG_FIELDS.find((item) => item.key === key)!;
    expect(field('flexem_poll_ms')).toMatchObject({ min: 200, max: 60000 });
    expect(field('flexem_timeout_ms')).toMatchObject({ min: 50, max: 5000 });
    expect(field('flexem_retries')).toMatchObject({ min: 0, max: 5 });
    expect(field('flexem_grace_ms')).toMatchObject({ min: 1000, max: 60000 });
    expect(field('modbus_slave_id')).toMatchObject({ min: 1, max: 247 });
    expect(field('modbus_tcp_port')).toMatchObject({ min: 1, max: 65535 });
    expect(field('modbus_tcp_clients')).toMatchObject({ min: 1, max: 8 });
    expect(field('modbus_addr_shift')).toMatchObject({ min: -1, max: 0 });
    expect(field('modbus_reg_co2')).toMatchObject({ min: 1, max: 65535 });
    expect(field('modbus_coil_base')).toMatchObject({ min: 1, max: 65535 });
    expect(field('modbus_diag_base')).toMatchObject({ min: 1, max: 65535 });
  });

  it('offers a dropdown for every enum parameter', () => {
    const enumKeys = ['modbus_addr_shift', 'modbus_undefined_policy', 'modbus_word_order', 'alarm_polarity'];
    for (const key of enumKeys) {
      const field = CONFIG_FIELDS.find((item) => item.key === key)!;
      expect(field.options?.length, key).toBeGreaterThan(1);
      expect(field.options!.map((option) => option.value), key).toContain(field.min);
      expect(field.options!.map((option) => option.value), key).toContain(field.max);
    }
    const numericKeys = CONFIG_KEYS.filter((key) => !enumKeys.includes(key));
    for (const key of numericKeys) {
      expect(CONFIG_FIELDS.find((item) => item.key === key)!.options, key).toBeUndefined();
    }
  });
});
