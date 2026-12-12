"""Safe AST math calculator and comprehensive unit/number-base converter."""

from __future__ import annotations

import ast
import math
import operator
import re
from dataclasses import dataclass
from typing import Callable


@dataclass
class CalcResult:
    kind: str  # "calculation" | "conversion"
    expression: str
    formatted_value: str
    raw_value: str
    subtitle: str
    extra_lines: list[str]


_BIN_OPS: dict[type[ast.operator], Callable[[float, float], float]] = {
    ast.Add: operator.add,
    ast.Sub: operator.sub,
    ast.Mult: operator.mul,
    ast.Div: operator.truediv,
    ast.FloorDiv: operator.floordiv,
    ast.Mod: operator.mod,
    ast.Pow: operator.pow,
    ast.BitXor: lambda a, b: float(int(a) ^ int(b)),
    ast.BitAnd: lambda a, b: float(int(a) & int(b)),
    ast.BitOr: lambda a, b: float(int(a) | int(b)),
    ast.LShift: lambda a, b: float(int(a) << int(b)),
    ast.RShift: lambda a, b: float(int(a) >> int(b)),
}

_UNARY_OPS: dict[type[ast.unaryop], Callable[[float], float]] = {
    ast.UAdd: operator.pos,
    ast.USub: operator.neg,
}

_MATH_FUNCS: dict[str, Callable[..., float]] = {
    "sqrt": math.sqrt,
    "abs": abs,
    "round": round,
    "floor": math.floor,
    "ceil": math.ceil,
    "sin": math.sin,
    "cos": math.cos,
    "tan": math.tan,
    "asin": math.asin,
    "acos": math.acos,
    "atan": math.atan,
    "log": math.log10,
    "ln": math.log,
    "log2": math.log2,
    "exp": math.exp,
    "pow": math.pow,
    "deg": math.degrees,
    "rad": math.radians,
    "min": min,
    "max": max,
    "fact": lambda x: float(math.factorial(int(x))),
}

_CONSTANTS: dict[str, float] = {
    "pi": math.pi,
    "e": math.e,
    "tau": math.tau,
}


def _eval_node(node: ast.AST) -> float:
    if isinstance(node, ast.Expression):
        return _eval_node(node.body)
    if isinstance(node, ast.Constant) and isinstance(node.value, (int, float)):
        return float(node.value)
    if isinstance(node, ast.Name):
        key = node.id.lower()
        if key in _CONSTANTS:
            return _CONSTANTS[key]
        raise ValueError(f"Unknown symbol: {node.id}")
    if isinstance(node, ast.UnaryOp) and type(node.op) in _UNARY_OPS:
        return _UNARY_OPS[type(node.op)](_eval_node(node.operand))
    if isinstance(node, ast.BinOp) and type(node.op) in _BIN_OPS:
        left = _eval_node(node.left)
        right = _eval_node(node.right)
        if isinstance(node.op, ast.Pow) and abs(right) > 1000:
            raise ValueError("Exponent too large")
        return _BIN_OPS[type(node.op)](left, right)
    if isinstance(node, ast.Call) and isinstance(node.func, ast.Name):
        fn = _MATH_FUNCS.get(node.func.id.lower())
        if fn is None:
            raise ValueError(f"Unknown function: {node.func.id}")
        args = [_eval_node(a) for a in node.args]
        return float(fn(*args))
    raise ValueError("Unsupported expression")


def _format_number(val: float) -> str:
    if math.isnan(val) or math.isinf(val):
        raise ValueError("Non-finite result")
    if abs(val - round(val)) < 1e-10 and abs(val) < 1e15:
        return f"{int(round(val)):,}".replace(",", " ")
    text = f"{val:.8f}".rstrip("0").rstrip(".")
    return text


def evaluate_math(query: str) -> CalcResult | None:
    raw = query.strip()
    if not raw:
        return None
    # Require at least one operator or math function or hex/bin literal
    normalized = raw.replace("×", "*").replace("÷", "/").replace(",", ".")
    # Support percentage shorthand like "200 + 15%" or "15% of 200"
    pct_of = re.fullmatch(r"([\d.]+)\s*%\s*(?:of|de)\s*([\d.]+)", normalized, re.IGNORECASE)
    if pct_of:
        a, b = float(pct_of.group(1)), float(pct_of.group(2))
        val = (a / 100.0) * b
        fmt = _format_number(val)
        return CalcResult(
            kind="calculation",
            expression=raw,
            formatted_value=fmt,
            raw_value=str(int(round(val)) if abs(val - round(val)) < 1e-10 else round(val, 8)),
            subtitle=f"{raw} = {fmt}",
            extra_lines=[f"{a:g}% de {b:g}", "Pressione Enter para copiar o resultado"],
        )

    # Support `^` as power in natural math if not bitwise
    expr = normalized.replace("^", "**")
    if not re.search(r"[+\-*/()]|0x[0-9a-f]+|0b[01]+|\b(sqrt|sin|cos|tan|log|ln|pi|abs|fact)\b", expr, re.IGNORECASE):
        return None
    if re.fullmatch(r"[\d.\s]+", expr):
        return None

    try:
        tree = ast.parse(expr, mode="eval")
        val = _eval_node(tree)
        fmt = _format_number(val)
    except Exception:
        return None

    extra: list[str] = []
    if abs(val - round(val)) < 1e-10 and 0 <= abs(val) < (1 << 53):
        ival = int(round(val))
        extra.append(f"Hex: {hex(ival)}   |   Bin: {bin(ival)}")
    extra.append("Enter para copiar o resultado para a área de transferência")

    raw_val = str(int(round(val))) if abs(val - round(val)) < 1e-10 else f"{val:.8f}".rstrip("0").rstrip(".")
    return CalcResult(
        kind="calculation",
        expression=raw,
        formatted_value=fmt,
        raw_value=raw_val,
        subtitle=f"{raw} = {fmt}",
        extra_lines=extra,
    )


# Unit conversion tables (factor to base unit per category)
_LINEAR_UNITS: dict[str, tuple[str, float, str]] = {
    # Length (base: meter)
    "mm": ("length", 0.001, "mm"),
    "millimeter": ("length", 0.001, "mm"),
    "millimeters": ("length", 0.001, "mm"),
    "cm": ("length", 0.01, "cm"),
    "centimeter": ("length", 0.01, "cm"),
    "centimeters": ("length", 0.01, "cm"),
    "m": ("length", 1.0, "m"),
    "meter": ("length", 1.0, "m"),
    "meters": ("length", 1.0, "m"),
    "metro": ("length", 1.0, "m"),
    "metros": ("length", 1.0, "m"),
    "km": ("length", 1000.0, "km"),
    "kilometer": ("length", 1000.0, "km"),
    "kilometers": ("length", 1000.0, "km"),
    "in": ("length", 0.0254, "in"),
    "inch": ("length", 0.0254, "in"),
    "inches": ("length", 0.0254, "in"),
    "pol": ("length", 0.0254, "in"),
    "ft": ("length", 0.3048, "ft"),
    "foot": ("length", 0.3048, "ft"),
    "feet": ("length", 0.3048, "ft"),
    "yd": ("length", 0.9144, "yd"),
    "yard": ("length", 0.9144, "yd"),
    "yards": ("length", 0.9144, "yd"),
    "mi": ("length", 1609.344, "mi"),
    "mile": ("length", 1609.344, "mi"),
    "miles": ("length", 1609.344, "mi"),
    "milha": ("length", 1609.344, "mi"),
    "milhas": ("length", 1609.344, "mi"),
    # Mass (base: kilogram)
    "mg": ("mass", 1e-6, "mg"),
    "g": ("mass", 0.001, "g"),
    "gram": ("mass", 0.001, "g"),
    "grams": ("mass", 0.001, "g"),
    "kg": ("mass", 1.0, "kg"),
    "kilogram": ("mass", 1.0, "kg"),
    "kilograms": ("mass", 1.0, "kg"),
    "lb": ("mass", 0.45359237, "lb"),
    "lbs": ("mass", 0.45359237, "lb"),
    "pound": ("mass", 0.45359237, "lb"),
    "pounds": ("mass", 0.45359237, "lb"),
    "oz": ("mass", 0.028349523125, "oz"),
    "ton": ("mass", 1000.0, "t"),
    "t": ("mass", 1000.0, "t"),
    # Data (base: byte, IEC/SI pragmatic)
    "b": ("data", 1.0, "B"),
    "byte": ("data", 1.0, "B"),
    "bytes": ("data", 1.0, "B"),
    "kb": ("data", 1024.0, "KB"),
    "kib": ("data", 1024.0, "KiB"),
    "mb": ("data", 1024.0**2, "MB"),
    "mib": ("data", 1024.0**2, "MiB"),
    "gb": ("data", 1024.0**3, "GB"),
    "gib": ("data", 1024.0**3, "GiB"),
    "tb": ("data", 1024.0**4, "TB"),
    "tib": ("data", 1024.0**4, "TiB"),
    # Speed (base: m/s)
    "m/s": ("speed", 1.0, "m/s"),
    "km/h": ("speed", 1000.0 / 3600.0, "km/h"),
    "kmh": ("speed", 1000.0 / 3600.0, "km/h"),
    "mph": ("speed", 1609.344 / 3600.0, "mph"),
    "knots": ("speed", 1852.0 / 3600.0, "kn"),
    "kn": ("speed", 1852.0 / 3600.0, "kn"),
    # Time (base: second)
    "ms": ("time", 0.001, "ms"),
    "s": ("time", 1.0, "s"),
    "sec": ("time", 1.0, "s"),
    "second": ("time", 1.0, "s"),
    "seconds": ("time", 1.0, "s"),
    "min": ("time", 60.0, "min"),
    "minute": ("time", 60.0, "min"),
    "minutes": ("time", 60.0, "min"),
    "h": ("time", 3600.0, "h"),
    "hr": ("time", 3600.0, "h"),
    "hour": ("time", 3600.0, "h"),
    "hours": ("time", 3600.0, "h"),
    "hora": ("time", 3600.0, "h"),
    "horas": ("time", 3600.0, "h"),
    "d": ("time", 86400.0, "d"),
    "day": ("time", 86400.0, "d"),
    "days": ("time", 86400.0, "d"),
    "dia": ("time", 86400.0, "d"),
    "dias": ("time", 86400.0, "d"),
    # Volume (base: liter)
    "ml": ("volume", 0.001, "mL"),
    "l": ("volume", 1.0, "L"),
    "liter": ("volume", 1.0, "L"),
    "liters": ("volume", 1.0, "L"),
    "litro": ("volume", 1.0, "L"),
    "litros": ("volume", 1.0, "L"),
    "gal": ("volume", 3.785411784, "gal"),
    "gallon": ("volume", 3.785411784, "gal"),
    "cup": ("volume", 0.2365882365, "cup"),
}

_TEMP_ALIASES = {
    "c": "C",
    "°c": "C",
    "celsius": "C",
    "f": "F",
    "°f": "F",
    "fahrenheit": "F",
    "k": "K",
    "kelvin": "K",
}

_CONV_RE = re.compile(
    r"^\s*(-?\d+(?:[.,]\d+)?)\s*([a-zA-Z°/]+)\s+(?:to|in|em|para|->)\s+([a-zA-Z°/]+)\s*$",
    re.IGNORECASE,
)


def _convert_temp(val: float, src: str, dst: str) -> float:
    if src == "C":
        c = val
    elif src == "F":
        c = (val - 32.0) * 5.0 / 9.0
    else:
        c = val - 273.15
    if dst == "C":
        return c
    if dst == "F":
        return c * 9.0 / 5.0 + 32.0
    return c + 273.15


def evaluate_conversion(query: str) -> CalcResult | None:
    m = _CONV_RE.match(query)
    if not m:
        return None
    val = float(m.group(1).replace(",", "."))
    src_raw = m.group(2).lower()
    dst_raw = m.group(3).lower()

    # Temperature
    if src_raw in _TEMP_ALIASES and dst_raw in _TEMP_ALIASES:
        src_t = _TEMP_ALIASES[src_raw]
        dst_t = _TEMP_ALIASES[dst_raw]
        out = _convert_temp(val, src_t, dst_t)
        fmt = f"{_format_number(out)} °{dst_t}" if dst_t in ("C", "F") else f"{_format_number(out)} K"
        return CalcResult(
            kind="conversion",
            expression=query.strip(),
            formatted_value=fmt,
            raw_value=fmt,
            subtitle=f"{val:g} °{src_t} = {fmt}",
            extra_lines=["Conversão de Temperatura", "Enter para copiar o resultado"],
        )

    # Linear units
    if src_raw in _LINEAR_UNITS and dst_raw in _LINEAR_UNITS:
        src_cat, src_factor, src_label = _LINEAR_UNITS[src_raw]
        dst_cat, dst_factor, dst_label = _LINEAR_UNITS[dst_raw]
        if src_cat != dst_cat:
            return None
        out = (val * src_factor) / dst_factor
        fmt = f"{_format_number(out)} {dst_label}"
        return CalcResult(
            kind="conversion",
            expression=query.strip(),
            formatted_value=fmt,
            raw_value=fmt,
            subtitle=f"{val:g} {src_label} = {fmt}",
            extra_lines=[f"Conversão ({src_cat})", "Enter para copiar o resultado"],
        )
    return None
