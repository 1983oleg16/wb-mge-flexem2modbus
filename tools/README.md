# Программы для проверки стенда

Необязательные утилиты на Python: помогают проверить шлюз без настоящего инкубатора
и без SCADA. В прошивку не входят и только читают данные.

| Файл | Назначение |
|---|---|
| `plc_emulator.py` | Эмулятор контроллера FLEXEM (протокол Flexem ASCII, команда чтения «E»): показания, дверь и аварии задаются в окне |
| `plc_monitor_v2.py` | Монитор контроллера FLEXEM напрямую по RS-485 (только чтение) |
| `modbus_monitor_v1.py` | Монитор шлюза: читает данные по Modbus RTU или TCP так же, как SCADA |
| `modbus_client.py` | Зависимость монитора шлюза: MBAP/RTU, CRC16, float; только стандартная библиотека |

## Зависимости

Python 3.12 с Tkinter и `pyserial==3.5`:

```bat
python -m pip install -r tools\requirements.txt
```

## Запуск

Из корня репозитория:

```bat
python tools\plc_emulator.py --port COM5
python tools\plc_monitor_v2.py --port COM5
python tools\modbus_monitor_v1.py
python tools\modbus_monitor_v1.py --transport rtu --endpoint COM20
```

- `plc_emulator.py` и `plc_monitor_v2.py` используют один и тот же COM-порт — одновременно
  их не запустить.
- `modbus_monitor_v1.py` требует `modbus_client.py` в той же папке.
- Адрес шлюза по умолчанию — `192.168.1.59:1502`; в окне монитора можно указать другой.

Подробнее — в разделе [«Программы на Python»](https://github.com/1983oleg16/wb-mge-flexem2modbus/blob/main/docs/tools.md).
