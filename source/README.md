# WB-MGE — форк flexem2modbus

Неофициальная производная [WB-MGE](https://github.com/wirenboard/wb-mge) 1.4.0
(база — коммит `e7f2736`) с конвертером **flexem2modbus** для CO₂-инкубатора
**MCO-170I-E** с контроллером FLEXEM FL3-24MT-AC.

Шлюз WB-MGE v3 с этой прошивкой читает ПЛК по протоколу Flexem ASCII (только чтение)
и отдаёт данные наружу по карте MCO-170I: Modbus RTU на RS-485-2, Modbus TCP на порту
1502 и веб-страница «Монитор». Штатный Modbus инкубатора не используется.

## Что здесь

- `main/flexem2modbus/` — наш конвертер: Flexem ASCII-мастер, Modbus RTU/TCP-сервер,
  карта MCO-170I, настройки, API;
- `main/frontend/` — веб-интерфейс, включая страницу «Монитор»;
- всё остальное (`main/`, `Makefile`, `CMakeLists.txt`, `patches/`, `scripts/`,
  `sdkconfig.defaults*`, `partitions_table.csv`, `dependencies.lock`) — исходники
  WB-MGE 1.4.0, на которых основана прошивка.

## Сборка

Как собрать прошивку — [BUILD.md](../BUILD.md) (в корне репозитория). Проверенный
путь: Windows + ESP-IDF v5.4.4 через `idf.py build`; веб-интерфейс собирается
Node.js 20.x. Установка ESP-IDF — в
[официальном README Wiren Board](https://github.com/wirenboard/wb-mge#manual-build-instructions).

## Документация и релиз

- Документация, инструкция и материалы релиза — [1983oleg16/wb-mge-flexem2modbus](https://github.com/1983oleg16/wb-mge-flexem2modbus).
- Проект не связан с Wiren Board и не поддерживается ею.

## Лицензия

The WB License (MIT-WB) — полный текст в [LICENSE.md](LICENSE.md). Использование —
только на оборудовании Wiren Board.
