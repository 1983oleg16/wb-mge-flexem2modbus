# Сборка прошивки из исходников

Полный исходный код прошивки `1.4.0-flexem2` находится в этом репозитории, в каталоге
[`source/`](source/). Это форк [WB-MGE](https://github.com/wirenboard/wb-mge) 1.4.0
(база — коммит `e7f2736`) с конвертером `flexem2modbus` и веб-страницей «Монитор».
Отдельный репозиторий для сборки не нужен.

Сборка — штатная для WB-MGE: Makefile сам собирает веб-интерфейс (Node.js + Vite)
и прошивку (ESP-IDF). Готовый образ получается в `source/build/mge_v3.bin`.

## Вариант 1 — Docker (рекомендуется, не требует установки ESP-IDF)

Нужны Git и Docker. Подходит для Linux, macOS и Windows (Docker Desktop).

```bash
git clone https://github.com/1983oleg16/wb-mge-flexem2modbus.git
cd wb-mge-flexem2modbus/source

docker build -t wb-mge-flexem2-builder .
docker run --rm -v "$(pwd)":/root/esp/project wb-mge-flexem2-builder make
```

В Windows PowerShell последняя команда выглядит так:

```powershell
docker run --rm -v "${PWD}:/root/esp/project" wb-mge-flexem2-builder make
```

`Dockerfile` фиксирует ESP-IDF v5.4.4 и ставит Node.js 20.x, поэтому версии
инструментов совпадают с теми, которыми собрана релизная прошивка. Первый запуск
`docker build` занимает несколько минут и требует интернет.

## Вариант 2 — нативно (Linux; на Windows — через Git Bash/MSYS2)

Понадобятся:

- Git;
- **Node.js 20.x** и npm;
- Python 3.8+;
- **ESP-IDF v5.4.4** с Xtensa-инструментами (установка через EIM);
- `make`, `sed`, `grep`, `find` (на Windows — из Git Bash/MSYS2).

Установка ESP-IDF подробно описана в официальном README Wiren Board:
<https://github.com/wirenboard/wb-mge#manual-build-instructions>
(разделы 1–3: Node.js, EIM, ESP-IDF; версия — именно **v5.4.4**).

Затем:

```bash
git clone https://github.com/1983oleg16/wb-mge-flexem2modbus.git
cd wb-mge-flexem2modbus/source
make
```

`make` проверяет закреплённую версию ESP-IDF (`make check-idf-pins`), при необходимости
применяет патчи из `patches/`, собирает `main/frontend` и запускает `idf.py build`.
Отдельные шаги доступны как `make build-frontend` и `make build-idf-project`.

## Что получится

- Результат сборки: **`source/build/mge_v3.bin`** — тот же формат образа, что и
  `01_nasha_proshivka.bin` в релизе; прошивается через веб-интерфейс шлюза
  («Система» → «Прошивка» → «Установить из файла»).
- Проверить SHA-256:
  - Linux/macOS: `sha256sum build/mge_v3.bin`
  - Windows PowerShell: `Get-FileHash build\mge_v3.bin -Algorithm SHA256`
  - сверьте с SHA-256 из [описания релиза](https://github.com/1983oleg16/wb-mge-flexem2modbus/releases/latest).
- При первой сборке нужен интернет: npm загружает пакеты по `package-lock.json`,
  а менеджер компонентов ESP-IDF — зависимости из `main/idf_component.yml`
  в `managed_components/` (их версии закреплены в `dependencies.lock`).
- Если сборка запускается с другой версией ESP-IDF, Makefile остановится с ошибкой
  проверки версий — установите v5.4.4, как указано в официальном README.
- `make test` не нужен для сборки — это отдельный набор тестов.

## Как устроен наш код

- `source/main/flexem2modbus/` — конвертер: Flexem ASCII-мастер, снимок данных,
  Modbus RTU/TCP-сервер, карта MCO-170I, настройки и API.
- `source/main/frontend/` — веб-интерфейс, включая страницу «Монитор» и настройки.
- `source/tools/bench/` — стендовые утилиты: эмулятор ПЛК и Modbus-мониторы.
- `source/api_tests/`, `source/unittests/` — тесты WB-MGE и конвертера.

Подробная инструкция по прошивке — [`docs/flashing.md`](docs/flashing.md),
страница на сайте — [«Сборка прошивки»](https://1983oleg16.github.io/wb-mge-flexem2modbus/build/).

## Лицензия

Исходники форка распространяются по **The WB License (MIT-WB)** — полный текст
в [`source/LICENSE.md`](source/LICENSE.md) и [`LICENSE-WB-MIT-WB.md`](LICENSE-WB-MIT-WB.md).
Условие лицензии: использование только на оборудовании Wiren Board.
