// Types, field metadata and pure decoders for the flexem2modbus converter web API
// (GET /api/status, GET/POST /api/config, POST /api/reset). The shapes and value ranges mirror
// main/flexem2modbus/web_api.c and config.h.

export interface ConverterStatus {
  alarms: boolean[];
  co2_pct: number;
  env_temp: number;
  chamber_temp: number;
  setpoint_temp: number;
  setpoint_co2: number;
  status_word: number;
  last_error: number;
  poll_fail: number;
  sec_since: number;
  uptime: number;
  version: number;
  door_open: boolean;
  stale: boolean;
  plc_alive: boolean;
}

export interface ConverterConfig {
  flexem_baud: number;
  flexem_parity: number;
  flexem_stop: number;
  flexem_poll_ms: number;
  flexem_timeout_ms: number;
  flexem_retries: number;
  flexem_grace_ms: number;
  modbus_slave_id: number;
  modbus_tcp_port: number;
  modbus_tcp_clients: number;
  modbus_addr_shift: number;
  modbus_undefined_policy: number;
  modbus_word_order: number;
  modbus_reg_co2: number;
  modbus_reg_temp_env: number;
  modbus_reg_temp_chamber: number;
  modbus_reg_setpoint_temp: number;
  modbus_reg_setpoint_co2: number;
  modbus_coil_base: number;
  modbus_diag_base: number;
  alarm_polarity: number;
  rtu_baud: number;
  rtu_parity: number;
  rtu_stop: number;
}

export interface ConverterField {
  key: keyof ConverterConfig;
  min: number;
  max: number;
  options?: ReadonlyArray<{ value: number; labelKey: string }>;
}

export interface ConverterGroup {
  titleKey: string;
  fields: readonly ConverterField[];
}

// Same order and coils as plc_monitor_v2.py (BIT_PARAMS, coils 2301..2403). The name is looked up
// in i18n by `key`.
export const ALARMS: ReadonlyArray<{ key: string; coil: number }> = [
  { key: 'alarm_door', coil: 2301 },
  { key: 'alarm_door_heater_overheat', coil: 2305 },
  { key: 'alarm_co2_empty', coil: 2311 },
  { key: 'alarm_uv_lamp', coil: 2312 },
  { key: 'alarm_co2_sensor', coil: 2321 },
  { key: 'alarm_chamber_temp_sensor', coil: 2332 },
  { key: 'alarm_overheat_sensor', coil: 2333 },
  { key: 'alarm_env_temp_sensor', coil: 2334 },
  { key: 'alarm_main_heater_open', coil: 2342 },
  { key: 'alarm_door_heater_open', coil: 2343 },
  { key: 'alarm_lower_heater_open', coil: 2344 },
  { key: 'alarm_chamber_temp_high', coil: 2361 },
  { key: 'alarm_chamber_overheat', coil: 2363 },
  { key: 'alarm_chamber_temp_low', coil: 2364 },
  { key: 'alarm_co2_low', coil: 2401 },
  { key: 'alarm_co2_high', coil: 2403 },
];

export const ALARM_COUNT = ALARMS.length;

// Status word (register 100) bits, web_api.c WEB_API_STATUS_BIT_*.
export const STATUS_BITS: ReadonlyArray<{ bit: number; key: string }> = [
  { bit: 0, key: 'bit_plc_connected' },
  { bit: 1, key: 'bit_stale' },
  { bit: 2, key: 'bit_timeout' },
  { bit: 3, key: 'bit_checksum' },
  { bit: 4, key: 'bit_mio_not_disabled' },
  { bit: 5, key: 'bit_config_invalid' },
  { bit: 7, key: 'bit_data_invalid' },
];

const STATUS_BIT_DATA_INVALID = 7;
const DATA_INVALID_MASK = 1 << STATUS_BIT_DATA_INVALID;

export const SEC_SINCE_SENTINEL_U16 = 0xffff;
export const SEC_SINCE_SENTINEL_U32 = 0xffffffff;

export const normalizeAlarms = (alarms: unknown): boolean[] =>
  ALARMS.map((_, index) => (Array.isArray(alarms) ? Boolean(alarms[index]) : false));

export const activeAlarmCount = (alarms: readonly boolean[]): number =>
  alarms.reduce((count, active) => count + (active ? 1 : 0), 0);

export const isDataValid = (status: Pick<ConverterStatus, 'plc_alive' | 'stale' | 'status_word'>): boolean =>
  status.plc_alive === true
  && status.stale === false
  && (Number(status.status_word) & DATA_INVALID_MASK) === 0;

export const activeStatusBits = (word: number): Array<{ bit: number; key: string }> =>
  STATUS_BITS.filter(({ bit }) => ((Number(word) >> bit) & 1) === 1);

export const unknownStatusBits = (word: number): number[] => {
  const known = new Set(STATUS_BITS.map(({ bit }) => bit));
  const value = Number(word);
  const bits: number[] = [];
  for (let bit = 0; bit < 16; bit += 1) {
    if (((value >> bit) & 1) === 1 && !known.has(bit)) {
      bits.push(bit);
    }
  }
  return bits;
};

// 0x0104 -> "1.4". 0 and 0xFFFF are the "not available" values of the firmware.
export const formatConverterVersion = (version: number): string => {
  if (!Number.isFinite(version) || version <= 0 || version === 0xffff) {
    return '—';
  }
  const value = Math.trunc(version);
  return `${(value >> 8) & 0xff}.${value & 0xff}`;
};

export const formatUptime = (seconds: number): string => {
  if (!Number.isFinite(seconds) || seconds < 0) {
    return '—';
  }
  const total = Math.floor(seconds);
  const days = Math.floor(total / 86400);
  const hours = Math.floor((total % 86400) / 3600);
  const minutes = Math.floor((total % 3600) / 60);
  const secs = total % 60;
  const clock = [hours, minutes, secs].map((part) => String(part).padStart(2, '0')).join(':');
  return days > 0 ? `${days}d ${clock}` : clock;
};

// Sentinels 0xFFFFFFFF / 0xFFFF mean "no successful poll yet".
export const validSecSince = (seconds: number): number | null => {
  if (!Number.isFinite(seconds)) {
    return null;
  }
  const value = Math.trunc(seconds);
  return value === SEC_SINCE_SENTINEL_U16 || value === SEC_SINCE_SENTINEL_U32 ? null : value;
};

export const formatReading = (value: number, digits: number): string =>
  Number.isFinite(value) ? value.toFixed(digits) : '—';

export const formatHexWord = (word: number): string =>
  `0x${(Number(word) & 0xffff).toString(16).toUpperCase().padStart(4, '0')}`;

// Line settings of both RS-485 ports. RS-485-1 carries the Flexem master link,
// RS-485-2 the Modbus RTU slave; the converter owns both, see config.h.
export const SERIAL_LINE_FIELDS = {
  rs485_1: { baud: 'flexem_baud', parity: 'flexem_parity', stop: 'flexem_stop' },
  rs485_2: { baud: 'rtu_baud', parity: 'rtu_parity', stop: 'rtu_stop' },
} as const satisfies Record<string, Record<'baud' | 'parity' | 'stop', keyof ConverterConfig>>;

export type SerialPortKey = keyof typeof SERIAL_LINE_FIELDS;

export const SERIAL_LINE_KEYS: ReadonlyArray<keyof ConverterConfig> = [
  'flexem_baud', 'flexem_parity', 'flexem_stop',
  'rtu_baud', 'rtu_parity', 'rtu_stop',
];

// Ranges mirror config.h / web_api.c. The line parameters live on the "Serial ports"
// page, so the converter form keeps only the polling timings of the Flexem link.
export const CONFIG_GROUPS: readonly ConverterGroup[] = [
  {
    titleKey: 'group_flexem',
    fields: [
      { key: 'flexem_poll_ms', min: 200, max: 60000 },
      { key: 'flexem_timeout_ms', min: 50, max: 5000 },
      { key: 'flexem_retries', min: 0, max: 5 },
      { key: 'flexem_grace_ms', min: 1000, max: 60000 },
    ],
  },
  {
    titleKey: 'group_modbus',
    fields: [
      { key: 'modbus_slave_id', min: 1, max: 247 },
      { key: 'modbus_tcp_port', min: 1, max: 65535 },
      { key: 'modbus_tcp_clients', min: 1, max: 8 },
      {
        key: 'modbus_addr_shift',
        min: -1,
        max: 0,
        options: [
          { value: 0, labelKey: 'opt_shift_0' },
          { value: -1, labelKey: 'opt_shift_minus1' },
        ],
      },
      {
        key: 'modbus_undefined_policy',
        min: 0,
        max: 1,
        options: [
          { value: 0, labelKey: 'opt_policy_strict' },
          { value: 1, labelKey: 'opt_policy_zeros' },
        ],
      },
      {
        key: 'modbus_word_order',
        min: 0,
        max: 1,
        options: [
          { value: 0, labelKey: 'opt_word_abcd' },
          { value: 1, labelKey: 'opt_word_cdab' },
        ],
      },
    ],
  },
  {
    titleKey: 'group_registers',
    fields: [
      { key: 'modbus_reg_co2', min: 1, max: 65535 },
      { key: 'modbus_reg_temp_env', min: 1, max: 65535 },
      { key: 'modbus_reg_temp_chamber', min: 1, max: 65535 },
      { key: 'modbus_reg_setpoint_temp', min: 1, max: 65535 },
      { key: 'modbus_reg_setpoint_co2', min: 1, max: 65535 },
      { key: 'modbus_coil_base', min: 1, max: 65535 },
      { key: 'modbus_diag_base', min: 1, max: 65535 },
    ],
  },
  {
    titleKey: 'group_alarm',
    fields: [
      {
        key: 'alarm_polarity',
        min: 0,
        max: 1,
        options: [
          { value: 0, labelKey: 'opt_polarity_normal' },
          { value: 1, labelKey: 'opt_polarity_inverted' },
        ],
      },
    ],
  },
];

export const CONFIG_FIELDS: readonly ConverterField[] = CONFIG_GROUPS.flatMap((group) => group.fields);

export const CONFIG_KEYS: ReadonlyArray<keyof ConverterConfig> = CONFIG_FIELDS.map((field) => field.key);
