#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Minimal read-only Modbus client (stdlib only) for the flexem2modbus converter.

Speaks Modbus TCP (MBAP) and Modbus RTU (CRC16) over raw sockets. Supports the
functions the converter exposes: FC03/FC04 (holding/input registers), FC01/FC02
(coils/discrete inputs) and FC05/06/15/16 (writes, which the read-only slave
answers with exception 0x01). No external libraries are required.

Every function accepts an optional `trace` list; when given, each exchange
appends a (request_hex, response_hex) tuple so callers can log the raw frames.
"""

from __future__ import annotations

import argparse
import socket
import struct
import sys


class ModbusError(Exception):
    """Base error for the Modbus client."""


class ModbusTimeout(ModbusError):
    """No response within the configured timeout (e.g. a foreign slave id)."""


class ModbusExceptionResponse(ModbusError):
    """The slave answered with a Modbus exception PDU."""

    def __init__(self, code: int, fc: int = 0):
        super().__init__(f"Modbus exception 0x{code:02X} (function 0x{fc:02X})")
        self.code = code
        self.fc = fc


DEFAULT_TIMEOUT = 1.0


def hexl(data) -> str:
    """Format bytes as space-separated uppercase hex."""
    return " ".join(f"{b:02X}" for b in data)


# ---------------------------------------------------------------------------
# CRC16 (Modbus RTU)
# ---------------------------------------------------------------------------

def crc16_modbus(data) -> int:
    """Modbus RTU CRC16 (poly 0xA001, init 0xFFFF) as a native integer.

    The two wire bytes are appended low byte first, i.e. for CRC value 0xCDC5
    the frame carries 0xC5 0xCD.
    """
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            if crc & 0x0001:
                crc = (crc >> 1) ^ 0xA001
            else:
                crc >>= 1
    return crc & 0xFFFF


def _crc_bytes(data) -> bytes:
    crc = crc16_modbus(data)
    return bytes([crc & 0xFF, (crc >> 8) & 0xFF])


def _pack_coils(values) -> bytes:
    """Pack a list of coil states (truthy/falsy) LSB-first into bytes."""
    out = bytearray((len(values) + 7) // 8)
    for i, value in enumerate(values):
        if value:
            out[i // 8] |= 1 << (i % 8)
    return bytes(out)


# ---------------------------------------------------------------------------
# Socket helpers
# ---------------------------------------------------------------------------

def _connect(host: str, port: int, timeout: float) -> socket.socket:
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.settimeout(timeout)
    try:
        sock.connect((host, port))
    except socket.timeout:
        sock.close()
        raise ModbusTimeout(f"connect timeout to {host}:{port}")
    except OSError as exc:
        sock.close()
        raise ModbusError(f"cannot connect to {host}:{port}: {exc}")
    return sock


def _recv_exact(sock: socket.socket, n: int) -> bytes:
    chunks = []
    remaining = n
    while remaining > 0:
        try:
            chunk = sock.recv(remaining)
        except socket.timeout:
            raise ModbusTimeout("response timeout")
        if not chunk:
            raise ModbusError("connection closed before a full response")
        chunks.append(chunk)
        remaining -= len(chunk)
    return b"".join(chunks)


# ---------------------------------------------------------------------------
# TCP (MBAP)
# ---------------------------------------------------------------------------

def _mbap_request(unit_id: int, pdu: bytes, tid: int = 0x0001) -> bytes:
    length = 1 + len(pdu)  # unit id byte + PDU
    header = struct.pack(">HHHB", tid, 0x0000, length, unit_id)
    return header + pdu


def _tcp_exchange(host: str, port: int, unit_id: int, pdu: bytes,
                  timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> bytes:
    request = _mbap_request(unit_id, pdu)
    sock = _connect(host, port, timeout)
    try:
        sock.sendall(request)
        header = _recv_exact(sock, 7)
        tid, proto, length, uid = struct.unpack(">HHHB", header)
        if proto != 0:
            raise ModbusError(f"unexpected protocol id 0x{proto:04X}")
        body_len = length - 1  # length counts unit id + PDU; PDU alone is length - 1
        if body_len < 0:
            raise ModbusError("invalid MBAP length")
        body = _recv_exact(sock, body_len)
        if trace is not None:
            trace.append((hexl(request), hexl(header + body)))
        return body  # the response PDU (function byte first)
    finally:
        sock.close()


def read_holding_tcp(host: str, port: int, slave_id: int, addr: int, count: int,
                     timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> list:
    """FC03 over Modbus TCP. Returns a list of 16-bit register values."""
    if not (1 <= count <= 125):
        raise ValueError("count must be 1..125")
    pdu = struct.pack(">BHH", 0x03, addr, count)
    resp = _tcp_exchange(host, port, slave_id, pdu, timeout, trace)
    fc = resp[0]
    if fc & 0x80:
        raise ModbusExceptionResponse(resp[1], fc & 0x7F)
    if fc != 0x03 or len(resp) < 2:
        raise ModbusError(f"unexpected response PDU: {hexl(resp)}")
    byte_count = resp[1]
    if byte_count != count * 2:
        raise ModbusError(f"byte_count {byte_count} != expected {count * 2}")
    data = resp[2:2 + byte_count]
    return [int.from_bytes(data[i:i + 2], "big") for i in range(0, len(data), 2)]


def read_coils_tcp(host: str, port: int, slave_id: int, addr: int, count: int,
                   timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> list:
    """FC01 over Modbus TCP. Returns a list of bools (LSB-first per byte)."""
    if not (1 <= count <= 2000):
        raise ValueError("count must be 1..2000")
    pdu = struct.pack(">BHH", 0x01, addr, count)
    resp = _tcp_exchange(host, port, slave_id, pdu, timeout, trace)
    fc = resp[0]
    if fc & 0x80:
        raise ModbusExceptionResponse(resp[1], fc & 0x7F)
    if fc != 0x01 or len(resp) < 2:
        raise ModbusError(f"unexpected response PDU: {hexl(resp)}")
    byte_count = resp[1]
    data = resp[2:2 + byte_count]
    bits = []
    for byte in data:
        for i in range(8):
            bits.append(bool(byte & (1 << i)))
            if len(bits) >= count:
                return bits
    return bits


def read_discrete_inputs_tcp(host: str, port: int, slave_id: int, addr: int, count: int,
                             timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> list:
    """FC02 over Modbus TCP. Returns a list of bools (LSB-first per byte)."""
    if not (1 <= count <= 2000):
        raise ValueError("count must be 1..2000")
    pdu = struct.pack(">BHH", 0x02, addr, count)
    resp = _tcp_exchange(host, port, slave_id, pdu, timeout, trace)
    fc = resp[0]
    if fc & 0x80:
        raise ModbusExceptionResponse(resp[1], fc & 0x7F)
    if fc != 0x02 or len(resp) < 2:
        raise ModbusError(f"unexpected response PDU: {hexl(resp)}")
    byte_count = resp[1]
    data = resp[2:2 + byte_count]
    bits = []
    for byte in data:
        for i in range(8):
            bits.append(bool(byte & (1 << i)))
            if len(bits) >= count:
                return bits
    return bits


def write_single_tcp(host: str, port: int, slave_id: int, addr: int, value: int,
                     timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> int:
    """FC06 over Modbus TCP. Returns 0 on success, else the exception code."""
    pdu = struct.pack(">BHH", 0x06, addr, value & 0xFFFF)
    resp = _tcp_exchange(host, port, slave_id, pdu, timeout, trace)
    fc = resp[0]
    if fc & 0x80:
        return resp[1]
    if fc != 0x06:
        raise ModbusError(f"unexpected response PDU: {hexl(resp)}")
    return 0


def write_coil_tcp(host: str, port: int, slave_id: int, addr: int, value,
                   timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> int:
    """FC05 over Modbus TCP. A truthy value sets the coil (0xFF00). Returns 0 on
    success, else the exception code."""
    pdu = struct.pack(">BHH", 0x05, addr, 0xFF00 if value else 0x0000)
    resp = _tcp_exchange(host, port, slave_id, pdu, timeout, trace)
    fc = resp[0]
    if fc & 0x80:
        return resp[1]
    if fc != 0x05:
        raise ModbusError(f"unexpected response PDU: {hexl(resp)}")
    return 0


def write_coils_tcp(host: str, port: int, slave_id: int, addr: int, values,
                    timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> int:
    """FC15 over Modbus TCP. `values` is an iterable of coil states. Returns 0 on
    success, else the exception code."""
    values = list(values)
    if not (1 <= len(values) <= 0x07B0):
        raise ValueError("values must hold 1..1968 coils")
    data = _pack_coils(values)
    pdu = struct.pack(">BHHB", 0x0F, addr, len(values), len(data)) + data
    resp = _tcp_exchange(host, port, slave_id, pdu, timeout, trace)
    fc = resp[0]
    if fc & 0x80:
        return resp[1]
    if fc != 0x0F:
        raise ModbusError(f"unexpected response PDU: {hexl(resp)}")
    return 0


def write_registers_tcp(host: str, port: int, slave_id: int, addr: int, values,
                        timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> int:
    """FC16 over Modbus TCP. `values` is an iterable of 16-bit registers. Returns
    0 on success, else the exception code."""
    values = list(values)
    if not (1 <= len(values) <= 123):
        raise ValueError("values must hold 1..123 registers")
    data = b"".join(struct.pack(">H", int(v) & 0xFFFF) for v in values)
    pdu = struct.pack(">BHHB", 0x10, addr, len(values), len(data)) + data
    resp = _tcp_exchange(host, port, slave_id, pdu, timeout, trace)
    fc = resp[0]
    if fc & 0x80:
        return resp[1]
    if fc != 0x10:
        raise ModbusError(f"unexpected response PDU: {hexl(resp)}")
    return 0


# ---------------------------------------------------------------------------
# RTU (CRC16)
# ---------------------------------------------------------------------------

def _rtu_exchange(host: str, port: int, frame: bytes,
                  timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> bytes:
    """Send one RTU frame and read the response (address byte first)."""
    sock = _connect(host, port, timeout)
    try:
        sock.sendall(frame)
        head = _recv_exact(sock, 2)
        fc = head[1]
        if fc & 0x80:
            rest = _recv_exact(sock, 1)  # exception code
            tail = _recv_exact(sock, 2)  # CRC
            resp = head + rest + tail
        elif fc in (0x03, 0x04, 0x01, 0x02):
            rest = _recv_exact(sock, 1)  # byte count
            data = _recv_exact(sock, rest[0])
            tail = _recv_exact(sock, 2)
            resp = head + rest + data + tail
        elif fc in (0x05, 0x06, 0x0F, 0x10):
            rest = _recv_exact(sock, 4)  # addr(2) + value(2) | addr(2) + count(2)
            tail = _recv_exact(sock, 2)
            resp = head + rest + tail
        else:
            raise ModbusError(f"unexpected RTU function 0x{fc:02X}")
        if trace is not None:
            trace.append((hexl(frame), hexl(resp)))
        return resp
    finally:
        sock.close()


def _check_rtu_crc(frame: bytes) -> None:
    if len(frame) < 4:
        raise ModbusError(f"short RTU frame: {hexl(frame)}")
    if crc16_modbus(frame[:-2]) != int.from_bytes(frame[-2:], "little"):
        raise ModbusError(f"RTU CRC mismatch in response: {hexl(frame)}")


def read_holding_rtu(host: str, port: int, slave_id: int, addr: int, count: int,
                     timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> list:
    """FC03 over Modbus RTU. Returns a list of 16-bit register values."""
    if not (1 <= count <= 125):
        raise ValueError("count must be 1..125")
    frame = bytes([slave_id, 0x03]) + struct.pack(">HH", addr, count)
    frame += _crc_bytes(frame)
    resp = _rtu_exchange(host, port, frame, timeout, trace)
    _check_rtu_crc(resp)
    if resp[0] != slave_id:
        raise ModbusError(f"slave id mismatch: {resp[0]} != {slave_id}")
    fc = resp[1]
    if fc & 0x80:
        raise ModbusExceptionResponse(resp[2], fc & 0x7F)
    if fc != 0x03:
        raise ModbusError(f"unexpected function 0x{fc:02X}")
    byte_count = resp[2]
    data = resp[3:3 + byte_count]
    return [int.from_bytes(data[i:i + 2], "big") for i in range(0, len(data), 2)]


def read_coils_rtu(host: str, port: int, slave_id: int, addr: int, count: int,
                   timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> list:
    """FC01 over Modbus RTU. Returns a list of bools (LSB-first per byte)."""
    if not (1 <= count <= 2000):
        raise ValueError("count must be 1..2000")
    frame = bytes([slave_id, 0x01]) + struct.pack(">HH", addr, count)
    frame += _crc_bytes(frame)
    resp = _rtu_exchange(host, port, frame, timeout, trace)
    _check_rtu_crc(resp)
    if resp[0] != slave_id:
        raise ModbusError(f"slave id mismatch: {resp[0]} != {slave_id}")
    fc = resp[1]
    if fc & 0x80:
        raise ModbusExceptionResponse(resp[2], fc & 0x7F)
    if fc != 0x01:
        raise ModbusError(f"unexpected function 0x{fc:02X}")
    byte_count = resp[2]
    data = resp[3:3 + byte_count]
    bits = []
    for byte in data:
        for i in range(8):
            bits.append(bool(byte & (1 << i)))
            if len(bits) >= count:
                return bits
    return bits


def write_single_rtu(host: str, port: int, slave_id: int, addr: int, value: int,
                     timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> int:
    """FC06 over Modbus RTU. Returns 0 on success, else the exception code."""
    frame = bytes([slave_id, 0x06]) + struct.pack(">HH", addr, value & 0xFFFF)
    frame += _crc_bytes(frame)
    resp = _rtu_exchange(host, port, frame, timeout, trace)
    _check_rtu_crc(resp)
    if resp[0] != slave_id:
        raise ModbusError(f"slave id mismatch: {resp[0]} != {slave_id}")
    fc = resp[1]
    if fc & 0x80:
        return resp[2]
    if fc != 0x06:
        raise ModbusError(f"unexpected function 0x{fc:02X}")
    return 0


def write_coil_rtu(host: str, port: int, slave_id: int, addr: int, value,
                   timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> int:
    """FC05 over Modbus RTU. A truthy value sets the coil (0xFF00). Returns 0 on
    success, else the exception code."""
    frame = bytes([slave_id, 0x05]) + struct.pack(">HH", addr, 0xFF00 if value else 0x0000)
    frame += _crc_bytes(frame)
    resp = _rtu_exchange(host, port, frame, timeout, trace)
    _check_rtu_crc(resp)
    if resp[0] != slave_id:
        raise ModbusError(f"slave id mismatch: {resp[0]} != {slave_id}")
    fc = resp[1]
    if fc & 0x80:
        return resp[2]
    if fc != 0x05:
        raise ModbusError(f"unexpected function 0x{fc:02X}")
    return 0


def write_coils_rtu(host: str, port: int, slave_id: int, addr: int, values,
                    timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> int:
    """FC15 over Modbus RTU. `values` is an iterable of coil states. Returns 0 on
    success, else the exception code."""
    values = list(values)
    if not (1 <= len(values) <= 0x07B0):
        raise ValueError("values must hold 1..1968 coils")
    data = _pack_coils(values)
    frame = bytes([slave_id, 0x0F]) + struct.pack(">HHB", addr, len(values), len(data)) + data
    frame += _crc_bytes(frame)
    resp = _rtu_exchange(host, port, frame, timeout, trace)
    _check_rtu_crc(resp)
    if resp[0] != slave_id:
        raise ModbusError(f"slave id mismatch: {resp[0]} != {slave_id}")
    fc = resp[1]
    if fc & 0x80:
        return resp[2]
    if fc != 0x0F:
        raise ModbusError(f"unexpected function 0x{fc:02X}")
    return 0


def write_registers_rtu(host: str, port: int, slave_id: int, addr: int, values,
                        timeout: float = DEFAULT_TIMEOUT, trace: list = None) -> int:
    """FC16 over Modbus RTU. `values` is an iterable of 16-bit registers. Returns
    0 on success, else the exception code."""
    values = list(values)
    if not (1 <= len(values) <= 123):
        raise ValueError("values must hold 1..123 registers")
    data = b"".join(struct.pack(">H", int(v) & 0xFFFF) for v in values)
    frame = bytes([slave_id, 0x10]) + struct.pack(">HHB", addr, len(values), len(data)) + data
    frame += _crc_bytes(frame)
    resp = _rtu_exchange(host, port, frame, timeout, trace)
    _check_rtu_crc(resp)
    if resp[0] != slave_id:
        raise ModbusError(f"slave id mismatch: {resp[0]} != {slave_id}")
    fc = resp[1]
    if fc & 0x80:
        return resp[2]
    if fc != 0x10:
        raise ModbusError(f"unexpected function 0x{fc:02X}")
    return 0


# ---------------------------------------------------------------------------
# Float decoding helpers (ABCD word order)
# ---------------------------------------------------------------------------

def registers_to_float_abcd(hi_word: int, lo_word: int) -> float:
    """Decode one float from two registers in ABCD (big-endian byte) order.

    The first register holds the most-significant 16 bits of the IEEE-754
    bit pattern; the bytes on the wire are [hi.hi, hi.lo, lo.hi, lo.lo].
    """
    raw = ((hi_word & 0xFFFF) << 16) | (lo_word & 0xFFFF)
    return struct.unpack(">f", struct.pack(">I", raw))[0]


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def _parse_endpoint(text: str):
    host, _, port_s = text.partition(":")
    if not host or not port_s:
        raise SystemExit(f"endpoint must be host:port, got {text!r}")
    return host, int(port_s)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(
        description="Minimal Modbus client (TCP/RTU) for the flexem2modbus converter."
    )
    parser.add_argument("transport", choices=["tcp", "rtu"])
    parser.add_argument("endpoint", help="host:port")
    parser.add_argument("fc", choices=["fc01", "fc02", "fc03", "fc04", "fc05",
                                       "fc06", "fc15", "fc16"])
    parser.add_argument("slave_id", type=lambda s: int(s, 0))
    parser.add_argument("addr", type=lambda s: int(s, 0))
    parser.add_argument("arg",
                        help="count for reads; value for fc05/fc06; "
                             "comma list for fc15 (coils) / fc16 (registers)")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT)
    args = parser.parse_args(argv)

    host, port = _parse_endpoint(args.endpoint)
    arg = None if args.fc in ("fc15", "fc16") else int(args.arg, 0)

    try:
        if args.fc in ("fc03", "fc04"):
            values = (read_holding_tcp if args.transport == "tcp" else read_holding_rtu)(
                host, port, args.slave_id, args.addr, arg, args.timeout
            )
            print(" ".join(f"0x{v:04X}" for v in values))
        elif args.fc in ("fc01", "fc02"):
            if args.transport == "tcp":
                fn = read_coils_tcp if args.fc == "fc01" else read_discrete_inputs_tcp
            else:
                # RTU keeps the legacy route (FC01 via read_coils_rtu).
                fn = read_coils_rtu
            bits = fn(host, port, args.slave_id, args.addr, arg, args.timeout)
            print(" ".join("1" if b else "0" for b in bits))
        elif args.fc == "fc06":
            code = (write_single_tcp if args.transport == "tcp" else write_single_rtu)(
                host, port, args.slave_id, args.addr, arg, args.timeout
            )
            print(f"exception 0x{code:02X}" if code else "ok")
        elif args.fc == "fc05":
            code = (write_coil_tcp if args.transport == "tcp" else write_coil_rtu)(
                host, port, args.slave_id, args.addr, arg, args.timeout
            )
            print(f"exception 0x{code:02X}" if code else "ok")
        elif args.fc in ("fc15", "fc16"):
            parts = [int(x, 0) for x in args.arg.split(",")]
            if args.fc == "fc15":
                code = (write_coils_tcp if args.transport == "tcp" else write_coils_rtu)(
                    host, port, args.slave_id, args.addr, parts, args.timeout
                )
            else:
                code = (write_registers_tcp if args.transport == "tcp" else write_registers_rtu)(
                    host, port, args.slave_id, args.addr, parts, args.timeout
                )
            print(f"exception 0x{code:02X}" if code else "ok")
    except ModbusExceptionResponse as exc:
        print(f"EXCEPTION 0x{exc.code:02X}", file=sys.stderr)
        return 1
    except ModbusError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
