# Стендовые Python-инструменты (эмулятор ПЛК и мониторы)

Локальные инструменты разработки и проверки конвертера `flexem2modbus`. В прошивку не входят, сборкой не используются.

| Файл | Назначение | Порт / адрес |
|---|---|---|
| `plc_emulator.py` | Эмулятор ПЛК FLEXEM FL3-24MT-AC (протокол Flexem ASCII, команда чтения "E"), GUI + `--headless` | `--port` (по умолчанию COM4; на стенде COM5) |
| `plc_monitor_v2.py` | Монитор ПЛК FLEXEM (Flexem ASCII, только чтение, пакетные запросы) | `--port` (по умолчанию COM5) |
| `modbus_monitor_v1.py` | Modbus-монитор конвертера (читает данные у шлюза, только чтение) | RTU COM20 или TCP 192.168.1.59:1502 |
| `modbus_client.py` | Зависимость Modbus-монитора (MBAP/RTU, CRC16, float), только stdlib | — |

## Зависимости

Python 3.12 с Tkinter и `pyserial==3.5` (`pip install -r requirements.txt`).
Шрифт Segoe UI — системный Windows. JSON/INI/иконок приложения не читают.

На рабочем ПК pyserial лежит в `<workspace>\_pylibs` (в системный Python не установлен), поэтому добавить в `PYTHONPATH`.

## Запуск (из корня репозитория `wb-mge`)

```
set PYTHONPATH=..\_pylibs
python tools\bench\plc_emulator.py --port COM5
python tools\bench\plc_monitor_v2.py --port COM5
python tools\bench\modbus_monitor_v1.py
python tools\bench\modbus_monitor_v1.py --transport rtu --endpoint COM20
python tools\bench\modbus_monitor_v1.py --dump
```

`plc_emulator.py` и `plc_monitor_v2.py` используют один и тот же COM5 — одновременно их не запустить.
`modbus_monitor_v1.py` требует `modbus_client.py` в своей папке.

## Стенд

- Шлюз WB-MGE v3: `192.168.1.59`, логин `admin/admin`; веб-интерфейс и Modbus TCP-порт 1502.
- RS485-1 шлюза: опрос ПЛК (Flexem ASCII) → COM5 (эмулятор).
- RS485-2 шлюза: Modbus RTU slave 9600 8N1, ID 1 → COM20 (Modbus-монитор).

Лаунчеры с преднастроенными портами и состоянием (`gui_emu_p75.py`, `gui_monitor_p75.py`) в репозиторий не входят:
они привязаны к путям рабочего ПК и лежат в `work\backup\python_tools_archive\` вне репозитория.
