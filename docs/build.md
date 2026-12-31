# Сборка прошивки из исходников

Полный исходный код прошивки `1.4.0-flexem2` — в каталоге
[`source/`](https://github.com/1983oleg16/wb-mge-flexem2modbus/tree/main/source) этого
репозитория. Это форк [WB-MGE](https://github.com/wirenboard/wb-mge) 1.4.0 (база —
коммит `e7f2736`) с конвертером `flexem2modbus` и веб-страницей «Монитор».

Ниже — тот путь, которым **реально собрана релизная прошивка** и который проверен на
чистом клоне этого репозитория. Проверено на **Windows** (PowerShell). На Linux шаги
те же, только активация `export.sh` вместо `export.ps1`; на Linux здесь не проверялось.

!!! note "make и Dockerfile не используются"
    `make` и `Dockerfile` в каталоге `source/` пришли из upstream WB-MGE. Через них этот
    репозиторий не собирался и они здесь не проверены, поэтому в инструкции их нет.

## Что нужно

- **Git** — клонирование и вшивание версии в прошивку;
- **Node.js 20.x** и npm — сборка веб-интерфейса;
- **ESP-IDF v5.4.4** с компилятором Xtensa и окружением Python 3.12 — сборка прошивки;
- **gzip** — упаковка статики веб-интерфейса. Входит в Git for Windows:
  `C:\Program Files\Git\usr\bin\gzip.exe`.

ESP-IDF ставится штатно, версия — именно **v5.4.4**. Установка описана в официальном
README Wiren Board: <https://github.com/wirenboard/wb-mge#manual-build-instructions>
(там про Node.js, EIM и ESP-IDF). На Windows после распаковки ESP-IDF выполните один
раз из его каталога:

```powershell
.\install.ps1
```

## Сборка (Windows PowerShell)

Запускайте сборку в PowerShell с разрешённым выполнением скриптов — иначе `export.ps1`
не загрузится. Один раз выполните
`Set-ExecutionPolicy -Scope CurrentUser -ExecutionPolicy RemoteSigned` или открывайте
PowerShell командой `powershell.exe -NoProfile -ExecutionPolicy Bypass`.

```powershell
# 1. Клонируем репозиторий
git clone https://github.com/1983oleg16/wb-mge-flexem2modbus.git
cd wb-mge-flexem2modbus\source

# 2. Собираем веб-интерфейс
cd main\frontend
npm install
npm run build

# 3. Упаковываем статику gzip (index.html/.css/.js -> .gz). Прошивка вшивает .gz.
Get-ChildItem dist -File |
  Where-Object { $_.Extension -notin '.gz','.woff2','.webp' } |
  ForEach-Object { & 'C:\Program Files\Git\usr\bin\gzip.exe' -k -f $_.FullName }

# 4. Активируем ESP-IDF
cd ..\..
. D:\esp\esp-idf\export.ps1     # путь к вашему ESP-IDF

# 5. Собираем прошивку
$hash   = (git rev-parse HEAD).Substring(0,7)
$branch = (git rev-parse --abbrev-ref HEAD) -replace '/','_'
$gitInfo = $hash + '_' + $branch

$idfArgs = @(
  '-DSDKCONFIG=sdkconfig.mge_v3',
  '-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.mge_v3',
  '-DTARGET_PROJECT_NAME=mge_v3',
  '-DFIRMWARE_VERSION=1.4.0-flexem2',
  "-DFIRMWARE_GIT_INFO=$gitInfo",
  '-DDEVICE_SIGNATURE=mge_v3',
  '-DMODEL_DEFINE=MODEL_mge_v3'
)
python "$env:IDF_PATH\tools\idf.py" @idfArgs build
```

Готовый образ — `source\build\mge_v3.bin`.

## Что получится

- **`source/build/mge_v3.bin`** — тот же формат образа, что `01_nasha_proshivka.bin`
  в релизе. Прошивается в веб-интерфейсе шлюза: «Система» → «Прошивка» →
  «Установить из файла» (подробнее — [«Прошивка и откат»](flashing.md)).
- Проверить SHA-256: `Get-FileHash build\mge_v3.bin -Algorithm SHA256`.
- **SHA собранного образа не совпадает с релизным** `241778A4…`. В прошивку вшивается
  строка из git — `<короткий хеш>_<ветка>`. Релиз собран с коммита приватного форка
  `df7fa10`, ветка `flexem2modbus-ui`, поэтому внутри него `df7fa10_flexem2modbus-ui`.
  Сборка этого репозитория даст свой `<хеш>_main`, и образ будет отличаться. Это
  нормально, на работу не влияет.
- При первой сборке нужен интернет: npm ставит пакеты по `package-lock.json`, а
  ESP-IDF скачивает зависимости компонентов в `managed_components/` (версии закреплены
  в `dependencies.lock`).

## Как устроен наш код

- `source/main/flexem2modbus/` — конвертер: Flexem ASCII-мастер, снимок данных,
  Modbus RTU/TCP-сервер, карта MCO-170I, настройки и API.
- `source/main/frontend/` — веб-интерфейс, включая страницу «Монитор» и настройки.
- `source/tools/bench/` — стендовые утилиты: эмулятор ПЛК и Modbus-мониторы.
- `source/api_tests/`, `source/unittests/` — тесты WB-MGE и конвертера.

## Лицензия

Исходники форка — по **The WB License (MIT-WB)**:
[`source/LICENSE.md`](https://github.com/1983oleg16/wb-mge-flexem2modbus/blob/main/source/LICENSE.md)
и
[`LICENSE-WB-MIT-WB.md`](https://github.com/1983oleg16/wb-mge-flexem2modbus/blob/main/LICENSE-WB-MIT-WB.md).
Использование — только на оборудовании Wiren Board.
