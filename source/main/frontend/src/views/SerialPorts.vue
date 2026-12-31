<script setup lang="ts">
import { computed, onMounted, ref } from 'vue';
import { useI18n } from 'vue-i18n';
import type { ConverterConfig } from '@/common/converter';
import { useConverterLive } from '@/common/converterLive';
import { useSettings } from '@/common/settings';
import { api } from '@/utils/api';
import Button from '@/components/Button.vue';
import Heading from '@/components/Heading.vue';
import Layout from '@/components/Layout.vue';
import SerialLineSettings from '@/components/SerialLineSettings.vue';
import Switch from '@/components/Switch.vue';

const { t } = useI18n();
const { data } = useSettings();
const { status: converterStatus } = useConverterLive();

const config = ref<ConverterConfig | null>(null);
const configFailed = ref(false);

const loadConfig = async () => {
  configFailed.value = false;
  try {
    config.value = await api<ConverterConfig>('api/config');
  } catch {
    configFailed.value = true;
  }
};

onMounted(loadConfig);

const plcConnected = computed(() => {
  const status = converterStatus.value;
  return status?.plc_alive === true
    && status.stale === false
    && (Number(status.status_word) & 1) === 1;
});

const modbusSummary = computed(() => {
  const value = config.value;
  return value
    ? t('modbus_server_summary', {
      slave: value.modbus_slave_id,
      port: value.modbus_tcp_port,
      clients: value.modbus_tcp_clients,
    })
    : '—';
});
</script>

<template>
  <Layout>
    <Heading :title="t('title')" :crumbs="t('crumbs')" />

    <div v-if="data" class="main-body">
      <div class="serial-intro">
        <p class="serial-intro-text">{{ t('intro') }}</p>
        <span
          v-if="converterStatus"
          class="serial-status"
          :class="{ 'serial-statusOnline': plcConnected }"
          data-test="plc-status"
        >
          <span class="serial-status-dot" />{{ plcConnected ? t('plc_connected') : t('plc_offline') }}
        </span>
      </div>

      <div v-if="configFailed" class="card serial-error" role="alert" data-test="config-load-error">
        <span>{{ t('config_load_error') }}</span>
        <Button type="button" variant="outline" data-test="config-retry" @click="loadConfig">
          {{ t('retry') }}
        </Button>
      </div>

      <div class="grid-2">
        <SerialLineSettings
          v-model:settings="data.rs485_1"
          port="rs485_1"
          :title="t('port_1')"
          :sub="t('port1_sub')"
          :config="config"
          @config-saved="config = $event"
        />

        <div class="stack">
          <SerialLineSettings
            v-model:settings="data.rs485_2"
            port="rs485_2"
            :title="t('port_2')"
            :sub="t('port2_sub')"
            :config="config"
            @config-saved="config = $event"
          />

          <section class="card">
            <div class="card-header">
              <div class="card-title-wrap">
                <div class="title">{{ t('modbus_server') }}</div>
                <div class="sub">{{ t('modbus_server_sub') }}</div>
              </div>
            </div>
            <div class="card-body serial-related">
              <div class="serial-related-text" data-test="modbus-summary">{{ modbusSummary }}</div>
              <router-link class="serial-related-link" :to="{ name: 'converter' }">
                {{ t('modbus_settings_link') }} →
              </router-link>
            </div>
          </section>

          <section class="card">
            <div class="card-header">
              <div class="card-title-wrap">
                <div class="title">{{ t('io_bus') }}</div>
                <div class="sub">{{ t('io_bus_sub') }}</div>
              </div>
            </div>
            <div class="card-body">
              <div class="field">
                <label for="io_bus">{{ t('io_bus_enable') }}</label>
                <div class="field-switch" data-test="io-bus-locked">
                  <Switch id="io_bus" v-model="data.io_bus" disabled />
                </div>
                <div class="field-hint">{{ t('io_bus_locked') }}</div>
              </div>
            </div>
          </section>
        </div>
      </div>
    </div>
  </Layout>
</template>

<style scoped>
.serial-intro {
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 8px 16px;
}

.serial-intro-text {
  margin: 0;
  font-size: 13px;
  color: var(--text-secondary);
}

.serial-status {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  font-size: 12px;
  font-weight: 500;
  color: var(--text-secondary);
  white-space: nowrap;
}

.serial-status-dot {
  width: 8px;
  height: 8px;
  border-radius: 50%;
  background: var(--text-muted);
}

.serial-statusOnline {
  color: var(--primary-color);
}

.serial-statusOnline .serial-status-dot {
  background: var(--primary-color);
}

.serial-error {
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 12px;
  padding: 12px 18px;
  color: #c62828;
  background: var(--danger-soft);
}

.serial-related {
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 8px 16px;
  padding-top: 14px;
  padding-bottom: 14px;
}

.serial-related-text {
  font-size: 13px;
  color: var(--text-secondary);
}

.serial-related-link {
  display: inline-flex;
  align-items: center;
  min-height: 28px;
  font-size: 12.5px;
  font-weight: 500;
  white-space: nowrap;
}

.field-switch {
  justify-self: end;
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
}
</style>

<i18n>
{
  "ru": {
    "title": "Последовательные порты",
    "crumbs": "Интерфейсы RS-485",
    "intro": "Обе линии RS-485 настраиваются здесь. Скорость, чётность и стоп-биты применяются к порту сразу после сохранения — перезагрузка не нужна.",
    "plc_connected": "ПЛК подключён",
    "plc_offline": "ПЛК не подключён",
    "config_load_error": "Не удалось загрузить параметры линий конвертера",
    "retry": "Повторить",
    "port_1": "RS-485-1",
    "port_2": "RS-485-2",
    "port1_sub": "ПЛК Flexem · левый клеммник · мастер шины",
    "port2_sub": "Modbus RTU · правый клеммник · слейв",
    "modbus_server": "Modbus-сервер",
    "modbus_server_sub": "Адрес слейва, TCP-порт и число клиентов",
    "modbus_server_summary": "Адрес слейва {slave} · TCP-порт {port} · до {clients} клиентов",
    "modbus_settings_link": "Настроить в конвертере",
    "io_bus": "I/O Bus",
    "io_bus_sub": "WB-MIO на линии RS-485-2",
    "io_bus_enable": "Включить I/O Bus",
    "io_bus_locked": "WB-MIO отключён конвертером — переключатель недоступен"
  },
  "en": {
    "title": "Serial ports",
    "crumbs": "RS-485 interfaces",
    "intro": "Both RS-485 lines are configured here. Baud rate, parity and stop bits are applied to the port right after saving — no reboot needed.",
    "plc_connected": "PLC connected",
    "plc_offline": "PLC not connected",
    "config_load_error": "Could not load the converter line settings",
    "retry": "Retry",
    "port_1": "RS-485-1",
    "port_2": "RS-485-2",
    "port1_sub": "Flexem PLC · left terminal · bus master",
    "port2_sub": "Modbus RTU · right terminal · slave",
    "modbus_server": "Modbus server",
    "modbus_server_sub": "Slave address, TCP port and client limit",
    "modbus_server_summary": "Slave address {slave} · TCP port {port} · up to {clients} clients",
    "modbus_settings_link": "Configure in the converter",
    "io_bus": "I/O Bus",
    "io_bus_sub": "WB-MIO on the RS-485-2 line",
    "io_bus_enable": "Enable I/O Bus",
    "io_bus_locked": "WB-MIO is disabled by the converter — the switch is unavailable"
  },
  "kk": {
    "title": "Сериялық порттар",
    "crumbs": "RS-485 интерфейстері",
    "intro": "Екі RS-485 желісі де осы жерде бапталады. Жылдамдық, жұптылық және стоп-биттер сақтағаннан кейін бірден қолданылады — қайта жүктеу қажет емес.",
    "plc_connected": "ПЛК қосылған",
    "plc_offline": "ПЛК қосылмаған",
    "config_load_error": "Конвертер желілерінің параметрлерін жүктеу мүмкін болмады",
    "retry": "Қайталау",
    "port_1": "RS-485-1",
    "port_2": "RS-485-2",
    "port1_sub": "Flexem ПЛК · сол клемма · шина мастері",
    "port2_sub": "Modbus RTU · оң клемма · слейв",
    "modbus_server": "Modbus-сервер",
    "modbus_server_sub": "Слейв мекенжайы, TCP порты және клиенттер саны",
    "modbus_server_summary": "Слейв мекенжайы {slave} · TCP порты {port} · {clients} дейін клиент",
    "modbus_settings_link": "Конвертерде баптау",
    "io_bus": "I/O Bus",
    "io_bus_sub": "RS-485-2 желісіндегі WB-MIO",
    "io_bus_enable": "I/O Bus қосу",
    "io_bus_locked": "WB-MIO конвертермен өшірілген — ауыстырғыш қолжетімсіз"
  },
  "it": {
    "title": "Porte seriali",
    "crumbs": "Interfacce RS-485",
    "intro": "Entrambe le linee RS-485 si configurano qui. Velocità, parità e bit di stop vengono applicati alla porta subito dopo il salvataggio — nessun riavvio necessario.",
    "plc_connected": "PLC collegato",
    "plc_offline": "PLC non collegato",
    "config_load_error": "Impossibile caricare i parametri delle linee del convertitore",
    "retry": "Riprova",
    "port_1": "RS-485-1",
    "port_2": "RS-485-2",
    "port1_sub": "PLC Flexem · morsettiera sinistra · master del bus",
    "port2_sub": "Modbus RTU · morsettiera destra · slave",
    "modbus_server": "Server Modbus",
    "modbus_server_sub": "Indirizzo slave, porta TCP e numero di client",
    "modbus_server_summary": "Indirizzo slave {slave} · porta TCP {port} · fino a {clients} client",
    "modbus_settings_link": "Configura nel convertitore",
    "io_bus": "I/O Bus",
    "io_bus_sub": "WB-MIO sulla linea RS-485-2",
    "io_bus_enable": "Abilita I/O Bus",
    "io_bus_locked": "WB-MIO è disattivato dal convertitore — l'interruttore non è disponibile"
  },
  "de": {
    "title": "Serielle Schnittstellen",
    "crumbs": "RS-485-Schnittstellen",
    "intro": "Beide RS-485-Leitungen werden hier konfiguriert. Baudrate, Parität und Stoppbits gelten für den Port sofort nach dem Speichern — kein Neustart nötig.",
    "plc_connected": "SPS verbunden",
    "plc_offline": "SPS nicht verbunden",
    "config_load_error": "Leitungsparameter des Konverters konnten nicht geladen werden",
    "retry": "Erneut versuchen",
    "port_1": "RS-485-1",
    "port_2": "RS-485-2",
    "port1_sub": "Flexem-SPS · linke Klemme · Bus-Master",
    "port2_sub": "Modbus RTU · rechte Klemme · Slave",
    "modbus_server": "Modbus-Server",
    "modbus_server_sub": "Slave-Adresse, TCP-Port und Client-Anzahl",
    "modbus_server_summary": "Slave-Adresse {slave} · TCP-Port {port} · bis zu {clients} Clients",
    "modbus_settings_link": "Im Konverter konfigurieren",
    "io_bus": "I/O Bus",
    "io_bus_sub": "WB-MIO an der RS-485-2-Leitung",
    "io_bus_enable": "I/O Bus aktivieren",
    "io_bus_locked": "WB-MIO ist vom Konverter deaktiviert — der Schalter ist nicht verfügbar"
  }
}
</i18n>
