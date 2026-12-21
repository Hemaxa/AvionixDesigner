#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""UART-пульт настройки PITCH_SCALE / ROLL_SCALE / COMPASS_TAPE / ROTATIONOBJECT / ENGINE_SCALE.

Зависимость: pip install pyserial
Запуск:      python scale_control_raw.py
"""
from __future__ import annotations

import argparse
import json
import math
import queue
import threading
import time
import tkinter as tk
from tkinter import ttk, filedialog, messagebox, colorchooser
from tkinter.scrolledtext import ScrolledText

MAGIC = bytes((0x53, 0x41, 0x49, 0x4E))
BAUDS = (9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600)

DEFAULT_TICK = "#D3D3D3"
DEFAULT_M20 = "#9C4868"
DEFAULT_COMPASS_COLOR = "#FFFFFF"
DEFAULT_ROTATION_COLOR = "#FFFFFF"


def fletcher32(data: bytes) -> int:
    a = b = 0
    # Сохранён исходный алгоритм checksum из пользовательского пульта.
    for byte in data:
        a = (a + byte) & 0xFFFF
        b = (b + byte) & 0xFFFF
    return (b << 16) | a


def make_packet(param_id: int, word: int, nbytes: int = 8) -> bytes:
    """Пакет команды 0x03 с iparam (nbytes байт, big-endian)."""
    if not 0 <= param_id <= 0xFFFF:
        raise ValueError("ID param[]: 0..65535")
    if word < 0 or word >= (1 << (8 * nbytes)):
        raise ValueError(f"Данные не помещаются в {nbytes} байт")

    payload = word.to_bytes(nbytes, "big")
    data = bytearray(
        MAGIC + bytes((0x03,)) + param_id.to_bytes(2, "big")
        + len(payload).to_bytes(2, "big") + payload
    )
    size = len(data) - len(MAGIC) + 4
    data[4:4] = size.to_bytes(2, "big")
    data += fletcher32(data).to_bytes(4, "big")
    return bytes(data)


def make_raw_packet(param_id: int, word: int) -> bytes:
    """Полный 150-битный iparam = 19 байт."""
    return make_packet(param_id, word, nbytes=19)


def parse_iparam(text: str) -> int:
    value = text.strip().replace("_", "").replace(" ", "")
    if not value:
        raise ValueError("Введите iparam")
    if value.lower().startswith("150'h"):
        value = value[5:]
    elif value.lower().startswith("0x"):
        value = value[2:]
    try:
        word = int(value, 16)
    except ValueError as exc:
        raise ValueError("iparam должен быть шестнадцатеричным числом") from exc
    if word < 0 or word >= (1 << 150):
        raise ValueError("iparam превышает 150 бит")
    return word


def signed_q7(value: float, name: str) -> int:
    scaled = round(value * 128)
    if not -32768 <= scaled <= 32767:
        raise ValueError(f"{name}: значение вне диапазона signed Q7")
    return scaled & 0xFFFF


def hex_to_rgb24(s: str) -> int:
    s = s.strip().lstrip("#")
    if len(s) != 6:
        raise ValueError("Цвет должен быть #RRGGBB")
    try:
        return int(s, 16) & 0xFFFFFF
    except ValueError as exc:
        raise ValueError("Некорректный RGB-цвет") from exc


def pack_compass_tape(
    enable: int,
    tape_y: int,
    heading: float,
    color: str = DEFAULT_COMPASS_COLOR,
) -> int:
    """COMPASS_TAPE iparam map:
    [0]       enable
    [13:2]    tape Y
    [30:14]   signed heading, Q7 degrees
    [54:31]   overlay RGB888 color
    [149:55]  reserved
    """
    if enable not in (0, 1):
        raise ValueError("enable: 0 или 1")
    if not 0 <= tape_y <= 4095:
        raise ValueError("tape_y: 0..4095")
    if not -180 <= heading <= 180:
        raise ValueError("heading: -180..+180")

    heading_q7 = round(heading * 128)
    rgb = hex_to_rgb24(color)
    return enable | (tape_y << 2) | ((heading_q7 & 0x1FFFF) << 14) | (rgb << 31)


def pack_pitch_scale(
    enable: int, mode: int, cx: int, cy: int,
    pitch: float, rotation: float,
) -> int:
    if enable not in (0, 1) or mode not in (0, 1):
        raise ValueError("enable и scale_mode должны быть 0 или 1")
    if not 0 <= cx <= 4095 or not 0 <= cy <= 4095:
        raise ValueError("center_x/y: 0..4095")
    if not -90 <= pitch <= 90:
        raise ValueError("pitch: -90..+90")
    if not -180 <= rotation <= 180:
        raise ValueError("rotation: -180..+180")

    word = 0
    word |= enable
    word |= mode << 1
    word |= cx << 2
    word |= cy << 14
    word |= signed_q7(pitch, "pitch") << 26
    word |= signed_q7(rotation, "rotation") << 42
    return word


def pack_roll_scale(
    enable: int,
    cx: int,
    cy: int,
    roll: float,
    tick_color: str,
    mark20_color: str,
    color_valid: int = 1,
) -> int:
    """ROLL_SCALE iparam map:
    [0]       enable
    [13:2]    center X
    [25:14]   center Y
    [41:26]   reserved
    [57:42]   roll angle (signed Q7)
    [69:58]   reserved (zero; geometry is fixed in RTL)
    [93:70]   tick RGB888
    [117:94]  mark20 RGB888
    [118]     color_valid
    """
    if enable not in (0, 1):
        raise ValueError("enable: 0 или 1")
    if not 0 <= cx <= 4095 or not 0 <= cy <= 4095:
        raise ValueError("center_x/y: 0..4095")
    if not -180 <= roll <= 180:
        raise ValueError("roll: -180..+180")

    tick = hex_to_rgb24(tick_color)
    m20 = hex_to_rgb24(mark20_color)
    word = 0
    word |= enable
    word |= cx << 2
    word |= cy << 14
    word |= signed_q7(roll, "roll") << 42
    word |= tick << 70
    word |= m20 << 94
    word |= (1 if color_valid else 0) << 118
    return word


def pack_rotation_object(
    enable: int,
    color: str,
    cx: int,
    cy: int,
    left: int,
    top: int,
    right: int,
    bot: int,
    sqx: int,
    angle: float,
) -> int:
    """ROTATIONOBJECT iparam map, as used by the supplied RTL:
    [0]       enable
    [24:1]    RGB888 color
    [36:25]   center X
    [48:37]   center Y
    [60:49]   left
    [72:61]   top
    [84:73]   right
    [96:85]   bottom
    [104:97]  texture width sqx
    [122:105] signed sine, Q16
    [140:123] signed cosine, Q16
    [149:141] reserved

    RTL shifts sinbuf/cosbuf right by 8, therefore Q16 gives +/-256
    in the downstream signed 18-bit sin/cos registers.
    """
    if enable not in (0, 1):
        raise ValueError("enable: 0 или 1")
    if not 0 <= cx <= 4095 or not 0 <= cy <= 4095:
        raise ValueError("center_x/y: 0..4095")
    for name, value in (
        ("left", left), ("top", top), ("right", right), ("bottom", bot)
    ):
        if not 0 <= value <= 4095:
            raise ValueError(f"{name}: 0..4095")
    if not 1 <= sqx <= 255:
        raise ValueError("sqx: 1..255")
    if not math.isfinite(angle):
        raise ValueError("angle должен быть конечным числом")

    radians = math.radians(angle % 360.0)
    sin_q16 = round(math.sin(radians) * 65536) & 0x3FFFF
    cos_q16 = round(math.cos(radians) * 65536) & 0x3FFFF

    word = 0
    word |= enable
    word |= hex_to_rgb24(color) << 1
    word |= cx << 25
    word |= cy << 37
    word |= left << 49
    word |= top << 61
    word |= right << 73
    word |= bot << 85
    word |= sqx << 97
    word |= sin_q16 << 105
    word |= cos_q16 << 123
    return word


def pack_engine_scale(
    enable: int,
    panel_x: int,
    panel_y: int,
    engine_count: int,
    engine_enabled,
    actual,
    caption: str,
) -> int:
    """Pack ENGINE_SCALE parameters into the 150-bit UART payload.

    [0]       module enable
    [2:1]     engine count minus one (0..3)
    [6:3]     engine enable mask (engine 1 at bit 3)
    [18:7]    panel origin X, absolute video pixels (0..4095)
    [30:19]   panel origin Y, absolute video pixels (0..4095)
    [46:31]  reserved (zero); panel dimensions are RTL localparams
    [54:47]   caption code: 0 none, 1 НОМ, 2 ВЗЛ, 3 КР, 4 НФМ, 5 МГ
    [62:55]   engine 1 value, 0..255 = 0..100%
    [70:63]   engine 2 value
    [78:71]   engine 3 value
    [86:79]   engine 4 value
    [149:87]  reserved (zero)
    """
    if enable not in (0, 1):
        raise ValueError("enable: 0 или 1")
    if not 0 <= int(panel_x) <= 4095 or not 0 <= int(panel_y) <= 4095:
        raise ValueError("Положение панели X/Y: 0..4095")
    if not 1 <= int(engine_count) <= 4:
        raise ValueError("Количество двигателей: 1..4")

    enables = tuple(bool(v) for v in engine_enabled)
    values = tuple(float(v) for v in actual)
    if len(enables) < 4 or len(values) < 4:
        raise ValueError("Для ENGINE_SCALE нужны четыре флага и четыре значения")

    captions = {"": 0, "НОМ": 1, "ВЗЛ": 2, "КР": 3, "НФМ": 4, "МГ": 5}
    caption_code = captions.get(str(caption).strip().upper())
    if caption_code is None:
        raise ValueError("Подпись: пусто, НОМ, ВЗЛ, КР, НФМ или МГ")

    count = int(engine_count)
    mask = 0
    for i in range(count):
        if enables[i]:
            mask |= 1 << i

    # Only the panel origin is dynamic. Width, height and all details are RTL constants.
    word = 0
    word |= int(enable)
    word |= (count - 1) << 1
    word |= mask << 3
    word |= int(panel_x) << 7
    word |= int(panel_y) << 19
    word |= caption_code << 47

    for i, value in enumerate(values[:4]):
        if not math.isfinite(value) or not 0.0 <= value <= 100.0:
            raise ValueError(f"Двигатель {i + 1}: значение должно быть 0..100%")
        quantized = int(round(value * 255.0 / 100.0))
        word |= (quantized & 0xFF) << (55 + i * 8)

    if word >= (1 << 150):
        raise ValueError("ENGINE_SCALE iparam превышает 150 бит")
    return word


def pack_speedscale(d: dict) -> int:
    """SPEEDSCALE: 450 бит = param[id] (база) | param[id+1] | param[id+2] (extras)."""
    def fld(name, value, lo, hi):
        value = int(round(value))
        if not lo <= value <= hi:
            raise ValueError(f"{name}: {lo}..{hi}")
        return value

    def q4(name, v):
        return fld(name, v * 16, 0, 28800)

    base = fld("enable", d["enable"], 0, 1)
    base |= fld("X", d["x"], 0, 1819) << 1
    base |= fld("Y", d["y"], 0, 617) << 13
    base |= q4("Vcur", d["cur"]) << 25
    base |= q4("Vpred", d["pred"]) << 40
    base |= fld("V0", d["v0"] * 65536, 1, 0xFFFFFFFF) << 56
    base |= fld("K", d["k"] * 65536, 1, 0xFFFFFFFF) << 88
    base |= fld("alpha", d["alpha"], 0, 255) << 120
    base |= fld("adaptive", d["adaptive"], 0, 1) << 128

    e = 0
    for bit, key in ((0, "ext"), (1, "trend"), (2, "predv"), (7, "is_mach"),
                     (8, "edit"), (13, "minw"), (14, "maxw")):
        e |= fld(key, d[key], 0, 1) << bit
    e |= fld("airdata", d["air"], 0, 3) << 3
    e |= fld("source", d["src"], 0, 2) << 5
    e |= fld("lower_mode", d["lmode"], 0, 2) << 9
    e |= fld("lower_state", d["lstate"], 0, 3) << 11
    e |= fld("Mach задан", d["tmach"] * 100, 0, 65535) << 18
    e |= fld("Mach текущий", d["cmach"] * 100, 0, 65535) << 34
    e |= q4("Путевая", d["gs"]) << 50
    e |= fld("flap", d["flap"], 0, 4) << 66
    for name, pos in (("tgt", 74), ("vmin", 98), ("vmax", 122), ("v1", 146),
                      ("vr", 170), ("v2", 194), ("vt", 218), ("fl", 242)):
        e |= (q4(name, d[name]) | (fld(name, d["st_" + name], 0, 3) << 16)) << pos
    return base | (e << 150)


class SerialLink:
    def __init__(self):
        self.ser = None
        self.rx = queue.Queue()
        self.stop = threading.Event()
        self.thread = None

    @property
    def is_open(self):
        return self.ser is not None and self.ser.is_open

    def open(self, port: str, baud: int):
        import serial
        self.close()
        self.ser = serial.Serial(
            port, baudrate=baud, bytesize=8, parity="N", stopbits=1,
            timeout=0.05, write_timeout=1.0,
        )
        self.stop.clear()
        self.thread = threading.Thread(target=self._reader, daemon=True)
        self.thread.start()

    def _reader(self):
        while not self.stop.is_set():
            try:
                chunk = self.ser.read(256)
                if chunk:
                    self.rx.put(("rx", chunk))
            except Exception as exc:
                self.rx.put(("err", str(exc)))
                return

    def write(self, packet: bytes):
        if not self.is_open:
            raise RuntimeError("UART не подключён")
        self.ser.write(packet)
        self.ser.flush()

    def close(self):
        self.stop.set()
        if self.thread and self.thread.is_alive():
            self.thread.join(timeout=0.3)
        if self.ser:
            try:
                self.ser.close()
            except Exception:
                pass
        self.ser = None
        self.thread = None


# ---------------------------------------------------------------------------
# GUI
# ---------------------------------------------------------------------------

PITCH_SLIDERS = [
    ("center_x", "center_x — центр X, px", 0, 4095, 1, True, 300),
    ("center_y", "center_y — центр Y, px", 0, 4095, 1, True, 300),
    ("pitch_angle", "pitch_angle — тангаж, °", -90, 90, 0.5, False, 300),
    ("rotation", "rotation_angle — поворот, °", -180, 180, 1, False, 300),
]
PITCH_DEFAULTS = {
    "center_x": 960, "center_y": 540,
    "pitch_angle": 0.0, "rotation": 0.0,
}

ROLL_SLIDERS = [
    ("center_x", "center_x — центр X, px", 0, 4095, 1, True, 300),
    ("center_y", "center_y — центр Y, px", 0, 4095, 1, True, 300),
    ("roll", "roll — крен, °", -180, 180, 0.5, False, 300),
]
ROLL_DEFAULTS = {"center_x": 960, "center_y": 540, "roll": 0.0}

COMPASS_SLIDERS = [
    ("tape_y", "tape_y — положение ленты Y, px", 0, 1080, 1, True, 300),
    ("heading", "heading — курс, °", -180, 180, 0.1, False, 300),
]
COMPASS_DEFAULTS = {"tape_y": 140, "heading": 0.0}

# ROTATIONOBJECT: пользователь управляет только X и углом.
# Остальная геометрия остаётся фиксированной, чтобы не перегружать пульт.
# Исходный iparam пользователя:
# 00058591727C2007A033F89FD02CA7880001FF
# left/top — 12-битные значения в дополнительном коде: -24 / -60.
ROTATION_FIXED = {
    "center_y": 357,
    "left": 0xFE8,       # -24 в signed 12-bit
    "top": 0xFC4,        # -60 в signed 12-bit
    "right": 25,
    "bot": 61,
    "sqx": 16,
    "color": "#0000FF",
}
ROTATION_SLIDERS = [
    ("center_x", "Положение X, px", 0, 4095, 1, True, 300),
    ("angle", "Угол вращения, °", 0, 360, 0.1, False, 300),
]
ROTATION_DEFAULTS = {"center_x": 964, "angle": 46.35274424975129}

# SPEEDSCALE: скорости в км/ч (UQ4 считается в pack), Mach в единицах.
_S = lambda k, t, mx=1800, res=0.5: (k, t, 0, mx, res, False, 300)
SPEED_MAIN = [
    ("x", "X шкалы, px", 0, 1819, 1, True, 300),
    ("y", "Y шкалы, px", 0, 617, 1, True, 300),
    _S("cur", "Vcur, км/ч"), _S("pred", "Vpred, км/ч"),
    ("alpha", "alpha (0..255)", 0, 255, 1, True, 300),
    ("v0", "V0, км/ч", 0.1, 500, 0.1, False, 300),
    ("k", "K", 0.1, 500, 0.1, False, 300),
]
SPEED_MARK = [
    _S("tgt", "Vзад (IAS)"), _S("vmin", "Vmin"), _S("vmax", "Vmax"),
    _S("v1", "V1"), _S("vr", "VR"), _S("v2", "V2"), _S("vt", "VT"),
    _S("fl", "V закрылков"),
]
SPEED_IND = [
    _S("gs", "Путевая, км/ч"),
    _S("tmach", "Mach заданный", 9.99, 0.01),
    _S("cmach", "Mach текущий", 9.99, 0.01),
]
SPEED_DEFAULTS = {
    "x": 591, "y": 140, "cur": 300, "pred": 300, "alpha": 255, "v0": 22.3,
    "k": 116.4, "tgt": 320, "vmin": 220, "vmax": 600, "v1": 250, "vr": 270,
    "v2": 290, "vt": 310, "fl": 280, "gs": 300, "tmach": 0.78, "cmach": 0.78,
}
SPEED_STATES = ("0 — скрыт", "1 — норма", "2 — недостоверно", "3 — отказ")
SPEED_CHECKS = (
    ("ext", "Доп. элементы включены", 1), ("trend", "Линия тренда", 1),
    ("predv", "Прогноз достоверен", 1), ("adaptive", "Адаптивное сжатие", 1),
    ("is_mach", "Задание в Mach", 0), ("edit", "Редактирование задания", 0),
    ("minw", "Vmin широкая", 0), ("maxw", "Vmax широкая", 0),
)
SPEED_COMBOS = (
    ("air", "Airdata", ("0 — норма", "1 — жёлтый крест", "2 — красный крест"), 0),
    ("src", "Источник", ("0 — нет", "1 — вариант 1", "2 — вариант 2"), 0),
    ("lmode", "Нижняя строка",
     ("0 — нет", "1 — Mach текущий", "2 — путевая скорость"), 0),
    ("lstate", "Состояние нижней", SPEED_STATES, 0),
    ("flap", "Метка закрылков",
     ("0 — нет", "1 — 1", "2 — 2", "3 — 3", "4 — спец."), 0),
)


def run_gui(args):
    root = tk.Tk()
    root.title("UART — настройка видеомодулей")
    root.minsize(940, 720)

    link = SerialLink()
    state = {"packet": None, "after": None}
    vars_: dict[str, tk.DoubleVar] = {}
    slider_widgets: list[tk.Widget] = []
    rotation_state = {"active": False, "after": None, "last": None}

    # ---------- helpers ----------
    def write_log(msg: str):
        log.configure(state="normal")
        log.insert("end", time.strftime("%H:%M:%S ") + msg + "\n")
        log.see("end")
        log.configure(state="disabled")

    def set_text(widget, value):
        widget.delete("1.0", "end")
        widget.insert("1.0", value)

    def current_scale() -> str:
        return scale_var.get()

    def refresh_ports():
        try:
            from serial.tools import list_ports
            ports = [p.device for p in list_ports.comports()]
        except Exception:
            ports = []
        port_cb["values"] = ports
        if ports and port_var.get() not in ports:
            port_var.set(ports[0])
        write_log("Порты: " + (", ".join(ports) if ports else "не найдены"))

    def get_rotation_speed() -> float:
        raw = rotation_speed_var.get().strip().replace(",", ".")
        try:
            speed = float(raw)
        except ValueError as exc:
            raise ValueError("Скорость вращения должна быть числом") from exc
        if not math.isfinite(speed) or not 0.0 <= speed <= 3600.0:
            raise ValueError("Скорость вращения: 0..3600 °/с")
        return speed

    def get_packet():
        try:
            param_id = int(id_var.get().strip(), 0)
        except ValueError as exc:
            raise ValueError("ID param[] должен быть целым числом") from exc
        if not 0 <= param_id <= 0xFFFF:
            raise ValueError("ID param[]: 0..65535")

        scale = current_scale()
        if scale == "PITCH_SCALE":
            cx = int(round(vars_["center_x"].get()))
            cy = int(round(vars_["center_y"].get()))
            mode = int(mode_var.get().split("—")[0].strip())
            word = pack_pitch_scale(
                int(enable_var.get()), mode, cx, cy,
                float(vars_["pitch_angle"].get()),
                float(vars_["rotation"].get()),
            )
            packet = make_packet(param_id, word, nbytes=8)
            nbytes = 8
        elif scale == "ROLL_SCALE":
            cx = int(round(vars_["center_x"].get()))
            cy = int(round(vars_["center_y"].get()))
            word = pack_roll_scale(
                int(enable_var.get()), cx, cy,
                float(vars_["roll"].get()),
                tick_color_var.get(), m20_color_var.get(), color_valid=1,
            )
            packet = make_raw_packet(param_id, word)
            nbytes = 19
        elif scale == "ROTATIONOBJECT":
            # Меняются только горизонтальное положение и угол.
            # Y, прямоугольник выборки, ширина текстуры и цвет фиксированы.
            word = pack_rotation_object(
                int(enable_var.get()),
                ROTATION_FIXED["color"],
                int(round(vars_["center_x"].get())),
                ROTATION_FIXED["center_y"],
                ROTATION_FIXED["left"],
                ROTATION_FIXED["top"],
                ROTATION_FIXED["right"],
                ROTATION_FIXED["bot"],
                ROTATION_FIXED["sqx"],
                float(vars_["angle"].get()),
            )
            packet = make_raw_packet(param_id, word)
            nbytes = 19
        elif scale == "ENGINE_SCALE":
            word = pack_engine_scale(
                int(enable_var.get()),
                int(engine_x_var.get()),
                int(engine_y_var.get()),
                int(engine_count_var.get()),
                tuple(v.get() for v in engine_enabled_vars),
                tuple(v.get() for v in engine_value_vars),
                engine_caption_var.get(),
            )
            packet = make_raw_packet(param_id, word)
            nbytes = 19
        elif scale == "SPEEDSCALE":
            if param_id + 2 > 0xFFFF:
                raise ValueError("SPEEDSCALE занимает 3 param[]: ID ≤ 65533")
            d = {k: v.get() for k, v in vars_.items()}
            d.update({k: sv(k) for k in speed_vars})
            d["enable"] = int(enable_var.get())
            word = pack_speedscale(d)
            mask = (1 << 150) - 1
            packet = b"".join(
                make_raw_packet(param_id + i, (word >> (150 * i)) & mask)
                for i in range(3)
            )
            nbytes = 57
        else:  # COMPASS_TAPE
            word = pack_compass_tape(
                int(enable_var.get()),
                int(round(vars_["tape_y"].get())),
                float(vars_["heading"].get()),
                compass_color_var.get(),
            )
            packet = make_raw_packet(param_id, word)
            nbytes = 19

        return param_id, word, packet, nbytes

    def disconnect():
        if rotation_state["active"]:
            stop_rotation(log_message=False)
        link.close()
        conn_btn.configure(text="Подключить", command=connect)
        conn_lbl.configure(text="Отключено", foreground="#a00")
        write_log("Порт закрыт")

    def send(log_tx=False):
        if state["packet"] is None or not link.is_open:
            return
        try:
            link.write(state["packet"])
            if log_tx:
                write_log("TX: " + " ".join(f"{b:02X}" for b in state["packet"]))
        except Exception as exc:
            write_log("Ошибка UART: " + str(exc))
            disconnect()

    def rebuild():
        state["after"] = None
        try:
            param_id, word, packet, nbytes = get_packet()
        except (ValueError, KeyError, tk.TclError) as exc:
            state["packet"] = None
            status_var.set("Ошибка: " + str(exc))
            set_text(iparam_text, "")
            set_text(packet_text, "")
            return
        state["packet"] = packet
        is_sp = current_scale() == "SPEEDSCALE"
        ids = f"{param_id}..{param_id + 2}" if is_sp else str(param_id)
        status_var.set(
            f"Корректно: {current_scale()} → param[{ids}], {nbytes} байт"
        )
        set_text(
            iparam_text,
            f"450'h{word:0113x}" if is_sp else f"150'h{word:038x}",
        )
        set_text(packet_text, " ".join(f"{b:02X}" for b in packet))
        send()

    def update_now():
        if state["after"] is not None:
            root.after_cancel(state["after"])
            state["after"] = None
        rebuild()

    def schedule_rebuild():
        if state["after"] is not None:
            root.after_cancel(state["after"])
        state["after"] = root.after(30, rebuild)

    def send_raw_iparam():
        try:
            param_id = int(id_var.get().strip(), 0)
            word = parse_iparam(raw_iparam_var.get())
            packet = make_raw_packet(param_id, word)
            set_text(iparam_text, f"150'h{word:038x}")
            set_text(packet_text, " ".join(f"{b:02X}" for b in packet))
            status_var.set(
                f"Ручной iparam: {word.bit_length()} бит, 19 байт, param[{param_id}]"
            )
            if not link.is_open:
                write_log("iparam сформирован, UART не подключён")
                return
            link.write(packet)
            write_log("TX iparam: " + " ".join(f"{b:02X}" for b in packet))
        except Exception as exc:
            messagebox.showerror("Отправка iparam", str(exc))
            write_log("Ошибка iparam: " + str(exc))

    def connect():
        try:
            link.open(port_var.get().strip(), int(baud_var.get()))
            conn_btn.configure(text="Отключить", command=disconnect)
            conn_lbl.configure(
                text=f"Подключено: {port_var.get()}", foreground="#070"
            )
            write_log(f"Открыт {port_var.get()} @ {baud_var.get()} 8N1")
            rebuild()
        except Exception as exc:
            messagebox.showerror("UART", str(exc))

    def save_json():
        try:
            param_id, _, _, _ = get_packet()
            data = {
                "scale": current_scale(),
                "param_id": param_id,
                "enable": int(enable_var.get()),
                **{key: value.get() for key, value in vars_.items()},
            }
            if current_scale() == "PITCH_SCALE":
                data["scale_mode"] = int(mode_var.get().split("—")[0])
            elif current_scale() == "ROLL_SCALE":
                data["tick_color"] = tick_color_var.get()
                data["mark20_color"] = m20_color_var.get()
            elif current_scale() == "COMPASS_TAPE":
                data["color"] = compass_color_var.get()
            elif current_scale() == "ROTATIONOBJECT":
                data["rotation_speed"] = get_rotation_speed()
            elif current_scale() == "ENGINE_SCALE":
                data["panel_x"] = int(engine_x_var.get())
                data["panel_y"] = int(engine_y_var.get())
                data["engine_count"] = int(engine_count_var.get())
                data["engine_enabled"] = [v.get() for v in engine_enabled_vars]
                data["engine_values"] = [v.get() for v in engine_value_vars]
                data["engine_caption"] = engine_caption_var.get()
            elif current_scale() == "SPEEDSCALE":
                data["speed_vars"] = {k: str(v.get()) for k, v in speed_vars.items()}

            path = filedialog.asksaveasfilename(
                defaultextension=".json", filetypes=(("JSON", "*.json"),)
            )
            if path:
                with open(path, "w", encoding="utf-8") as file:
                    json.dump(data, file, ensure_ascii=False, indent=2)
                write_log("Сохранено: " + path)
        except Exception as exc:
            messagebox.showerror("Сохранение", str(exc))

    def load_json():
        path = filedialog.askopenfilename(filetypes=(("JSON", "*.json"),))
        if not path:
            return
        try:
            with open(path, encoding="utf-8") as file:
                data = json.load(file)
            scale = data.get("scale", "PITCH_SCALE")
            if scale == "BANK_SCALE":
                scale = "ROLL_SCALE"
            if scale not in (
                "PITCH_SCALE", "ROLL_SCALE", "COMPASS_TAPE",
                "ROTATIONOBJECT", "ENGINE_SCALE", "SPEEDSCALE"
            ):
                scale = "PITCH_SCALE"

            scale_var.set(scale)
            on_scale_change()
            id_var.set(str(data.get("param_id", args.id)))
            enable_var.set(int(data.get("enable", 1)))

            if scale == "PITCH_SCALE":
                sm = int(data.get("scale_mode", 0))
                mode_var.set(
                    f"{sm} — " + ("Линейная" if sm == 0 else "Логарифмическая")
                )
            elif scale == "ROLL_SCALE":
                if "tick_color" in data:
                    tick_color_var.set(data["tick_color"])
                    refresh_color_btn(tick_btn, tick_color_var)
                if "mark20_color" in data:
                    m20_color_var.set(data["mark20_color"])
                    refresh_color_btn(m20_btn, m20_color_var)
            elif scale == "COMPASS_TAPE":
                compass_color_var.set(data.get("color", DEFAULT_COMPASS_COLOR))
                refresh_color_btn(compass_color_btn, compass_color_var)
            elif scale == "ROTATIONOBJECT":
                rotation_speed_var.set(str(data.get("rotation_speed", 30.0)))
            elif scale == "ENGINE_SCALE":
                engine_x_var.set(max(0, min(4095, int(data.get("panel_x", data.get("engine_x", 48))))))
                engine_y_var.set(max(0, min(4095, int(data.get("panel_y", data.get("engine_y", 110))))))
                engine_count_var.set(max(1, min(4, int(data.get("engine_count", 3)))))
                engine_caption_var.set(str(data.get("engine_caption", "ВЗЛ")).upper())
                enabled = data.get("engine_enabled", [True, True, True, True])
                values = data.get("engine_values", [31.0, 33.0, 30.0, 30.0])
                for i in range(4):
                    if i < len(enabled):
                        engine_enabled_vars[i].set(bool(enabled[i]))
                    if i < len(values):
                        engine_value_vars[i].set(max(0.0, min(100.0, float(values[i]))))
                update_engine_rows()
            elif scale == "SPEEDSCALE":
                for k, v in data.get("speed_vars", {}).items():
                    if k in speed_vars:
                        speed_vars[k].set(v)

            for key in vars_:
                if key in data:
                    try:
                        vars_[key].set(float(data[key]))
                    except (TypeError, ValueError, tk.TclError):
                        pass
            rebuild()
            write_log("Загружено: " + path)
        except Exception as exc:
            messagebox.showerror("Загрузка", str(exc))

    def poll_rx():
        try:
            while True:
                kind, payload = link.rx.get_nowait()
                write_log(
                    ("RX: " if kind == "rx" else "UART error: ")
                    + (
                        " ".join(f"{byte:02X}" for byte in payload)
                        if kind == "rx" else payload
                    )
                )
                if kind == "err":
                    disconnect()
        except queue.Empty:
            pass
        root.after(60, poll_rx)

    def refresh_color_btn(btn: tk.Button, var: tk.StringVar):
        color = var.get()
        try:
            r = int(color[1:3], 16)
            g = int(color[3:5], 16)
            b = int(color[5:7], 16)
            fg = "white" if (r * 299 + g * 587 + b * 114) < 128000 else "black"
        except (ValueError, IndexError):
            fg = "black"
        btn.configure(
            text=color, background=color, foreground=fg, activebackground=color
        )

    def choose_color(var: tk.StringVar, btn: tk.Button):
        selected = colorchooser.askcolor(
            color=var.get(), parent=root, title="Цвет"
        )
        if selected and selected[1]:
            var.set(selected[1].upper())
            refresh_color_btn(btn, var)
            schedule_rebuild()

    # ---------- rotation animation ----------
    def stop_rotation(log_message=True):
        rotation_state["active"] = False
        rotation_state["last"] = None
        if rotation_state["after"] is not None:
            try:
                root.after_cancel(rotation_state["after"])
            except tk.TclError:
                pass
            rotation_state["after"] = None
        rotation_start_btn.configure(state="normal")
        rotation_stop_btn.configure(state="disabled")
        if log_message:
            write_log("ROTATIONOBJECT: вращение остановлено")

    def rotation_tick():
        rotation_state["after"] = None
        if not rotation_state["active"] or current_scale() != "ROTATIONOBJECT":
            return

        now = time.perf_counter()
        last = rotation_state["last"]
        dt = max(0.0, now - last) if last is not None else 0.0
        rotation_state["last"] = now

        try:
            speed = get_rotation_speed()
        except ValueError as exc:
            status_var.set("Ошибка: " + str(exc))
            stop_rotation()
            return

        if "angle" not in vars_:
            stop_rotation()
            return

        # Непрерывная угловая скорость, независимая от частоты Tk after().
        angle = (vars_["angle"].get() + speed * dt) % 360.0
        vars_["angle"].set(angle)
        update_now()

        # Пакет занимает 34 байта при 150-битном iparam (8N1 = 10 бит/байт).
        # Не ставим пакеты чаще, чем UART физически может их передать.
        try:
            baud = max(1, int(baud_var.get()))
        except (ValueError, tk.TclError):
            baud = 115200
        packet_bytes = len(state["packet"]) if state["packet"] else 34
        uart_ms = math.ceil(packet_bytes * 10 * 1000 / baud * 1.20)
        interval_ms = max(20, uart_ms)

        if rotation_state["active"]:
            rotation_state["after"] = root.after(interval_ms, rotation_tick)

    def start_rotation():
        if current_scale() != "ROTATIONOBJECT":
            return
        if not link.is_open:
            messagebox.showwarning("UART", "Сначала подключи порт")
            return
        try:
            get_rotation_speed()
        except ValueError as exc:
            messagebox.showerror("Вращение", str(exc))
            return

        if rotation_state["active"]:
            return
        rotation_state["active"] = True
        rotation_state["last"] = time.perf_counter()
        rotation_start_btn.configure(state="disabled")
        rotation_stop_btn.configure(state="normal")
        write_log(
            f"ROTATIONOBJECT: старт, скорость {get_rotation_speed():g} °/с, "
            f"угол {vars_['angle'].get():.1f}°"
        )
        rotation_tick()

    # ---------- top bar ----------
    top = ttk.LabelFrame(root, text="Выбор модуля и соединение")
    top.pack(fill="x", padx=8, pady=7)

    ttk.Label(top, text="Модуль:").grid(row=0, column=0, padx=(7, 3), pady=6)
    scale_var = tk.StringVar(value="PITCH_SCALE")
    scale_cb = ttk.Combobox(
        top, textvariable=scale_var, width=18,
        values=("PITCH_SCALE", "ROLL_SCALE", "COMPASS_TAPE", "ROTATIONOBJECT",
                "ENGINE_SCALE", "SPEEDSCALE"),
        state="readonly",
    )
    scale_cb.grid(row=0, column=1, padx=3)

    ttk.Label(top, text="ID param[]:").grid(row=0, column=2, padx=(14, 3))
    id_var = tk.StringVar(value=str(args.id))
    ttk.Entry(top, textvariable=id_var, width=7).grid(row=0, column=3, padx=3)

    ttk.Label(top, text="Порт:").grid(row=0, column=4, padx=(14, 3))
    port_var = tk.StringVar(value=args.port)
    port_cb = ttk.Combobox(top, textvariable=port_var, width=12)
    port_cb.grid(row=0, column=5, padx=3)
    ttk.Button(top, text="Обновить", command=refresh_ports).grid(
        row=0, column=6, padx=3
    )

    ttk.Label(top, text="Baud:").grid(row=0, column=7, padx=(10, 3))
    baud_var = tk.StringVar(value=str(args.baud))
    ttk.Combobox(
        top, textvariable=baud_var, width=9, values=tuple(map(str, BAUDS))
    ).grid(row=0, column=8, padx=3)

    conn_btn = ttk.Button(top, text="Подключить")
    conn_btn.grid(row=0, column=9, padx=8)
    conn_lbl = ttk.Label(top, text="Отключено", foreground="#a00")
    conn_lbl.grid(row=0, column=10, padx=4)

    # ---------- parameter body ----------
    body = ttk.LabelFrame(root, text="Параметры")
    body.pack(fill="x", padx=8, pady=5)
    body.columnconfigure(1, weight=1)

    enable_var = tk.IntVar(value=1)
    mode_var = tk.StringVar(value="0 — Линейная")
    tick_color_var = tk.StringVar(value=DEFAULT_TICK)
    m20_color_var = tk.StringVar(value=DEFAULT_M20)
    compass_color_var = tk.StringVar(value=DEFAULT_COMPASS_COLOR)
    rotation_speed_var = tk.StringVar(value="30")

    # ENGINE_SCALE controls. Panel size and internal geometry remain in RTL localparams.
    engine_x_var = tk.IntVar(value=48)
    engine_y_var = tk.IntVar(value=110)
    engine_count_var = tk.IntVar(value=3)
    engine_caption_var = tk.StringVar(value="ВЗЛ")
    engine_enabled_vars = [tk.BooleanVar(value=True) for _ in range(4)]
    engine_value_vars = [tk.DoubleVar(value=v) for v in (31.0, 33.0, 30.0, 30.0)]
    engine_enable_widgets = []
    engine_value_widgets = []

    ttk.Label(body, text="enable — включение модуля").grid(
        row=0, column=0, sticky="w", padx=8, pady=5
    )
    ttk.Checkbutton(body, variable=enable_var, command=schedule_rebuild).grid(
        row=0, column=1, sticky="w", padx=5
    )

    pitch_frame = ttk.Frame(body)
    roll_frame = ttk.Frame(body)
    compass_frame = ttk.Frame(body)
    rotation_frame = ttk.Frame(body)
    engine_frame = ttk.Frame(body)

    # --- ENGINE_SCALE controls ---
    # Position is sent in iparam; panel dimensions and all drawing details are RTL localparams.
    ttk.Label(engine_frame, text="Положение панели").grid(
        row=0, column=0, sticky="w", padx=8, pady=4
    )
    ttk.Label(engine_frame, text="X:").grid(row=0, column=1, sticky="e", padx=(5, 2))
    engine_x_entry = ttk.Spinbox(
        engine_frame, from_=0, to=4095, increment=1, width=7,
        textvariable=engine_x_var, command=schedule_rebuild,
    )
    engine_x_entry.grid(row=0, column=2, sticky="w", padx=2, pady=4)
    engine_x_entry.bind("<KeyRelease>", lambda _event: schedule_rebuild())
    ttk.Label(engine_frame, text="Y:").grid(row=0, column=3, sticky="e", padx=(10, 2))
    engine_y_entry = ttk.Spinbox(
        engine_frame, from_=0, to=4095, increment=1, width=7,
        textvariable=engine_y_var, command=schedule_rebuild,
    )
    engine_y_entry.grid(row=0, column=4, sticky="w", padx=2, pady=4)
    engine_y_entry.bind("<KeyRelease>", lambda _event: schedule_rebuild())

    ttk.Label(engine_frame, text="Количество двигателей").grid(
        row=1, column=0, sticky="w", padx=8, pady=4
    )
    engine_count_cb = ttk.Combobox(
        engine_frame, textvariable=engine_count_var, state="readonly",
        width=5, values=(1, 2, 3, 4),
    )
    engine_count_cb.grid(row=1, column=1, sticky="w", padx=5, pady=4)

    ttk.Label(engine_frame, text="Подпись режима").grid(
        row=2, column=0, sticky="w", padx=8, pady=4
    )
    engine_caption_cb = ttk.Combobox(
        engine_frame, textvariable=engine_caption_var, state="readonly",
        width=10, values=("", "НОМ", "ВЗЛ", "КР", "НФМ", "МГ"),
    )
    engine_caption_cb.grid(row=2, column=1, sticky="w", padx=5, pady=4)

    for i in range(4):
        row = 3 + i
        ttk.Label(engine_frame, text=f"Двигатель {i + 1}").grid(
            row=row, column=0, sticky="w", padx=8, pady=2
        )
        enabled_cb = ttk.Checkbutton(
            engine_frame, text="Включён", variable=engine_enabled_vars[i],
            command=schedule_rebuild,
        )
        enabled_cb.grid(row=row, column=1, sticky="w", padx=5, pady=2)
        value_scale = tk.Scale(
            engine_frame, from_=0, to=100, resolution=0.5,
            orient="horizontal", showvalue=True,
            variable=engine_value_vars[i], length=430,
            command=lambda _value: schedule_rebuild(),
            highlightthickness=0,
        )
        value_scale.grid(row=row, column=2, sticky="ew", padx=5, pady=2)
        engine_enable_widgets.append(enabled_cb)
        engine_value_widgets.append(value_scale)
    engine_frame.columnconfigure(2, weight=1)

    def update_engine_rows(*_):
        try:
            count = max(1, min(4, int(engine_count_var.get())))
        except (ValueError, tk.TclError):
            count = 3
        for i, (check, scale_widget) in enumerate(zip(engine_enable_widgets, engine_value_widgets)):
            state_name = "normal" if i < count else "disabled"
            check.configure(state=state_name)
            scale_widget.configure(state=state_name)

    def engine_controls_changed(*_):
        update_engine_rows()
        schedule_rebuild()

    engine_x_var.trace_add("write", lambda *_: schedule_rebuild())
    engine_y_var.trace_add("write", lambda *_: schedule_rebuild())
    engine_count_var.trace_add("write", engine_controls_changed)
    engine_caption_var.trace_add("write", lambda *_: schedule_rebuild())
    update_engine_rows()

    # --- compass controls ---
    ttk.Label(compass_frame, text="Цвет шкалы и подписей").grid(
        row=2, column=0, sticky="w", padx=8, pady=4
    )
    compass_color_btn = tk.Button(
        compass_frame, text=DEFAULT_COMPASS_COLOR, width=12, relief="groove",
        command=lambda: choose_color(compass_color_var, compass_color_btn),
    )
    compass_color_btn.grid(row=2, column=1, sticky="w", padx=5, pady=4)
    refresh_color_btn(compass_color_btn, compass_color_var)

    # --- pitch controls ---
    ttk.Label(pitch_frame, text="scale_mode — закон расположения").grid(
        row=0, column=0, sticky="w", padx=8, pady=5
    )
    ttk.Combobox(
        pitch_frame, textvariable=mode_var, state="readonly", width=28,
        values=("0 — Линейная", "1 — Логарифмическая"),
    ).grid(row=0, column=1, sticky="w", padx=5)
    mode_var.trace_add("write", lambda *_: schedule_rebuild())

    # --- roll colour controls ---
    ttk.Label(roll_frame, text="Цвет насечек (кроме 20°)").grid(
        row=0, column=0, sticky="w", padx=8, pady=4
    )
    tick_btn = tk.Button(
        roll_frame, text=DEFAULT_TICK, width=12, relief="groove",
        command=lambda: choose_color(tick_color_var, tick_btn),
    )
    tick_btn.grid(row=0, column=1, sticky="w", padx=5)
    refresh_color_btn(tick_btn, tick_color_var)

    ttk.Label(roll_frame, text="Цвет насечки 20°").grid(
        row=1, column=0, sticky="w", padx=8, pady=4
    )
    m20_btn = tk.Button(
        roll_frame, text=DEFAULT_M20, width=12, relief="groove",
        command=lambda: choose_color(m20_color_var, m20_btn),
    )
    m20_btn.grid(row=1, column=1, sticky="w", padx=5)
    refresh_color_btn(m20_btn, m20_color_var)

    # --- rotation controls: X + angle only ---
    ttk.Label(
        rotation_frame,
        text="Y=540; область=1920×1080; sqx=240; цвет=#FFFFFF (фиксировано)",
    ).grid(row=0, column=0, columnspan=3, sticky="w", padx=8, pady=(5, 2))

    rotation_control_frame = ttk.Frame(rotation_frame)
    rotation_control_frame.grid(
        row=4, column=0, columnspan=3, sticky="w", padx=8, pady=8
    )
    ttk.Label(rotation_control_frame, text="Скорость, °/с:").pack(side="left")
    ttk.Entry(
        rotation_control_frame, textvariable=rotation_speed_var, width=8
    ).pack(side="left", padx=(5, 12))
    rotation_start_btn = ttk.Button(
        rotation_control_frame, text="▶ Старт 360°", command=start_rotation
    )
    rotation_start_btn.pack(side="left", padx=4)
    rotation_stop_btn = ttk.Button(
        rotation_control_frame, text="■ Стоп", command=stop_rotation,
        state="disabled",
    )
    rotation_stop_btn.pack(side="left", padx=4)

    # --- SPEEDSCALE: 450 бит = param[id], param[id+1], param[id+2] ---
    speed_frame = ttk.Frame(body)
    speed_nb = ttk.Notebook(speed_frame)
    speed_nb.pack(fill="x", padx=4, pady=4)
    speed_tabs = {}
    for _key, _title in (("main", "Основное"), ("mark", "Маркеры"), ("ind", "Индикация")):
        speed_tabs[_key] = ttk.Frame(speed_nb)
        speed_nb.add(speed_tabs[_key], text=_title)
    speed_vars = {}

    def sv(key):
        return int(str(speed_vars[key].get()).split()[0])

    def sp_combo(parent, row, col, key, items, default):
        var = tk.StringVar(value=items[default])
        var.trace_add("write", lambda *_: schedule_rebuild())
        speed_vars[key] = var
        ttk.Combobox(
            parent, textvariable=var, values=items, state="readonly", width=20
        ).grid(row=row, column=col, sticky="w", padx=5, pady=2)

    def sp_check(parent, row, col, key, text, default):
        var = tk.IntVar(value=default)
        var.trace_add("write", lambda *_: schedule_rebuild())
        speed_vars[key] = var
        ttk.Checkbutton(parent, text=text, variable=var).grid(
            row=row, column=col, sticky="w", padx=8, pady=2
        )

    for _r, _spec in enumerate(SPEED_MARK):
        sp_combo(speed_tabs["mark"], _r, 3, "st_" + _spec[0], SPEED_STATES, 1)
    for _n, (_k, _t, _d) in enumerate(SPEED_CHECKS):
        sp_check(speed_tabs["ind"], 3 + _n // 2, _n % 2, _k, _t, _d)
    for _n, (_k, _t, _items, _d) in enumerate(SPEED_COMBOS):
        ttk.Label(speed_tabs["ind"], text=_t).grid(
            row=7 + _n, column=0, sticky="w", padx=8, pady=2
        )
        sp_combo(speed_tabs["ind"], 7 + _n, 1, _k, _items, _d)

    def clear_sliders():
        for widget in slider_widgets:
            widget.destroy()
        slider_widgets.clear()
        vars_.clear()

    def add_slider(parent, row, key, label, mn, mx, res, integer, length):
        lbl = ttk.Label(parent, text=label)
        lbl.grid(row=row, column=0, sticky="w", padx=8, pady=3)
        defaults = {
            "PITCH_SCALE": PITCH_DEFAULTS,
            "ROLL_SCALE": ROLL_DEFAULTS,
            "COMPASS_TAPE": COMPASS_DEFAULTS,
            "ROTATIONOBJECT": ROTATION_DEFAULTS,
            "SPEEDSCALE": SPEED_DEFAULTS,
        }[current_scale()]
        var = tk.DoubleVar(value=defaults.get(key, 0))
        vars_[key] = var
        entry_var = tk.StringVar()
        entry = ttk.Entry(parent, textvariable=entry_var, width=9)
        entry.grid(row=row, column=2, sticky="w", padx=(8, 8), pady=3)
        syncing = {"busy": False}

        def fmt(value):
            return str(int(round(value))) if integer else f"{value:g}"

        def slider_changed(_=None):
            if syncing["busy"]:
                return
            syncing["busy"] = True
            try:
                value = var.get()
                if integer:
                    value = round(value)
                entry_var.set(fmt(value))
            finally:
                syncing["busy"] = False
            update_now()

        def entry_changed(*_):
            if syncing["busy"]:
                return
            text = entry_var.get().strip().replace(",", ".")
            if not text:
                return
            try:
                value = float(text)
            except ValueError:
                return
            value = max(mn, min(mx, value))
            if integer:
                value = round(value)
            syncing["busy"] = True
            try:
                var.set(value)
            finally:
                syncing["busy"] = False
            schedule_rebuild()

        scale = tk.Scale(
            parent, from_=mn, to=mx, resolution=res, orient="horizontal",
            showvalue=False, variable=var, length=length,
            command=slider_changed, highlightthickness=0,
        )
        scale.grid(row=row, column=1, sticky="ew", padx=5, pady=3)
        entry_var.trace_add("write", entry_changed)
        entry_var.set(fmt(var.get()))
        parent.columnconfigure(1, weight=1)
        slider_widgets.extend([lbl, entry, scale])
        return var

    def build_sliders_for(scale: str):
        clear_sliders()
        if scale == "SPEEDSCALE":
            for tab, rows in (("main", SPEED_MAIN), ("mark", SPEED_MARK),
                              ("ind", SPEED_IND)):
                for r, spec in enumerate(rows):
                    add_slider(speed_tabs[tab], r, *spec)
            return
        specs_by_scale = {
            "PITCH_SCALE": (PITCH_SLIDERS, pitch_frame, 1),
            "ROLL_SCALE": (ROLL_SLIDERS, roll_frame, 2),
            "COMPASS_TAPE": (COMPASS_SLIDERS, compass_frame, 0),
            "ROTATIONOBJECT": (ROTATION_SLIDERS, rotation_frame, 1),
            "ENGINE_SCALE": ([], engine_frame, 0),
        }
        specs, parent, start_row = specs_by_scale[scale]
        for index, spec in enumerate(specs):
            add_slider(parent, start_row + index, *spec)

    def on_scale_change(*_):
        scale = current_scale()
        if scale != "ROTATIONOBJECT" and rotation_state["active"]:
            stop_rotation()
        body.configure(text=f"Параметры {scale}")
        pitch_frame.grid_remove()
        roll_frame.grid_remove()
        compass_frame.grid_remove()
        rotation_frame.grid_remove()
        engine_frame.grid_remove()
        speed_frame.grid_remove()

        if scale == "PITCH_SCALE":
            pitch_frame.grid(row=1, column=0, columnspan=3, sticky="ew")
        elif scale == "ROLL_SCALE":
            roll_frame.grid(row=1, column=0, columnspan=3, sticky="ew")
        elif scale == "COMPASS_TAPE":
            compass_frame.grid(row=1, column=0, columnspan=3, sticky="ew")
        elif scale == "ROTATIONOBJECT":
            rotation_frame.grid(row=1, column=0, columnspan=3, sticky="ew")
        elif scale == "ENGINE_SCALE":
            engine_frame.grid(row=1, column=0, columnspan=3, sticky="ew")
            update_engine_rows()
        else:  # SPEEDSCALE
            speed_frame.grid(row=1, column=0, columnspan=3, sticky="ew")

        build_sliders_for(scale)
        schedule_rebuild()

    scale_var.trace_add("write", on_scale_change)

    # ---------- output / raw / controls ----------
    out = ttk.LabelFrame(root, text="Сформированный iparam[149:0] и UART-пакет")
    out.pack(fill="both", expand=True, padx=8, pady=6)

    status_var = tk.StringVar(value="")
    ttk.Label(out, textvariable=status_var).pack(anchor="w", padx=8, pady=5)

    ttk.Label(out, text="iparam (150 бит):").pack(anchor="w", padx=8)
    iparam_text = tk.Text(out, height=2, wrap="word")
    iparam_text.pack(fill="x", padx=8, pady=3)

    ttk.Label(out, text="Пакет TX:").pack(anchor="w", padx=8)
    packet_text = tk.Text(out, height=4, wrap="word")
    packet_text.pack(fill="x", padx=8, pady=3)

    raw_frame = ttk.Frame(out)
    raw_frame.pack(fill="x", padx=8, pady=(5, 2))
    ttk.Label(raw_frame, text="Ввести iparam вручную (150'h / hex):").pack(side="left")
    raw_iparam_var = tk.StringVar(value="150'h" + "0" * 38)
    ttk.Entry(raw_frame, textvariable=raw_iparam_var).pack(
        side="left", fill="x", expand=True, padx=6
    )
    ttk.Button(raw_frame, text="Отправить iparam", command=send_raw_iparam).pack(
        side="left"
    )

    controls = ttk.Frame(out)
    controls.pack(fill="x", padx=8, pady=6)
    ttk.Button(controls, text="Отправить", command=lambda: send(log_tx=True)).pack(
        side="left"
    )
    ttk.Button(controls, text="Сохранить настройки", command=save_json).pack(
        side="right"
    )
    ttk.Button(controls, text="Загрузить настройки", command=load_json).pack(
        side="right", padx=5
    )

    log_frame = ttk.LabelFrame(root, text="Журнал")
    log_frame.pack(fill="both", expand=True, padx=8, pady=(0, 8))
    log = ScrolledText(log_frame, height=6, state="disabled")
    log.pack(fill="both", expand=True, padx=5, pady=5)

    # ---------- init / shutdown ----------
    def close_window():
        if rotation_state["active"]:
            stop_rotation(log_message=False)
        link.close()
        root.destroy()

    conn_btn.configure(command=connect)
    id_var.trace_add("write", lambda *_: schedule_rebuild())
    root.protocol("WM_DELETE_WINDOW", close_window)
    refresh_ports()
    on_scale_change()
    poll_rx()
    root.mainloop()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="COM4")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument(
        "--id", type=lambda value: int(value, 0), default=0,
        help="индекс param[] в tube_graph",
    )
    args = parser.parse_args()
    run_gui(args)


if __name__ == "__main__":
    main()