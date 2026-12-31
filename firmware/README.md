# Прошивка

Готовый образ `01_nasha_proshivka.bin` публикуется не в репозитории, а во вкладке
**Releases**: <https://github.com/1983oleg16/wb-mge-flexem2modbus/releases/latest>.

| Параметр | Значение |
|---|---|
| Версия | `1.4.0-flexem2` |
| База | WB-MGE 1.4.0 (коммит `e7f2736`, ветка `main` upstream) |
| Файл | `01_nasha_proshivka.bin` (1 254 384 байта) |
| SHA-256 | `241778A4C5E4205B5CBE2B02433994A4ACED651DE5F415A1CC12FCBE7DE45323` |

## Исходники

Полный исходный код — в каталоге [`source/`](../source/) этого репозитория: форк
[wirenboard/wb-mge](https://github.com/wirenboard/wb-mge) 1.4.0 (лицензия MIT-WB,
база — коммит `e7f2736`). Как собрать — [BUILD.md](../BUILD.md): Windows +
ESP-IDF v5.4.4 через `idf.py build` (веб-интерфейс — Node.js 20.x). Образ собирается
в `source/build/mge_v3.bin`.

## Официальная прошивка

Заводской образ Wiren Board в этом репозитории не распространяется:
[WB-MGE v3 на вики](https://wiki.wirenboard.com/wiki/WB-MGE_v.3_Modbus_Ethernet_Gateway)
(раздел «Обновление прошивки»), [релизы wb-mge](https://github.com/wirenboard/wb-mge/releases).

## Лицензия

Прошивка и её производные распространяются по **The WB License (MIT-WB)** —
полный текст в [`LICENSE-WB-MIT-WB.md`](../LICENSE-WB-MIT-WB.md). Условие лицензии:
использование только на оборудовании Wiren Board.
