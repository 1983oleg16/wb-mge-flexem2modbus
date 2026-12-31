#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Мониторинг контроллера FLEXEM FL3-24MT-AC по внешнему RS485-порту.

Протокол FLEXEM ASCII, ТОЛЬКО ЧТЕНИЕ (команда "E"). Никакие команды записи,
перезагрузки или изменения параметров контроллера не формируются и не отправляются.

Версия 2: пакетное чтение (3 запроса вместо 23 поштучных), блок «Состояния»
(дверь M200), 16 документированных аварий, строка-сводка и легенда.

Запуск GUI:            python plc_monitor_v2.py --port COM5
Самопроверка без GUI:  python plc_monitor_v2.py --test --port COM5
"""

from __future__ import annotations

import argparse
import math
import queue
import struct
import sys
import threading
import time
from dataclasses import dataclass
from typing import Dict, Optional, Tuple

import serial
from serial.tools import list_ports

try:
    import tkinter as tk
    from tkinter import messagebox, ttk
except ImportError:  # --test должен работать и без доступного Tk
    tk = None
    messagebox = None
    ttk = None


# ---------------------------------------------------------------------------
# Параметры подключения и протокола
# ---------------------------------------------------------------------------

DEFAULT_PORT = "COM5"
BAUDRATE = 9600
DEFAULT_PERIOD = 1.0       # период опроса в GUI, с
DEFAULT_TIMEOUT = 0.2      # ожидание ответа на один запрос, с
DEFAULT_RETRIES = 1        # число повторов при ошибке (всего попыток: retries + 1)
MAX_READ_BYTES = 0x1C      # максимальное количество байт в одном запросе
STX = 0x02
ETX = 0x03


# ---------------------------------------------------------------------------
# Протокол: кадр, контрольная сумма, чтение байт
# ---------------------------------------------------------------------------

def calc_checksum(body: str) -> int:
    """Контрольная сумма: (сумма ASCII-кодов тела + 3) mod 256."""
    total = 3
    for ch in body:
        total += ord(ch)
    return total & 0xFF


def checksum_hex(body: str) -> str:
    """Контрольная сумма тела в виде двух заглавных hex-цифр."""
    return f"{calc_checksum(body):02X}"


def build_frame(body: str) -> bytes:
    """Собрать кадр: STX + ASCII-тело + ETX + 2 ASCII-символа КС."""
    return (
        bytes([STX])
        + body.encode("ascii")
        + bytes([ETX])
        + checksum_hex(body).encode("ascii")
    )


def _frame_ready(raw: bytes) -> bool:
    """Есть ли в буфере полный кадр (STX ... ETX + 2 символа КС)."""
    stx = raw.find(bytes([STX]))
    if stx < 0:
        return False
    etx = raw.find(bytes([ETX]), stx + 1)
    return etx >= 0 and len(raw) >= etx + 3


def parse_response(raw: bytes, expected_count: int) -> Optional[bytes]:
    """
    Разобрать ответ: найти STX/ETX, проверить КС и декодировать hex-данные.
    Возвращает байты данных или None, если кадр битый/неполный.
    """
    stx = raw.find(bytes([STX]))
    if stx < 0:
        return None
    etx = raw.find(bytes([ETX]), stx + 1)
    if etx < 0 or len(raw) < etx + 3:
        return None

    data_ascii = raw[stx + 1:etx]
    cks_ascii = raw[etx + 1:etx + 3]

    try:
        data_text = data_ascii.decode("ascii")
        cks_text = cks_ascii.decode("ascii")
    except UnicodeDecodeError:
        return None

    # В ответе должно быть ровно expected_count байт (по 2 hex-символа на байт)
    if len(data_text) != expected_count * 2:
        return None

    # Контрольная сумма ответа считается по той же формуле, что и для запроса
    if cks_text.upper() != checksum_hex(data_text):
        return None

    try:
        data = bytes.fromhex(data_text)
    except ValueError:
        return None

    if len(data) != expected_count:
        return None
    return data


def open_serial(port_name: str) -> serial.Serial:
    """Открыть последовательный порт 9600 8N1 с коротким таймаутом чтения."""
    port = serial.Serial()
    port.port = port_name
    port.baudrate = BAUDRATE
    port.bytesize = serial.EIGHTBITS
    port.parity = serial.PARITY_NONE
    port.stopbits = serial.STOPBITS_ONE
    port.timeout = 0.05        # короткий таймаут для итеративного ожидания кадра
    port.write_timeout = 1.0
    port.open()
    try:
        port.reset_input_buffer()
    except serial.SerialException:
        pass
    return port


def _exchange(port: serial.Serial, body: str, timeout: float) -> bytes:
    """Очистить входной буфер, отправить кадр и принять ответ до таймаута."""
    # Перед каждым запросом убираем возможный мусор из входного буфера
    port.reset_input_buffer()
    port.write(build_frame(body))

    deadline = time.monotonic() + timeout
    raw = bytearray()
    while time.monotonic() < deadline:
        chunk = port.read(port.in_waiting or 1)
        if chunk:
            raw.extend(chunk)
            if _frame_ready(bytes(raw)):
                break
    return bytes(raw)


def read_bytes(
    port: serial.Serial,
    address: int,
    count: int = 1,
    timeout: float = DEFAULT_TIMEOUT,
    retries: int = DEFAULT_RETRIES,
) -> Optional[bytes]:
    """
    Прочитать count байт с 24-битного байтового адреса командой "E".
    Возвращает bytes или None, если ответ не получен/кадр битый.
    Исключения уровня порта (обрыв связи) пробрасываются вызывающему коду.
    """
    if not 0 <= address <= 0xFFFFFF:
        raise ValueError("Адрес вне 24-битного диапазона")
    if not 1 <= count <= MAX_READ_BYTES:
        raise ValueError("Некорректное количество байт для чтения")

    # Тело запроса: E + 6 hex-цифр адреса (заглавные) + 2 hex-цифры количества
    body = f"E{address:06X}{count:02X}"

    for attempt in range(retries + 1):
        raw = _exchange(port, body, timeout)
        data = parse_response(raw, count)
        if data is not None:
            return data
        if attempt < retries:
            time.sleep(0.01)
    return None


# ---------------------------------------------------------------------------
# Карта переменных контроллера
# ---------------------------------------------------------------------------

def d_byte_address(register: int) -> int:
    """Байтовый адрес D-регистра: 0x4000 + 2*N."""
    return 0x4000 + 2 * register


@dataclass(frozen=True)
class FloatParam:
    """Величина float32 (4 байта = 2 D-регистра)."""
    key: str
    title: str
    d_register: int
    unit: str
    decimals: int
    is_setpoint: bool = False

    @property
    def byte_address(self) -> int:
        return d_byte_address(self.d_register)


@dataclass(frozen=True)
class BitParam:
    """Дискретный сигнал: байтовый адрес, номер бита и подпись."""
    key: str
    title: str
    m_bit: int
    byte_address: int
    bit: int
    coil: Optional[int] = None


# Порядок величин: сначала измеренные значения, затем уставки
FLOAT_PARAMS = (
    FloatParam("co2", "Концентрация CO₂", 24, "%", 2),
    FloatParam("chamber_temp", "Температура камеры", 36, "°C", 1),
    FloatParam("env_temp", "Температура окружающей среды", 34, "°C", 1),
    FloatParam("temp_setpoint", "Уставка температуры", 210, "°C", 1, is_setpoint=True),
    FloatParam("co2_setpoint", "Уставка CO₂", 218, "%", 1, is_setpoint=True),
)

# 16 документированных аварий (M200 и M72 в этот список не входят).
# M-биты упакованы с адреса 0x0000: байтовый адрес = M//8, номер бита = M%8.
# Например: M300 -> байт 0x0025 (37), бит 4; M400 -> байт 0x0032, бит 0.
BIT_PARAMS = (
    BitParam("m300", "Авария двери", 300, 0x0025, 4, 2301),
    BitParam("m304", "Перегрев нагревателя двери", 304, 0x0026, 0, 2305),
    BitParam("m310", "Пустой баллон CO₂", 310, 0x0026, 6, 2311),
    BitParam("m311", "Ресурс УФ-лампы", 311, 0x0026, 7, 2312),
    BitParam("m320", "Неисправность датчика CO₂", 320, 0x0028, 0, 2321),
    BitParam("m331", "Неисправность датчика температуры камеры", 331, 0x0029, 3, 2332),
    BitParam("m332", "Неисправность датчика перегрева", 332, 0x0029, 4, 2333),
    BitParam("m333", "Неисправность датчика температуры среды", 333, 0x0029, 5, 2334),
    BitParam("m341", "Обрыв нагревателя основной цепи", 341, 0x002A, 5, 2342),
    BitParam("m342", "Обрыв нагревателя двери", 342, 0x002A, 6, 2343),
    BitParam("m343", "Обрыв нижнего нагревателя", 343, 0x002A, 7, 2344),
    BitParam("m360", "Температура камеры выше верхнего предела", 360, 0x002D, 0, 2361),
    BitParam("m362", "Перегрев камеры", 362, 0x002D, 2, 2363),
    BitParam("m363", "Температура камеры ниже нижнего предела", 363, 0x002D, 3, 2364),
    BitParam("m400", "Низкий уровень CO₂", 400, 0x0032, 0, 2401),
    BitParam("m402", "Высокий уровень CO₂", 402, 0x0032, 2, 2403),
)

# Состояние двери: M200 -> байт 0x0019, бит 0. Это не авария, а состояние.
DOOR_PARAM = BitParam("m200", "Дверь открыта", 200, 0x0019, 0, None)

FLOAT_BY_KEY = {p.key: p for p in FLOAT_PARAMS}
BIT_BY_KEY = {p.key: p for p in BIT_PARAMS}
TOTAL_SIGNALS = len(FLOAT_PARAMS) + len(BIT_PARAMS) + 1  # + состояние двери


# ---------------------------------------------------------------------------
# Пакетное чтение: 3 запроса вместо 23 поштучных
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class FloatBatch:
    """Пакетный запрос группы float32: байты плюс смещения величин внутри."""
    title: str
    address: int
    count: int
    items: Tuple[Tuple[str, int], ...]  # (key, смещение в байтах)


# Измеряемые величины: 0x4030..0x404B (28 байт): D24, D34, D36
MEASURED_BATCH = FloatBatch(
    "Измеряемые величины",
    0x4030,
    28,
    (("co2", 0x00), ("env_temp", 0x14), ("chamber_temp", 0x18)),
)
# Уставки: 0x41A4..0x41B7 (20 байт): D210, D218
SETPOINT_BATCH = FloatBatch(
    "Уставки",
    0x41A4,
    20,
    (("temp_setpoint", 0x00), ("co2_setpoint", 0x10)),
)
FLOAT_BATCHES = (MEASURED_BATCH, SETPOINT_BATCH)

# Дискретные: 0x0019..0x0032 включительно = 26 байт: M200 + все 16 аварий
DISCRETE_BATCH_ADDRESS = 0x0019
DISCRETE_BATCH_COUNT = 0x1A


# ---------------------------------------------------------------------------
# Чтение всех величин
# ---------------------------------------------------------------------------

@dataclass
class Snapshot:
    """Результат одного цикла опроса."""
    values: Dict[str, Optional[float]]
    states: Dict[str, Optional[bool]]
    door_open: Optional[bool]
    errors: int
    finished_at: float

    @property
    def all_ok(self) -> bool:
        return self.errors == 0


def read_float32(
    port: serial.Serial,
    address: int,
    timeout: float = DEFAULT_TIMEOUT,
    retries: int = DEFAULT_RETRIES,
) -> Optional[float]:
    """Прочитать float32 little-endian (4 байта)."""
    data = read_bytes(port, address, 4, timeout=timeout, retries=retries)
    if data is None:
        return None
    value = struct.unpack("<f", data)[0]
    if not math.isfinite(value):
        return None
    return value


def read_bit(
    port: serial.Serial,
    byte_address: int,
    bit: int,
    timeout: float = DEFAULT_TIMEOUT,
    retries: int = DEFAULT_RETRIES,
) -> Optional[bool]:
    """Прочитать один байт и вернуть значение указанного бита."""
    data = read_bytes(port, byte_address, 1, timeout=timeout, retries=retries)
    if data is None:
        return None
    return bool(data[0] & (1 << bit))


def read_all(
    port: serial.Serial,
    timeout: float = DEFAULT_TIMEOUT,
    retries: int = DEFAULT_RETRIES,
    stop_event: Optional[threading.Event] = None,
) -> Optional[Snapshot]:
    """
    Один цикл чтения: 2 пакета float (28 + 20 байт) и 1 пакет дискретных
    (26 байт, 0x0019..0x0032). Возвращает Snapshot либо None, если опрос
    прерван запросом остановки.
    """
    values: Dict[str, Optional[float]] = {p.key: None for p in FLOAT_PARAMS}
    states: Dict[str, Optional[bool]] = {p.key: None for p in BIT_PARAMS}
    door_open: Optional[bool] = None
    errors = 0

    for batch in FLOAT_BATCHES:
        if stop_event is not None and stop_event.is_set():
            return None
        data = read_bytes(
            port, batch.address, batch.count, timeout=timeout, retries=retries
        )
        if data is None:
            # Пакет не прочитан: все его (не-)значения считаем ошибкой
            errors += len(batch.items)
            continue
        for key, offset in batch.items:
            value = struct.unpack_from("<f", data, offset)[0]
            if not math.isfinite(value):
                errors += 1
                continue
            values[key] = value

    if stop_event is not None and stop_event.is_set():
        return None
    discrete = read_bytes(
        port,
        DISCRETE_BATCH_ADDRESS,
        DISCRETE_BATCH_COUNT,
        timeout=timeout,
        retries=retries,
    )
    if discrete is None:
        errors += len(BIT_PARAMS) + 1
    else:
        for param in BIT_PARAMS:
            offset = param.byte_address - DISCRETE_BATCH_ADDRESS
            if 0 <= offset < len(discrete):
                states[param.key] = bool(discrete[offset] & (1 << param.bit))
        door_offset = DOOR_PARAM.byte_address - DISCRETE_BATCH_ADDRESS
        if 0 <= door_offset < len(discrete):
            door_open = bool(discrete[door_offset] & (1 << DOOR_PARAM.bit))

    return Snapshot(
        values=values,
        states=states,
        door_open=door_open,
        errors=errors,
        finished_at=time.time(),
    )


# ---------------------------------------------------------------------------
# Поток фонового опроса
# ---------------------------------------------------------------------------

class PollWorker(threading.Thread):
    """
    Фоновый поток: открывает порт, циклически читает значения и складывает
    события в очередь. GUI обновляется только через очередь и root.after.
    """

    def __init__(
        self,
        port_name: str,
        period: float,
        timeout: float,
        retries: int,
        out_queue: "queue.Queue[Tuple[str, object]]",
    ) -> None:
        super().__init__(name="plc-poll", daemon=True)
        self.port_name = port_name
        self.period = period
        self.timeout = timeout
        self.retries = retries
        self.out_queue = out_queue
        self.stop_event = threading.Event()

    def run(self) -> None:
        port: Optional[serial.Serial] = None
        try:
            while not self.stop_event.is_set():
                # При отсутствии соединения пытаемся открыть порт снова и снова
                if port is None:
                    try:
                        port = open_serial(self.port_name)
                    except Exception as exc:  # обрыв/нет порта — не падаем
                        self.out_queue.put(
                            ("error", f"Не удалось открыть порт {self.port_name}: {exc}")
                        )
                        self.stop_event.wait(min(max(self.period, 1.0), 5.0))
                        continue
                    self.out_queue.put(("connected", self.port_name))

                started = time.monotonic()
                try:
                    snapshot = read_all(
                        port,
                        timeout=self.timeout,
                        retries=self.retries,
                        stop_event=self.stop_event,
                    )
                except serial.SerialException as exc:
                    # Связь потеряна: закрываем порт и пробуем открыть заново
                    self.out_queue.put(("error", f"Обрыв связи: {exc}"))
                    try:
                        port.close()
                    except Exception:
                        pass
                    port = None
                    self.stop_event.wait(max(0.3, self.period))
                    continue
                except Exception as exc:  # прочие ошибки не должны ронять поток
                    self.out_queue.put(("error", f"Ошибка опроса: {exc}"))
                else:
                    if snapshot is not None:
                        self.out_queue.put(("snapshot", snapshot))

                # Период между началами циклов; если опрос дольше периода,
                # следующая попытка начнётся сразу.
                elapsed = time.monotonic() - started
                self.stop_event.wait(max(0.05, self.period - elapsed))
        finally:
            if port is not None:
                try:
                    port.close()
                except Exception:
                    pass
            self.out_queue.put(("stopped", None))


# ---------------------------------------------------------------------------
# Самопроверка без GUI
# ---------------------------------------------------------------------------

def format_value(value: Optional[float], decimals: int) -> str:
    """Форматирование значения; для отсутствующего — прочерк."""
    if value is None:
        return "—"
    text = f"{value:.{decimals}f}"
    if text in ("-0.0", "-0.00"):
        text = text[1:]
    return text


def _format_timestamp(ts: float) -> str:
    return time.strftime("%d.%m.%Y %H:%M:%S", time.localtime(ts))


def run_test(port_name: str, timeout: float, retries: int) -> int:
    """Один цикл чтения всех значений с печатью в консоль."""
    print("=== Самопроверка FLEXEM FL3-24MT-AC (только чтение) ===")
    print(f"Порт: {port_name}, {BAUDRATE} 8N1, таймаут {timeout:.2f} с, "
          f"повторов {retries}")
    print("КС тела E00000901 (эталон read_bytes.ps1):", checksum_hex("E00000901"))
    print("Пакетные запросы цикла:")
    for batch in FLOAT_BATCHES:
        print(
            f"  {batch.title}: 0x{batch.address:06X}, {batch.count} байт — "
            + ", ".join(f"{key}@+0x{offset:02X}" for key, offset in batch.items)
        )
    print(
        f"  Дискретные: 0x{DISCRETE_BATCH_ADDRESS:06X}, {DISCRETE_BATCH_COUNT} байт "
        f"(M200 + 16 аварий, до 0x{DISCRETE_BATCH_ADDRESS + DISCRETE_BATCH_COUNT - 1:04X})"
    )
    print()

    try:
        port = open_serial(port_name)
    except Exception as exc:
        print(f"ОШИБКА: не удалось открыть порт {port_name}: {exc}")
        return 2

    try:
        snapshot = read_all(port, timeout=timeout, retries=retries)
    except Exception as exc:
        print(f"ОШИБКА: сбой обмена с контроллером: {exc}")
        return 2
    finally:
        try:
            port.close()
        except Exception:
            pass

    if snapshot is None:
        print("ОШИБКА: цикл чтения прерван")
        return 2

    print("Измеряемые величины:")
    for param in FLOAT_PARAMS:
        if param.is_setpoint:
            continue
        value = snapshot.values.get(param.key)
        print(
            f"  D{param.d_register} (0x{param.byte_address:06X}): "
            f"{format_value(value, param.decimals)} {param.unit} — {param.title}"
        )
    print()
    print("Уставки:")
    for param in FLOAT_PARAMS:
        if not param.is_setpoint:
            continue
        value = snapshot.values.get(param.key)
        print(
            f"  D{param.d_register} (0x{param.byte_address:06X}): "
            f"{format_value(value, param.decimals)} {param.unit} — {param.title}"
        )
    print()
    print("Состояние двери:")
    if snapshot.door_open is None:
        door_text = "— (не прочитано)"
    elif snapshot.door_open:
        door_text = "1 — ОТКРЫТА"
    else:
        door_text = "0 — закрыта"
    print(
        f"  M{DOOR_PARAM.m_bit} (байт 0x{DOOR_PARAM.byte_address:04X}, "
        f"бит {DOOR_PARAM.bit}): {door_text} — {DOOR_PARAM.title}"
    )
    print()
    print("Аварии (1 — активно, 0 — норма):")
    for param in BIT_PARAMS:
        state = snapshot.states.get(param.key)
        if state is None:
            text = "— (не прочитано)"
        elif state:
            text = "1 — АКТИВНО"
        else:
            text = "0 — норма"
        coil = f", coil {param.coil}" if param.coil is not None else ""
        print(
            f"  M{param.m_bit} (байт 0x{param.byte_address:04X}, бит {param.bit}{coil}): "
            f"{text} — {param.title}"
        )

    floats_ok = sum(v is not None for v in snapshot.values.values())
    bits_ok = sum(v is not None for v in snapshot.states.values())
    print()
    print(
        f"Итог: прочитано {floats_ok} из {len(FLOAT_PARAMS)} float-значений, "
        f"{bits_ok} из {len(BIT_PARAMS)} аварий, дверь: "
        + ("—" if snapshot.door_open is None else ("ОТКРЫТА" if snapshot.door_open else "закрыта"))
        + "."
    )
    if snapshot.errors:
        print(f"Ошибок чтения: {snapshot.errors}")
    print(f"Время цикла: {_format_timestamp(snapshot.finished_at)}")

    if (
        floats_ok == len(FLOAT_PARAMS)
        and bits_ok == len(BIT_PARAMS)
        and snapshot.door_open is not None
        and snapshot.errors == 0
    ):
        print("РЕЗУЛЬТАТ: УСПЕХ")
        return 0
    print("РЕЗУЛЬТАТ: ОШИБКА (прочитаны не все значения)")
    return 1


# ---------------------------------------------------------------------------
# Графический интерфейс
# ---------------------------------------------------------------------------

# Цветовая схема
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

# Максимальная длина строки-сводки по авариям (чтобы не ломать ширину окна)
SUMMARY_MAX_CHARS = 92

STATUS_COLORS = {
    "idle": MUTED,
    "ok": COLOR_OK,
    "error": COLOR_ALARM,
    "warn": COLOR_WARN,
}


def format_alarm_summary(active_titles: Tuple[str, ...] | list[str]) -> str:
    """Строка-сводка по активным авариям с обрезкой по длине."""
    if not active_titles:
        return "● Аварий нет"
    prefix = f"● Активно: {len(active_titles)} — "
    text = prefix
    for index, title in enumerate(active_titles):
        piece = f"«{title}»"
        separator = ", " if index else ""
        if len(text) + len(separator) + len(piece) > SUMMARY_MAX_CHARS:
            return text.rstrip() + "…"
        text += separator + piece
    return text


class PlcMonitorApp:
    """Окно мониторинга. Опрос выполняется в PollWorker."""

    def __init__(self, root: "tk.Tk", default_port: str, default_period: float) -> None:
        self.root = root
        self._queue: "queue.Queue[Tuple[str, object]]" = queue.Queue()
        self._worker: Optional[PollWorker] = None
        self._active_port: Optional[str] = None
        self._period = default_period
        self._error_count = 0
        self._closing = False

        self.port_var = tk.StringVar(master=root, value=default_port)
        self.period_var = tk.StringVar(master=root, value=f"{default_period:g}")
        self.status_var = tk.StringVar(master=root, value="Не подключено")
        self.last_poll_var = tk.StringVar(master=root, value="Последний опрос: —")
        self.last_success_var = tk.StringVar(master=root, value="Последний успешный опрос: —")
        self.errors_var = tk.StringVar(master=root, value="Ошибок чтения: 0")
        self.door_var = tk.StringVar(master=root, value="Дверь: —")
        self.summary_var = tk.StringVar(master=root, value="● Нет данных")

        # Строковые переменные для всех отображаемых float-значений
        self.value_vars: Dict[str, "tk.StringVar"] = {
            p.key: tk.StringVar(master=root, value="—") for p in FLOAT_PARAMS
        }

        self._build_ui()
        self._refresh_ports()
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

        self.root.title("Мониторинг FLEXEM FL3-24MT-AC — только чтение")
        self.root.configure(bg=BG_COLOR)
        self.root.minsize(900, 600)

        outer = tk.Frame(self.root, bg=BG_COLOR, padx=10, pady=4)
        outer.pack(fill="both", expand=True)

        # Панель управления
        controls = ttk.Frame(outer)
        controls.pack(fill="x")

        ttk.Label(controls, text="Порт RS485:").grid(row=0, column=0, sticky="w")
        self.port_combo = ttk.Combobox(
            controls,
            textvariable=self.port_var,
            state="readonly",
            width=10,
            values=(),
            postcommand=self._refresh_ports,
        )
        self.port_combo.grid(row=0, column=1, padx=(6, 6), sticky="w")

        self.refresh_btn = ttk.Button(
            controls, text="Обновить", width=11, command=self._refresh_ports
        )
        self.refresh_btn.grid(row=0, column=2, sticky="w")

        ttk.Label(controls, text="Период опроса, с:").grid(
            row=0, column=3, padx=(22, 6), sticky="w"
        )
        self.period_spin = ttk.Spinbox(
            controls,
            from_=0.2,
            to=60.0,
            increment=0.1,
            width=6,
            textvariable=self.period_var,
        )
        self.period_spin.grid(row=0, column=4, sticky="w")

        self.connect_btn = ttk.Button(
            controls, text="Подключить", width=14, command=self._on_connect
        )
        self.connect_btn.grid(row=0, column=5, padx=(22, 6), sticky="w")

        self.disconnect_btn = ttk.Button(
            controls, text="Отключить", width=14, command=self._on_disconnect
        )
        self.disconnect_btn.grid(row=0, column=6, sticky="w")
        controls.grid_columnconfigure(7, weight=1)

        # Крупные показания измеряемых величин
        tk.Label(
            outer, text="Текущие показания", font=FONT_SECTION, bg=BG_COLOR, fg=TEXT
        ).pack(anchor="w", pady=(4, 0))

        measured = tk.Frame(outer, bg=BG_COLOR)
        measured.pack(fill="x")
        for column in range(3):
            measured.grid_columnconfigure(column, weight=1, uniform="measured")

        big_keys = ("co2", "chamber_temp", "env_temp")
        for column, key in enumerate(big_keys):
            param = FLOAT_BY_KEY[key]
            self._make_value_card(
                measured,
                f"{param.title}, {param.unit}",
                self.value_vars[key],
                row=0,
                column=column,
                big=True,
            )

        # Уставки рядом
        tk.Label(
            outer, text="Уставки", font=FONT_SECTION, bg=BG_COLOR, fg=TEXT
        ).pack(anchor="w", pady=(2, 0))

        setpoints = tk.Frame(outer, bg=BG_COLOR)
        setpoints.pack(fill="x")
        for column in range(2):
            setpoints.grid_columnconfigure(column, weight=1, uniform="setpoints")

        for column, key in enumerate(("temp_setpoint", "co2_setpoint")):
            param = FLOAT_BY_KEY[key]
            self._make_value_card(
                setpoints,
                f"{param.title}, {param.unit}",
                self.value_vars[key],
                row=0,
                column=column,
                big=False,
            )

        # Состояния (отдельно от аварий): одна строка «кружок + текст»
        states_box = tk.LabelFrame(
            outer,
            text="Состояния",
            font=FONT_SECTION,
            bg=CARD_BG,
            fg=TEXT,
            padx=8,
            pady=2,
            highlightbackground=BORDER,
            highlightthickness=1,
        )
        states_box.pack(fill="x", pady=(3, 3))

        door_cell = tk.Frame(states_box, bg=CARD_BG)
        door_cell.pack(anchor="w", padx=10)
        self.door_canvas = tk.Canvas(
            door_cell, width=16, height=16, bg=CARD_BG, highlightthickness=0
        )
        self.door_canvas.pack(side="left")
        self.door_oval = self.door_canvas.create_oval(
            2, 2, 14, 14, fill=COLOR_UNKNOWN, outline=""
        )
        self.door_label = tk.Label(
            door_cell,
            textvariable=self.door_var,
            font=FONT_BASE,
            bg=CARD_BG,
            fg=MUTED,
            anchor="w",
        )
        self.door_label.pack(side="left", padx=(6, 0))

        # Аварии: сводка, 16 сигналов в две колонки, легенда
        alarm_box = tk.LabelFrame(
            outer,
            text="Аварии",
            font=FONT_SECTION,
            bg=CARD_BG,
            fg=TEXT,
            padx=8,
            pady=2,
            highlightbackground=BORDER,
            highlightthickness=1,
        )
        alarm_box.pack(fill="both", expand=True, pady=(3, 3))
        alarm_box.grid_columnconfigure(0, weight=1)
        alarm_box.grid_columnconfigure(1, weight=1)

        self.summary_label = tk.Label(
            alarm_box,
            textvariable=self.summary_var,
            font=FONT_BASE_BOLD,
            bg=CARD_BG,
            fg=MUTED,
            anchor="w",
            justify="left",
        )
        self.summary_label.grid(
            row=0, column=0, columnspan=2, sticky="w", padx=10, pady=(0, 1)
        )

        self.indicators: Dict[str, Tuple["tk.Canvas", int]] = {}
        for index, param in enumerate(BIT_PARAMS):
            row, column = divmod(index, 2)
            cell = tk.Frame(alarm_box, bg=CARD_BG)
            cell.grid(row=row + 1, column=column, sticky="w", padx=10, pady=0)
            canvas = tk.Canvas(
                cell, width=16, height=16, bg=CARD_BG, highlightthickness=0
            )
            canvas.pack(side="left")
            oval = canvas.create_oval(2, 2, 14, 14, fill=COLOR_UNKNOWN, outline="")
            tk.Label(
                cell, text=param.title, font=FONT_BASE, bg=CARD_BG, fg=TEXT, anchor="w"
            ).pack(side="left", padx=(6, 0))
            self.indicators[param.key] = (canvas, oval)

        tk.Label(
            alarm_box,
            text="Зелёный — норма,  жёлтый — состояние,  красный — авария,  "
                 "серый — нет данных",
            font=FONT_SMALL,
            bg=CARD_BG,
            fg=MUTED,
        ).grid(row=9, column=0, columnspan=2, sticky="w", padx=10, pady=(2, 0))

        # Статусная строка, метка успешного чтения и счётчик ошибок
        status_box = tk.Frame(
            outer,
            bg=CARD_BG,
            padx=10,
            pady=4,
            highlightbackground=BORDER,
            highlightthickness=1,
        )
        # Панель статуса резервирует место у нижнего края ДО панели аварий:
        # иначе expand=True у панели аварий выдавливает статус за край окна.
        status_box.pack(side="bottom", fill="x", before=alarm_box)
        alarm_box.pack_configure(side="top", fill="both", expand=True)
        status_box.grid_columnconfigure(0, weight=1)
        status_box.grid_columnconfigure(1, weight=1)

        self.status_label = tk.Label(
            status_box,
            textvariable=self.status_var,
            font=FONT_STATUS,
            bg=CARD_BG,
            fg=STATUS_COLORS["idle"],
            anchor="w",
            wraplength=560,
            justify="left",
        )
        self.status_label.grid(row=0, column=0, sticky="w")

        self.errors_label = tk.Label(
            status_box,
            textvariable=self.errors_var,
            font=FONT_BASE,
            bg=CARD_BG,
            fg=TEXT,
            anchor="e",
        )
        self.errors_label.grid(row=0, column=1, sticky="e")

        self.last_poll_label = tk.Label(
            status_box,
            textvariable=self.last_poll_var,
            font=FONT_SMALL,
            bg=CARD_BG,
            fg=MUTED,
            anchor="w",
        )
        self.last_poll_label.grid(row=1, column=0, sticky="w", pady=(4, 0))

        self.last_success_label = tk.Label(
            status_box,
            textvariable=self.last_success_var,
            font=FONT_SMALL,
            bg=CARD_BG,
            fg=MUTED,
            anchor="e",
        )
        self.last_success_label.grid(row=1, column=1, sticky="e", pady=(4, 0))

    def _make_value_card(
        self,
        parent: "tk.Frame",
        title: str,
        variable: "tk.StringVar",
        row: int,
        column: int,
        big: bool,
    ) -> None:
        card = tk.Frame(
            parent,
            bg=CARD_BG,
            highlightbackground=BORDER,
            highlightthickness=1,
        )
        card.grid(row=row, column=column, sticky="nsew", padx=4, pady=2)
        tk.Label(
            card, text=title, font=FONT_CARD_TITLE, bg=CARD_BG, fg=MUTED, anchor="w"
        ).pack(anchor="w", padx=14, pady=(3, 0))
        tk.Label(
            card,
            textvariable=variable,
            font=FONT_BIG_VALUE if big else FONT_MED_VALUE,
            bg=CARD_BG,
            fg=TEXT,
            anchor="w",
        ).pack(anchor="w", padx=14, pady=(0, 3))

    # ----- список портов -----

    def _refresh_ports(self) -> None:
        """Обновить список COM-портов, сохранив текущий выбор."""
        try:
            ports = [p.device for p in list_ports.comports()]
        except Exception:
            ports = []

        # Убираем дубли, сохраняя порядок
        unique_ports = list(dict.fromkeys(ports))

        current = self.port_var.get().strip()
        if not current:
            current = DEFAULT_PORT
            self.port_var.set(current)
        if current not in unique_ports:
            unique_ports.insert(0, current)
        self.port_combo.configure(values=unique_ports)

    # ----- управление подключением -----

    def _set_ui_running(self, running: bool) -> None:
        if running:
            self.connect_btn.configure(state="disabled")
            self.disconnect_btn.configure(state="normal")
            self.port_combo.configure(state="disabled")
            self.refresh_btn.configure(state="disabled")
            self.period_spin.configure(state="disabled")
        else:
            self.connect_btn.configure(state="normal")
            self.disconnect_btn.configure(state="disabled")
            self.port_combo.configure(state="readonly")
            self.refresh_btn.configure(state="normal")
            self.period_spin.configure(state="normal")

    def _on_connect(self) -> None:
        if self._worker is not None:
            return

        port_name = self.port_var.get().strip()
        if not port_name:
            messagebox.showerror("Ошибка", "Не выбран COM-порт.")
            return

        try:
            period = float(self.period_var.get().replace(",", "."))
        except ValueError:
            messagebox.showerror("Ошибка", "Некорректный период опроса.")
            return
        if not 0.2 <= period <= 60.0:
            messagebox.showerror(
                "Ошибка", "Период опроса должен быть от 0,2 до 60 секунд."
            )
            return

        self._period = period
        self._worker = PollWorker(
            port_name=port_name,
            period=period,
            timeout=DEFAULT_TIMEOUT,
            retries=DEFAULT_RETRIES,
            out_queue=self._queue,
        )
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
        """Периодически забирать события потока через root.after."""
        while True:
            try:
                kind, payload = self._queue.get_nowait()
            except queue.Empty:
                break

            if kind == "snapshot" and isinstance(payload, Snapshot):
                self._handle_snapshot(payload)
            elif kind == "connected" and isinstance(payload, str):
                self._active_port = payload
                self._set_status(f"Подключён: {payload}", "ok")
            elif kind == "error" and isinstance(payload, str):
                self._error_count += 1
                self._update_error_counter()
                self._set_status(f"Ошибка: {payload}", "error")
            elif kind == "stopped":
                self._worker = None
                self._active_port = None
                self._set_ui_running(False)
                self._clear_values()
                self._set_status("Не подключено", "idle")

        if not self._closing:
            self.root.after(100, self._drain_queue)

    def _handle_snapshot(self, snapshot: Snapshot) -> None:
        # Значения float
        for param in FLOAT_PARAMS:
            value = snapshot.values.get(param.key)
            self.value_vars[param.key].set(format_value(value, param.decimals))

        # Дискретные индикаторы аварий
        for param in BIT_PARAMS:
            state = snapshot.states.get(param.key)
            self._set_indicator(param.key, state)

        # Состояние двери и строка-сводка по авариям
        self._set_door_state(snapshot.door_open)
        self._update_alarm_summary(snapshot.states)

        self.last_poll_var.set(
            "Последний опрос: " + _format_timestamp(snapshot.finished_at)
        )

        if snapshot.errors:
            self._error_count += snapshot.errors
            self._update_error_counter()
            self._set_status(
                f"Ошибка чтения: не прочитано значений — {snapshot.errors} "
                f"из {TOTAL_SIGNALS}",
                "error",
            )
        else:
            self.last_success_var.set(
                "Последний успешный опрос: " + _format_timestamp(snapshot.finished_at)
            )
            port = self._active_port or self.port_var.get()
            self._set_status(f"Подключён: {port}", "ok")

    def _set_indicator(self, key: str, state: Optional[bool]) -> None:
        canvas, oval = self.indicators[key]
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
            self.door_canvas.itemconfigure(self.door_oval, fill=COLOR_UNKNOWN)
            self.door_var.set("Дверь: закрыта")
            self.door_label.configure(fg=TEXT, font=FONT_BASE)

    def _update_alarm_summary(self, states: Dict[str, Optional[bool]]) -> None:
        active = [p.title for p in BIT_PARAMS if states.get(p.key) is True]
        if active:
            self.summary_var.set(format_alarm_summary(active))
            self.summary_label.configure(fg=COLOR_ALARM)
        elif any(states.get(p.key) is None for p in BIT_PARAMS):
            self.summary_var.set("● Нет данных")
            self.summary_label.configure(fg=MUTED)
        else:
            self.summary_var.set(format_alarm_summary([]))
            self.summary_label.configure(fg=COLOR_OK)

    def _clear_values(self) -> None:
        for variable in self.value_vars.values():
            variable.set("—")
        for param in BIT_PARAMS:
            self._set_indicator(param.key, None)
        self._set_door_state(None)
        self.summary_var.set("● Нет данных")
        self.summary_label.configure(fg=MUTED)

    def _update_error_counter(self) -> None:
        self.errors_var.set(f"Ошибок чтения: {self._error_count}")
        self.errors_label.configure(fg=COLOR_ALARM if self._error_count else TEXT)

    def _set_status(self, text: str, kind: str) -> None:
        self.status_var.set(text)
        self.status_label.configure(fg=STATUS_COLORS.get(kind, MUTED))


def run_gui(default_port: str, default_period: float) -> int:
    if tk is None or ttk is None or messagebox is None:
        print("ОШИБКА: недоступен tkinter; запустите программу с ключом --test.")
        return 2

    root = tk.Tk()
    PlcMonitorApp(root, default_port, default_period)

    # Позиционирование окна: Tk по умолчанию ставит окно примерно в (234, 234)
    # физических пикселей, из-за чего при масштабе 150% низ окна уходит за экран.
    root.update_idletasks()
    sw = root.winfo_screenwidth()
    sh = root.winfo_screenheight()

    # На Windows winfo_screenwidth/height могут вернуть физические пиксели,
    # тогда как geometry() и размеры Tk-виджетов задаются в условных единицах
    # с учётом масштаба экрана (150% -> 1.5). Приводим экран к единицам окна.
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
    # Верхняя привязка: окно гарантированно не уйдёт за нижний край экрана.
    y = 0
    root.geometry(f"{w}x{h}+{x}+{y}")

    root.mainloop()
    return 0


# ---------------------------------------------------------------------------
# Точка входа
# ---------------------------------------------------------------------------

def main(argv: Optional[list[str]] = None) -> int:
    # Чтобы русский текст в консоли Windows выводился в UTF-8 без искажений
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except Exception:
            pass

    parser = argparse.ArgumentParser(
        description="Мониторинг FLEXEM FL3-24MT-AC по RS485 (только чтение)."
    )
    parser.add_argument(
        "--test",
        action="store_true",
        help="один цикл чтения всех значений без GUI (код 0 при успехе)",
    )
    parser.add_argument(
        "--port",
        default=DEFAULT_PORT,
        help=f"имя COM-порта (по умолчанию {DEFAULT_PORT})",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=DEFAULT_TIMEOUT,
        help=f"таймаут ответа на запрос, с (по умолчанию {DEFAULT_TIMEOUT})",
    )
    parser.add_argument(
        "--retries",
        type=int,
        default=DEFAULT_RETRIES,
        help=f"число повторов при ошибке (по умолчанию {DEFAULT_RETRIES})",
    )
    args = parser.parse_args(argv)

    if not 0.05 <= args.timeout <= 5.0:
        parser.error("Таймаут должен быть от 0,05 до 5 секунд.")
    if args.retries < 0 or args.retries > 10:
        parser.error("Число повторов должно быть от 0 до 10.")

    if args.test:
        return run_test(args.port, args.timeout, args.retries)
    return run_gui(args.port, DEFAULT_PERIOD)


if __name__ == "__main__":
    sys.exit(main())
