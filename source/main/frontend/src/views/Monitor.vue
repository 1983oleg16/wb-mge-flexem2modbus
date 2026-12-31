<script setup lang="ts">
import { computed, onMounted, onUnmounted, ref } from 'vue';
import { useI18n } from 'vue-i18n';
import Heading from '@/components/Heading.vue';
import Layout from '@/components/Layout.vue';
import {
  ALARMS,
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
  type ConverterStatus,
} from '@/common/converter';
import { api } from '@/utils/api';
import { useConverterLive } from '@/common/converterLive';

const POLL_INTERVAL_MS = 1000;
const ERROR_KEYS: Record<number, string> = {
  0: 'error_0',
  1: 'error_1',
  2: 'error_2',
  3: 'error_3',
  4: 'error_4',
};

const { t } = useI18n();
const { status: liveStatus } = useConverterLive();
const status = ref<ConverterStatus | null>(null);
const offline = ref(false);

let timer: ReturnType<typeof setInterval> | undefined;
let inFlight = false;
let disposed = false;

// Skip a tick while the previous request is still in flight, so a slow device never piles up requests.
const poll = async () => {
  if (inFlight) {
    return;
  }
  inFlight = true;
  try {
    const next = await api<ConverterStatus>('api/status');
    if (disposed) {
      return;
    }
    status.value = { ...next, alarms: normalizeAlarms(next.alarms) };
    liveStatus.value = status.value;
    offline.value = false;
  } catch (err) {
    if (disposed) {
      return;
    }
    liveStatus.value = null;
    offline.value = true;
  } finally {
    inFlight = false;
  }
};

onMounted(() => {
  poll();
  timer = setInterval(poll, POLL_INTERVAL_MS);
});

onUnmounted(() => {
  disposed = true;
  if (timer !== undefined) {
    clearInterval(timer);
    timer = undefined;
  }
});

const dataValid = computed(() => (status.value ? isDataValid(status.value) : false));
const invalidReasons = computed(() => {
  const current = status.value;
  if (!current) {
    return [];
  }
  const reasons: string[] = [];
  if (!current.plc_alive) {
    reasons.push(t('reason_plc'));
  }
  if (current.stale) {
    reasons.push(t('reason_stale'));
  }
  if ((Number(current.status_word) & (1 << 7)) !== 0) {
    reasons.push(t('reason_data_invalid'));
  }
  return reasons;
});

const reading = (value: number | undefined, digits: number) =>
  (status.value && value !== undefined ? formatReading(value, digits) : '—');
const co2Text = computed(() => reading(status.value?.co2_pct, 2));
const chamberTempText = computed(() => reading(status.value?.chamber_temp, 1));
const envTempText = computed(() => reading(status.value?.env_temp, 1));
const setpointTempText = computed(() => reading(status.value?.setpoint_temp, 1));
const setpointCo2Text = computed(() => reading(status.value?.setpoint_co2, 1));
const doorOpen = computed(() => status.value?.door_open === true);

const alarmRows = computed(() => ALARMS.map((alarm, index) => ({
  key: alarm.key,
  active: status.value?.alarms[index] === true,
})));
const alarmCount = computed(() => activeAlarmCount(status.value?.alarms ?? []));

const errorText = computed(() => {
  const code = status.value?.last_error;
  if (code === undefined) {
    return '—';
  }
  const key = ERROR_KEYS[code];
  return key ? t(key) : t('error_unknown', { code });
});
const uptimeText = computed(() => (status.value ? formatUptime(status.value.uptime) : '—'));
const pollFailText = computed(() => (status.value ? String(status.value.poll_fail) : '—'));
const versionText = computed(() => (status.value ? formatConverterVersion(status.value.version) : '—'));
const statusWordText = computed(() => (status.value ? formatHexWord(status.value.status_word) : '—'));
const statusBitsText = computed(() => {
  const word = Number(status.value?.status_word ?? 0);
  const bits = [
    ...activeStatusBits(word).map((item) => t(item.key)),
    ...unknownStatusBits(word).map((bit) => t('bit_unknown', { bit })),
  ];
  return bits.length > 0 ? bits.join(', ') : t('bits_none');
});
const secSinceText = computed(() => {
  if (!status.value) {
    return '—';
  }
  const seconds = validSecSince(status.value.sec_since);
  return seconds === null ? '—' : t('unit_sec', { n: seconds });
});
</script>

<template>
  <Layout>
    <Heading :title="t('title')" :crumbs="t('crumbs')" />

    <div class="main-body">
      <div
        :class="['monitor-validity', dataValid ? 'monitor-validityOk' : 'monitor-validityBad']"
        data-test="validity"
      >
        <span class="monitor-validity-dot" />
        <span class="monitor-validity-text">{{ dataValid ? t('valid') : t('invalid') }}</span>
        <span v-if="invalidReasons.length" class="monitor-validity-reason">{{ invalidReasons.join('; ') }}</span>
        <span v-if="offline" class="monitor-offline" data-test="offline">{{ t('offline') }}</span>
      </div>

      <div class="monitor-metrics">
        <section class="card monitor-metric">
          <div class="monitor-metric-label">{{ t('co2') }}</div>
          <div :class="['monitor-metric-value', 'mono', { 'monitor-metric-valueStale': !dataValid }]" data-test="co2">{{ co2Text }}</div>
        </section>
        <section class="card monitor-metric">
          <div class="monitor-metric-label">{{ t('chamber_temp') }}</div>
          <div :class="['monitor-metric-value', 'mono', { 'monitor-metric-valueStale': !dataValid }]" data-test="chamber-temp">{{ chamberTempText }}</div>
        </section>
        <section class="card monitor-metric">
          <div class="monitor-metric-label">{{ t('env_temp') }}</div>
          <div :class="['monitor-metric-value', 'mono', { 'monitor-metric-valueStale': !dataValid }]" data-test="env-temp">{{ envTempText }}</div>
        </section>
      </div>

      <div class="monitor-row">
        <section class="card">
          <div class="card-header">
            <div class="title">{{ t('setpoints') }}</div>
          </div>
          <div class="card-body monitor-kv">
            <div class="monitor-kv-row">
              <span>{{ t('setpoint_temp') }}</span>
              <span class="mono" data-test="setpoint-temp">{{ setpointTempText }}</span>
            </div>
            <div class="monitor-kv-row">
              <span>{{ t('setpoint_co2') }}</span>
              <span class="mono" data-test="setpoint-co2">{{ setpointCo2Text }}</span>
            </div>
          </div>
        </section>

        <section class="card">
          <div class="card-header">
            <div class="title">{{ t('door') }}</div>
          </div>
          <div class="card-body monitor-door">
            <span :class="['monitor-door-state', { 'monitor-door-stateOpen': doorOpen }]" data-test="door">
              {{ doorOpen ? t('door_open') : t('door_closed') }}
            </span>
          </div>
        </section>
      </div>

      <section class="card">
        <div class="card-header">
          <div class="title">{{ t('alarms') }}</div>
          <div :class="['pill', { 'monitor-pillAlarm': alarmCount > 0 }]" data-test="alarms-summary">
            {{ t('alarms_summary', { n: alarmCount }) }}
          </div>
        </div>
        <div class="card-body monitor-alarms">
          <div
            v-for="row in alarmRows"
            :key="row.key"
            :class="['monitor-alarm', { 'monitor-alarmActive': row.active }]"
            data-test="alarm"
          >
            <span class="monitor-alarm-dot" />{{ t(row.key) }}
          </div>
        </div>
      </section>

      <section class="card monitor-diag" data-test="diag">
        <span class="monitor-diag-item">
          <span class="monitor-diag-key">{{ t('error') }}:</span>
          <span data-test="last-error">{{ errorText }}</span>
        </span>
        <span class="monitor-diag-item">
          <span class="monitor-diag-key">{{ t('uptime') }}:</span>
          <span class="mono" data-test="uptime">{{ uptimeText }}</span>
        </span>
        <span class="monitor-diag-item">
          <span class="monitor-diag-key">{{ t('poll_fail') }}:</span>
          <span class="mono" data-test="poll-fail">{{ pollFailText }}</span>
        </span>
        <span class="monitor-diag-item">
          <span class="monitor-diag-key">{{ t('status_word') }}:</span>
          <span class="mono" data-test="status-word">{{ statusWordText }}</span>
          <span class="monitor-diag-bits" data-test="status-bits">{{ statusBitsText }}</span>
        </span>
        <span class="monitor-diag-item">
          <span class="monitor-diag-key">{{ t('version') }}:</span>
          <span class="mono" data-test="version">{{ versionText }}</span>
        </span>
        <span class="monitor-diag-item">
          <span class="monitor-diag-key">{{ t('sec_since') }}:</span>
          <span class="mono" data-test="sec-since">{{ secSinceText }}</span>
        </span>
      </section>
    </div>
  </Layout>
</template>

<style scoped>
.monitor-validity {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 12px;
  padding: 14px 18px;
  border-radius: var(--r-lg);
  border: 1px solid var(--border-color);
  font-size: 15px;
  font-weight: 600;
}

.monitor-validityOk {
  background: var(--brand-soft);
  border-color: var(--brand-soft-border);
  color: var(--primary-color);
}

.monitor-validityBad {
  background: var(--danger-soft);
  border-color: color-mix(in oklch, #c62828 35%, transparent);
  color: #c62828;
}

.monitor-validity-dot {
  width: 12px;
  height: 12px;
  border-radius: 50%;
  background: currentColor;
  flex-shrink: 0;
}

.monitor-validity-reason {
  font-size: 12px;
  font-weight: 400;
  color: var(--text-secondary);
}

.monitor-offline {
  margin-left: auto;
  font-size: 12px;
  font-weight: 500;
  color: #c62828;
}

.monitor-metrics {
  display: grid;
  grid-template-columns: repeat(3, minmax(0, 1fr));
  gap: 16px;
}

.monitor-metric {
  padding: 16px 18px;
}

.monitor-metric-label {
  font-size: 12px;
  color: var(--text-secondary);
}

.monitor-metric-value {
  margin-top: 6px;
  font-size: 38px;
  line-height: 1.05;
  font-weight: 600;
  letter-spacing: -0.02em;
  font-variant-numeric: tabular-nums;
  color: var(--text-color);
}

.monitor-metric-valueStale {
  color: var(--text-muted);
}

.monitor-row {
  display: grid;
  grid-template-columns: 1fr 1fr;
  gap: 16px;
  align-items: start;
}

.monitor-kv {
  padding: 2px 18px 10px;
}

.monitor-kv-row {
  display: flex;
  justify-content: space-between;
  gap: 12px;
  padding: 8px 0;
  border-bottom: 1px dashed var(--border-color);
  font-size: 13px;
  color: var(--text-secondary);
}

.monitor-kv-row:last-child {
  border-bottom: 0;
}

.monitor-door {
  display: flex;
  align-items: center;
  min-height: 58px;
}

.monitor-door-state {
  font-size: 22px;
  font-weight: 600;
  color: var(--text-color);
}

.monitor-door-stateOpen {
  color: #c62828;
}

.monitor-alarms {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: 2px 18px;
  padding: 8px 18px 12px;
}

.monitor-alarm {
  display: flex;
  align-items: center;
  gap: 8px;
  padding: 4px 0;
  font-size: 12.5px;
  color: var(--text-muted);
}

.monitor-alarm-dot {
  width: 8px;
  height: 8px;
  border-radius: 50%;
  background: var(--border-strong);
  flex-shrink: 0;
}

.monitor-alarmActive {
  color: #c62828;
  font-weight: 600;
}

.monitor-alarmActive .monitor-alarm-dot {
  background: #c62828;
}

.monitor-pillAlarm {
  color: #c62828;
  border-color: color-mix(in oklch, #c62828 35%, transparent);
  background: var(--danger-soft);
}

.monitor-diag {
  display: flex;
  flex-wrap: wrap;
  gap: 6px 22px;
  padding: 10px 18px;
  font-size: 12px;
  color: var(--text-secondary);
}

.monitor-diag-item {
  display: inline-flex;
  align-items: baseline;
  gap: 6px;
  flex-wrap: wrap;
}

.monitor-diag-key {
  color: var(--text-muted);
}

.monitor-diag-bits {
  color: var(--text-muted);
}

@media (max-width: 1024px) {
  .monitor-metrics,
  .monitor-row {
    grid-template-columns: 1fr;
  }
}

@media (max-width: 680px) {
  .monitor-alarms {
    grid-template-columns: 1fr;
  }

  .monitor-metric-value {
    font-size: 30px;
  }
}
</style>

<i18n>
{
  "ru": {
    "title": "Монитор",
    "crumbs": "Конвертер Flexem → Modbus",
    "valid": "Данные достоверны",
    "invalid": "Данные недостоверны",
    "reason_plc": "нет связи с ПЛК",
    "reason_stale": "данные устарели",
    "reason_data_invalid": "status_word: данные недостоверны",
    "offline": "Нет связи с устройством",
    "co2": "CO₂, %",
    "chamber_temp": "Температура камеры, °C",
    "env_temp": "Температура среды, °C",
    "setpoints": "Уставки",
    "setpoint_temp": "Температура, °C",
    "setpoint_co2": "CO₂, %",
    "door": "Дверь",
    "door_open": "Открыта",
    "door_closed": "Закрыта",
    "alarms": "Аварии",
    "alarms_summary": "{n} из 16",
    "error": "Ошибка Flexem",
    "error_0": "0 — нет",
    "error_1": "1 — нет ответа",
    "error_2": "2 — плохая контрольная сумма",
    "error_3": "3 — битый кадр",
    "error_4": "4 — переполнение",
    "error_unknown": "{code} — неизвестный код",
    "uptime": "Время работы",
    "poll_fail": "Неудачных опросов",
    "status_word": "Статус-слово",
    "bits_none": "нет активных битов",
    "bit_unknown": "бит {bit}",
    "version": "Версия",
    "sec_since": "С последнего успешного опроса",
    "unit_sec": "{n} с",
    "bit_plc_connected": "PLC подключён",
    "bit_stale": "stale",
    "bit_timeout": "таймаут",
    "bit_checksum": "ошибка КС/кадра",
    "bit_mio_not_disabled": "MIO не отключён",
    "bit_config_invalid": "конфиг невалиден",
    "bit_data_invalid": "данные недостоверны",
    "alarm_door": "Авария двери",
    "alarm_door_heater_overheat": "Перегрев нагревателя двери",
    "alarm_co2_empty": "Пустой баллон CO₂",
    "alarm_uv_lamp": "Ресурс УФ-лампы",
    "alarm_co2_sensor": "Неисправность датчика CO₂",
    "alarm_chamber_temp_sensor": "Неисправность датчика температуры камеры",
    "alarm_overheat_sensor": "Неисправность датчика перегрева",
    "alarm_env_temp_sensor": "Неисправность датчика температуры среды",
    "alarm_main_heater_open": "Обрыв нагревателя основной цепи",
    "alarm_door_heater_open": "Обрыв нагревателя двери",
    "alarm_lower_heater_open": "Обрыв нижнего нагревателя",
    "alarm_chamber_temp_high": "Температура камеры выше верхнего предела",
    "alarm_chamber_overheat": "Перегрев камеры",
    "alarm_chamber_temp_low": "Температура камеры ниже нижнего предела",
    "alarm_co2_low": "Низкий уровень CO₂",
    "alarm_co2_high": "Высокий уровень CO₂"
  },
  "en": {
    "title": "Monitor",
    "crumbs": "Flexem → Modbus converter",
    "valid": "Data is valid",
    "invalid": "Data is invalid",
    "reason_plc": "no PLC connection",
    "reason_stale": "data is stale",
    "reason_data_invalid": "status_word: data is invalid",
    "offline": "No connection to the device",
    "co2": "CO₂, %",
    "chamber_temp": "Chamber temperature, °C",
    "env_temp": "Ambient temperature, °C",
    "setpoints": "Setpoints",
    "setpoint_temp": "Temperature, °C",
    "setpoint_co2": "CO₂, %",
    "door": "Door",
    "door_open": "Open",
    "door_closed": "Closed",
    "alarms": "Alarms",
    "alarms_summary": "{n} of 16",
    "error": "Flexem error",
    "error_0": "0 — none",
    "error_1": "1 — no response",
    "error_2": "2 — bad checksum",
    "error_3": "3 — bad frame",
    "error_4": "4 — overflow",
    "error_unknown": "{code} — unknown code",
    "uptime": "Uptime",
    "poll_fail": "Failed polls",
    "status_word": "Status word",
    "bits_none": "no active bits",
    "bit_unknown": "bit {bit}",
    "version": "Version",
    "sec_since": "Since last successful poll",
    "unit_sec": "{n} s",
    "bit_plc_connected": "PLC connected",
    "bit_stale": "stale",
    "bit_timeout": "timeout",
    "bit_checksum": "checksum/frame error",
    "bit_mio_not_disabled": "MIO not disabled",
    "bit_config_invalid": "config invalid",
    "bit_data_invalid": "data invalid",
    "alarm_door": "Door alarm",
    "alarm_door_heater_overheat": "Door heater overheat",
    "alarm_co2_empty": "CO₂ cylinder empty",
    "alarm_uv_lamp": "UV lamp life",
    "alarm_co2_sensor": "CO₂ sensor fault",
    "alarm_chamber_temp_sensor": "Chamber temperature sensor fault",
    "alarm_overheat_sensor": "Overheat sensor fault",
    "alarm_env_temp_sensor": "Ambient temperature sensor fault",
    "alarm_main_heater_open": "Main heater circuit open",
    "alarm_door_heater_open": "Door heater open",
    "alarm_lower_heater_open": "Lower heater open",
    "alarm_chamber_temp_high": "Chamber temperature above upper limit",
    "alarm_chamber_overheat": "Chamber overheat",
    "alarm_chamber_temp_low": "Chamber temperature below lower limit",
    "alarm_co2_low": "Low CO₂ level",
    "alarm_co2_high": "High CO₂ level"
  }
}
</i18n>
