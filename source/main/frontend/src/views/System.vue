<script setup lang="ts">
import { computed, ref } from 'vue';
import { useI18n } from 'vue-i18n';
import { changeLang, languages, type Locale } from '@/i18n';
import { useAlerts } from '@/common/alert';
import { DeviceUpdateError, useFirmware } from '@/common/firmware';
import { useInfo } from '@/common/info';
import { LOGIN_MAX_LENGTH, LOGIN_PATTERN, PASSWORD_MAX_LENGTH, PASSWORD_MIN_LENGTH, PASSWORD_PATTERN } from '@/common/credentials';
import { markPasswordSet, passwordSet } from '@/common/session';
import { SettingsRefreshError, useSettings } from '@/common/settings';
import { useUptime } from '@/common/uptime';
import Switch from '@/components/Switch.vue';
import type { CommandResponse, DeepPartial, Settings } from '@/common/types';
import Button from '@/components/Button.vue';
import Configuration from '@/components/Configuration.vue';
import InfoRow from '@/components/InfoRow.vue';
import Heading from '@/components/Heading.vue';
import Info from '@/components/Info.vue';
import InputNumber from '@/components/InputNumber.vue';
import PasswordInput from '@/components/PasswordInput.vue';
import FileUpload from '@/components/FileUpload.vue';
import Layout from '@/components/Layout.vue';
import { api } from '@/utils/api';
import { addressAfterRename } from '@/utils/deviceAddress';
import { onCustomValidation } from '@/utils/validation';

// Names as the firmware's validate_allowed_hosts() accepts them: DNS names of letters, digits and
// hyphens, separated by commas and/or spaces.
const DNS_LABEL_PATTERN = '[A-Za-z0-9]([A-Za-z0-9\\-]*[A-Za-z0-9])?';
const DNS_NAME_PATTERN = `${DNS_LABEL_PATTERN}(\\.${DNS_LABEL_PATTERN})*`;
const ALLOWED_HOSTS_PATTERN = `[ ,]*(${DNS_NAME_PATTERN}([ ,]+${DNS_NAME_PATTERN})*[ ,]*)?`;
const ALLOWED_HOSTS_MAX_LENGTH = 63;
// As the firmware's validate_hostname() accepts it.
const HOSTNAME_PATTERN = '[A-Za-z0-9\\-]+';
const HOSTNAME_MAX_LENGTH = 31;

const { t, locale } = useI18n();
const language = ref<Locale>(locale.value as Locale);
const firmwareFile = ref<File[]>();
const loadedMethod = ref();
const { isUpdating, update } = useFirmware();
const { showAlert } = useAlerts();
const { data: settings, initData: savedSettings, isChanged, updateSettings } = useSettings();
const { isReconnecting, uptime } = useUptime();
const { info } = useInfo();

const updateFirmware = async () => {
  loadedMethod.value = 'firmware';
  showAlert(t('firmware_update_processed'), { type: 'success' });

  try {
    await update(firmwareFile.value?.[0] as File);
    location.reload();
  } catch (err) {
    firmwareFile.value = [];
    if (err instanceof DeviceUpdateError) {
      showAlert(err.message, { type: 'error' });
    } else {
      const isInProgress = (err as Error)?.message === 'update_in_progress';
      showAlert(t(isInProgress ? 'firmware_update_in_progress' : 'wirmware_update_error'), { type: 'error' });
    }
  } finally {
    loadedMethod.value = null;
  }
};

const cmd = async (command: string, confirmText?: string) => {
  if (confirmText) {
    const isConfirm = confirm(confirmText);
    if (!isConfirm) {
      return;
    }
  }

  loadedMethod.value = command;
  await api<CommandResponse>('cmd', { method: 'POST', json: { cmd: command } });
  isReconnecting.value = true;
  loadedMethod.value = null;
  setTimeout(() => {
    location.reload();
  }, 3500);
};

// The device never sends the password back, so the field starts empty and only a typed one is new.
const newPasswordEntered = computed(() => !!settings.value?.pass);
const changesCredentials = computed(() => isChanged(['login']) || newPasswordEntered.value);
// Without a password there is none to confirm.
const needsCurrentPassword = computed(() => changesCredentials.value && passwordSet.value);
const currentPassword = ref('');

// The device answers only to its current names: a page opened by the old one would have every next
// request refused with 421, so it moves to the new name. The session cookie stays with the old name,
// so a device with a password asks for the login again there.
const updateDeviceName = async () => {
  const target = addressAfterRename(location.href, savedSettings.value?.hostname ?? '', settings.value!.hostname);
  try {
    await updateSettings({ hostname: settings.value!.hostname, allowed_hosts: settings.value!.allowed_hosts });
  } catch (err) {
    // updateSettings() has already told the user why. A failed re-read still means the device took
    // the name, and a page opened by the old one cannot re-read it.
    console.error('Failed to save the device name', err);
    if (!(err instanceof SettingsRefreshError)) {
      return;
    }
  }
  if (target !== null) {
    location.assign(target);
  }
};

const updateInterface = async () => {
  if (isChanged(['login', 'web_port']) || newPasswordEntered.value) {
    const json: DeepPartial<Settings> = {
      login: settings.value!.login,
      web_port: settings.value!.web_port,
    };
    if (newPasswordEntered.value) {
      json.pass = settings.value!.pass;
    }
    if (needsCurrentPassword.value) {
      json.current_pass = currentPassword.value;
    }
    let saved = false;
    try {
      await updateSettings(json);
      currentPassword.value = '';
      saved = true;
    } catch (err) {
      // updateSettings() has already told the user why; the fields stay as typed for a retry. A
      // failed re-read still means the device took the settings.
      console.error('Failed to save the web interface settings', err);
      saved = err instanceof SettingsRefreshError;
    }
    // Had the device no password, it has answered this first one with a session for this browser.
    if (saved && json.pass) {
      markPasswordSet();
    }
  }
  changeLang(language.value);
};
</script>

<template>
  <Layout>
    <Heading :title="t('title')" :crumbs="t('crumbs')" />

    <div class="main-body">
      <div class="grid-2">
      <div class="stack">
        <section class="card">
          <form
            autocomplete="off"
            @submit.prevent="updateDeviceName"
          >
            <div class="card-header">
              <div class="card-title-wrap">
                <div class="title">{{ t('device_name') }}</div>
                <div class="sub">{{ t('device_name_sub') }}</div>
              </div>
              <Button
                type="submit"
                :disabled="!settings!.hostname || !isChanged(['hostname', 'allowed_hosts'])"
              >
                {{ t('save') }}
              </Button>
            </div>
            <div class="card-body">
              <div class="field">
                <label for="hostname">{{ t('hostname_label') }}</label>
                <input
                  id="hostname"
                  v-model="settings!.hostname"
                  type="text"
                  class="mono"
                  name="hostname"
                  :maxlength="HOSTNAME_MAX_LENGTH"
                  :pattern="HOSTNAME_PATTERN"
                  required
                  @input="(ev) => onCustomValidation(ev, t('wrong_hostname_pattern'))"
                />
              </div>
              <InfoRow :label="t('access_url_label')">
                <a class="mono muted" :href="`http://${settings!.hostname}.local`" target="_blank">http://{{ settings!.hostname }}.local</a>
              </InfoRow>
              <div class="field">
                <label for="allowed_hosts">{{ t('allowed_hosts_label') }}</label>
                <input
                  id="allowed_hosts"
                  v-model="settings!.allowed_hosts"
                  type="text"
                  class="mono"
                  name="allowed_hosts"
                  :maxlength="ALLOWED_HOSTS_MAX_LENGTH"
                  :pattern="ALLOWED_HOSTS_PATTERN"
                  @input="(ev) => onCustomValidation(ev, t('wrong_allowed_hosts_pattern'))"
                />
                <div class="hint">{{ t('allowed_hosts_hint') }}</div>
              </div>
            </div>
          </form>
        </section>

        <section class="card">
          <div class="card-header">
            <div class="title">{{ t('device_info') }}</div>
          </div>
          <div class="card-body">
            <InfoRow :label="t('serial_num')"><span class="mono">{{ info!.serial_num }}</span></InfoRow>
            <InfoRow :label="t('uptime')">
              <span class="muted uptime-value">
                <template v-if="uptime">
                  <template v-if="uptime.days">
                    <span>{{ t('uptime_days', { n: uptime.days }) }}</span>
                  </template>
                  <template v-if="uptime.hours">
                    <span>{{ t('uptime_hours', { n: uptime.hours }) }}</span>
                  </template>
                  <span>{{ t('uptime_minutes', { n: uptime.minutes }) }}</span>
                </template>
                <template v-else>
                  <span>—</span>
                </template>
              </span>
            </InfoRow>
            <!-- Heap memory: free, high water mark, and total -->
            <InfoRow :label="t('heap_info')">
              <span class="mono">{{ Math.round(info!.heap_free / 1024) }}({{ Math.round(info!.heap_min_free / 1024) }})/{{ Math.round(info!.heap_total / 1024) }} {{ t('kb') }}</span>
            </InfoRow>
            <!-- PSRAM availability and size detected at boot -->
            <InfoRow label="PSRAM">
              <span class="mono">
                <span v-if="info!.psram_available">{{ t('psram_available', { kb: info!.psram_size_kb }) }} {{ t('kb') }}</span>
                <span v-else>{{ t('psram_not_available') }}</span>
              </span>
            </InfoRow>
          </div>
        </section>

        <section class="card">
          <div class="card-header">
            <div class="card-title-wrap">
              <div class="title">{{ t('power_title') }}</div>
              <div class="sub">{{ t('power_sub') }}</div>
            </div>
            <div class="power-header-controls">
              <span class="power-vout-label">V<sub>out</sub></span>
              <Switch
                id="system_vout"
                v-model="settings!.vout"
                :aria-label="t('vout_aria')"
                @change="() => updateSettings({ vout: settings!.vout })"
              />
            </div>
          </div>
          <div class="card-body">
            <InfoRow :label="t('power')"><span class="mono">{{ info?.system_voltage?.toFixed(1) }} {{ t('v') }}</span></InfoRow>
          </div>
        </section>
</div>

      <div class="stack">
        <!-- Web interface card moved to the top of the right column -->
        <section class="card">
          <form
            :autocomplete="changesCredentials ? 'on' : 'off'"
            @submit.prevent="updateInterface">
            <div class="card-header">
              <div class="title">{{ t('interface') }}</div>
              <Button
                type="submit"
                :disabled="!isChanged(['login', 'web_port']) && !newPasswordEntered && language === locale"
              >
                {{ t('save') }}
              </Button>
            </div>
            <div class="card-body">
              <div class="field">
                <label for="port">{{ t('port') }}</label>
                <InputNumber id="port" v-model="settings!.web_port" type="text" name="port" min="1" max="65535" required />
              </div>
              <div class="field">
                <label for="username">{{ t('login') }}</label>
                <input
                  id="username"
                  v-model="settings!.login"
                  type="text"
                  :pattern="LOGIN_PATTERN"
                  :maxlength="LOGIN_MAX_LENGTH"
                  name="username"
                  :autocomplete="isChanged(['login']) ? 'username' : 'off'"
                  required
                  @input="(ev) => onCustomValidation(ev, t('wrong_username_pattern'))"
                />
              </div>
              <div class="field">
                <label for="new-password">{{ t('password') }}</label>
                <PasswordInput
                  id="new-password"
                  v-model="settings!.pass"
                  :placeholder="t('pass_unchanged_placeholder')"
                  :autocomplete="newPasswordEntered ? 'new-password' : 'off'"
                  name="new-password"
                  :pattern="PASSWORD_PATTERN"
                  :minlength="PASSWORD_MIN_LENGTH"
                  :maxlength="PASSWORD_MAX_LENGTH"
                  @input="(ev: Event) => onCustomValidation(ev, t('wrong_password_pattern'))"
                />
              </div>
              <div v-if="needsCurrentPassword" class="field">
                <label for="current-password">{{ t('current_password') }}</label>
                <PasswordInput
                  id="current-password"
                  v-model="currentPassword"
                  name="current-password"
                  autocomplete="current-password"
                  :maxlength="PASSWORD_MAX_LENGTH"
                  required
                />
                <div class="hint">{{ t('current_password_hint') }}</div>
              </div>
              <div class="field">
                <label for="language">{{ t('language') }}</label>
                <select id="language" v-model="language" name="language">
                  <option v-for="(lang, code) in languages" :key="code" :value="code">{{ lang }}</option>
                </select>
              </div>
            </div>
          </form>
        </section>

        <section class="card">
          <div class="card-header">
            <div class="title">{{ t('firmware') }}</div>
          </div>
          <div class="card-body">
            <InfoRow :label="t('firmware_current')">
              <span class="mono">{{ info?.firmware }}</span>
            </InfoRow>
                        <InfoRow :label="t('firmware_update_row')">
              <div class="firmware-update">
                <div class="firmware-update-actions">
                  <FileUpload
                    v-model="firmwareFile"
                    :placeholder="t('firmware_install_from_file')"
                    accept=".bin"
                    :uploading-placeholder="isUpdating ? t('firmware_updating') : t('update')"
                    :is-loading="isUpdating"
                    :disabled="loadedMethod === 'firmware'"
                    @upload="updateFirmware"
                  />
                </div>
              </div>
              <template v-if="firmwareFile" #hint>
                <Info :text="t('wirmware_update_info')" />
              </template>
            </InfoRow>
<InfoRow :label="t('reboot')">
              <Button type="button" variant="danger" :disabled="loadedMethod === 'reboot'" @click="cmd('reboot', t('reboot_confirm'))">{{ t('restart') }}</Button>
            </InfoRow>
          </div>
        </section>

        <Configuration :cmd="cmd" :loaded-method="loadedMethod" />
      </div>
      </div>
    </div>
  </Layout>
</template>

<style scoped>
.firmware-update {
  display: flex;
  flex-direction: column;
  align-items: flex-end;
  gap: 6px;
}

.firmware-update-actions,
.system-saveWrapper {
  display: flex;
  gap: 6px;
  justify-content: flex-end;
}

.system-save {
  width: 12px;
  height: 12px;
}

.uptime-value {
  display: flex;
  gap: 4px;
}

.power-header-controls {
  display: flex;
  align-items: center;
  gap: 10px;
}

.power-vout-label {
  font-size: 12px;
  color: var(--text-secondary);
}

</style>

<i18n>
{
  "en": {
    "title": "System",
    "crumbs": "Device & maintenance",
    "device_name": "Device name",
    "device_name_sub": "Used as hostname and mDNS name on the local network",
    "device_info": "Device information",
    "firmware": "Firmware",
    "hostname_label": "Name",
    "access_url_label": "Access URL",
    "allowed_hosts_label": "Allowed names",
    "allowed_hosts_hint": "Other names the device answers to, separated by commas",
    "wrong_allowed_hosts_pattern": "Names of Latin letters, digits, hyphens and dots, separated by commas",
    "wrong_hostname_pattern": "Use only Latin letters, numbers and hyphens",
    "serial_num": "Serial number",
    "power_title": "Power",
    "power_sub": "Supply & auxiliary output",
    "power": "Supply voltage",
    "vout_aria": "Vout power output",
    "v": "V",
    "uptime": "Uptime",
    "uptime_days": "- | {n} day | {n} days | {n} days",
    "uptime_hours": "less than an hour | {n} hour | {n} hours | {n} hours",
    "uptime_minutes": "minute | {n} minute | {n} minutes | {n} minutes",
    "interface": "Web interface",
    "language": "Language",
    "firmware_current": "Current version",
    "firmware_update_row": "Update",
    "firmware_install_from_file": "Install from file",
    "wirmware_update_info": "The device will reboot after the update",
    "firmware_update_processed": "Firmware update in progress",
    "wirmware_update_error": "Firmware update error",
    "firmware_update_in_progress": "An update is already running, the device will reboot shortly",
    "update": "Update",
    "firmware_updating": "Updating",
    "reboot": "Reboot",
    "restart": "Reboot device",
    "reboot_confirm": "Are you sure you want to reboot the device?",
    "links": "Links",
    "documentation": "Documentation",
    "support": "Support",
    "website": "Buy devices",
    "wrong_username_pattern": "Use only Latin letters, numbers, hyphens, and underscores",
    "current_password": "Current password",
    "current_password_hint": "Needed to change the username or the password",
    "wrong_password_pattern": "8 to 31 characters: Latin letters, numbers, spaces, and special characters",
    "heap_info": "Heap used(hwm)/all",
    "kb": "KB",
    "psram_available": "{kb}",
    "psram_not_available": "Not available"
  },
  "ru": {
    "title": "Система",
    "crumbs": "Устройство и обслуживание",
    "device_name": "Имя устройства",
    "device_name_sub": "Используется как hostname и mDNS-имя в локальной сети",
    "device_info": "Информация об устройстве",
    "firmware": "Прошивка",
    "hostname_label": "Имя",
    "access_url_label": "mDNS адрес",
    "allowed_hosts_label": "Разрешённые имена",
    "allowed_hosts_hint": "Другие имена, на которые отвечает прибор, через запятую",
    "wrong_allowed_hosts_pattern": "Имена из латинских букв, цифр, дефисов и точек через запятую",
    "wrong_hostname_pattern": "Используйте только латиницу, цифры и дефисы",
    "serial_num": "Серийный номер",
    "power_title": "Питание",
    "power_sub": "Питание и вспомогательный выход",
    "power": "Напряжение питания",
    "vout_aria": "Выход питания Vout",
    "v": "В",
    "uptime": "Время работы",
    "uptime_days": "- | {n} день | {n} дня | {n} дней",
    "uptime_hours": "- | {n} час | {n} часа | {n} часов",
    "uptime_minutes": "минута | {n} минута | {n} минуты | {n} минут",
    "interface": "Веб-интерфейс",
    "language": "Язык",
    "firmware_current": "Текущая версия",
    "firmware_update_row": "Обновление",
    "firmware_install_from_file": "Установить из файла",
    "wirmware_update_info": "После обновления устройство будет перезагружено",
    "firmware_update_processed": "Обновление ПО в процессе",
    "wirmware_update_error": "Ошибка обновления прошивки",
    "firmware_update_in_progress": "Обновление уже идёт, устройство скоро перезагрузится",
    "update": "Обновить",
    "firmware_updating": "Обновление",
    "reboot": "Перезагрузка",
    "restart": "Перезагрузить",
    "reboot_confirm": "Вы уверены, что хотите перезагрузить устройство?",
    "links": "Ссылки",
    "documentation": "Документация",
    "support": "Техподдержка",
    "website": "Купить устройства",
    "wrong_username_pattern": "Используйте только латиницу, цифры, дефисы и нижние подчеркивания",
    "current_password": "Текущий пароль",
    "current_password_hint": "Нужен, чтобы сменить имя пользователя или пароль",
    "wrong_password_pattern": "От 8 до 31 символа: латиница, цифры, пробелы и спецсимволы",
    "heap_info": "Память свободная(минимум)/всего",
    "kb": "КБ",
    "psram_available": "{kb}",
    "psram_not_available": "Недоступна"
  },
  "kk": {
    "title": "Жүйе",
    "crumbs": "Құрылғы және қызмет көрсету",
    "device_name": "Құрылғы атауы",
    "device_name_sub": "Жергілікті желіде hostname және mDNS атауы ретінде қолданылады",
    "device_info": "Құрылғы туралы ақпарат",
    "firmware": "Микробағдарлама",
    "hostname_label": "Атауы",
    "access_url_label": "Қол жеткізу URL",
    "allowed_hosts_label": "Рұқсат етілген атаулар",
    "allowed_hosts_hint": "Құрылғы жауап беретін басқа атаулар, үтір арқылы",
    "wrong_allowed_hosts_pattern": "Латын әріптерінен, сандардан, дефистер мен нүктелерден тұратын атаулар, үтір арқылы",
    "wrong_hostname_pattern": "Тек латын әріптері, сандар және дефис қолданыңыз",
    "serial_num": "Сериялық нөмір",
    "power_title": "Қуат",
    "power_sub": "Қуат және көмекші шығыс",
    "power": "Қорек кернеуі",
    "vout_aria": "Vout қуат шығысы",
    "v": "В",
    "uptime": "Жұмыс уақыты",
    "uptime_days": "- | {n} күн | {n} күн | {n} күн",
    "uptime_hours": "бір сағаттан аз | {n} сағат | {n} сағат | {n} сағат",
    "uptime_minutes": "минут | {n} минут | {n} минут | {n} минут",
    "interface": "Веб-интерфейс",
    "language": "Тіл",
    "firmware_current": "Ағымдағы нұсқа",
    "firmware_update_row": "Жаңарту",
    "firmware_install_from_file": "Файлдан орнату",
    "wirmware_update_info": "Жаңартудан кейін құрылғы қайта жүктеледі",
    "firmware_update_processed": "Микробағдарламаны жаңарту жүріп жатыр",
    "wirmware_update_error": "Микробағдарламаны жаңарту қатесі",
    "firmware_update_in_progress": "Жаңарту басталып қойды, құрылғы жақында қайта жүктеледі",
    "update": "Жаңарту",
    "firmware_updating": "Жаңартылуда",
    "reboot": "Қайта жүктеу",
    "restart": "Құрылғыны қайта жүктеу",
    "reboot_confirm": "Құрылғыны қайта жүктегіңіз келетініне сенімдісіз бе?",
    "links": "Сілтемелер",
    "documentation": "Құжаттама",
    "support": "Қолдау",
    "website": "Құрылғыларды сатып алу",
    "wrong_username_pattern": "Тек латын әріптері, сандар, дефис және астыңғы сызықша қолданыңыз",
    "current_password": "Ағымдағы құпиясөз",
    "current_password_hint": "Пайдаланушы атын немесе құпиясөзді өзгерту үшін қажет",
    "wrong_password_pattern": "8-ден 31-ге дейін таңба: латын әріптері, сандар, бос орындар және арнайы таңбалар",
    "heap_info": "Жад своб(мин)/барлығы",
    "kb": "КБ",
    "psram_available": "{kb}",
    "psram_not_available": "Қол жетімсіз"
  },
  "it": {
    "title": "Sistema",
    "crumbs": "Dispositivo e manutenzione",
    "device_name": "Nome dispositivo",
    "device_name_sub": "Usato come hostname e nome mDNS nella rete locale",
    "device_info": "Informazioni dispositivo",
    "firmware": "Firmware",
    "hostname_label": "Nome",
    "access_url_label": "URL di accesso",
    "allowed_hosts_label": "Nomi consentiti",
    "allowed_hosts_hint": "Altri nomi a cui risponde il dispositivo, separati da virgole",
    "wrong_allowed_hosts_pattern": "Nomi di lettere latine, cifre, trattini e punti, separati da virgole",
    "wrong_hostname_pattern": "Usa solo lettere latine, numeri e trattini",
    "serial_num": "Numero di serie",
    "power_title": "Alimentazione",
    "power_sub": "Alimentazione e uscita ausiliaria",
    "power": "Tensione di alimentazione",
    "vout_aria": "Uscita di alimentazione Vout",
    "v": "V",
    "uptime": "Tempo di attività",
    "uptime_days": "- | {n} giorno | {n} giorni | {n} giorni",
    "uptime_hours": "meno di un'ora | {n} ora | {n} ore | {n} ore",
    "uptime_minutes": "minuto | {n} minuto | {n} minuti | {n} minuti",
    "interface": "Interfaccia web",
    "language": "Lingua",
    "firmware_current": "Versione attuale",
    "firmware_update_row": "Aggiornamento",
    "firmware_install_from_file": "Installa da file",
    "wirmware_update_info": "Il dispositivo si riavvierà dopo l'aggiornamento",
    "firmware_update_processed": "Aggiornamento firmware in corso",
    "wirmware_update_error": "Errore di aggiornamento firmware",
    "firmware_update_in_progress": "Un aggiornamento è già in corso, il dispositivo si riavvierà a breve",
    "update": "Aggiorna",
    "firmware_updating": "Aggiornamento",
    "reboot": "Riavvia",
    "restart": "Riavvia dispositivo",
    "reboot_confirm": "Sei sicuro di voler riavviare il dispositivo?",
    "links": "Link",
    "documentation": "Documentazione",
    "support": "Supporto",
    "website": "Acquista dispositivi",
    "wrong_username_pattern": "Usa solo lettere latine, numeri, trattini e underscore",
    "current_password": "Password attuale",
    "current_password_hint": "Necessaria per cambiare il nome utente o la password",
    "wrong_password_pattern": "Da 8 a 31 caratteri: lettere latine, numeri, spazi e caratteri speciali",
    "heap_info": "Heap lib(min)/tot",
    "kb": "KB",
    "psram_available": "{kb}",
    "psram_not_available": "Non disponibile"
  },
  "de": {
    "title": "System",
    "crumbs": "Gerät und Wartung",
    "device_name": "Gerätename",
    "device_name_sub": "Wird als Hostname und mDNS-Name im lokalen Netzwerk verwendet",
    "device_info": "Geräteinformationen",
    "firmware": "Firmware",
    "hostname_label": "Name",
    "access_url_label": "Zugriffs-URL",
    "allowed_hosts_label": "Zulässige Namen",
    "allowed_hosts_hint": "Weitere Namen, auf die das Gerät antwortet, durch Kommas getrennt",
    "wrong_allowed_hosts_pattern": "Namen aus lateinischen Buchstaben, Ziffern, Bindestrichen und Punkten, durch Kommas getrennt",
    "wrong_hostname_pattern": "Nur lateinische Buchstaben, Zahlen und Bindestriche verwenden",
    "serial_num": "Seriennummer",
    "power_title": "Stromversorgung",
    "power_sub": "Versorgung und Hilfsausgang",
    "power": "Versorgungsspannung",
    "vout_aria": "Vout-Stromausgang",
    "v": "V",
    "uptime": "Betriebszeit",
    "uptime_days": "- | {n} Tag | {n} Tage | {n} Tage",
    "uptime_hours": "weniger als eine Stunde | {n} Stunde | {n} Stunden | {n} Stunden",
    "uptime_minutes": "Minute | {n} Minute | {n} Minuten | {n} Minuten",
    "interface": "Weboberfläche",
    "language": "Sprache",
    "firmware_current": "Aktuelle Version",
    "firmware_update_row": "Update",
    "firmware_install_from_file": "Aus Datei installieren",
    "wirmware_update_info": "Das Gerät wird nach dem Update neu gestartet",
    "firmware_update_processed": "Firmware-Update läuft",
    "wirmware_update_error": "Fehler beim Firmware-Update",
    "firmware_update_in_progress": "Ein Update läuft bereits, das Gerät startet in Kürze neu",
    "update": "Aktualisieren",
    "firmware_updating": "Wird aktualisiert",
    "reboot": "Neustart",
    "restart": "Gerät neu starten",
    "reboot_confirm": "Möchten Sie das Gerät wirklich neu starten?",
    "links": "Links",
    "documentation": "Dokumentation",
    "support": "Support",
    "website": "Geräte kaufen",
    "wrong_username_pattern": "Nur lateinische Buchstaben, Zahlen, Bindestriche und Unterstriche verwenden",
    "current_password": "Aktuelles Passwort",
    "current_password_hint": "Erforderlich, um den Benutzernamen oder das Passwort zu ändern",
    "wrong_password_pattern": "8 bis 31 Zeichen: lateinische Buchstaben, Zahlen, Leerzeichen und Sonderzeichen",
    "heap_info": "Heap frei(Min)/ges",
    "kb": "KB",
    "psram_available": "{kb}",
    "psram_not_available": "Nicht verfügbar"
  }
}
</i18n>
