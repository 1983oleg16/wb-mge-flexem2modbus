<script setup lang="ts">
import { computed, reactive, ref, watch } from 'vue';
import { useI18n } from 'vue-i18n';
import { useAlerts } from '@/common/alert';
import { SERIAL_LINE_FIELDS, type ConverterConfig, type SerialPortKey } from '@/common/converter';
import { useConverterLive } from '@/common/converterLive';
import { useSettings } from '@/common/settings';
import type { RsSettings, Settings } from '@/common/types';
import { api } from '@/utils/api';
import Button from '@/components/Button.vue';
import Switch from '@/components/Switch.vue';

const props = defineProps<{
  port: SerialPortKey;
  title: string;
  sub?: string;
  config: ConverterConfig | null;
}>();
const emit = defineEmits<{ 'config-saved': [ConverterConfig] }>();

const { t } = useI18n();
const { showAlert } = useAlerts();
const { isChanged, isLoading, updateSettings } = useSettings();
const { config: liveConfig } = useConverterLive();
const settings = defineModel<RsSettings>('settings', { required: true });

const baudrateOptions = [1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200];
const parityOptions = [
  { value: 0, labelKey: 'parity_none' },
  { value: 1, labelKey: 'parity_even' },
  { value: 2, labelKey: 'parity_odd' },
];
const stopBitsOptions = [1, 2];

const line = reactive({ baud: 9600, parity: 0, stop: 1 });
const saving = ref(false);

const keys = computed(() => SERIAL_LINE_FIELDS[props.port]);

const syncFromConfig = () => {
  const config = props.config;
  if (!config) {
    return;
  }
  const k = keys.value;
  line.baud = config[k.baud];
  line.parity = config[k.parity];
  line.stop = config[k.stop];
};

// Watch the three values, not the object: another port's save replaces the whole
// config object in the parent and must not clobber unsaved edits made here.
watch(
  () => {
    const config = props.config;
    const k = keys.value;
    return config ? `${config[k.baud]}/${config[k.parity]}/${config[k.stop]}` : null;
  },
  syncFromConfig,
  { immediate: true },
);

const lineDirty = computed(() => {
  const config = props.config;
  if (!config) {
    return false;
  }
  const k = keys.value;
  return line.baud !== config[k.baud] || line.parity !== config[k.parity] || line.stop !== config[k.stop];
});

const stockDirty = computed(() => isChanged([props.port]));

const canSave = computed(() =>
  !!props.config && !saving.value && !isLoading.value && (lineDirty.value || stockDirty.value)
);

const save = async () => {
  if (!canSave.value || !props.config) {
    return;
  }
  const k = keys.value;
  const saveLine = lineDirty.value;
  const saveStock = stockDirty.value;

  saving.value = true;
  if (saveLine) {
    try {
      // Only this line's keys: the firmware merges a partial JSON into the stored
      // config, so the other card's unsaved edits stay unsaved.
      const next = await api<ConverterConfig>('api/config', {
        method: 'POST',
        json: { [k.baud]: line.baud, [k.parity]: line.parity, [k.stop]: line.stop },
      });
      emit('config-saved', next);
      liveConfig.value = { ...next };
      showAlert(t('line_saved'), { type: 'success' });
    } catch {
      showAlert(t('line_save_error'), { type: 'error' });
      saving.value = false;
      return;
    }
  }
  if (saveStock) {
    const data: Partial<Settings> = { [props.port]: settings.value };
    try {
      await updateSettings(data);
    } catch {
      // updateSettings() has already shown the reason; the switches keep the edited state.
    }
  }
  saving.value = false;
};
</script>

<template>
  <section class="card" :data-test="`port-${port}`">
    <form @submit.prevent="save">
      <div class="card-header">
        <div class="card-title-wrap">
          <div class="title">{{ title }}</div>
          <div v-if="sub" class="sub">{{ sub }}</div>
        </div>
        <Button
          type="button"
          :is-loading="saving"
          :disabled="!canSave"
          data-test="line-save"
          @click="save"
        >
          {{ t('save') }}
        </Button>
      </div>
      <div class="card-body">
        <div class="field">
          <label :for="`${port}-baudrate`">{{ t('baudrate') }}</label>
          <select
            :id="`${port}-baudrate`"
            v-model.number="line.baud"
            name="baudrate"
            :disabled="!config || saving"
            data-test="line-baud"
          >
            <option v-for="item in baudrateOptions" :key="`baudrate_${port}_${item}`" :value="item">{{ item }}</option>
          </select>
        </div>
        <div class="field">
          <label :for="`${port}-parity`">{{ t('parity') }}</label>
          <select
            :id="`${port}-parity`"
            v-model.number="line.parity"
            name="parity"
            :disabled="!config || saving"
            data-test="line-parity"
          >
            <option v-for="item in parityOptions" :key="`parity_${port}_${item.value}`" :value="item.value">
              {{ t(item.labelKey) }}
            </option>
          </select>
        </div>
        <div class="field">
          <label :for="`${port}-stopbits`">{{ t('stopbits') }}</label>
          <select
            :id="`${port}-stopbits`"
            v-model.number="line.stop"
            name="stopbits"
            :disabled="!config || saving"
            data-test="line-stop"
          >
            <option v-for="item in stopBitsOptions" :key="`stopbits_${port}_${item}`" :value="item">{{ item }}</option>
          </select>
        </div>
        <div class="field">
          <label :for="`${port}-databits`">{{ t('databits') }}</label>
          <span :id="`${port}-databits`" class="field-readonly" data-test="line-databits">{{ t('databits_fixed') }}</span>
          <div class="field-hint">{{ t('databits_hint') }}</div>
        </div>
        <div class="field">
          <label :for="`${port}-fail_safe`">{{ t('failsafe') }}</label>
          <div class="field-switch">
            <Switch
              :id="`${port}-fail_safe`"
              v-model="settings.fail_safe"
              :disabled="saving"
              data-test="line-failsafe"
            />
          </div>
          <div class="field-hint">{{ t('failsafe_hint') }}</div>
        </div>
        <div class="field">
          <label :for="`${port}-term`">{{ t('terminator') }}</label>
          <div class="field-switch">
            <Switch
              :id="`${port}-term`"
              v-model="settings.term"
              :disabled="saving"
              data-test="line-term"
            />
          </div>
          <div class="field-hint">{{ t('terminator_hint') }}</div>
        </div>
      </div>
    </form>
  </section>
</template>

<style scoped>
.field-switch {
  justify-self: end;
}

.field-readonly {
  justify-self: end;
  font-size: 12.5px;
  color: var(--text-secondary);
}

.field-hint {
  grid-column: 1 / -1;
  font-size: 11px;
  color: var(--text-muted);
  line-height: 1.4;
}

@media (max-width: 560px) {
  .field {
    grid-template-columns: minmax(0, 1fr) auto;
  }

  .field-readonly {
    justify-self: start;
  }
}
</style>

<i18n>
{
  "ru": {
    "baudrate": "Скорость обмена, бод",
    "parity": "Чётность",
    "parity_none": "Нет (N)",
    "parity_even": "Чётная (E)",
    "parity_odd": "Нечётная (O)",
    "stopbits": "Стоп-биты",
    "databits": "Биты данных",
    "databits_fixed": "8 · фиксировано",
    "databits_hint": "8 бит данных — обязательный формат для Modbus RTU и протокола Flexem.",
    "failsafe": "Failsafe bias",
    "failsafe_hint": "Bias-резисторы 560 Ω подтягивают линии A/B. Обычно включают на мастере шины.",
    "terminator": "Терминатор 120 Ω",
    "terminator_hint": "Резистор между линиями A и B. Включайте, если порт стоит в конце шины.",
    "save": "Сохранить",
    "line_saved": "Параметры линии сохранены и применены",
    "line_save_error": "Не удалось сохранить параметры линии"
  },
  "en": {
    "baudrate": "Baud rate, baud",
    "parity": "Parity",
    "parity_none": "None (N)",
    "parity_even": "Even (E)",
    "parity_odd": "Odd (O)",
    "stopbits": "Stop bits",
    "databits": "Data bits",
    "databits_fixed": "8 · fixed",
    "databits_hint": "8 data bits are mandatory for Modbus RTU and the Flexem protocol.",
    "failsafe": "Failsafe bias",
    "failsafe_hint": "560 Ω bias resistors pull the A/B lines apart. Usually enabled on the bus master.",
    "terminator": "120 Ω terminator",
    "terminator_hint": "A resistor between lines A and B. Enable it when the port is at the end of the bus.",
    "save": "Save",
    "line_saved": "Line settings saved and applied",
    "line_save_error": "Could not save the line settings"
  },
  "kk": {
    "baudrate": "Алмасу жылдамдығы, бод",
    "parity": "Жұптылық",
    "parity_none": "Жоқ (N)",
    "parity_even": "Жұп (E)",
    "parity_odd": "Тақ (O)",
    "stopbits": "Стоп-биттер",
    "databits": "Дерек биттері",
    "databits_fixed": "8 · бекітілген",
    "databits_hint": "8 дерек биті Modbus RTU және Flexem протоколы үшін міндетті формат.",
    "failsafe": "Failsafe bias",
    "failsafe_hint": "560 Ω bias резисторлары A/B желілерін тартып тұрады. Әдетте шина мастерінде қосылады.",
    "terminator": "120 Ω терминатор",
    "terminator_hint": "A және B желілерінің арасына қойылатын резистор. Порт шинаның соңында тұрса қосыңыз.",
    "save": "Сақтау",
    "line_saved": "Желі параметрлері сақталып, қолданылды",
    "line_save_error": "Желі параметрлерін сақтау мүмкін болмады"
  },
  "it": {
    "baudrate": "Velocità in baud",
    "parity": "Parità",
    "parity_none": "Nessuna (N)",
    "parity_even": "Pari (E)",
    "parity_odd": "Dispari (O)",
    "stopbits": "Bit di stop",
    "databits": "Bit di dati",
    "databits_fixed": "8 · fisso",
    "databits_hint": "8 bit di dati sono obbligatori per Modbus RTU e il protocollo Flexem.",
    "failsafe": "Failsafe bias",
    "failsafe_hint": "Resistori di bias da 560 Ω polarizzano le linee A/B. Di solito si abilitano sul master del bus.",
    "terminator": "Terminatore 120 Ω",
    "terminator_hint": "Resistenza tra le linee A e B. Abilitala se la porta si trova all'estremità del bus.",
    "save": "Salva",
    "line_saved": "Parametri della linea salvati e applicati",
    "line_save_error": "Impossibile salvare i parametri della linea"
  },
  "de": {
    "baudrate": "Baudrate, Baud",
    "parity": "Parität",
    "parity_none": "Keine (N)",
    "parity_even": "Gerade (E)",
    "parity_odd": "Ungerade (O)",
    "stopbits": "Stoppbits",
    "databits": "Datenbits",
    "databits_fixed": "8 · fest",
    "databits_hint": "8 Datenbits sind für Modbus RTU und das Flexem-Protokoll vorgeschrieben.",
    "failsafe": "Failsafe bias",
    "failsafe_hint": "560-Ω-Bias-Widerstände spannen die A/B-Leitungen vor. Üblich beim Bus-Master.",
    "terminator": "120-Ω-Abschlusswiderstand",
    "terminator_hint": "Widerstand zwischen den Leitungen A und B. Aktivieren, wenn der Port am Busende liegt.",
    "save": "Speichern",
    "line_saved": "Leitungsparameter gespeichert und angewendet",
    "line_save_error": "Leitungsparameter konnten nicht gespeichert werden"
  }
}
</i18n>
