#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Эмулятор ПЛК FLEXEM FL3-24MT-AC (протокол Flexem ASCII, команда чтения "E").

Эмулирует ответы на запросы чтения байт: E + 6 hex-цифр адреса + 2 hex-цифры
количества байт. Память — 64 КБ, карта переменных совпадает с plc_monitor_v2.py.

Запуск с окном:     python plc_emulator.py --port COM4
Сервер без окна:    python plc_emulator.py --headless --port COM4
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
from typing import Dict, List, Optional, Tuple

# pyserial лежит в _pylibs рядом с рабочей папкой
_PYLIBS = r"D:\Documents\deepseek-harness\default-workspace\_pylibs"
if _PYLIBS not in sys.path:
    sys.path.insert(0, _PYLIBS)

import serial
from serial.tools import list_ports

try:
    import tkinter as tk
    from tkinter import messagebox, ttk
except ImportError:  # --headless должен работать без Tk
    tk = None
    ttk = None
    messagebox = None


# ---------------------------------------------------------------------------
# Параметры подключения и протокола
# ---------------------------------------------------------------------------

DEFAULT_PORT = "COM4"
BAUDRATE = 9600
MAX_READ_BYTES = 0x1C
MEMORY_SIZE = 0x10000
STX = 0x02
ETX = 0x03
STX_BYTE = bytes([STX])
ETX_BYTE = bytes([ETX])

DOOR_M_BIT = 200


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
    """Кадр: STX + ASCII-тело + ETX + 2 ASCII-символа КС."""
    return (
        bytes([STX])
        + body.encode("ascii")
        + bytes([ETX])
        + checksum_hex(body).encode("ascii")
    )


# ---------------------------------------------------------------------------
# Карта переменных (как в plc_monitor_v2.py)
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class FloatField:
    key: str
    title: str
    d_register: int
    decimals: int
    big: bool = False


FLOAT_FIELDS: Tuple[FloatField, ...] = (
    FloatField("co2", "Концентрация CO₂, %", 24, 2, True),
    FloatField("chamber_temp", "Температура камеры, °C", 36, 1, True),
    FloatField("env_temp", "Температура окружающей среды, °C", 34, 1, True),
    FloatField("temp_setpoint", "Уставка температуры, °C", 210, 1, False),
    FloatField("co2_setpoint", "Уставка CO₂, %", 218, 1, False),
)
FIELD_BY_KEY: Dict[str, FloatField] = {f.key: f for f in FLOAT_FIELDS}

DEFAULT_FLOAT_VALUES: Dict[str, float] = {
    "co2": 0.08,
    "chamber_temp": 37.0,
    "env_temp": 21.2,
    "temp_setpoint": 37.0,
    "co2_setpoint": 5.0,
}


@dataclass(frozen=True)
class AlarmDef:
    key: str
    title: str
    m_bit: int


ALARMS: Tuple[AlarmDef, ...] = (
    AlarmDef("m300", "Авария двери", 300),
    AlarmDef("m304", "Перегрев нагревателя двери", 304),
    AlarmDef("m310", "Пустой баллон CO₂", 310),
    AlarmDef("m311", "Ресурс УФ-лампы", 311),
    AlarmDef("m320", "Неисправность датчика CO₂", 320),
    AlarmDef("m331", "Неисправность датчика температуры камеры", 331),
    AlarmDef("m332", "Неисправность датчика перегрева", 332),
    AlarmDef("m333", "Неисправность датчика температуры среды", 333),
    AlarmDef("m341", "Обрыв нагревателя основной цепи", 341),
    AlarmDef("m342", "Обрыв нагревателя двери", 342),
    AlarmDef("m343", "Обрыв нижнего нагревателя", 343),
    AlarmDef("m360", "Температура камеры выше верхнего предела", 360),
    AlarmDef("m362", "Перегрев камеры", 362),
    AlarmDef("m363", "Температура камеры ниже нижнего предела", 363),
    AlarmDef("m400", "Низкий уровень CO₂", 400),
    AlarmDef("m402", "Высокий уровень CO₂", 402),
)
ALARM_BY_KEY: Dict[str, AlarmDef] = {a.key: a for a in ALARMS}


# ---------------------------------------------------------------------------
# Память ПЛК
# ---------------------------------------------------------------------------

class PlcMemory:
    """Побайтовая память 64 КБ, общая для GUI и серверного потока."""

    def __init__(self) -> None:
        self._lock = threading.RLock()
        self.data = bytearray(MEMORY_SIZE)
        self.reset_defaults()

    # ----- служебное -----

    @staticmethod
    def float_address(d_register: int) -> int:
        return 0x4000 + 2 * d_register

    @staticmethod
    def _bit_location(m_bit: int) -> Tuple[int, int]:
        return m_bit // 8, m_bit % 8

    def _pack_float(self, d_register: int, value: float) -> None:
        address = self.float_address(d_register)
        if d_register < 0 or address + 4 > MEMORY_SIZE:
            raise ValueError("D-регистр вне памяти")
        struct.pack_into("<f", self.data, address, float(value))

    def _write_bit(self, m_bit: int, state: bool) -> None:
        byte_index, bit = self._bit_location(m_bit)
        if not 0 <= byte_index < MEMORY_SIZE:
            raise ValueError("M-бит вне памяти")
        if state:
            self.data[byte_index] |= (1 << bit)
        else:
            self.data[byte_index] &= (~(1 << bit)) & 0xFF

    # ----- инициализация -----

    def reset_defaults(self) -> None:
        with self._lock:
            self.data[:] = bytes(MEMORY_SIZE)
            for field in FLOAT_FIELDS:
                self._pack_float(field.d_register, DEFAULT_FLOAT_VALUES[field.key])
            for alarm in ALARMS:
                self._write_bit(alarm.m_bit, False)
            self._write_bit(DOOR_M_BIT, False)

    # ----- float32 (little-endian) -----

    def set_float(self, d_register: int, value: float) -> None:
        value = float(value)
        if not math.isfinite(value):
            raise ValueError("Значение должно быть конечным числом")
        with self._lock:
            try:
                self._pack_float(d_register, value)
            except (OverflowError, struct.error) as exc:
                raise ValueError("Значение не представимо как float32") from exc

    def get_float(self, d_register: int) -> float:
        with self._lock:
            return struct.unpack_from("<f", self.data, self.float_address(d_register))[0]

    # ----- дискретные биты -----

    def set_bit(self, m_bit: int, state: bool) -> None:
        with self._lock:
            self._write_bit(m_bit, bool(state))

    def get_bit(self, m_bit: int) -> bool:
        with self._lock:
            byte_index, bit = self._bit_location(m_bit)
            return bool(self.data[byte_index] & (1 << bit))

    # ----- чтение байт для протокола -----

    def read_bytes(self, address: int, count: int) -> bytes:
        """Байты с адреса; за пределами 64 КБ — нули (длина всегда count)."""
        with self._lock:
            if count <= 0:
                return b""
            if address < 0 or address >= MEMORY_SIZE:
                return bytes(count)
            chunk = bytes(self.data[address:address + count])
        if len(chunk) < count:
            chunk += bytes(count - len(chunk))
        return chunk


# ---------------------------------------------------------------------------
# Разбор кадров запросов
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class ReadRequest:
    address: int
    count: int
    body: str


class FrameParser:
    """Накопительный разбор потока байт на кадры STX ... ETX C1 C2."""

    def __init__(self) -> None:
        self._buffer = bytearray()

    def feed(self, data: bytes) -> None:
        self._buffer.extend(data)

    def pop_frame(self) -> Optional[bytes]:
        stx = self._buffer.find(STX_BYTE)
        if stx < 0:
            self._buffer.clear()
            return None
        if stx:
            del self._buffer[:stx]
        etx = self._buffer.find(ETX_BYTE, 1)
        if etx < 0:
            if len(self._buffer) > 1024:  # защита от мусора без ETX
                del self._buffer[:1]
            return None
        end = etx + 3
        if len(self._buffer) < end:
            return None
        frame = bytes(self._buffer[:end])
        del self._buffer[:end]
        return frame


def parse_request_frame(frame: bytes) -> Optional[ReadRequest]:
    """Проверить кадр запроса; при битой КС/формате вернуть None."""
    if len(frame) < 5 or frame[0] != STX:
        return None
    etx = frame.find(ETX_BYTE, 1)
    if etx < 0 or len(frame) != etx + 3:
        return None
    try:
        body = frame[1:etx].decode("ascii")
        cks = frame[etx + 1:etx + 3].decode("ascii")
    except UnicodeDecodeError:
        return None
    if checksum_hex(body) != cks.upper():
        return None
    if len(body) != 9 or body[0] != "E":
        return None
    try:
        address = int(body[1:7], 16)
        count = int(body[7:9], 16)
    except ValueError:
        return None
    if not 1 <= count <= MAX_READ_BYTES:
        return None
    return ReadRequest(address=address, count=count, body=body)


# ---------------------------------------------------------------------------
# Серверный поток
# ---------------------------------------------------------------------------

class EmulatorServer(threading.Thread):
    """
    Фоновый поток: открывает порт, разбирает запросы, отвечает из памяти.
    GUI и тесты могут менять память параллельно — доступ защищён блокировкой.
    """

    def __init__(
        self,
        port_name: str,
        memory: PlcMemory,
        out_queue: "Optional[queue.Queue[Tuple[str, object]]]" = None,
        retry_open: bool = True,
        emit_requests: bool = True,
    ) -> None:
        super().__init__(name="plc-emulator", daemon=True)
        self.port_name = port_name
        self.memory = memory
        self.out_queue = out_queue
        self.retry_open = retry_open
        self.emit_requests = emit_requests
        self.stop_event = threading.Event()
        self.opened = threading.Event()
        self._stats_lock = threading.Lock()
        self._requests = 0
        self._responses = 0
        self._invalid = 0

    # ----- статистика -----

    def stats(self) -> Tuple[int, int, int]:
        with self._stats_lock:
            return self._requests, self._responses, self._invalid

    def _emit(self, kind: str, payload: object = None) -> None:
        if self.out_queue is not None:
            self.out_queue.put((kind, payload))

    # ----- порт -----

    def _open_port(self) -> serial.Serial:
        port = serial.Serial()
        port.port = self.port_name
        port.baudrate = BAUDRATE
        port.bytesize = serial.EIGHTBITS
        port.parity = serial.PARITY_NONE
        port.stopbits = serial.STOPBITS_ONE
        port.timeout = 0.02
        port.write_timeout = 1.0
        port.open()
        try:
            port.reset_input_buffer()
            port.reset_output_buffer()
        except Exception:
            pass
        return port

    # ----- обработка кадра -----

    def _handle_frame(self, frame: bytes, port: serial.Serial) -> None:
        request = parse_request_frame(frame)
        if request is None:
            with self._stats_lock:
                self._invalid += 1
            return
        with self._stats_lock:
            self._requests += 1
        data = self.memory.read_bytes(request.address, request.count)
        reply = build_frame(data.hex().upper())
        port.write(reply)
        port.flush()
        with self._stats_lock:
            self._responses += 1
        if self.emit_requests:
            self._emit("request", (request.address, request.count))

    # ----- основной цикл -----

    def run(self) -> None:
        try:
            while not self.stop_event.is_set():
                try:
                    port = self._open_port()
                except Exception as exc:
                    self._emit(
                        "error",
                        f"Не удалось открыть порт {self.port_name}: {exc}",
                    )
                    if not self.retry_open:
                        break
                    self.stop_event.wait(1.0)
                    continue

                self.opened.set()
                self._emit("opened", self.port_name)
                parser = FrameParser()
                try:
                    while not self.stop_event.is_set():
                        chunk = port.read(port.in_waiting or 1)
                        if not chunk:
                            continue
                        parser.feed(chunk)
                        while True:
                            frame = parser.pop_frame()
                            if frame is None:
                                break
                            self._handle_frame(frame, port)
                except Exception as exc:
                    if not self.stop_event.is_set():
                        self._emit("error", f"Ошибка обмена: {exc}")
                finally:
                    try:
                        port.close()
                    except Exception:
                        pass
                self._emit("closed", self.port_name)
                if self.stop_event.is_set() or not self.retry_open:
                    break
                self.stop_event.wait(0.3)
        finally:
            self.opened.clear()
            self._emit("stopped")


# ---------------------------------------------------------------------------
# Запуск без GUI
# ---------------------------------------------------------------------------

def run_headless(port_name: str) -> int:
    memory = PlcMemory()
    events: "queue.Queue[Tuple[str, object]]" = queue.Queue()
    server = EmulatorServer(
        port_name, memory, events, retry_open=False, emit_requests=False
    )
    server.start()

    opened = False
    try:
        while not opened:
            try:
                kind, payload = events.get(timeout=1.0)
            except queue.Empty:
                if not server.is_alive():
                    break
                continue
            if kind == "opened":
                opened = True
            elif kind == "error":
                print(f"ОШИБКА: {payload}", flush=True)
            elif kind == "stopped":
                break

        if not opened:
            print(f"ОШИБКА: не удалось открыть порт {port_name}.", flush=True)
            return 2

        print(
            f"Эмулятор FLEXEM FL3-24MT-AC запущен: {port_name}, "
            f"{BAUDRATE} 8N1. Ctrl+C — выход.",
            flush=True,
        )

        while server.is_alive():
            try:
                kind, payload = events.get(timeout=0.5)
            except queue.Empty:
                continue
            if kind == "error":
                print(f"ОШИБКА: {payload}", flush=True)
            elif kind == "closed":
                print(f"Порт {payload} закрыт.", flush=True)
    except KeyboardInterrupt:
        print("\nОстановка...", flush=True)
    finally:
        server.stop_event.set()
        server.join(timeout=2.0)
        requests, responses, invalid = server.stats()
        print(
            f"Итог: запросов {requests}, ответов {responses}, "
            f"отброшено кадров {invalid}.",
            flush=True,
        )
    return 0


# ---------------------------------------------------------------------------
# Графический интерфейс
# ---------------------------------------------------------------------------

BG_COLOR = "#eef1f5"
CARD_BG = "#ffffff"
BORDER = "#d0d5dd"
TEXT = "#101828"
MUTED = "#475467"
COLOR_OK = "#2e7d32"
COLOR_ALARM = "#c62828"
COLOR_WARN = "#b54708"
COLOR_UNKNOWN = "#9e9e9e"
COLOR_INVALID_BG = "#fdecea"

FONT_BASE = ("Segoe UI", 9)
FONT_BASE_BOLD = ("Segoe UI", 9, "bold")
FONT_SMALL = ("Segoe UI", 8)
FONT_SECTION = ("Segoe UI", 11, "bold")
FONT_CARD_TITLE = ("Segoe UI", 10)
FONT_ENTRY_BIG = ("Segoe UI", 18, "bold")
FONT_ENTRY_MED = ("Segoe UI", 14, "bold")
FONT_STATUS = ("Segoe UI", 9, "bold")

STATUS_COLORS = {
    "idle": MUTED,
    "ok": COLOR_OK,
    "error": COLOR_ALARM,
    "warn": COLOR_WARN,
}


def format_float(value: float, decimals: int) -> str:
    text = f"{value:.{decimals}f}"
    if text in ("-0.0", "-0.00"):
        text = text[1:]
    return text


def shorten(text: str, limit: int) -> str:
    return text if len(text) <= limit else text[: limit - 1] + "…"


class PlcEmulatorApp:
    """Окно эмулятора. Сервер работает в потоке EmulatorServer."""

    def __init__(self, root: "tk.Tk", default_port: str) -> None:
        self.root = root
        self.memory = PlcMemory()
        self._queue: "queue.Queue[Tuple[str, object]]" = queue.Queue()
        self._worker: Optional[EmulatorServer] = None
        self._closing = False
        self._last_stats: Tuple[int, int, int] = (0, 0, 0)
        self.entries: Dict[str, "tk.Entry"] = {}
        self.alarm_buttons: Dict[str, "tk.Button"] = {}

        self.port_var = tk.StringVar(master=root, value=default_port)
        self.status_var = tk.StringVar(master=root, value="Закрыт")
        self.counter_var = tk.StringVar(master=root, value="Запросов: 0 · Ответов: 0")
        self.last_request_var = tk.StringVar(master=root, value="Последний запрос: —")
        self.invalid_var = tk.StringVar(master=root, value="Отброшено кадров: 0")
        self.summary_var = tk.StringVar(master=root, value="● Активных аварий: 0")
        self.door_var = tk.StringVar(master=root, value="Дверь открыта: ВЫКЛ")
        self.door_state = False
        self.value_vars: Dict[str, "tk.StringVar"] = {
            field.key: tk.StringVar(
                master=root,
                value=format_float(
                    self.memory.get_float(field.d_register), field.decimals
                ),
            )
            for field in FLOAT_FIELDS
        }

        self._build_ui()
        self._refresh_ports()
        self._refresh_all_from_memory()
        self._set_running(False)
        self.root.protocol("WM_DELETE_WINDOW", self._on_window_close)
        self.root.after(100, self._drain_queue)
        self.root.after(200, self._update_counters)

    # ----- построение интерфейса -----

    def _build_ui(self) -> None:
        style = ttk.Style(self.root)
        style.configure("TLabel", font=FONT_BASE)
        style.configure("TButton", font=FONT_BASE)
        style.configure("TCombobox", font=FONT_BASE)

        self.root.title("Эмулятор FLEXEM FL3-24MT-AC — Flexem ASCII")
        self.root.configure(bg=BG_COLOR)
        self.root.minsize(900, 600)

        outer = tk.Frame(self.root, bg=BG_COLOR, padx=10, pady=4)
        outer.pack(fill="both", expand=True)

        # Верхняя панель управления
        controls = tk.Frame(outer, bg=BG_COLOR)
        controls.pack(fill="x")
        tk.Label(controls, text="Порт RS485:", font=FONT_BASE,
                 bg=BG_COLOR, fg=TEXT).grid(row=0, column=0, sticky="w")
        self.port_combo = ttk.Combobox(
            controls, textvariable=self.port_var, state="readonly",
            width=9, values=(), postcommand=self._refresh_ports,
        )
        self.port_combo.grid(row=0, column=1, padx=(6, 6), sticky="w")
        self.refresh_btn = ttk.Button(
            controls, text="Обновить", width=10, command=self._refresh_ports
        )
        self.refresh_btn.grid(row=0, column=2, sticky="w")
        tk.Label(controls, text="9600 8N1", font=FONT_BASE,
                 bg=BG_COLOR, fg=TEXT).grid(row=0, column=3, padx=(18, 6), sticky="w")
        self.open_btn = ttk.Button(
            controls, text="Открыть", width=11, command=self._on_open
        )
        self.open_btn.grid(row=0, column=4, padx=(6, 4), sticky="w")
        self.close_btn = ttk.Button(
            controls, text="Закрыть", width=11, command=self._on_close_port
        )
        self.close_btn.grid(row=0, column=5, sticky="w")
        controls.grid_columnconfigure(6, weight=1)
        self.top_status_label = tk.Label(
            controls, textvariable=self.status_var, font=FONT_STATUS,
            bg=BG_COLOR, fg=STATUS_COLORS["idle"], anchor="e",
        )
        self.top_status_label.grid(row=0, column=7, sticky="e")
        self.top_counter_label = tk.Label(
            controls, textvariable=self.counter_var, font=FONT_SMALL,
            bg=BG_COLOR, fg=MUTED, anchor="e",
        )
        self.top_counter_label.grid(row=0, column=8, sticky="e", padx=(12, 0))

        # Текущие показания — поля ввода
        tk.Label(outer, text="Текущие показания", font=FONT_SECTION,
                 bg=BG_COLOR, fg=TEXT).pack(anchor="w", pady=(4, 0))
        measured = tk.Frame(outer, bg=BG_COLOR)
        measured.pack(fill="x")
        for column in range(3):
            measured.grid_columnconfigure(column, weight=1, uniform="measured")
        big_fields = [f for f in FLOAT_FIELDS if f.big]
        for column, field in enumerate(big_fields):
            self._make_field_card(measured, field, 0, column)

        # Уставки
        tk.Label(outer, text="Уставки", font=FONT_SECTION,
                 bg=BG_COLOR, fg=TEXT).pack(anchor="w", pady=(2, 0))
        setpoints = tk.Frame(outer, bg=BG_COLOR)
        setpoints.pack(fill="x")
        for column in range(2):
            setpoints.grid_columnconfigure(column, weight=1, uniform="setpoints")
        small_fields = [f for f in FLOAT_FIELDS if not f.big]
        for column, field in enumerate(small_fields):
            self._make_field_card(setpoints, field, 0, column)

        # Состояния — переключатель двери
        states_box = tk.LabelFrame(
            outer, text="Состояния", font=FONT_SECTION, bg=CARD_BG, fg=TEXT,
            padx=8, pady=2, highlightbackground=BORDER, highlightthickness=1,
        )
        states_box.pack(fill="x", pady=(3, 3))
        self.door_btn = tk.Button(
            states_box, textvariable=self.door_var, command=self._toggle_door,
            font=FONT_BASE_BOLD, bg=COLOR_OK, activebackground="#1b5e20",
            fg="white", activeforeground="white", relief="flat", bd=0,
            padx=14, pady=4, cursor="hand2", anchor="w", width=26,
        )
        self.door_btn.pack(side="left", padx=10)
        tk.Label(
            states_box, text="M200 → байт 0x0019, бит 0",
            font=FONT_SMALL, bg=CARD_BG, fg=MUTED,
        ).pack(side="left", padx=(6, 0))

        # Аварии — 16 кнопок-переключателей в две колонки
        alarm_box = tk.LabelFrame(
            outer, text="Аварии", font=FONT_SECTION, bg=CARD_BG, fg=TEXT,
            padx=8, pady=2, highlightbackground=BORDER, highlightthickness=1,
        )
        alarm_box.pack(fill="both", expand=True, pady=(3, 3))
        alarm_box.grid_columnconfigure(0, weight=1, uniform="alarms")
        alarm_box.grid_columnconfigure(1, weight=1, uniform="alarms")

        self.summary_label = tk.Label(
            alarm_box, textvariable=self.summary_var, font=FONT_BASE_BOLD,
            bg=CARD_BG, fg=COLOR_OK, anchor="w",
        )
        self.summary_label.grid(
            row=0, column=0, columnspan=2, sticky="w", padx=10, pady=(0, 1)
        )

        for index, alarm in enumerate(ALARMS):
            row, column = divmod(index, 2)
            btn = tk.Button(
                alarm_box, text=alarm.title, font=FONT_BASE, anchor="w",
                justify="left", bg=COLOR_OK, activebackground="#1b5e20",
                fg="white", activeforeground="white", relief="flat", bd=0,
                padx=8, pady=1, cursor="hand2",
                command=lambda key=alarm.key: self._toggle_alarm(key),
            )
            btn.grid(row=row + 1, column=column, sticky="ew", padx=8, pady=1)
            self.alarm_buttons[alarm.key] = btn

        tk.Label(
            alarm_box,
            text="Зелёная кнопка — норма,  красная — авария. "
                 "Нажмите, чтобы переключить состояние.",
            font=FONT_SMALL, bg=CARD_BG, fg=MUTED,
        ).grid(row=9, column=0, columnspan=2, sticky="w", padx=10, pady=(2, 0))

        # Статусная строка (резервируем место у нижнего края до панели аварий)
        status_box = tk.Frame(
            outer, bg=CARD_BG, padx=10, pady=4,
            highlightbackground=BORDER, highlightthickness=1,
        )
        status_box.pack(side="bottom", fill="x", before=alarm_box)
        alarm_box.pack_configure(side="top", fill="both", expand=True)
        status_box.grid_columnconfigure(0, weight=1)
        status_box.grid_columnconfigure(1, weight=1)

        self.status_label = tk.Label(
            status_box, textvariable=self.status_var, font=FONT_STATUS,
            bg=CARD_BG, fg=STATUS_COLORS["idle"], anchor="w",
            wraplength=560, justify="left",
        )
        self.status_label.grid(row=0, column=0, sticky="w")
        self.counter_label = tk.Label(
            status_box, textvariable=self.counter_var, font=FONT_BASE,
            bg=CARD_BG, fg=TEXT, anchor="e",
        )
        self.counter_label.grid(row=0, column=1, sticky="e")
        self.last_request_label = tk.Label(
            status_box, textvariable=self.last_request_var, font=FONT_SMALL,
            bg=CARD_BG, fg=MUTED, anchor="w",
        )
        self.last_request_label.grid(row=1, column=0, sticky="w", pady=(4, 0))
        self.invalid_label = tk.Label(
            status_box, textvariable=self.invalid_var, font=FONT_SMALL,
            bg=CARD_BG, fg=MUTED, anchor="e",
        )
        self.invalid_label.grid(row=1, column=1, sticky="e", pady=(4, 0))

    def _make_field_card(
        self, parent: "tk.Frame", field: FloatField, row: int, column: int
    ) -> None:
        card = tk.Frame(parent, bg=CARD_BG,
                        highlightbackground=BORDER, highlightthickness=1)
        card.grid(row=row, column=column, sticky="nsew", padx=4, pady=2)
        tk.Label(
            card, text=field.title, font=FONT_CARD_TITLE,
            bg=CARD_BG, fg=MUTED, anchor="w",
        ).pack(anchor="w", padx=14, pady=(3, 0))
        entry = tk.Entry(
            card, textvariable=self.value_vars[field.key],
            font=FONT_ENTRY_BIG if field.big else FONT_ENTRY_MED,
            bg=CARD_BG, fg=TEXT, relief="flat", bd=0, highlightthickness=1,
            highlightbackground=BORDER, highlightcolor="#2f6fed",
            insertbackground=TEXT, justify="left",
        )
        entry.pack(fill="x", padx=10, pady=(1, 4))
        entry.bind("<KeyRelease>",
                   lambda event, key=field.key: self._apply_field(key, False))
        entry.bind("<FocusOut>",
                   lambda event, key=field.key: self._apply_field(key, True))
        entry.bind("<Return>",
                   lambda event, key=field.key: self._apply_field(key, True))
        self.entries[field.key] = entry

    # ----- поля ввода -----

    def _show_field_from_memory(self, key: str) -> None:
        field = FIELD_BY_KEY[key]
        value = self.memory.get_float(field.d_register)
        self.value_vars[key].set(format_float(value, field.decimals))

    def _apply_field(self, key: str, reload_on_error: bool) -> None:
        field = FIELD_BY_KEY[key]
        entry = self.entries[key]
        text = self.value_vars[key].get().strip().replace(",", ".")
        valid = False
        try:
            value = float(text)
            if math.isfinite(value):
                self.memory.set_float(field.d_register, value)
                valid = True
        except (ValueError, OverflowError, struct.error):
            valid = False

        if valid:
            entry.configure(bg=CARD_BG, highlightbackground=BORDER)
            if reload_on_error:
                self._show_field_from_memory(key)
        else:
            entry.configure(bg=COLOR_INVALID_BG, highlightbackground=COLOR_ALARM)
            if reload_on_error:  # при уходе с поля возвращаем последнее верное
                self._show_field_from_memory(key)
                entry.configure(bg=CARD_BG, highlightbackground=BORDER)

    # ----- состояния и аварии -----

    def _refresh_all_from_memory(self) -> None:
        for field in FLOAT_FIELDS:
            self._show_field_from_memory(field.key)
        for key in self.alarm_buttons:
            self._refresh_alarm_button(key)
        self._refresh_door()
        self._update_alarm_summary()

    def _refresh_door(self) -> None:
        state = self.memory.get_bit(DOOR_M_BIT)
        self.door_state = state
        if state:
            self.door_var.set("Дверь открыта: ВКЛ")
            self.door_btn.configure(bg=COLOR_WARN, activebackground="#8a5a00")
        else:
            self.door_var.set("Дверь открыта: ВЫКЛ")
            self.door_btn.configure(bg=COLOR_OK, activebackground="#1b5e20")

    def _toggle_door(self) -> None:
        self.memory.set_bit(DOOR_M_BIT, not self.memory.get_bit(DOOR_M_BIT))
        self._refresh_door()

    def _refresh_alarm_button(self, key: str) -> None:
        alarm = ALARM_BY_KEY[key]
        if self.memory.get_bit(alarm.m_bit):
            self.alarm_buttons[key].configure(
                bg=COLOR_ALARM, activebackground="#8e1c1c",
                fg="white", activeforeground="white",
            )
        else:
            self.alarm_buttons[key].configure(
                bg=COLOR_OK, activebackground="#1b5e20",
                fg="white", activeforeground="white",
            )

    def _toggle_alarm(self, key: str) -> None:
        alarm = ALARM_BY_KEY[key]
        self.memory.set_bit(alarm.m_bit, not self.memory.get_bit(alarm.m_bit))
        self._refresh_alarm_button(key)
        self._update_alarm_summary()

    def _update_alarm_summary(self) -> None:
        active = [a.title for a in ALARMS if self.memory.get_bit(a.m_bit)]
        if active:
            text = f"● Активных аварий: {len(active)} — «{active[0]}»"
            if len(active) > 1:
                text += f" и ещё {len(active) - 1}"
            self.summary_var.set(text)
            self.summary_label.configure(fg=COLOR_ALARM)
        else:
            self.summary_var.set("● Активных аварий: 0")
            self.summary_label.configure(fg=COLOR_OK)

    # ----- список портов -----

    def _refresh_ports(self) -> None:
        try:
            ports = [p.device for p in list_ports.comports()]
        except Exception:
            ports = []
        unique_ports = list(dict.fromkeys(ports))
        current = self.port_var.get().strip() or DEFAULT_PORT
        if current not in unique_ports:
            unique_ports.insert(0, current)
        self.port_combo.configure(values=unique_ports)

    # ----- открытие/закрытие порта -----

    def _set_running(self, running: bool) -> None:
        if running:
            self.open_btn.configure(state="disabled")
            self.close_btn.configure(state="normal")
            self.port_combo.configure(state="disabled")
            self.refresh_btn.configure(state="disabled")
        else:
            self.open_btn.configure(state="normal")
            self.close_btn.configure(state="disabled")
            self.port_combo.configure(state="readonly")
            self.refresh_btn.configure(state="normal")

    def _on_open(self) -> None:
        if self._worker is not None:
            return
        port_name = self.port_var.get().strip()
        if not port_name:
            messagebox.showerror("Ошибка", "Не выбран COM-порт.")
            return
        worker = EmulatorServer(port_name, self.memory, self._queue,
                                retry_open=True)
        self._worker = worker
        self._last_stats = (0, 0, 0)
        self._update_counters()
        self._set_running(True)
        self._set_status("Открытие…", "warn")
        try:
            worker.start()
        except Exception as exc:
            self._worker = None
            self._set_running(False)
            self._set_status(f"Ошибка запуска: {exc}", "error")

    def _on_close_port(self) -> None:
        worker = self._worker
        if worker is None:
            return
        self.close_btn.configure(state="disabled")
        self._set_status("Закрытие…", "warn")
        worker.stop_event.set()

    def _on_window_close(self) -> None:
        self._closing = True
        worker = self._worker
        if worker is not None:
            worker.stop_event.set()
            try:
                worker.join(timeout=2.0)
            except Exception:
                pass
        self.root.destroy()

    # ----- события фонового потока и счётчики -----

    def _drain_queue(self) -> None:
        while True:
            try:
                kind, payload = self._queue.get_nowait()
            except queue.Empty:
                break

            if kind == "opened":
                self._set_status(f"Открыт: {payload}", "ok")
            elif kind == "closed":
                worker = self._worker
                if worker is not None and not worker.stop_event.is_set():
                    self._set_status("Порт закрыт, переоткрытие…", "warn")
            elif kind == "error":
                self._set_status(
                    "Ошибка: " + shorten(str(payload), 110), "error"
                )
            elif kind == "request" and isinstance(payload, tuple):
                try:
                    address, count = payload
                except (TypeError, ValueError):
                    pass
                else:
                    self.last_request_var.set(
                        f"Последний запрос: 0x{int(address):06X}, "
                        f"{int(count)} байт, {time.strftime('%H:%M:%S')}"
                    )
            elif kind == "stopped":
                worker = self._worker
                if worker is not None:
                    self._last_stats = worker.stats()
                self._worker = None
                self._set_running(False)
                self._set_status("Закрыт", "idle")

        if not self._closing:
            self.root.after(100, self._drain_queue)

    def _update_counters(self) -> None:
        worker = self._worker
        if worker is not None:
            self._last_stats = worker.stats()
        requests, responses, invalid = self._last_stats
        self.counter_var.set(f"Запросов: {requests} · Ответов: {responses}")
        self.invalid_var.set(f"Отброшено кадров: {invalid}")
        if not self._closing:
            self.root.after(200, self._update_counters)

    def _set_status(self, text: str, kind: str) -> None:
        self.status_var.set(text)
        color = STATUS_COLORS.get(kind, MUTED)
        self.status_label.configure(fg=color)
        self.top_status_label.configure(fg=color)


def run_gui(default_port: str) -> int:
    if tk is None or ttk is None or messagebox is None:
        print("ОШИБКА: недоступен tkinter; запустите с ключом --headless.")
        return 2

    root = tk.Tk()
    PlcEmulatorApp(root, default_port)

    # Позиционирование как в plc_monitor_v2.py: окно не должно уходить за экран
    # при масштабе Windows 150%.
    root.update_idletasks()
    sw = root.winfo_screenwidth()
    sh = root.winfo_screenheight()
    if sys.platform == "win32":
        try:
            import ctypes

            scale = ctypes.windll.shcore.GetScaleFactorForDevice(0) / 100.0
        except Exception:
            scale = 1.0
        if scale and scale > 0:
            sw = int(round(sw / scale))
            sh = int(round(sh / scale))

    min_w, min_h = 900, 600
    w = max(root.winfo_reqwidth(), min_w)
    h = max(root.winfo_reqheight(), min_h)
    w = min(w, sw)
    h = min(h, sh)
    x = max(0, (sw - w) // 2)
    root.geometry(f"{w}x{h}+{x}+0")

    root.mainloop()
    return 0


# ---------------------------------------------------------------------------
# Точка входа
# ---------------------------------------------------------------------------

def main(argv: Optional[List[str]] = None) -> int:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except Exception:
            pass

    parser = argparse.ArgumentParser(
        description="Эмулятор ПЛК FLEXEM FL3-24MT-AC (Flexem ASCII)."
    )
    parser.add_argument(
        "--port",
        default=DEFAULT_PORT,
        help=f"имя COM-порта (по умолчанию {DEFAULT_PORT})",
    )
    parser.add_argument(
        "--headless",
        action="store_true",
        help="без GUI: только сервер на указанном порту",
    )
    args = parser.parse_args(argv)

    port_name = args.port.strip()
    if not port_name:
        parser.error("Не задано имя COM-порта.")
    if args.headless:
        return run_headless(port_name)
    return run_gui(port_name)


if __name__ == "__main__":
    sys.exit(main())
