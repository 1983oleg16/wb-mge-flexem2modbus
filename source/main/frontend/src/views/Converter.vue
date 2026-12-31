<script setup lang="ts">
import { computed, onMounted, ref } from 'vue';
import { useI18n } from 'vue-i18n';
import Heading from '@/components/Heading.vue';
import Layout from '@/components/Layout.vue';
import Button from '@/components/Button.vue';
import { useAlerts } from '@/common/alert';
import { CONFIG_FIELDS, CONFIG_GROUPS, type ConverterConfig } from '@/common/converter';
import { ApiError, api } from '@/utils/api';
import { useConverterLive } from '@/common/converterLive';

const { t } = useI18n();
const { showAlert } = useAlerts();
const { config: liveConfig } = useConverterLive();

const config = ref<ConverterConfig | null>(null);
const saved = ref<ConverterConfig | null>(null);
const loading = ref(true);
const loadFailed = ref(false);
const saving = ref(false);
const resetting = ref(false);
const saveError = ref<string | null>(null);

const loadConfig = async () => {
  loading.value = true;
  loadFailed.value = false;
  try {
    const next = await api<ConverterConfig>('api/config');
    config.value = { ...next };
    saved.value = { ...next };
    liveConfig.value = { ...next };
  } catch (err) {
    loadFailed.value = true;
  } finally {
    loading.value = false;
  }
};

onMounted(loadConfig);

const dirty = computed(() => {
  if (!config.value || !saved.value) {
    return false;
  }
  return CONFIG_FIELDS.some(({ key }) => config.value![key] !== saved.value![key]);
});

const fieldLabel = (field: string | undefined) => {
  const meta = CONFIG_FIELDS.find(({ key }) => key === field);
  return meta ? t(`cfg_${meta.key}`) : (field ?? '—');
};

// The firmware answers a rejected POST with 400 and {"error":"invalid_config","field":"<key>"}.
const describeSaveError = async (err: unknown): Promise<string> => {
  if (err instanceof ApiError) {
    return t('save_error_rejected');
  }
  const response = (err as { response?: { json?: () => Promise<unknown> } })?.response;
  if (typeof response?.json === 'function') {
    try {
      const body = await response.json() as { error?: string; field?: string } | null;
      if (body?.error === 'invalid_config') {
        return t('save_error_field', { field: fieldLabel(body.field) });
      }
    } catch (parseError) {
      // Not a converter API envelope: fall through to the generic message.
    }
  }
  return t('save_error_network');
};

const saveConfig = async () => {
  if (!config.value || saving.value) {
    return;
  }
  saving.value = true;
  saveError.value = null;
  try {
    const next = await api<ConverterConfig>('api/config', { method: 'POST', json: { ...config.value } });
    config.value = { ...next };
    saved.value = { ...next };
    liveConfig.value = { ...next };
    showAlert(t('saved'), { type: 'success' });
  } catch (err) {
    saveError.value = await describeSaveError(err);
    showAlert(saveError.value, { type: 'error' });
  } finally {
    saving.value = false;
  }
};

const resetConfig = async () => {
  if (resetting.value) {
    return;
  }
  if (!confirm(t('reset_confirm'))) {
    return;
  }
  resetting.value = true;
  saveError.value = null;
  try {
    await api<{ ok: boolean }>('api/reset', { method: 'POST' });
    const next = await api<ConverterConfig>('api/config');
    config.value = { ...next };
    saved.value = { ...next };
    liveConfig.value = { ...next };
    loadFailed.value = false;
    showAlert(t('reset_done'), { type: 'success' });
  } catch (err) {
    saveError.value = t('reset_error');
    showAlert(saveError.value, { type: 'error' });
  } finally {
    resetting.value = false;
  }
};
</script>

<template>
  <Layout>
    <Heading :title="t('title')" :crumbs="t('crumbs')">
      <Button
        type="button"
        :is-loading="saving"
        :disabled="!dirty || saving || loading || loadFailed"
        data-test="save"
        @click="saveConfig"
      >
        {{ t('save') }}
      </Button>
    </Heading>

    <div class="main-body">
      <div v-if="loading" class="card converter-state" data-test="loading">{{ t('loading') }}</div>

      <div v-else-if="loadFailed" class="card converter-state converter-stateError" data-test="load-error">
        <span>{{ t('load_error') }}</span>
        <Button type="button" variant="outline" data-test="retry" @click="loadConfig">{{ t('retry') }}</Button>
      </div>

      <form v-else-if="config" class="converter-form" @submit.prevent="saveConfig">
        <div v-if="saveError" class="converter-error" role="alert" data-test="save-error">{{ saveError }}</div>

        <div class="converter-note" data-test="line-note">
          <span>{{ t('line_note') }}</span>
          <router-link class="converter-note-link" :to="{ name: 'settings' }">{{ t('line_link') }} →</router-link>
        </div>

        <section v-for="group in CONFIG_GROUPS" :key="group.titleKey" class="card">
          <div class="card-header">
            <div class="title">{{ t(group.titleKey) }}</div>
          </div>
          <div class="card-body">
            <div v-for="field in group.fields" :key="field.key" class="field">
              <label :for="`cfg-${field.key}`">{{ t(`cfg_${field.key}`) }}</label>
              <select
                v-if="field.options"
                :id="`cfg-${field.key}`"
                v-model="config[field.key]"
                :name="field.key"
                :data-test="`cfg-${field.key}`"
              >
                <option v-for="option in field.options" :key="option.value" :value="option.value">
                  {{ t(option.labelKey) }}
                </option>
              </select>
              <input
                v-else
                :id="`cfg-${field.key}`"
                v-model.number="config[field.key]"
                type="number"
                :name="field.key"
                :min="field.min"
                :max="field.max"
                step="1"
                required
                :data-test="`cfg-${field.key}`"
              />
            </div>
          </div>
        </section>

        <section class="card">
          <div class="card-body converter-reset">
            <span class="converter-hint">{{ t('reset_hint') }}</span>
            <Button
              type="button"
              variant="danger"
              :disabled="resetting || saving"
              data-test="reset"
              @click="resetConfig"
            >
              {{ resetting ? t('resetting') : t('reset') }}
            </Button>
          </div>
        </section>

        <div class="converter-actions">
          <Button type="submit" :is-loading="saving" :disabled="!dirty || saving" data-test="save-bottom">
            {{ t('save') }}
          </Button>
        </div>
      </form>
    </div>
  </Layout>
</template>

<style scoped>
.converter-form {
  display: flex;
  flex-direction: column;
  gap: 16px;
}

.converter-state {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  padding: 16px 18px;
}

.converter-stateError {
  color: #c62828;
}

.converter-error {
  padding: 10px 14px;
  border-radius: var(--r-md);
  border: 1px solid color-mix(in oklch, #c62828 35%, transparent);
  background: var(--danger-soft);
  color: #c62828;
  font-size: 13px;
}

.converter-reset {
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 12px;
  padding: 14px 18px;
}

.converter-hint {
  font-size: 12px;
  color: var(--text-muted);
}

.converter-actions {
  display: flex;
  justify-content: flex-end;
}

.converter-note {
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 8px 16px;
  padding: 12px 16px;
  border: 1px solid var(--border-color);
  border-radius: var(--r-lg);
  background: var(--bg-surface);
  font-size: 12.5px;
  color: var(--text-secondary);
}

.converter-note-link {
  display: inline-flex;
  align-items: center;
  min-height: 28px;
  font-size: 12.5px;
  font-weight: 500;
  white-space: nowrap;
}
</style>

<i18n>
{
  "ru": {
    "title": "Настройки конвертера",
    "crumbs": "Параметры Flexem → Modbus",
    "loading": "Загрузка настроек…",
    "load_error": "Не удалось загрузить настройки конвертера",
    "retry": "Повторить",
    "save": "Сохранить",
    "saved": "Настройки конвертера сохранены",
    "reset": "Сбросить настройки конвертера",
    "resetting": "Сброс…",
    "reset_done": "Настройки конвертера сброшены к значениям по умолчанию",
    "reset_confirm": "Сбросить настройки конвертера к значениям по умолчанию?",
    "reset_hint": "Сброс вернёт все параметры конвертера к значениям по умолчанию.",
    "line_note": "Параметры линий RS-485-1 и RS-485-2 — на странице «Последовательные порты». В этом разделе остаются только тайминги опроса.",
    "line_link": "Настроить линии",
    "reset_error": "Не удалось сбросить настройки конвертера",
    "save_error_rejected": "Сервер отклонил настройки конвертера",
    "save_error_field": "Сервер отклонил параметр: {field}",
    "save_error_network": "Не удалось сохранить настройки конвертера: нет связи с устройством",
    "group_flexem": "Связь с ПЛК Flexem",
    "group_modbus": "Modbus-сервер",
    "group_registers": "Карта регистров",
    "group_alarm": "Аварии",
    "cfg_flexem_poll_ms": "Период опроса, мс",
    "cfg_flexem_timeout_ms": "Таймаут ответа, мс",
    "cfg_flexem_retries": "Повторы при ошибке",
    "cfg_flexem_grace_ms": "Удержание данных при потере связи, мс",
    "cfg_modbus_slave_id": "Адрес Modbus-слейва",
    "cfg_modbus_tcp_port": "Порт Modbus TCP",
    "cfg_modbus_tcp_clients": "Клиентов Modbus TCP",
    "cfg_modbus_addr_shift": "Сдвиг адресов",
    "cfg_modbus_undefined_policy": "Незаданные адреса",
    "cfg_modbus_word_order": "Порядок слов (float)",
    "cfg_modbus_reg_co2": "Регистр CO₂",
    "cfg_modbus_reg_temp_env": "Регистр температуры среды",
    "cfg_modbus_reg_temp_chamber": "Регистр температуры камеры",
    "cfg_modbus_reg_setpoint_temp": "Регистр уставки температуры",
    "cfg_modbus_reg_setpoint_co2": "Регистр уставки CO₂",
    "cfg_modbus_coil_base": "Первый адрес аварий (катушки)",
    "cfg_modbus_diag_base": "Первый регистр диагностики",
    "cfg_alarm_polarity": "Полярность аварий",
    "opt_shift_0": "0 — без сдвига",
    "opt_shift_minus1": "−1 — адрес на 1 меньше",
    "opt_policy_strict": "strict — 0x02 на незаданные адреса",
    "opt_policy_zeros": "zeros — нули для незаданных адресов",
    "opt_word_abcd": "ABCD (старшее слово первым)",
    "opt_word_cdab": "CDAB (младшее слово первым)",
    "opt_polarity_normal": "normal (1 = авария)",
    "opt_polarity_inverted": "inverted (0 = авария)"
  },
  "en": {
    "title": "Converter settings",
    "crumbs": "Flexem → Modbus parameters",
    "loading": "Loading settings…",
    "load_error": "Could not load the converter settings",
    "retry": "Retry",
    "save": "Save",
    "saved": "Converter settings saved",
    "reset": "Reset converter settings",
    "resetting": "Resetting…",
    "reset_done": "Converter settings reset to defaults",
    "reset_confirm": "Reset the converter settings to their defaults?",
    "reset_hint": "Reset returns all converter parameters to their default values.",
    "line_note": "The RS-485-1 and RS-485-2 line parameters live on the “Serial ports” page. Only the polling timings stay in this section.",
    "line_link": "Configure the lines",
    "reset_error": "Could not reset the converter settings",
    "save_error_rejected": "The server rejected the converter settings",
    "save_error_field": "The server rejected the parameter: {field}",
    "save_error_network": "Could not save the converter settings: no connection to the device",
    "group_flexem": "Flexem PLC link",
    "group_modbus": "Modbus server",
    "group_registers": "Register map",
    "group_alarm": "Alarms",
    "cfg_flexem_poll_ms": "Poll period, ms",
    "cfg_flexem_timeout_ms": "Response timeout, ms",
    "cfg_flexem_retries": "Retries on error",
    "cfg_flexem_grace_ms": "Data hold on link loss, ms",
    "cfg_modbus_slave_id": "Modbus slave address",
    "cfg_modbus_tcp_port": "Modbus TCP port",
    "cfg_modbus_tcp_clients": "Modbus TCP clients",
    "cfg_modbus_addr_shift": "Address shift",
    "cfg_modbus_undefined_policy": "Undefined addresses",
    "cfg_modbus_word_order": "Word order (float)",
    "cfg_modbus_reg_co2": "CO₂ register",
    "cfg_modbus_reg_temp_env": "Ambient temperature register",
    "cfg_modbus_reg_temp_chamber": "Chamber temperature register",
    "cfg_modbus_reg_setpoint_temp": "Temperature setpoint register",
    "cfg_modbus_reg_setpoint_co2": "CO₂ setpoint register",
    "cfg_modbus_coil_base": "First alarm coil",
    "cfg_modbus_diag_base": "First diagnostic register",
    "cfg_alarm_polarity": "Alarm polarity",
    "opt_shift_0": "0 — no shift",
    "opt_shift_minus1": "−1 — address is 1 lower",
    "opt_policy_strict": "strict — 0x02 for undefined addresses",
    "opt_policy_zeros": "zeros — zeros for undefined addresses",
    "opt_word_abcd": "ABCD (high word first)",
    "opt_word_cdab": "CDAB (low word first)",
    "opt_polarity_normal": "normal (1 = alarm)",
    "opt_polarity_inverted": "inverted (0 = alarm)"
  }
}
</i18n>
