#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""GUI-монитор и headless-снимок шлюза-конвертера flexem2modbus (WB-MGE) по Modbus.

Монитор читает данные у шлюза-конвертера (который сам опрашивает ПЛК FLEXEM и
отдаёт снимок по Modbus) и показывает их «как в приложении»: крупные показания,
уставки, дверь, 16 аварий и строку диагностики.

Транспорт на выбор:
  * Modbus TCP  — MBAP поверх сокета (функции из modbus_client.py, импортом);
  * Modbus RTU  — физический COM-порт через pyserial (CRC16 берётся из
    modbus_client.crc16_modbus, не дублируется).

Регистры/коилы описаны в wb-mge/main/flexem2modbus/modbus_map.h / modbus_map.c:
  FC03 float (по 2 регистра, ABCD по умолчанию): CO2=25, среда=35, камера=37,
      уставка темп.=39, уставка CO2=41;
  FC03 диагностика (база 100): status_word=100, last_error=101, poll_fail=102,
      sec_since=103, uptime=104, version=105, data_invalid=106, door=107;
  FC01: 16 аварий, коилы 2301,2305,2311,2312,2321,2332,2333,2334,2342,2343,
      2344,2361,2363,2364,2401,2403 (неконтигуальные — читаются по одному).

ТОЛЬКО ЧТЕНИЕ: никаких записей (FC05/06/15/16) не формируется.

Примеры:
  python modbus_monitor_v1.py --dump --transport tcp --endpoint 192.168.1.59:1502 --slave 1
  python modbus_monitor_v1.py --dump --transport rtu --endpoint COM20 --slave 1
  python modbus_monitor_v1.py            # GUI (TCP по умолчанию)
"""

from __future__ import annotations

import argparse
import math
import os
import queue
import struct
import sys
import threading
import time
from dataclasses import dataclass
from typing import Optional

_SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
if _SCRIPT_DIR not in sys.path:
    sys.path.insert(0, _SCRIPT_DIR)

_PYLIBS = os.path.join(_SCRIPT_DIR, "_pylibs")
if _PYLIBS not in sys.path:
    sys.path.insert(0, _PYLIBS)

import modbus_client  # noqa: E402  (MBAP/RTU/CRC/float, stdlib-only, read-only)

try:
    import tkinter as tk
    from tkinter import messagebox, ttk
except ImportError:  # --dump должен работать и без доступного Tk
    tk = None
    messagebox = None
    ttk = None


# ---------------------------------------------------------------------------
# Карта регистров (из wb-mge/main/flexem2modbus/modbus_map.h / modbus_map.c)
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class FloatParam:
    key: str
    title: str
    addr: int
    unit: str
    decimals: int
    is_setpoint: bool = False


FLOAT_PARAMS = (
    FloatParam("co2", "Концентрация CO₂", 25, "%", 2),
    FloatParam("chamber_temp", "Температура камеры", 37, "°C", 1),
    FloatParam("env_temp", "Температура окружающей среды", 35, "°C", 1),
    FloatParam("temp_setpoint", "Уставка температуры", 39, "°C", 1, True),
    FloatParam("co2_setpoint", "Уставка CO₂", 41, "%", 1, True),
)
FLOAT_BY_KEY = {p.key: p for p in FLOAT_PARAMS}

# Блоки чтения FC03: (ключи, стартовый регистр, количество регистров).
# Каждый float занимает 2 регистра. Блоки подобраны так, чтобы не задевать
# неопределённые адреса (в strict-режиме slave вернёт исключение 0x02).
FLOAT_BLOCKS = (
    (("co2",), 25, 2),
    (("env_temp", "chamber_temp"), 35, 4),
    (("temp_setpoint", "co2_setpoint"), 39, 4),
)

# 16 документированных аварий: (коил, название). Порядок и названия — из
# plc_monitor_v2.py (BIT_PARAMS, поле coil); тот же порядок, что и
# modbus_map_coil_addrs[] в modbus_map.c.
COIL_PARAMS = (
    (2301, "Авария двери"),
    (2305, "Перегрев нагревателя двери"),
    (2311, "Пустой баллон CO₂"),
    (2312, "Ресурс УФ-лампы"),
    (2321, "Неисправность датчика CO₂"),
    (2332, "Неисправность датчика температуры камеры"),
    (2333, "Неисправность датчика перегрева"),
    (2334, "Неисправность датчика температуры среды"),
    (2342, "Обрыв нагревателя основной цепи"),
    (2343, "Обрыв нагревателя двери"),
    (2344, "Обрыв нижнего нагревателя"),
    (2361, "Температура камеры выше верхнего предела"),
    (2363, "Перегрев камеры"),
    (2364, "Температура камеры ниже нижнего предела"),
    (2401, "Низкий уровень CO₂"),
    (2403, "Высокий уровень CO₂"),
)

# Диагностика (база 100) — адреса регистров.
DIAG_STATUS = 100
DIAG_ERROR = 101
DIAG_POLL_FAIL = 102
DIAG_SEC_SINCE = 103
DIAG_UPTIME = 104
DIAG_VERSION = 105
DIAG_DATA_INVALID = 106
DIAG_DOOR = 107
DIAG_BASE = 100
DIAG_COUNT = 8  # 100..107

# Коды ошибки Flexem (flexem_master.h).
ERROR_CODES = {
    0: "нет ошибки",
    1: "нет ответа",
    2: "плохая контрольная сумма",
    3: "битый кадр",
    4: "переполнение",
}

# Биты status_word (modbus_map.h). Бит 6 зарезервирован и читается 0.
STATUS_BITS = (
    (0, "PLC подключён"),
    (1, "данные устарели (stale)"),
    (2, "таймаут последнего запроса"),
    (3, "ошибка КС/кадра/переполнение"),
    (4, "MIO не отключён"),
    (5, "конфигурация невалидна"),
    (7, "данные недостоверны"),
)

# Сентинел sec_since_last_ok в прошивке — 0xFFFFFFFF (никогда не было успешного
# опроса), но регистр 103 отдаёт только младшие 16 бит, т.е. 0xFFFF.
SEC_SINCE_SENTINEL = 0xFFFF

# Параметры по умолчанию.
DEFAULT_HOST = "192.168.1.59"
DEFAULT_TCP_PORT = 1502
DEFAULT_RTU_PORT = "COM20"
DEFAULT_SLAVE = 1
DEFAULT_BAUD = 9600
DEFAULT_PARITY = "N"
DEFAULT_STOPBITS = 1
DEFAULT_TIMEOUT = 1.0
DEFAULT_PERIOD = 1.0
DEFAULT_WORD_ORDER = "abcd"


# ---------------------------------------------------------------------------
# Декодирование float (порядок слов)
# ---------------------------------------------------------------------------

def decode_float(hi_word: int, lo_word: int, word_order: str = DEFAULT_WORD_ORDER) -> float:
    """Собрать float из двух 16-битных регистров.

    word_order "abcd" (по умолчанию): первый регистр — старшее слово.
    word_order "cdab": первый регистр — младшее слово.
    """
    if word_order == "cdab":
        return modbus_client.registers_to_float_abcd(lo_word, hi_word)
    return modbus_client.registers_to_float_abcd(hi_word, lo_word)


# ---------------------------------------------------------------------------
# Транспорт
# ---------------------------------------------------------------------------

class TcpTransport:
    """Modbus TCP через готовые функции modbus_client (MBAP)."""

    def __init__(self, host: str, port: int, slave_id: int, timeout: float) -> None:
        self.host = host
        self.port = port
        self.slave_id = slave_id
        self.timeout = timeout

    def read_holding(self, addr: int, count: int) -> list:
        return modbus_client.read_holding_tcp(
            self.host, self.port, self.slave_id, addr, count, self.timeout
        )

    def read_coil(self, addr: int) -> bool:
        return modbus_client.read_coils_tcp(
            self.host, self.port, self.slave_id, addr, 1, self.timeout
        )[0]

    def close(self) -> None:
        pass


class RtuTransport:
    """Modbus RTU по физическому COM-порту (pyserial).

    Кадр собирается вручную, но CRC16 берётся из modbus_client.crc16_modbus —
    алгоритм не дублируется.
    """

    def __init__(self, port_name: str, slave_id: int, baud: int,
                 parity: str = DEFAULT_PARITY, stopbits: int = DEFAULT_STOPBITS,
                 timeout: float = DEFAULT_TIMEOUT) -> None:
        import serial

        self.serial = serial
        self.slave_id = slave_id
        self.timeout = timeout
        self._port_name = port_name

        ser = serial.Serial()
        ser.port = port_name
        ser.baudrate = baud
        ser.bytesize = serial.EIGHTBITS
        ser.parity = {
            "N": serial.PARITY_NONE,
            "E": serial.PARITY_EVEN,
            "O": serial.PARITY_ODD,
        }[parity]
        ser.stopbits = serial.STOPBITS_TWO if stopbits == 2 else serial.STOPBITS_ONE
        ser.timeout = timeout
        ser.write_timeout = 1.0
        ser.open()
        try:
            ser.reset_input_buffer()
        except Exception:
            pass
        self.ser = ser

    def close(self) -> None:
        if getattr(self, "ser", None) is not None:
            try:
                self.ser.close()
            except Exception:
                pass
            self.ser = None

    def _frame(self, fc: int, payload: bytes) -> bytes:
        frame = bytes([self.slave_id, fc]) + payload
        crc = modbus_client.crc16_modbus(frame)
        return frame + bytes([crc & 0xFF, (crc >> 8) & 0xFF])

    def _read_exact(self, n: int, timeout: float) -> bytes:
        self.ser.timeout = timeout
        buf = bytearray()
        while len(buf) < n:
            chunk = self.ser.read(n - len(buf))
            if not chunk:
                raise modbus_client.ModbusTimeout(
                    f"RTU timeout после {len(buf)}/{n} байт"
                )
            buf.extend(chunk)
        return bytes(buf)

    def _check_crc(self, frame: bytes) -> None:
        if modbus_client.crc16_modbus(frame[:-2]) != int.from_bytes(frame[-2:], "little"):
            raise modbus_client.ModbusError(
                f"RTU CRC mismatch: {modbus_client.hexl(frame)}"
            )

    def _exchange(self, frame: bytes, timeout: float) -> bytes:
        self.ser.reset_input_buffer()
        self.ser.write(frame)
        self.ser.flush()

        head = self._read_exact(2, timeout)
        addr, fc = head[0], head[1]
        if fc & 0x80:
            tail = self._read_exact(3, timeout)  # code + CRC(2)
            self._check_crc(head + tail)
            if addr != self.slave_id:
                raise modbus_client.ModbusError(f"slave id mismatch: {addr} != {self.slave_id}")
            raise modbus_client.ModbusExceptionResponse(tail[0], fc & 0x7F)
        if fc in (0x03, 0x04):
            bc = self._read_exact(1, timeout)[0]
            data = self._read_exact(bc, timeout)
            crc2 = self._read_exact(2, timeout)
            full = head + bytes([bc]) + data + crc2
            self._check_crc(full)
            if addr != self.slave_id:
                raise modbus_client.ModbusError(f"slave id mismatch: {addr} != {self.slave_id}")
            return data
        if fc in (0x01, 0x02):
            bc = self._read_exact(1, timeout)[0]
            data = self._read_exact(bc, timeout)
            crc2 = self._read_exact(2, timeout)
            full = head + bytes([bc]) + data + crc2
            self._check_crc(full)
            if addr != self.slave_id:
                raise modbus_client.ModbusError(f"slave id mismatch: {addr} != {self.slave_id}")
            return data
        raise modbus_client.ModbusError(f"неожиданный FC 0x{fc:02X}")

    def read_holding(self, addr: int, count: int) -> list:
        data = self._exchange(self._frame(0x03, struct.pack(">HH", addr, count)), self.timeout)
        return [int.from_bytes(data[i:i + 2], "big") for i in range(0, len(data), 2)]

    def read_coil(self, addr: int) -> bool:
        data = self._exchange(self._frame(0x01, struct.pack(">HH", addr, 1)), self.timeout)
        return bool(data[0] & 0x01)


# ---------------------------------------------------------------------------
# Снимок: чтение всех значений
# ---------------------------------------------------------------------------

@dataclass
class Snapshot:
    values: dict
    alarms: dict
    status_word: Optional[int]
    last_error: Optional[int]
    poll_fail: Optional[int]
    sec_since: Optional[int]
    uptime: Optional[int]
    version: Optional[int]
    data_invalid: Optional[bool]
    door_open: Optional[bool]
    errors: int
    finished_at: float

    @property
    def all_ok(self) -> bool:
        return self.errors == 0


def read_snapshot(transport, word_order: str = DEFAULT_WORD_ORDER,
                  stop_event: Optional[threading.Event] = None) -> Optional[Snapshot]:
    """Один цикл чтения. Возвращает Snapshot или None при запросе остановки.

    Первый запрос служит пробой связи: таймаут на нём пробрасывается наверх
    (неверный slave ID / нет устройства), чтобы не ждать 20 таймаутов подряд.
    """
    values = {p.key: None for p in FLOAT_PARAMS}
    alarms = {coil: None for coil, _ in COIL_PARAMS}
    errors = 0

    first = True
    for keys, addr, count in FLOAT_BLOCKS:
        try:
            regs = transport.read_holding(addr, count)
        except modbus_client.ModbusTimeout:
            if first:
                raise
            errors += len(keys)
            continue
        except modbus_client.ModbusError:
            errors += len(keys)
            continue
        for i, key in enumerate(keys):
            if len(regs) >= 2 * (i + 1):
                value = decode_float(regs[2 * i], regs[2 * i + 1], word_order)
                if math.isfinite(value):
                    values[key] = value
                else:
                    errors += 1
            else:
                errors += 1
        first = False

    status_word = last_error = poll_fail = sec_since = uptime = version = None
    data_invalid = door_open = None
    try:
        regs = transport.read_holding(DIAG_BASE, DIAG_COUNT)
    except modbus_client.ModbusError:
        regs = []
        errors += DIAG_COUNT
    if len(regs) >= DIAG_COUNT:
        status_word = regs[0]
        last_error = regs[1]
        poll_fail = regs[2]
        sec_since = regs[3]
        uptime = regs[4]
        version = regs[5]
        data_invalid = bool(regs[6])
        door_open = bool(regs[7])
    else:
        errors += DIAG_COUNT - len(regs)

    for coil, _ in COIL_PARAMS:
        if stop_event is not None and stop_event.is_set():
            return None
        try:
            alarms[coil] = transport.read_coil(coil)
        except modbus_client.ModbusError:
            errors += 1

    return Snapshot(
        values=values,
        alarms=alarms,
        status_word=status_word,
        last_error=last_error,
        poll_fail=poll_fail,
        sec_since=sec_since,
        uptime=uptime,
        version=version,
        data_invalid=data_invalid,
        door_open=door_open,
        errors=errors,
        finished_at=time.time(),
    )


# ---------------------------------------------------------------------------
# Форматирование
# ---------------------------------------------------------------------------

def format_value(value: Optional[float], decimals: int) -> str:
    if value is None:
        return "—"
    text = f"{value:.{decimals}f}"
    if text in ("-0.0", "-0.00"):
        text = text[1:]
    return text


def format_uptime(seconds: Optional[int]) -> str:
    if seconds is None:
        return "—"
    days, rem = divmod(seconds, 86400)
    hours, rem = divmod(rem, 3600)
    minutes, secs = divmod(rem, 60)
    if days:
        return f"{days} д {hours:02d}:{minutes:02d}:{secs:02d}"
    return f"{hours:02d}:{minutes:02d}:{secs:02d}"


def format_sec_since(seconds: Optional[int]) -> str:
    if seconds is None:
        return "—"
    if seconds == SEC_SINCE_SENTINEL:
        return "— (0xFFFF: не было успешного опроса)"
    return f"{seconds} с"


def format_version(version: Optional[int]) -> str:
    if version is None:
        return "—"
    major = (version >> 8) & 0xFF
    minor = version & 0xFF
    return f"{major}.{minor} (0x{version:04X})"


def format_error(code: Optional[int]) -> str:
    if code is None:
        return "—"
    return ERROR_CODES.get(code, f"неизвестный код {code}")


def format_data_invalid(value: Optional[bool]) -> str:
    if value is None:
        return "—"
    return "1 (данные недостоверны)" if value else "0 (данные достоверны)"


def status_word_text(status_word: Optional[int]) -> str:
    if status_word is None:
        return "—"
    bits = [name for bit, name in STATUS_BITS if status_word & (1 << bit)]
    return ", ".join(bits) if bits else "—"


def diag_lines(snap: Snapshot) -> list:
    """Строки диагностики для вывода (dump и GUI)."""
    lines = []
    if snap.status_word is not None:
        lines.append(f"status_word = 0x{snap.status_word:04X} ({status_word_text(snap.status_word)})")
    else:
        lines.append("status_word = —")
    lines.append(
        f"last_error = {snap.last_error} ({format_error(snap.last_error)})"
        if snap.last_error is not None else "last_error = —"
    )
    lines.append(f"poll_fail = {snap.poll_fail}" if snap.poll_fail is not None else "poll_fail = —")
    lines.append(f"sec_since = {format_sec_since(snap.sec_since)}")
    lines.append(f"uptime = {format_uptime(snap.uptime)}")
    lines.append(f"version = {format_version(snap.version)}")
    lines.append(f"data_invalid = {format_data_invalid(snap.data_invalid)}")
    return lines


def door_text(door_open: Optional[bool]) -> str:
    if door_open is None:
        return "—"
    return "ОТКРЫТА" if door_open else "закрыта"


def alarm_summary(snap: Snapshot) -> str:
    total = len(COIL_PARAMS)
    read_ok = sum(1 for coil, _ in COIL_PARAMS if snap.alarms.get(coil) is not None)
    active = sum(1 for coil, _ in COIL_PARAMS if snap.alarms.get(coil) is True)
    if read_ok < total:
        return f"● Данные неполные: активно {active} из {total} (прочитано {read_ok})"
    if active:
        return f"● Активно аварий: {active} из {total}"
    return f"● Аварий нет: 0 из {total}"


def describe_transport(config: dict) -> str:
    if config["transport"] == "tcp":
        return f"TCP {config['host']}:{config['port']} (slave {config['slave']})"
    return (f"RTU {config['rtu_port']} {config['baud']} 8{config['parity']}"
            f"{config['stopbits']} (slave {config['slave']})")


# ---------------------------------------------------------------------------
# Сборка транспорта из конфигурации
# ---------------------------------------------------------------------------

def make_transport(config: dict):
    if config["transport"] == "tcp":
        return TcpTransport(config["host"], config["port"], config["slave"], config["timeout"])
    return RtuTransport(
        config["rtu_port"], config["slave"], config["baud"],
        config["parity"], config["stopbits"], config["timeout"],
    )


def parse_tcp_endpoint(endpoint: str):
    host, _, port_s = endpoint.partition(":")
    if not host or not port_s:
        raise SystemExit(f"endpoint для TCP должен быть host:port, получено {endpoint!r}")
    return host, int(port_s)


# ---------------------------------------------------------------------------
# Headless-режим (--dump)
# ---------------------------------------------------------------------------

def _format_timestamp(ts: float) -> str:
    return time.strftime("%d.%m.%Y %H:%M:%S", time.localtime(ts))


def print_snapshot(snap: Snapshot, config: dict) -> None:
    print("=== Снимок Modbus (flexem2modbus, только чтение) ===")
    print(f"Транспорт: {describe_transport(config)}")
    print()
    print("Измеряемые величины:")
    for param in FLOAT_PARAMS:
        if param.is_setpoint:
            continue
        value = snap.values.get(param.key)
        print(f"  reg {param.addr} ({param.key}): {format_value(value, param.decimals)} "
              f"{param.unit} — {param.title}")
    print()
    print("Уставки:")
    for param in FLOAT_PARAMS:
        if not param.is_setpoint:
            continue
        value = snap.values.get(param.key)
        print(f"  reg {param.addr} ({param.key}): {format_value(value, param.decimals)} "
              f"{param.unit} — {param.title}")
    print()
    print("Состояние двери:")
    print(f"  reg {DIAG_DOOR}: {door_text(snap.door_open)}")
    print()
    print("Аварии (1 — активно, 0 — норма):")
    for coil, title in COIL_PARAMS:
        state = snap.alarms.get(coil)
        if state is None:
            text = "— (не прочитано)"
        elif state:
            text = "1 — АКТИВНО"
        else:
            text = "0 — норма"
        print(f"  coil {coil}: {text} — {title}")
    print()
    print("Диагностика:")
    for line in diag_lines(snap):
        print(f"  {line}")
    print()
    print(alarm_summary(snap))


def run_dump(config: dict, word_order: str) -> int:
    try:
        transport = make_transport(config)
    except Exception as exc:
        print(f"ОШИБКА: не удалось открыть {describe_transport(config)}: {exc}")
        return 2

    try:
        snap = read_snapshot(transport, word_order)
    except modbus_client.ModbusTimeout as exc:
        print(f"ОШИБКА: таймаут — нет ответа от slave {config['slave']} "
              f"(проверьте slave ID / адрес): {exc}")
        return 2
    except modbus_client.ModbusError as exc:
        print(f"ОШИБКА: {exc}")
        return 2
    except Exception as exc:
        print(f"ОШИБКА: {exc}")
        return 2
    finally:
        transport.close()

    if snap is None:
        print("ОШИБКА: цикл чтения прерван")
        return 2

    print_snapshot(snap, config)
    print(f"Время снимка: {_format_timestamp(snap.finished_at)}")
    if snap.all_ok:
        print("РЕЗУЛЬТАТ: УСПЕХ")
        return 0
    print(f"РЕЗУЛЬТАТ: ОШИБКА (не прочитано значений: {snap.errors})")
    return 1


# ---------------------------------------------------------------------------
# Фоновый поток опроса (для GUI)
# ---------------------------------------------------------------------------

class PollWorker(threading.Thread):
    """Фоновый поток: открывает транспорт, циклически читает снимок и кладёт
    события в очередь. GUI обновляется через root.after."""

    def __init__(self, factory, period: float, out_queue) -> None:
        super().__init__(name="modbus-poll", daemon=True)
        self.factory = factory
        self.period = period
        self.out_queue = out_queue
        self.stop_event = threading.Event()
        self.transport = None

    def run(self) -> None:
        try:
            while not self.stop_event.is_set():
                if self.transport is None:
                    try:
                        self.transport = self.factory()
                    except Exception as exc:
                        self.out_queue.put(("error", f"Не удалось открыть: {exc}"))
                        self.stop_event.wait(min(max(self.period, 1.0), 5.0))
                        continue
                    self.out_queue.put(("connected", None))

                started = time.monotonic()
                try:
                    snap = read_snapshot(self.transport, stop_event=self.stop_event)
                except modbus_client.ModbusTimeout:
                    self.out_queue.put(("error", "Таймаут: нет ответа (slave ID?)"))
                except Exception as exc:
                    self.out_queue.put(("error", f"Ошибка опроса: {exc}"))
                    try:
                        self.transport.close()
                    except Exception:
                        pass
                    self.transport = None
                    self.stop_event.wait(max(0.3, self.period))
                    continue
                else:
                    if snap is not None:
                        self.out_queue.put(("snapshot", snap))

                elapsed = time.monotonic() - started
                self.stop_event.wait(max(0.05, self.period - elapsed))
        finally:
            if self.transport is not None:
                try:
                    self.transport.close()
                except Exception:
                    pass
            self.out_queue.put(("stopped", None))


# ---------------------------------------------------------------------------
# GUI
# ---------------------------------------------------------------------------

BG_COLOR = "#eef1f5"
CARD_BG = "#ffffff"
BORDER = "#d0d5dd"
TEXT = "#101828"
MUTED = "#475467"
COLOR_OK = "#2e7d32"
COLOR_ALARM = "#c62828"
COLOR_UNKNOWN = "#9e9e9e"
COLOR_WARN = "#b54708"

FONT_BASE = ("Segoe UI", 9)
FONT_BASE_BOLD = ("Segoe UI", 9, "bold")
FONT_SMALL = ("Segoe UI", 8)
FONT_SECTION = ("Segoe UI", 11, "bold")
FONT_CARD_TITLE = ("Segoe UI", 10)
FONT_BIG_VALUE = ("Segoe UI", 24, "bold")
FONT_MED_VALUE = ("Segoe UI", 18, "bold")
FONT_STATUS = ("Segoe UI", 9, "bold")
FONT_BANNER = ("Segoe UI", 11, "bold")

STATUS_COLORS = {
    "idle": MUTED,
    "ok": COLOR_OK,
    "error": COLOR_ALARM,
    "warn": COLOR_WARN,
}


class MonitorApp:
    def __init__(self, root, defaults: dict) -> None:
        self.root = root
        self._queue = queue.Queue()
        self._worker: Optional[PollWorker] = None
        self._active_desc: Optional[str] = None
        self._period = defaults["period"]
        self._error_count = 0
        self._closing = False
        self._defaults = defaults

        self.transport_var = tk.StringVar(master=root, value=defaults["transport"])
        self.host_var = tk.StringVar(master=root, value=defaults["host"])
        self.tcp_port_var = tk.StringVar(master=root, value=str(defaults["port"]))
        self.rtu_port_var = tk.StringVar(master=root, value=defaults["rtu_port"])
        self.baud_var = tk.StringVar(master=root, value=str(defaults["baud"]))
        self.slave_var = tk.StringVar(master=root, value=str(defaults["slave"]))
        self.period_var = tk.StringVar(master=root, value=f"{defaults['period']:g}")

        self.status_var = tk.StringVar(master=root, value="Не подключено")
        self.last_poll_var = tk.StringVar(master=root, value="Последний опрос: —")
        self.last_success_var = tk.StringVar(master=root, value="Последний успешный опрос: —")
        self.errors_var = tk.StringVar(master=root, value="Ошибок чтения: 0")
        self.door_var = tk.StringVar(master=root, value="Дверь: —")
        self.summary_var = tk.StringVar(master=root, value="● Нет данных")
        self.diag_var = tk.StringVar(master=root, value="")
        self.plc_state_var = tk.StringVar(master=root, value="СОСТОЯНИЕ ПЛК НЕИЗВЕСТНО")

        self.value_vars = {p.key: tk.StringVar(master=root, value="—") for p in FLOAT_PARAMS}

        self._build_ui()
        self._refresh_ports()
        self._on_transport_change()
        self._set_ui_running(False)
        self.root.protocol("WM_DELETE_WINDOW", self._on_close)
        self.root.after(100, self._drain_queue)

    # ----- построение интерфейса -----

    def _build_ui(self) -> None:
        style = ttk.Style(self.root)
        style.configure("TLabel", font=FONT_BASE)
        style.configure("TButton", font=FONT_BASE)
        style.configure("TCombobox", font=FONT_BASE)
        style.configure("TSpinbox", font=FONT_BASE)
        style.configure("TRadiobutton", font=FONT_BASE)

        self.root.title("Мониторинг конвертера flexem2modbus (Modbus) — только чтение")
        self.root.configure(bg=BG_COLOR)
        self.root.minsize(960, 720)

        outer = tk.Frame(self.root, bg=BG_COLOR, padx=10, pady=4)
        outer.pack(fill="both", expand=True)

        # Панель управления
        controls = ttk.Frame(outer)
        controls.pack(fill="x")

        ttk.Label(controls, text="Транспорт:").grid(row=0, column=0, sticky="w")
        ttk.Radiobutton(controls, text="TCP", variable=self.transport_var, value="tcp",
                        command=self._on_transport_change).grid(row=0, column=1, sticky="w")
        ttk.Radiobutton(controls, text="RS485 (RTU)", variable=self.transport_var,
                        value="rtu", command=self._on_transport_change).grid(
            row=0, column=2, sticky="w")

        ttk.Label(controls, text="Slave ID:").grid(row=0, column=3, padx=(22, 6), sticky="w")
        self.slave_entry = ttk.Entry(controls, textvariable=self.slave_var, width=5)
        self.slave_entry.grid(row=0, column=4, sticky="w")

        ttk.Label(controls, text="Период опроса, с:").grid(row=0, column=5, padx=(22, 6), sticky="w")
        self.period_spin = ttk.Spinbox(controls, from_=0.2, to=60.0, increment=0.1, width=6,
                                       textvariable=self.period_var)
        self.period_spin.grid(row=0, column=6, sticky="w")

        self.connect_btn = ttk.Button(controls, text="Подключить", width=14,
                                      command=self._on_connect)
        self.connect_btn.grid(row=0, column=7, padx=(22, 6), sticky="w")
        self.disconnect_btn = ttk.Button(controls, text="Отключить", width=14,
                                         command=self._on_disconnect)
        self.disconnect_btn.grid(row=0, column=8, sticky="w")
        controls.grid_columnconfigure(9, weight=1)

        # Параметры TCP
        self.tcp_frame = ttk.Frame(controls)
        self.tcp_frame.grid(row=1, column=0, columnspan=10, sticky="w", pady=(4, 0))
        ttk.Label(self.tcp_frame, text="Хост:").grid(row=0, column=0, sticky="w")
        self.host_entry = ttk.Entry(self.tcp_frame, textvariable=self.host_var, width=16)
        self.host_entry.grid(row=0, column=1, padx=(6, 10), sticky="w")
        ttk.Label(self.tcp_frame, text="Порт:").grid(row=0, column=2, sticky="w")
        self.tcp_port_entry = ttk.Entry(self.tcp_frame, textvariable=self.tcp_port_var, width=7)
        self.tcp_port_entry.grid(row=0, column=3, padx=(6, 10), sticky="w")

        # Параметры RTU
        self.rtu_frame = ttk.Frame(controls)
        self.rtu_frame.grid(row=2, column=0, columnspan=10, sticky="w", pady=(4, 0))
        ttk.Label(self.rtu_frame, text="COM-порт:").grid(row=0, column=0, sticky="w")
        self.port_combo = ttk.Combobox(self.rtu_frame, textvariable=self.rtu_port_var,
                                       state="readonly", width=10, values=(),
                                       postcommand=self._refresh_ports)
        self.port_combo.grid(row=0, column=1, padx=(6, 6), sticky="w")
        self.refresh_btn = ttk.Button(self.rtu_frame, text="Обновить", width=11,
                                      command=self._refresh_ports)
        self.refresh_btn.grid(row=0, column=2, sticky="w")
        ttk.Label(self.rtu_frame, text="Baud:").grid(row=0, column=3, padx=(16, 6), sticky="w")
        self.baud_entry = ttk.Entry(self.rtu_frame, textvariable=self.baud_var, width=7)
        self.baud_entry.grid(row=0, column=4, sticky="w")

        # Баннер состояния связи с ПЛК
        self.plc_banner_label = tk.Label(outer, textvariable=self.plc_state_var,
                                         font=FONT_BANNER, bg=COLOR_UNKNOWN, fg="#ffffff",
                                         anchor="w", padx=10, pady=6)
        self.plc_banner_label.pack(fill="x", pady=(6, 1))

        # Крупные показания
        tk.Label(outer, text="Текущие показания", font=FONT_SECTION, bg=BG_COLOR,
                 fg=TEXT).pack(anchor="w", pady=(4, 0))
        measured = tk.Frame(outer, bg=BG_COLOR)
        measured.pack(fill="x")
        for column in range(3):
            measured.grid_columnconfigure(column, weight=1, uniform="measured")
        for column, key in enumerate(("co2", "chamber_temp", "env_temp")):
            param = FLOAT_BY_KEY[key]
            self._make_value_card(measured, f"{param.title}, {param.unit}",
                                  self.value_vars[key], 0, column, big=True)

        # Уставки
        tk.Label(outer, text="Уставки", font=FONT_SECTION, bg=BG_COLOR,
                 fg=TEXT).pack(anchor="w", pady=(2, 0))
        setpoints = tk.Frame(outer, bg=BG_COLOR)
        setpoints.pack(fill="x")
        for column in range(2):
            setpoints.grid_columnconfigure(column, weight=1, uniform="setpoints")
        for column, key in enumerate(("temp_setpoint", "co2_setpoint")):
            param = FLOAT_BY_KEY[key]
            self._make_value_card(setpoints, f"{param.title}, {param.unit}",
                                  self.value_vars[key], 0, column, big=False)

        # Состояние двери
        states_box = tk.LabelFrame(outer, text="Состояния", font=FONT_SECTION, bg=CARD_BG,
                                   fg=TEXT, padx=8, pady=2,
                                   highlightbackground=BORDER, highlightthickness=1)
        states_box.pack(fill="x", pady=(3, 3))
        door_cell = tk.Frame(states_box, bg=CARD_BG)
        door_cell.pack(anchor="w", padx=10)
        self.door_canvas = tk.Canvas(door_cell, width=16, height=16, bg=CARD_BG,
                                     highlightthickness=0)
        self.door_canvas.pack(side="left")
        self.door_oval = self.door_canvas.create_oval(2, 2, 14, 14, fill=COLOR_UNKNOWN, outline="")
        self.door_label = tk.Label(door_cell, textvariable=self.door_var, font=FONT_BASE,
                                   bg=CARD_BG, fg=MUTED, anchor="w")
        self.door_label.pack(side="left", padx=(6, 0))

        # Аварии
        alarm_box = tk.LabelFrame(outer, text="Аварии", font=FONT_SECTION, bg=CARD_BG,
                                  fg=TEXT, padx=8, pady=2,
                                  highlightbackground=BORDER, highlightthickness=1)
        alarm_box.pack(fill="x", pady=(3, 3))
        alarm_box.grid_columnconfigure(0, weight=1)
        alarm_box.grid_columnconfigure(1, weight=1)
        self.summary_label = tk.Label(alarm_box, textvariable=self.summary_var,
                                      font=FONT_BASE_BOLD, bg=CARD_BG, fg=MUTED,
                                      anchor="w", justify="left")
        self.summary_label.grid(row=0, column=0, columnspan=2, sticky="w", padx=10, pady=(0, 1))
        self.indicators = {}
        for index, (coil, title) in enumerate(COIL_PARAMS):
            row, column = divmod(index, 2)
            cell = tk.Frame(alarm_box, bg=CARD_BG)
            cell.grid(row=row + 1, column=column, sticky="w", padx=10, pady=0)
            canvas = tk.Canvas(cell, width=16, height=16, bg=CARD_BG, highlightthickness=0)
            canvas.pack(side="left")
            oval = canvas.create_oval(2, 2, 14, 14, fill=COLOR_UNKNOWN, outline="")
            tk.Label(cell, text=title, font=FONT_BASE, bg=CARD_BG, fg=TEXT,
                     anchor="w").pack(side="left", padx=(6, 0))
            self.indicators[coil] = (canvas, oval)

        # Диагностика
        diag_box = tk.LabelFrame(outer, text="Диагностика", font=FONT_SECTION, bg=CARD_BG,
                                 fg=TEXT, padx=8, pady=2,
                                 highlightbackground=BORDER, highlightthickness=1)
        diag_box.pack(fill="x", pady=(3, 3))
        self.diag_label = tk.Label(diag_box, textvariable=self.diag_var, font=FONT_SMALL,
                                   bg=CARD_BG, fg=MUTED, anchor="w", justify="left")
        self.diag_label.pack(anchor="w", padx=10)

        # Статусная строка
        status_box = tk.Frame(outer, bg=CARD_BG, padx=10, pady=4,
                              highlightbackground=BORDER, highlightthickness=1)
        status_box.pack(fill="x", pady=(3, 0))
        status_box.grid_columnconfigure(0, weight=1)
        status_box.grid_columnconfigure(1, weight=1)
        self.status_label = tk.Label(status_box, textvariable=self.status_var, font=FONT_STATUS,
                                     bg=CARD_BG, fg=STATUS_COLORS["idle"], anchor="w",
                                     wraplength=560, justify="left")
        self.status_label.grid(row=0, column=0, sticky="w")
        self.errors_label = tk.Label(status_box, textvariable=self.errors_var, font=FONT_BASE,
                                     bg=CARD_BG, fg=TEXT, anchor="e")
        self.errors_label.grid(row=0, column=1, sticky="e")
        self.last_poll_label = tk.Label(status_box, textvariable=self.last_poll_var,
                                        font=FONT_SMALL, bg=CARD_BG, fg=MUTED, anchor="w")
        self.last_poll_label.grid(row=1, column=0, sticky="w", pady=(4, 0))
        self.last_success_label = tk.Label(status_box, textvariable=self.last_success_var,
                                           font=FONT_SMALL, bg=CARD_BG, fg=MUTED, anchor="e")
        self.last_success_label.grid(row=1, column=1, sticky="e", pady=(4, 0))

    def _make_value_card(self, parent, title, variable, row, column, big):
        card = tk.Frame(parent, bg=CARD_BG, highlightbackground=BORDER, highlightthickness=1)
        card.grid(row=row, column=column, sticky="nsew", padx=4, pady=2)
        tk.Label(card, text=title, font=FONT_CARD_TITLE, bg=CARD_BG, fg=MUTED,
                 anchor="w").pack(anchor="w", padx=14, pady=(3, 0))
        tk.Label(card, textvariable=variable,
                 font=FONT_BIG_VALUE if big else FONT_MED_VALUE, bg=CARD_BG, fg=TEXT,
                 anchor="w").pack(anchor="w", padx=14, pady=(0, 3))

    # ----- список COM-портов -----

    def _refresh_ports(self) -> None:
        try:
            from serial.tools import list_ports
            ports = [p.device for p in list_ports.comports()]
        except Exception:
            ports = []
        unique_ports = list(dict.fromkeys(ports))
        current = self.rtu_port_var.get().strip()
        if not current:
            current = self._defaults["rtu_port"]
            self.rtu_port_var.set(current)
        if current not in unique_ports:
            unique_ports.insert(0, current)
        self.port_combo.configure(values=unique_ports)

    # ----- переключение транспорта -----

    def _on_transport_change(self) -> None:
        is_tcp = self.transport_var.get() == "tcp"
        if is_tcp:
            self.tcp_frame.grid()
            self.rtu_frame.grid_remove()
        else:
            self.tcp_frame.grid_remove()
            self.rtu_frame.grid()

    # ----- управление подключением -----

    def _set_ui_running(self, running: bool) -> None:
        state = "disabled" if running else "normal"
        self.connect_btn.configure(state=state)
        self.disconnect_btn.configure(state="normal" if running else "disabled")
        self.host_entry.configure(state=state)
        self.tcp_port_entry.configure(state=state)
        self.port_combo.configure(state="disabled" if running else "readonly")
        self.refresh_btn.configure(state=state)
        self.baud_entry.configure(state=state)
        self.slave_entry.configure(state=state)
        self.period_spin.configure(state=state)

    def _collect_config(self) -> Optional[dict]:
        try:
            slave = int(self.slave_var.get().strip())
        except ValueError:
            messagebox.showerror("Ошибка", "Некорректный Slave ID.")
            return None
        try:
            period = float(self.period_var.get().replace(",", "."))
        except ValueError:
            messagebox.showerror("Ошибка", "Некорректный период опроса.")
            return None
        if not 0.2 <= period <= 60.0:
            messagebox.showerror("Ошибка", "Период опроса должен быть от 0,2 до 60 секунд.")
            return None

        config = {
            "transport": self.transport_var.get(),
            "slave": slave,
            "timeout": self._defaults["timeout"],
            "baud": self._defaults["baud"],
            "parity": self._defaults["parity"],
            "stopbits": self._defaults["stopbits"],
            "host": self._defaults["host"],
            "port": self._defaults["port"],
            "rtu_port": self._defaults["rtu_port"],
        }
        if config["transport"] == "tcp":
            host = self.host_var.get().strip()
            try:
                port = int(self.tcp_port_var.get().strip())
            except ValueError:
                messagebox.showerror("Ошибка", "Некорректный TCP-порт.")
                return None
            if not host:
                messagebox.showerror("Ошибка", "Не указан хост.")
                return None
            config["host"], config["port"] = host, port
        else:
            rtu_port = self.rtu_port_var.get().strip()
            try:
                baud = int(self.baud_var.get().strip())
            except ValueError:
                messagebox.showerror("Ошибка", "Некорректный baud.")
                return None
            if not rtu_port:
                messagebox.showerror("Ошибка", "Не выбран COM-порт.")
                return None
            config["rtu_port"], config["baud"] = rtu_port, baud
        return config

    def _on_connect(self) -> None:
        if self._worker is not None:
            return
        config = self._collect_config()
        if config is None:
            return
        self._period = float(self.period_var.get().replace(",", "."))
        self._active_desc = describe_transport(config)

        def factory():
            return make_transport(config)

        self._worker = PollWorker(factory, self._period, self._queue)
        self._worker.start()
        self._set_ui_running(True)
        self._set_status("Подключение…", "warn")

    def _on_disconnect(self) -> None:
        if self._worker is None:
            return
        self.disconnect_btn.configure(state="disabled")
        self._set_status("Отключение…", "warn")
        self._worker.stop_event.set()

    def _on_close(self) -> None:
        self._closing = True
        if self._worker is not None:
            self._worker.stop_event.set()
            self._worker.join(timeout=3.0)
        self.root.destroy()

    # ----- обработка событий фонового потока -----

    def _drain_queue(self) -> None:
        while True:
            try:
                kind, payload = self._queue.get_nowait()
            except queue.Empty:
                break

            if kind == "snapshot" and isinstance(payload, Snapshot):
                self._handle_snapshot(payload)
            elif kind == "connected":
                self._set_status(f"Подключён: {self._active_desc}", "ok")
            elif kind == "error" and isinstance(payload, str):
                self._error_count += 1
                self._update_error_counter()
                self._set_status(f"Ошибка: {payload}", "error")
            elif kind == "stopped":
                self._worker = None
                self._active_desc = None
                self._set_ui_running(False)
                self._clear_values()
                self._set_status("Не подключено", "idle")

        if not self._closing:
            self.root.after(100, self._drain_queue)

    def _handle_snapshot(self, snap: Snapshot) -> None:
        state, banner = self._plc_link_state(snap)
        self.plc_state_var.set(banner)
        self.plc_banner_label.configure(
            bg={"bad": COLOR_ALARM, "ok": COLOR_OK}.get(state, COLOR_UNKNOWN))
        if state == "bad":
            # Нули от шлюза при недостоверных данных — не измерения.
            for variable in self.value_vars.values():
                variable.set("—")
            for coil, _ in COIL_PARAMS:
                self._set_indicator(coil, None)
            self._set_door_state(None)
            self.summary_var.set("● Нет связи с ПЛК — состояние аварий неизвестно")
            self.summary_label.configure(fg=COLOR_ALARM)
        else:
            for param in FLOAT_PARAMS:
                value = snap.values.get(param.key)
                self.value_vars[param.key].set(format_value(value, param.decimals))
            for coil, _ in COIL_PARAMS:
                self._set_indicator(coil, snap.alarms.get(coil))
            self._set_door_state(snap.door_open)
            self.summary_var.set(alarm_summary(snap))
            active = sum(1 for coil, _ in COIL_PARAMS if snap.alarms.get(coil) is True)
            if active:
                self.summary_label.configure(fg=COLOR_ALARM)
            elif any(snap.alarms.get(coil) is None for coil, _ in COIL_PARAMS):
                self.summary_label.configure(fg=MUTED)
            else:
                self.summary_label.configure(fg=COLOR_OK)

        self.diag_var.set("\n".join(diag_lines(snap)))
        self.last_poll_var.set("Последний опрос: " + _format_timestamp(snap.finished_at))

        if snap.errors:
            self._error_count += snap.errors
            self._update_error_counter()
            self._set_status(f"Ошибка чтения: не прочитано значений — {snap.errors}", "error")
        else:
            self.last_success_var.set("Последний успешный опрос: " + _format_timestamp(snap.finished_at))
            self._set_status(f"Подключён к шлюзу: {self._active_desc}", "ok")

    def _plc_link_state(self, snap: Snapshot):
        """Состояние связи с ПЛК по status_word/data_invalid шлюза."""
        word = snap.status_word
        if word is None:
            return "unknown", "СОСТОЯНИЕ ПЛК НЕИЗВЕСТНО — нет данных диагностики"
        alive = bool(word & 0x0001)
        invalid = bool(snap.data_invalid) or bool(word & 0x0002) or bool(word & 0x0080)
        if alive and not invalid:
            return "ok", "ПЛК ПОДКЛЮЧЁН — данные достоверны"
        if snap.last_error == 1 or (word & 0x0004):
            reason = "нет ответа от ПЛК"
        elif snap.last_error in (2, 3, 4):
            reason = "ошибка кадра при опросе ПЛК"
        else:
            reason = "данные устарели"
        return "bad", f"НЕТ СВЯЗИ С ПЛК — {reason}; показания недостоверны"

    def _set_indicator(self, coil: int, state: Optional[bool]) -> None:
        canvas, oval = self.indicators[coil]
        if state is None:
            color = COLOR_UNKNOWN
        elif state:
            color = COLOR_ALARM
        else:
            color = COLOR_OK
        canvas.itemconfigure(oval, fill=color)

    def _set_door_state(self, state: Optional[bool]) -> None:
        if state is None:
            self.door_canvas.itemconfigure(self.door_oval, fill=COLOR_UNKNOWN)
            self.door_var.set("Дверь: —")
            self.door_label.configure(fg=MUTED, font=FONT_BASE)
        elif state:
            self.door_canvas.itemconfigure(self.door_oval, fill=COLOR_WARN)
            self.door_var.set("Дверь: ОТКРЫТА")
            self.door_label.configure(fg=COLOR_WARN, font=FONT_BASE_BOLD)
        else:
            self.door_canvas.itemconfigure(self.door_oval, fill=COLOR_OK)
            self.door_var.set("Дверь: закрыта")
            self.door_label.configure(fg=TEXT, font=FONT_BASE)

    def _clear_values(self) -> None:
        for variable in self.value_vars.values():
            variable.set("—")
        for coil, _ in COIL_PARAMS:
            self._set_indicator(coil, None)
        self._set_door_state(None)
        self.summary_var.set("● Нет данных")
        self.summary_label.configure(fg=MUTED)
        self.diag_var.set("")
        self.plc_state_var.set("СОСТОЯНИЕ ПЛК НЕИЗВЕСТНО")
        self.plc_banner_label.configure(bg=COLOR_UNKNOWN)

    def _update_error_counter(self) -> None:
        self.errors_var.set(f"Ошибок чтения: {self._error_count}")
        self.errors_label.configure(fg=COLOR_ALARM if self._error_count else TEXT)

    def _set_status(self, text: str, kind: str) -> None:
        self.status_var.set(text)
        self.status_label.configure(fg=STATUS_COLORS.get(kind, MUTED))


def run_gui(defaults: dict) -> int:
    if tk is None or ttk is None or messagebox is None:
        print("ОШИБКА: недоступен tkinter; используйте --dump для headless-режима.")
        return 2

    root = tk.Tk()
    MonitorApp(root, defaults)

    root.update_idletasks()
    sw = root.winfo_screenwidth()
    sh = root.winfo_screenheight()
    if sys.platform == "win32":
        try:
            import ctypes
            scale = ctypes.windll.shcore.GetScaleFactorForDevice(0) / 100.0
        except Exception:
            scale = 1.0
        if scale > 0:
            sw = int(round(sw / scale))
            sh = int(round(sh / scale))

    min_w, min_h = root.tk.call("wm", "minsize", root._w)
    w = max(root.winfo_reqwidth(), min_w)
    h = max(root.winfo_reqheight(), min_h)
    if w > sw:
        w = max(min_w, min(w, sw))
    if h > sh:
        h = max(min_h, min(h, sh))
    x = max(0, min((sw - w) // 2, sw - w))
    y = 0
    root.geometry(f"{w}x{h}+{x}+{y}")

    root.mainloop()
    return 0


# ---------------------------------------------------------------------------
# Точка входа
# ---------------------------------------------------------------------------

def build_defaults(args) -> dict:
    host, port = DEFAULT_HOST, DEFAULT_TCP_PORT
    rtu_port = DEFAULT_RTU_PORT
    if args.transport == "tcp":
        host, port = parse_tcp_endpoint(args.endpoint or f"{DEFAULT_HOST}:{DEFAULT_TCP_PORT}")
    else:
        rtu_port = args.endpoint or DEFAULT_RTU_PORT
    return {
        "transport": args.transport,
        "host": host,
        "port": port,
        "rtu_port": rtu_port,
        "slave": args.slave,
        "baud": args.baud,
        "parity": args.parity,
        "stopbits": args.stopbits,
        "timeout": args.timeout,
        "period": args.period,
    }


def main(argv=None) -> int:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except Exception:
            pass

    parser = argparse.ArgumentParser(
        description="Мониторинг конвертера flexem2modbus по Modbus (TCP/RTU, только чтение).",
        epilog=(
            "Примеры:\n"
            "  python modbus_monitor_v1.py --dump --transport tcp "
            "--endpoint 192.168.1.59:1502 --slave 1\n"
            "  python modbus_monitor_v1.py --dump --transport rtu "
            "--endpoint COM20 --slave 1\n"
            "  python modbus_monitor_v1.py    # GUI (TCP по умолчанию)"
        ),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("--dump", action="store_true",
                        help="один снимок без GUI (код 0 при успехе)")
    parser.add_argument("--transport", choices=["tcp", "rtu"], default="tcp",
                        help="транспорт: tcp (MBAP) или rtu (RS485/COM); по умолчанию tcp")
    parser.add_argument("--endpoint", default=None,
                        help="tcp: host:port (по умолчанию 192.168.1.59:1502); "
                             "rtu: имя COM-порта (по умолчанию COM20)")
    parser.add_argument("--slave", type=int, default=DEFAULT_SLAVE,
                        help=f"slave/unit ID (по умолчанию {DEFAULT_SLAVE})")
    parser.add_argument("--baud", type=int, default=DEFAULT_BAUD,
                        help=f"скорость RTU (по умолчанию {DEFAULT_BAUD})")
    parser.add_argument("--parity", choices=["N", "E", "O"], default=DEFAULT_PARITY,
                        help="чётность RTU (по умолчанию N)")
    parser.add_argument("--stopbits", type=int, choices=[1, 2], default=DEFAULT_STOPBITS,
                        help="стоп-биты RTU (по умолчанию 1)")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT,
                        help=f"таймаут ответа, с (по умолчанию {DEFAULT_TIMEOUT})")
    parser.add_argument("--period", type=float, default=DEFAULT_PERIOD,
                        help=f"период опроса в GUI, с (по умолчанию {DEFAULT_PERIOD})")
    parser.add_argument("--word-order", choices=["abcd", "cdab"], default=DEFAULT_WORD_ORDER,
                        help="порядок слов float (по умолчанию abcd)")
    args = parser.parse_args(argv)

    if not 0.1 <= args.timeout <= 30.0:
        parser.error("Таймаут должен быть от 0,1 до 30 секунд.")
    if not 1 <= args.slave <= 247:
        parser.error("Slave ID должен быть от 1 до 247.")

    defaults = build_defaults(args)

    if args.dump:
        return run_dump(defaults, args.word_order)
    return run_gui(defaults)


if __name__ == "__main__":
    sys.exit(main())
