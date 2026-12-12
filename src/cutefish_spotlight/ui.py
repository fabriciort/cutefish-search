"""Native PyQt6 macOS-26-Tahoe-faithful Spotlight UI for Debian 13 & CutefishOS 1.0.

Visual behavior mirrors macOS 26 Spotlight:
- Starts as a sleek floating Liquid Glass capsule pill (680x62, radius 31) with 4 subtle
  circular browse-mode buttons (Apps, Files, Actions, Clipboard) on the right.
- Expands smoothly downward into a single clean rounded Liquid Glass card only when typing
  or entering a browse mode (with inline autocomplete, top-hit icon on the right, translucent
  glass selection highlight, clean single-column rows, and optional Ctrl+P preview drawer).
- Speaks `cutefish_surface_blur_v1` (real compositor Liquid Glass) and `cutefish_window_hints_v1`
  (`skip_taskbar`, `above_dock`, `center` resize) directly to `cutefish-compositor`.
"""

from __future__ import annotations

import argparse
import datetime
import os
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path
from typing import Any

from . import __app_name__, __version__
from .config import SpotlightConfig
from .cutefish_wayland import CutefishWaylandBridge, get_qt_wayland_handles
from .engine import SearchResult, SpotlightEngine
from .ipc import (
    UnixIpcServer,
    daemon_socket_path,
    parse_spotlight_uri,
    send_ipc_message,
    ui_socket_path,
)

PILL_WIDTH = 680
PILL_HEIGHT = 62
PILL_RADIUS = 31
EXPANDED_RADIUS = 24
ROW_HEIGHT = 44

IMAGE_EXTS = {".png", ".jpg", ".jpeg", ".webp", ".bmp", ".gif"}
TEXT_PREVIEW_EXTS = {
    ".txt", ".md", ".json", ".yaml", ".yml", ".toml", ".ini", ".cfg",
    ".py", ".sh", ".js", ".ts", ".c", ".h", ".cpp", ".rs", ".go", ".html", ".css", ".xml", ".csv",
}


def _human_size(num: int) -> str:
    val = float(num)
    for unit in ("B", "KB", "MB", "GB", "TB"):
        if val < 1024.0:
            return f"{val:.1f} {unit}" if unit != "B" else f"{int(val)} B"
        val /= 1024.0
    return f"{val:.1f} PB"


def _human_time(ts: float) -> str:
    if not ts:
        return "—"
    try:
        return datetime.datetime.fromtimestamp(ts).strftime("%d/%m/%Y %H:%M")
    except Exception:
        return "—"


def _detect_dark_theme(config: SpotlightConfig) -> bool:
    if config.theme == "dark":
        return True
    if config.theme == "light":
        return False
    env_theme = (os.environ.get("GTK_THEME") or "").lower()
    if "dark" in env_theme:
        return True
    try:
        from PyQt6.QtWidgets import QApplication
        app = QApplication.instance()
        if app is not None:
            return app.palette().window().color().lightness() < 128
    except Exception:
        pass
    return True


def _build_stylesheet(dark: bool, compositor_mode: str, radius: int) -> str:
    if dark:
        if compositor_mode == "glass":
            shell_bg = "transparent"
            shell_border = "1px solid rgba(255, 255, 255, 34)"
        elif compositor_mode == "blur":
            shell_bg = "rgba(22, 24, 30, 150)"
            shell_border = "1px solid rgba(255, 255, 255, 38)"
        else:
            shell_bg = "rgba(20, 22, 27, 232)"
            shell_border = "1px solid rgba(255, 255, 255, 42)"
        text = "#F5F7FA"
        placeholder = "rgba(245, 247, 250, 115)"
        muted = "rgba(235, 240, 248, 130)"
        sep = "rgba(255, 255, 255, 24)"
        circle_bg = "rgba(255, 255, 255, 16)"
        circle_border = "rgba(255, 255, 255, 32)"
        circle_hover = "rgba(255, 255, 255, 34)"
        circle_active = "rgba(255, 255, 255, 56)"
        sel_bg = "rgba(255, 255, 255, 34)"
        hover_bg = "rgba(255, 255, 255, 16)"
        chip_bg = "rgba(255, 255, 255, 22)"
        drawer_bg = "rgba(255, 255, 255, 14)"
    else:
        if compositor_mode == "glass":
            shell_bg = "transparent"
            shell_border = "1px solid rgba(255, 255, 255, 140)"
        elif compositor_mode == "blur":
            shell_bg = "rgba(246, 247, 251, 165)"
            shell_border = "1px solid rgba(0, 0, 0, 24)"
        else:
            shell_bg = "rgba(246, 247, 251, 238)"
            shell_border = "1px solid rgba(0, 0, 0, 28)"
        text = "#111827"
        placeholder = "rgba(17, 24, 39, 105)"
        muted = "rgba(17, 24, 39, 128)"
        sep = "rgba(0, 0, 0, 18)"
        circle_bg = "rgba(0, 0, 0, 12)"
        circle_border = "rgba(0, 0, 0, 24)"
        circle_hover = "rgba(0, 0, 0, 22)"
        circle_active = "rgba(0, 0, 0, 38)"
        sel_bg = "rgba(0, 0, 0, 20)"
        hover_bg = "rgba(0, 0, 0, 10)"
        chip_bg = "rgba(0, 0, 0, 14)"
        drawer_bg = "rgba(0, 0, 0, 8)"

    return f"""
    QWidget#SpotlightRoot {{
        background: transparent;
    }}
    QFrame#SpotlightShell {{
        background-color: {shell_bg};
        border: {shell_border};
        border-radius: {radius}px;
    }}
    QLineEdit#SearchInput {{
        background: transparent;
        border: none;
        color: {text};
        font-size: 22px;
        font-weight: 400;
        padding: 0px;
        selection-background-color: rgba(10, 132, 255, 180);
    }}
    QLabel#InlineHint {{
        color: {muted};
        font-size: 16px;
        font-weight: 400;
        padding-left: 4px;
    }}
    QPushButton.CircleModeBtn {{
        background-color: {circle_bg};
        border: 1px solid {circle_border};
        border-radius: 19px;
        min-width: 38px;
        max-width: 38px;
        min-height: 38px;
        max-height: 38px;
        padding: 0px;
    }}
    QPushButton.CircleModeBtn:hover {{
        background-color: {circle_hover};
    }}
    QPushButton.CircleModeBtn[active="true"] {{
        background-color: {circle_active};
        border: 1px solid rgba(255, 255, 255, 95);
    }}
    QPushButton#ModeChip {{
        background-color: {chip_bg};
        color: {text};
        border: none;
        border-radius: 12px;
        padding: 4px 10px;
        font-size: 12px;
        font-weight: 500;
    }}
    QPushButton#ModeChip:hover {{
        background-color: {circle_hover};
    }}
    QFrame#Divider {{
        background-color: {sep};
        max-height: 1px;
        min-height: 1px;
    }}
    QListWidget#ResultsList {{
        background: transparent;
        border: none;
        outline: none;
        color: {text};
        padding: 4px 8px 8px 8px;
    }}
    QListWidget#ResultsList::item {{
        background: transparent;
        border: none;
        border-radius: 11px;
        padding: 0px;
        margin: 1px 0px;
    }}
    QListWidget#ResultsList::item:selected {{
        background-color: {sel_bg};
        color: {text};
    }}
    QListWidget#ResultsList::item:hover:!selected {{
        background-color: {hover_bg};
    }}
    QScrollBar:vertical {{
        background: transparent;
        width: 5px;
        margin: 4px 2px 4px 0px;
    }}
    QScrollBar::handle:vertical {{
        background: {circle_hover};
        border-radius: 2px;
        min-height: 24px;
    }}
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {{
        height: 0px;
    }}
    QFrame#CalcHero {{
        background-color: {drawer_bg};
        border-radius: 14px;
        padding: 10px 14px;
    }}
    QLabel#CalcValue {{
        color: {text};
        font-size: 26px;
        font-weight: 600;
    }}
    QLabel#CalcSub {{
        color: {muted};
        font-size: 12px;
    }}
    QFrame#PreviewDrawer {{
        background-color: {drawer_bg};
        border-radius: 12px;
        padding: 8px 12px;
    }}
    QLabel#DrawerMeta {{
        color: {muted};
        font-size: 12px;
    }}
    QTextEdit#DrawerText {{
        background: transparent;
        border: none;
        color: {text};
        font-family: monospace;
        font-size: 11px;
    }}
    """


def run_gui(
    start_hidden: bool = False,
    initial_query: str = "",
    initial_mode: str = "all",
) -> int:
    # Silence noisy Qt SVG theme & Wayland text-input warnings before Qt starts
    existing_rules = os.environ.get("QT_LOGGING_RULES", "")
    extra_rules = "qt.svg.warning=false;qt.qpa.wayland.textinput.warning=false"
    os.environ["QT_LOGGING_RULES"] = f"{existing_rules};{extra_rules}".strip(";")

    try:
        from PyQt6.QtCore import QEvent, QObject, QPointF, QRect, QRectF, QSize, Qt, QTimer, pyqtSignal
        from PyQt6.QtGui import (
            QColor,
            QFont,
            QFontMetrics,
            QIcon,
            QKeyEvent,
            QPainter,
            QPainterPath,
            QPen,
            QPixmap,
        )
        from PyQt6.QtWidgets import (
            QApplication,
            QCheckBox,
            QComboBox,
            QDialog,
            QDialogButtonBox,
            QFileDialog,
            QFormLayout,
            QFrame,
            QHBoxLayout,
            QLabel,
            QLineEdit,
            QListWidget,
            QListWidgetItem,
            QPushButton,
            QStyle,
            QStyledItemDelegate,
            QStyleOptionViewItem,
            QTextEdit,
            QVBoxLayout,
            QWidget,
        )
    except ImportError as exc:
        print(
            f"Erro: PyQt6 não está instalado ({exc}).\n"
            "No Debian 13 / CutefishOS, instale com:\n"
            "  sudo apt install python3-pyqt6 python3-pyqt6.qtsvg",
            file=sys.stderr,
        )
        return 1

    # Pure QPainter crisp vector glyphs (zero SVG warnings, zero broken theme icons)
    def make_glyph_icon(kind: str, color_hex: str = "#F3F4F6", size: int = 22) -> QIcon:
        pm = QPixmap(size, size)
        pm.fill(Qt.GlobalColor.transparent)
        p = QPainter(pm)
        if not p.isActive():
            return QIcon()
        p.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        col = QColor(color_hex)
        pen = QPen(col, max(1.6, size * 0.085), Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)
        p.setPen(pen)
        p.setBrush(Qt.BrushStyle.NoBrush)

        s = float(size)
        if kind == "search":
            r = s * 0.28
            cx, cy = s * 0.43, s * 0.43
            p.drawEllipse(QPointF(cx, cy), r, r)
            p.drawLine(QPointF(cx + r * 0.72, cy + r * 0.72), QPointF(s * 0.84, s * 0.84))
        elif kind == "apps":
            # macOS-style "A" / Apps triad
            p.drawLine(QPointF(s * 0.50, s * 0.18), QPointF(s * 0.22, s * 0.78))
            p.drawLine(QPointF(s * 0.50, s * 0.18), QPointF(s * 0.78, s * 0.78))
            p.drawLine(QPointF(s * 0.31, s * 0.60), QPointF(s * 0.69, s * 0.60))
        elif kind == "files":
            path = QPainterPath()
            path.moveTo(s * 0.16, s * 0.30)
            path.lineTo(s * 0.42, s * 0.30)
            path.lineTo(s * 0.50, s * 0.38)
            path.lineTo(s * 0.84, s * 0.38)
            path.lineTo(s * 0.84, s * 0.76)
            path.lineTo(s * 0.16, s * 0.76)
            path.closeSubpath()
            p.drawPath(path)
        elif kind == "actions":
            # Stacked layers icon (matching macOS 26 Actions circle)
            p.drawPolygon([QPointF(s * 0.50, s * 0.20), QPointF(s * 0.82, s * 0.38), QPointF(s * 0.50, s * 0.54), QPointF(s * 0.18, s * 0.38)])
            p.drawLine(QPointF(s * 0.20, s * 0.54), QPointF(s * 0.50, s * 0.70))
            p.drawLine(QPointF(s * 0.80, s * 0.54), QPointF(s * 0.50, s * 0.70))
            p.drawLine(QPointF(s * 0.20, s * 0.67), QPointF(s * 0.50, s * 0.83))
            p.drawLine(QPointF(s * 0.80, s * 0.67), QPointF(s * 0.50, s * 0.83))
        elif kind == "clipboard":
            p.drawRoundedRect(QRectF(s * 0.24, s * 0.24, s * 0.52, s * 0.60), s * 0.08, s * 0.08)
            p.drawRoundedRect(QRectF(s * 0.38, s * 0.15, s * 0.24, s * 0.14), s * 0.05, s * 0.05)
        elif kind == "calc":
            p.drawRoundedRect(QRectF(s * 0.20, s * 0.16, s * 0.60, s * 0.68), s * 0.10, s * 0.10)
            p.drawLine(QPointF(s * 0.34, s * 0.52), QPointF(s * 0.46, s * 0.52))
            p.drawLine(QPointF(s * 0.40, s * 0.46), QPointF(s * 0.40, s * 0.58))
            p.drawLine(QPointF(s * 0.56, s * 0.52), QPointF(s * 0.68, s * 0.52))
            p.drawLine(QPointF(s * 0.34, s * 0.68), QPointF(s * 0.68, s * 0.68))
        elif kind == "web":
            p.drawEllipse(QRectF(s * 0.18, s * 0.18, s * 0.64, s * 0.64))
            p.drawLine(QPointF(s * 0.18, s * 0.50), QPointF(s * 0.82, s * 0.50))
            p.drawEllipse(QRectF(s * 0.36, s * 0.18, s * 0.28, s * 0.64))
        elif kind == "doc":
            p.drawRoundedRect(QRectF(s * 0.24, s * 0.16, s * 0.52, s * 0.68), s * 0.08, s * 0.08)
            p.drawLine(QPointF(s * 0.34, s * 0.38), QPointF(s * 0.66, s * 0.38))
            p.drawLine(QPointF(s * 0.34, s * 0.52), QPointF(s * 0.66, s * 0.52))
            p.drawLine(QPointF(s * 0.34, s * 0.66), QPointF(s * 0.54, s * 0.66))
        else:
            p.drawRoundedRect(QRectF(s * 0.20, s * 0.20, s * 0.60, s * 0.60), s * 0.14, s * 0.14)
        p.end()
        return QIcon(pm)

    def make_badge_icon(kind: str, size: int = 30) -> QIcon:
        colors = {
            "calc": "#FF9F0A",
            "conversion": "#FF9F0A",
            "dictionary": "#BF5AF2",
            "folder": "#0A84FF",
            "file": "#64D2FF",
            "action": "#30D158",
            "clipboard": "#5E5CE6",
            "web": "#0A84FF",
            "url": "#0A84FF",
            "app": "#6366F1",
        }
        glyph_map = {
            "calc": "calc",
            "conversion": "calc",
            "folder": "files",
            "file": "doc",
            "action": "actions",
            "clipboard": "clipboard",
            "web": "web",
            "url": "web",
            "app": "apps",
        }
        pm = QPixmap(size, size)
        pm.fill(Qt.GlobalColor.transparent)
        p = QPainter(pm)
        if not p.isActive():
            return QIcon()
        p.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        bg = QColor(colors.get(kind, "#52525B"))
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(bg)
        p.drawRoundedRect(QRectF(1, 1, size - 2, size - 2), size * 0.24, size * 0.24)
        inner = make_glyph_icon(glyph_map.get(kind, "doc"), "#FFFFFF", int(size * 0.66))
        inner_pm = inner.pixmap(QSize(int(size * 0.66), int(size * 0.66)))
        if not inner_pm.isNull():
            off = (size - inner_pm.width()) // 2
            p.drawPixmap(off, off, inner_pm)
        p.end()
        return QIcon(pm)

    class SpotlightRowDelegate(QStyledItemDelegate):
        """Renders macOS 26 Tahoe crisp single-line rows with right-aligned subtle hint."""

        def __init__(self, parent: QObject | None = None) -> None:
            super().__init__(parent)
            self.dark = True

        def sizeHint(self, option: QStyleOptionViewItem, index: Any) -> QSize:
            kind = index.data(Qt.ItemDataRole.UserRole + 3)
            if kind == "header":
                return QSize(option.rect.width(), 24)
            return QSize(option.rect.width(), ROW_HEIGHT)

        def paint(self, painter: QPainter, option: QStyleOptionViewItem, index: Any) -> None:
            if not painter.isActive():
                return
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)

            rect = option.rect
            kind = index.data(Qt.ItemDataRole.UserRole + 3)
            title = str(index.data(Qt.ItemDataRole.DisplayRole) or "")
            subtitle = str(index.data(Qt.ItemDataRole.UserRole + 1) or "")
            hint = str(index.data(Qt.ItemDataRole.UserRole + 2) or "")
            icon = index.data(Qt.ItemDataRole.DecorationRole)

            if kind == "header":
                hdr_col = QColor(235, 240, 248, 120) if self.dark else QColor(17, 24, 39, 120)
                f = QFont(option.font)
                f.setPointSize(9)
                f.setBold(True)
                painter.setFont(f)
                painter.setPen(hdr_col)
                painter.drawText(rect.adjusted(12, 4, -12, 0), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft, title)
                painter.restore()
                return

            selected = bool(option.state & QStyle.StateFlag.State_Selected)
            hovered = bool(option.state & QStyle.StateFlag.State_MouseOver)

            if selected:
                bg = QColor(255, 255, 255, 36) if self.dark else QColor(0, 0, 0, 22)
                painter.setPen(Qt.PenStyle.NoPen)
                painter.setBrush(bg)
                painter.drawRoundedRect(QRectF(rect.adjusted(2, 1, -2, -1)), 11.0, 11.0)
            elif hovered:
                bg = QColor(255, 255, 255, 16) if self.dark else QColor(0, 0, 0, 10)
                painter.setPen(Qt.PenStyle.NoPen)
                painter.setBrush(bg)
                painter.drawRoundedRect(QRectF(rect.adjusted(2, 1, -2, -1)), 11.0, 11.0)

            # Icon on left
            icon_size = 28
            icon_rect = QRect(rect.left() + 12, rect.top() + (rect.height() - icon_size) // 2, icon_size, icon_size)
            if isinstance(icon, QIcon) and not icon.isNull():
                icon.paint(painter, icon_rect)

            text_color = QColor("#F5F7FA") if self.dark else QColor("#111827")
            muted_color = QColor(235, 240, 248, 130) if self.dark else QColor(17, 24, 39, 125)

            # Right-aligned subtle action hint on selected row (or muted folder path for files)
            right_margin = 14
            right_text = hint if selected else (subtitle if kind in ("file", "folder") else "")
            right_width = 0
            if right_text:
                rf = QFont(option.font)
                rf.setPointSize(11)
                painter.setFont(rf)
                rfm = QFontMetrics(rf)
                max_right = 210
                elided_right = rfm.elidedText(right_text, Qt.TextElideMode.ElideMiddle, max_right)
                right_width = rfm.horizontalAdvance(elided_right) + 18
                painter.setPen(muted_color)
                rrect = QRect(rect.right() - right_width, rect.top(), right_width - right_margin, rect.height())
                painter.drawText(rrect, Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignRight, elided_right)

            # Main title (crisp, single-line macOS 26 style)
            tf = QFont(option.font)
            tf.setPointSize(13)
            tf.setWeight(QFont.Weight.Medium if selected else QFont.Weight.Normal)
            painter.setFont(tf)
            tfm = QFontMetrics(tf)
            avail_w = max(80, rect.width() - (icon_size + 28) - right_width - 10)
            elided_title = tfm.elidedText(title, Qt.TextElideMode.ElideRight, avail_w)
            painter.setPen(text_color)
            trect = QRect(icon_rect.right() + 12, rect.top(), avail_w, rect.height())
            painter.drawText(trect, Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft, elided_title)

            painter.restore()

    class IpcBridge(QObject):
        command_received = pyqtSignal(dict)

    class SettingsDialog(QDialog):
        def __init__(self, cfg: SpotlightConfig, parent: QWidget | None = None) -> None:
            super().__init__(parent)
            self.cfg = cfg
            self.setWindowTitle("Preferências do Cutefish Spotlight")
            self.setMinimumWidth(460)
            layout = QVBoxLayout(self)

            form = QFormLayout()
            self.theme_combo = QComboBox()
            self.theme_combo.addItems(["auto", "dark", "light"])
            self.theme_combo.setCurrentText(cfg.theme)
            form.addRow("Tema visual:", self.theme_combo)

            self.effect_combo = QComboBox()
            self.effect_combo.addItem("Liquid Glass (Cutefish nativo)", "glass")
            self.effect_combo.addItem("Blur Simples (Compositor)", "blur")
            self.effect_combo.addItem("Fosco Sólido (Sem blur)", "solid")
            self.effect_combo.setCurrentIndex(max(0, self.effect_combo.findData(cfg.surface_effect)))
            form.addRow("Efeito de vidro:", self.effect_combo)

            self.dirs_edit = QLineEdit(", ".join(cfg.indexed_dirs))
            dir_row = QHBoxLayout()
            dir_row.addWidget(self.dirs_edit)
            add_dir_btn = QPushButton("Adicionar…")
            add_dir_btn.clicked.connect(self._pick_dir)
            dir_row.addWidget(add_dir_btn)
            form.addRow("Pastas indexadas:", dir_row)

            self.excl_edit = QLineEdit(", ".join(cfg.excluded_paths))
            self.excl_edit.setPlaceholderText("Ex.: ~/Segredos, ~/VMs")
            form.addRow("Privacidade (excluir):", self.excl_edit)

            self.chk_content = QCheckBox("Indexar conteúdo de arquivos de texto/código")
            self.chk_content.setChecked(cfg.index_file_contents)
            form.addRow("", self.chk_content)

            self.chk_clip = QCheckBox("Ativar histórico pesquisável da Área de Transferência")
            self.chk_clip.setChecked(cfg.enable_clipboard_history)
            form.addRow("", self.chk_clip)

            self.chk_plocate = QCheckBox("Usar plocate do Debian como busca complementar")
            self.chk_plocate.setChecked(cfg.enable_plocate_fallback)
            form.addRow("", self.chk_plocate)

            self.chk_reef = QCheckBox("Descobrir apps macOS instalados via Reef")
            self.chk_reef.setChecked(cfg.enable_reef_apps)
            form.addRow("", self.chk_reef)

            self.chk_web = QCheckBox("Ativar sugestão de busca na Web")
            self.chk_web.setChecked(cfg.enable_web_search)
            form.addRow("", self.chk_web)

            layout.addLayout(form)
            buttons = QDialogButtonBox(
                QDialogButtonBox.StandardButton.Save | QDialogButtonBox.StandardButton.Cancel
            )
            buttons.accepted.connect(self._save)
            buttons.rejected.connect(self.reject)
            layout.addWidget(buttons)

        def _pick_dir(self) -> None:
            chosen = QFileDialog.getExistingDirectory(self, "Escolher pasta para indexar", str(Path.home()))
            if chosen:
                cur = [d.strip() for d in self.dirs_edit.text().split(",") if d.strip()]
                if chosen not in cur:
                    cur.append(chosen)
                    self.dirs_edit.setText(", ".join(cur))

        def _save(self) -> None:
            self.cfg.theme = self.theme_combo.currentText()
            self.cfg.surface_effect = str(self.effect_combo.currentData() or "glass")
            self.cfg.indexed_dirs = [d.strip() for d in self.dirs_edit.text().split(",") if d.strip()] or [str(Path.home())]
            self.cfg.excluded_paths = [d.strip() for d in self.excl_edit.text().split(",") if d.strip()]
            self.cfg.index_file_contents = self.chk_content.isChecked()
            self.cfg.enable_clipboard_history = self.chk_clip.isChecked()
            self.cfg.enable_plocate_fallback = self.chk_plocate.isChecked()
            self.cfg.enable_reef_apps = self.chk_reef.isChecked()
            self.cfg.enable_web_search = self.chk_web.isChecked()
            self.cfg.save()
            self.accept()

    class SpotlightWindow(QWidget):
        BROWSE_MODES = [
            ("apps", "Aplicativos", "Ctrl+1"),
            ("files", "Arquivos", "Ctrl+2"),
            ("actions", "Ações", "Ctrl+3"),
            ("clipboard", "Clipboard", "Ctrl+4"),
        ]

        def __init__(self, engine: SpotlightEngine) -> None:
            super().__init__()
            self.engine = engine
            self.current_mode = "all"
            self.current_results: list[SearchResult] = []
            self._history_index = -1
            self._history_cache: list[str] = []
            self._show_drawer = False
            self._expanded = False
            self._inline_completion = ""
            self._icon_cache: dict[str, QIcon] = {}
            self._wayland_bridge = CutefishWaylandBridge()
            self._compositor_mode = "fallback"

            self.setObjectName("SpotlightRoot")
            self.setWindowTitle(__app_name__)
            # NOTE: Do NOT use Qt.WindowType.Tool on Wayland — it breaks zwp_text_input_v3 focus!
            # Instead, `cutefish_window_hints_v1` sets skip_taskbar=1 and level=above_dock cleanly.
            self.setWindowFlags(
                Qt.WindowType.FramelessWindowHint
                | Qt.WindowType.WindowStaysOnTopHint
            )
            self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground, True)
            self.setFixedWidth(PILL_WIDTH)

            self._build_ui()
            self._apply_theme()

            self._search_timer = QTimer(self)
            self._search_timer.setSingleShot(True)
            self._search_timer.setInterval(35)
            self._search_timer.timeout.connect(self._execute_search)

            stats = self.engine.index_store.get_stats()
            if stats["total_files"] == 0 and not stats["indexing"]:
                self._trigger_reindex()

            self._update_layout_state(expanded=False)

        def _build_ui(self) -> None:
            self._outer_layout = QVBoxLayout(self)
            self._outer_layout.setContentsMargins(0, 0, 0, 0)
            self._outer_layout.setSpacing(0)

            self.shell = QFrame()
            self.shell.setObjectName("SpotlightShell")
            shell_layout = QVBoxLayout(self.shell)
            shell_layout.setContentsMargins(0, 0, 0, 0)
            shell_layout.setSpacing(0)

            # ─── Top Capsule Search Bar (62px) ───
            self.top_bar = QWidget()
            self.top_bar.setFixedHeight(PILL_HEIGHT)
            top_row = QHBoxLayout(self.top_bar)
            top_row.setContentsMargins(20, 0, 14, 0)
            top_row.setSpacing(10)

            self.search_icon_lbl = QLabel()
            self.search_icon_lbl.setFixedSize(24, 24)
            self.search_icon_lbl.setAlignment(Qt.AlignmentFlag.AlignCenter)
            top_row.addWidget(self.search_icon_lbl)

            self.mode_chip = QPushButton("")
            self.mode_chip.setObjectName("ModeChip")
            self.mode_chip.setCursor(Qt.CursorShape.PointingHandCursor)
            self.mode_chip.clicked.connect(lambda: self.set_mode("all"))
            self.mode_chip.setVisible(False)
            top_row.addWidget(self.mode_chip)

            self.search_input = QLineEdit()
            self.search_input.setObjectName("SearchInput")
            self.search_input.setPlaceholderText("Busca do Spotlight")
            self.search_input.textChanged.connect(self._on_text_changed)
            self.search_input.installEventFilter(self)
            top_row.addWidget(self.search_input, 1)

            self.inline_hint = QLabel("")
            self.inline_hint.setObjectName("InlineHint")
            self.inline_hint.setVisible(False)
            top_row.addWidget(self.inline_hint)

            # 4 macOS-26 circular browse buttons (visible when idle)
            self.circle_wrap = QWidget()
            circle_row = QHBoxLayout(self.circle_wrap)
            circle_row.setContentsMargins(0, 0, 0, 0)
            circle_row.setSpacing(6)
            self.circle_buttons: dict[str, QPushButton] = {}
            for key, label, shortcut in self.BROWSE_MODES:
                btn = QPushButton()
                btn.setProperty("class", "CircleModeBtn")
                btn.setProperty("active", "false")
                btn.setToolTip(f"{label} ({shortcut})")
                btn.setCursor(Qt.CursorShape.PointingHandCursor)
                btn.setIconSize(QSize(19, 19))
                btn.clicked.connect(lambda _c=False, k=key: self.set_mode(k))
                circle_row.addWidget(btn)
                self.circle_buttons[key] = btn
            top_row.addWidget(self.circle_wrap)

            # Top-hit icon on far right when typing (just like macOS 26 screenshot 4!)
            self.top_hit_icon = QLabel()
            self.top_hit_icon.setFixedSize(32, 32)
            self.top_hit_icon.setAlignment(Qt.AlignmentFlag.AlignCenter)
            self.top_hit_icon.setVisible(False)
            top_row.addWidget(self.top_hit_icon)

            shell_layout.addWidget(self.top_bar)

            # ─── Expandable Results Container (hidden when idle!) ───
            self.results_container = QWidget()
            res_layout = QVBoxLayout(self.results_container)
            res_layout.setContentsMargins(0, 0, 0, 0)
            res_layout.setSpacing(0)

            div = QFrame()
            div.setObjectName("Divider")
            res_layout.addWidget(div)

            # Calculator / Conversion / Dictionary hero card
            self.calc_hero = QFrame()
            self.calc_hero.setObjectName("CalcHero")
            hero_v = QVBoxLayout(self.calc_hero)
            hero_v.setContentsMargins(14, 10, 14, 10)
            hero_v.setSpacing(2)
            self.calc_value = QLabel("")
            self.calc_value.setObjectName("CalcValue")
            self.calc_sub = QLabel("")
            self.calc_sub.setObjectName("CalcSub")
            hero_v.addWidget(self.calc_value)
            hero_v.addWidget(self.calc_sub)
            self.calc_hero.setVisible(False)
            hero_wrap = QHBoxLayout()
            hero_wrap.setContentsMargins(12, 10, 12, 4)
            hero_wrap.addWidget(self.calc_hero)
            res_layout.addLayout(hero_wrap)

            # Single-column results list (or Apps Icon Grid)
            self.results_list = QListWidget()
            self.results_list.setObjectName("ResultsList")
            self.results_list.setMouseTracking(True)
            self.results_list.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
            self.results_list.setVerticalScrollMode(QListWidget.ScrollMode.ScrollPerPixel)
            self.row_delegate = SpotlightRowDelegate(self.results_list)
            self.results_list.setItemDelegate(self.row_delegate)
            self.results_list.currentRowChanged.connect(self._on_selection_changed)
            self.results_list.itemActivated.connect(lambda _item: self._activate_current(False))
            res_layout.addWidget(self.results_list, 1)

            # Optional Ctrl+P Quick Look preview drawer (hidden by default)
            self.preview_drawer = QFrame()
            self.preview_drawer.setObjectName("PreviewDrawer")
            drawer_v = QVBoxLayout(self.preview_drawer)
            drawer_v.setContentsMargins(10, 8, 10, 8)
            drawer_v.setSpacing(4)
            self.drawer_meta = QLabel("")
            self.drawer_meta.setObjectName("DrawerMeta")
            self.drawer_meta.setWordWrap(True)
            self.drawer_text = QTextEdit()
            self.drawer_text.setObjectName("DrawerText")
            self.drawer_text.setReadOnly(True)
            self.drawer_text.setMaximumHeight(96)
            self.drawer_text.setVisible(False)
            drawer_v.addWidget(self.drawer_meta)
            drawer_v.addWidget(self.drawer_text)
            self.preview_drawer.setVisible(False)
            drawer_wrap = QHBoxLayout()
            drawer_wrap.setContentsMargins(12, 0, 12, 10)
            drawer_wrap.addWidget(self.preview_drawer)
            res_layout.addLayout(drawer_wrap)

            self.results_container.setVisible(False)
            shell_layout.addWidget(self.results_container, 1)

            self._outer_layout.addWidget(self.shell)

        def _apply_theme(self) -> None:
            dark = _detect_dark_theme(self.engine.config)
            self.row_delegate.dark = dark
            radius = EXPANDED_RADIUS if self._expanded else PILL_RADIUS
            self.setStyleSheet(_build_stylesheet(dark, self._compositor_mode, radius))

            glyph_col = "#E5E7EB" if dark else "#374151"
            search_pm = make_glyph_icon("search", glyph_col, 22).pixmap(QSize(22, 22))
            if not search_pm.isNull():
                self.search_icon_lbl.setPixmap(search_pm)
            for key, btn in self.circle_buttons.items():
                btn.setIcon(make_glyph_icon(key, glyph_col, 20))

        def _sync_cutefish_wayland(self) -> None:
            app_inst = QApplication.instance()
            if app_inst is None:
                return
            wl_display, wl_surface = get_qt_wayland_handles(app_inst, self)
            if not wl_display or not wl_surface:
                return
            self._wayland_bridge.connect(wl_display)
            if self._wayland_bridge.has_hints:
                self._wayland_bridge.apply_window_hints(wl_surface)

            dark = _detect_dark_theme(self.engine.config)
            desired = self.engine.config.surface_effect
            radius = EXPANDED_RADIUS if self._expanded else PILL_RADIUS

            if self._wayland_bridge.has_blur and desired in ("glass", "blur"):
                ok = self._wayland_bridge.apply_surface_effect(
                    wl_surface=wl_surface,
                    x=0,
                    y=0,
                    width=self.width(),
                    height=self.height(),
                    radius=radius,
                    effect=desired,
                    dark=dark,
                )
                new_mode = desired if ok else "fallback"
            else:
                if self._wayland_bridge.has_blur:
                    self._wayland_bridge.apply_surface_effect(
                        wl_surface=wl_surface,
                        x=0,
                        y=0,
                        width=self.width(),
                        height=self.height(),
                        radius=radius,
                        effect="solid",
                        dark=dark,
                    )
                new_mode = "fallback"

            if new_mode != self._compositor_mode:
                self._compositor_mode = new_mode
            self._apply_theme()
            self.update()

        def _update_layout_state(self, expanded: bool, target_rows: int = 0) -> None:
            self._expanded = expanded
            self.results_container.setVisible(expanded)
            has_query = bool(self.search_input.text().strip())
            self.circle_wrap.setVisible(not has_query and self.current_mode == "all")
            self.top_hit_icon.setVisible(expanded and bool(self.current_results))

            if not expanded:
                target_h = PILL_HEIGHT
            else:
                if self.current_mode == "apps" and self.engine.config.apps_view_mode == "grid":
                    target_h = 410
                else:
                    hero_h = 78 if self.calc_hero.isVisible() else 0
                    drawer_h = 130 if (self._show_drawer and self.preview_drawer.isVisible()) else 0
                    list_h = max(ROW_HEIGHT + 16, min(330, target_rows * ROW_HEIGHT + 28))
                    target_h = PILL_HEIGHT + 2 + hero_h + list_h + drawer_h

            self.setFixedSize(PILL_WIDTH, target_h)
            self._apply_theme()
            if self.isVisible():
                self._sync_cutefish_wayland()

        def center_on_screen(self) -> None:
            screen = QApplication.primaryScreen()
            if screen is None:
                return
            geo = screen.availableGeometry()
            x = geo.x() + (geo.width() - self.width()) // 2
            y = geo.y() + int(geo.height() * 0.19)
            self.move(x, y)

        def show_spotlight(self, query: str = "", mode: str | None = None) -> None:
            self.engine.refresh_catalogs()
            self._show_drawer = False
            self.preview_drawer.setVisible(False)
            if mode and mode in ("all", "apps", "files", "actions", "clipboard"):
                self.set_mode(mode, run_search=False)
            else:
                self.set_mode("all", run_search=False)

            self.search_input.blockSignals(True)
            self.search_input.setText(query)
            self.search_input.blockSignals(False)

            self._history_index = -1
            self._history_cache = self.engine.usage_store.get_recent_queries(20)
            self._execute_search()
            self.center_on_screen()
            self.show()
            self.raise_()
            self.activateWindow()
            self.search_input.setFocus(Qt.FocusReason.ActiveWindowFocusReason)
            QTimer.singleShot(10, self._sync_cutefish_wayland)

        def toggle_spotlight(self, query: str = "", mode: str | None = None) -> None:
            if self.isVisible() and not query:
                self.hide()
            else:
                self.show_spotlight(query=query, mode=mode)

        def set_mode(self, mode: str, run_search: bool = True) -> None:
            self.current_mode = mode
            labels = {"apps": "Apps ×", "files": "Arquivos ×", "actions": "Ações ×", "clipboard": "Clipboard ×"}
            if mode in labels:
                self.mode_chip.setText(labels[mode])
                self.mode_chip.setVisible(True)
            else:
                self.mode_chip.setVisible(False)

            for key, btn in self.circle_buttons.items():
                btn.setProperty("active", "true" if key == mode else "false")
                btn.style().unpolish(btn)
                btn.style().polish(btn)

            if mode == "apps" and self.engine.config.apps_view_mode == "grid":
                self.results_list.setItemDelegate(QStyledItemDelegate(self.results_list))
                self.results_list.setViewMode(QListWidget.ViewMode.IconMode)
                self.results_list.setResizeMode(QListWidget.ResizeMode.Adjust)
                self.results_list.setGridSize(QSize(124, 92))
                self.results_list.setIconSize(QSize(44, 44))
                self.results_list.setWordWrap(True)
            else:
                self.results_list.setViewMode(QListWidget.ViewMode.ListMode)
                self.results_list.setGridSize(QSize())
                self.results_list.setIconSize(QSize(28, 28))
                self.results_list.setWordWrap(False)
                self.results_list.setItemDelegate(self.row_delegate)

            if run_search:
                self._execute_search()

        def _on_text_changed(self, _text: str) -> None:
            self._search_timer.start()

        def _resolve_icon(self, res: SearchResult) -> QIcon:
            cache_key = f"{res.kind}:{res.icon}"
            cached = self._icon_cache.get(cache_key)
            if cached is not None:
                return cached
            icon = QIcon()
            if res.kind == "app" and res.icon:
                if os.path.isabs(res.icon) and os.path.exists(res.icon):
                    icon = QIcon(res.icon)
                else:
                    icon = QIcon.fromTheme(res.icon)
            if icon.isNull():
                icon = make_badge_icon(res.kind, 32)
            self._icon_cache[cache_key] = icon
            return icon

        def _action_hint(self, res: SearchResult) -> str:
            if res.kind == "app":
                return "Abrir  ↵"
            if res.kind in ("calc", "conversion", "clipboard", "dictionary"):
                return "Copiar  ↵"
            if res.kind == "action":
                return "Executar  ↵"
            if res.kind in ("url", "web"):
                return "Web  ↵"
            return "Abrir  ↵"

        def _execute_search(self) -> None:
            query = self.search_input.text()
            stripped = query.strip()

            # Idle capsule state (matches macOS 26 Screenshot 3 & 5!)
            if not stripped and self.current_mode == "all":
                self.current_results = []
                self.results_list.clear()
                self.calc_hero.setVisible(False)
                self.inline_hint.setVisible(False)
                self._inline_completion = ""
                self._update_layout_state(expanded=False)
                return

            self.current_results = self.engine.search(query, mode=self.current_mode)
            self.results_list.blockSignals(True)
            self.results_list.clear()

            # Hero card for calculator / conversion / dictionary
            hero_item: SearchResult | None = None
            list_results = list(self.current_results)
            if list_results and list_results[0].kind in ("calc", "conversion", "dictionary"):
                hero_item = list_results[0]
                if hero_item.kind in ("calc", "conversion"):
                    self.calc_value.setText(hero_item.payload["formatted"])
                    self.calc_sub.setText(f"{hero_item.payload['expression']}   •   Enter para copiar")
                else:
                    self.calc_value.setText(hero_item.payload["word"])
                    self.calc_sub.setText(hero_item.payload["definition"][:140])
                self.calc_hero.setVisible(True)
            else:
                self.calc_hero.setVisible(False)

            is_grid = self.current_mode == "apps" and self.engine.config.apps_view_mode == "grid"
            selectable_rows: list[int] = []
            max_display = 40 if is_grid else 8

            for idx, res in enumerate(list_results[:max_display]):
                icon = self._resolve_icon(res)
                item = QListWidgetItem(icon, res.title)
                item.setData(Qt.ItemDataRole.UserRole, idx)
                item.setData(Qt.ItemDataRole.UserRole + 1, res.subtitle)
                item.setData(Qt.ItemDataRole.UserRole + 2, self._action_hint(res))
                item.setData(Qt.ItemDataRole.UserRole + 3, res.kind)
                self.results_list.addItem(item)
                selectable_rows.append(self.results_list.count() - 1)

            self.results_list.blockSignals(False)

            if selectable_rows:
                self.results_list.setCurrentRow(selectable_rows[0])
                self._sync_selection_chrome(list_results[0])
            else:
                self.inline_hint.setVisible(False)
                self._inline_completion = ""
                self.top_hit_icon.clear()

            self._update_layout_state(expanded=True, target_rows=max(1, len(selectable_rows)))

        def _selected_result(self) -> SearchResult | None:
            item = self.results_list.currentItem()
            if item is None:
                return None
            idx = item.data(Qt.ItemDataRole.UserRole)
            if idx is None or not (0 <= idx < len(self.current_results)):
                return None
            return self.current_results[idx]

        def _on_selection_changed(self, _row: int) -> None:
            res = self._selected_result()
            if res is not None:
                self._sync_selection_chrome(res)

        def _sync_selection_chrome(self, res: SearchResult) -> None:
            # Top-right icon (matching macOS 26 screenshot 4!)
            icon = self._resolve_icon(res)
            pm = icon.pixmap(QSize(30, 30))
            if not pm.isNull():
                self.top_hit_icon.setPixmap(pm)

            # Subtle inline hint next to typed text ("— Abrir")
            q = self.search_input.text().strip()
            if q and res.title.lower().startswith(q.lower()) and len(res.title) > len(q):
                self._inline_completion = res.title
                self.inline_hint.setText(f"— {res.title}")
                self.inline_hint.setVisible(True)
            elif q and res.kind == "app":
                self._inline_completion = res.title
                self.inline_hint.setText("— Abrir")
                self.inline_hint.setVisible(True)
            else:
                self._inline_completion = ""
                self.inline_hint.setVisible(False)

            if self._show_drawer:
                self._populate_drawer(res)

        def _populate_drawer(self, res: SearchResult) -> None:
            self.drawer_text.setVisible(False)
            if res.kind in ("file", "folder"):
                fpath = Path(res.payload["path"])
                self.drawer_meta.setText(
                    f"{fpath}  •  {_human_size(res.payload.get('size', 0))}  •  {_human_time(res.payload.get('mtime', 0))}"
                )
                if fpath.is_file() and fpath.suffix.lower() in TEXT_PREVIEW_EXTS:
                    try:
                        self.drawer_text.setPlainText(fpath.read_bytes()[:2048].decode("utf-8", errors="replace"))
                        self.drawer_text.setVisible(True)
                    except OSError:
                        pass
            elif res.kind == "clipboard":
                self.drawer_meta.setText(f"Clipboard ({res.payload.get('char_count', 0)} chars)")
                self.drawer_text.setPlainText(res.payload.get("content", "")[:2048])
                self.drawer_text.setVisible(True)
            else:
                self.drawer_meta.setText(res.subtitle)
            self.preview_drawer.setVisible(True)

        def _activate_current(self, secondary: bool = False) -> None:
            res = self._selected_result()
            if res is None:
                return
            self.engine.usage_store.record_query(self.search_input.text())
            ok, msg = self.engine.activate(res, secondary=secondary)

            if msg == "INTERNAL:reindex":
                self._trigger_reindex()
                self.hide()
                return
            if msg == "INTERNAL:open_settings":
                self._open_settings()
                return
            if msg == "INTERNAL:clear_clipboard":
                self.engine.clipboard_store.clear()
                send_ipc_message(daemon_socket_path(), {"cmd": "clear_clipboard"})
                self._execute_search()
                return

            if ok:
                self.hide()

        def _trigger_reindex(self) -> None:
            resp = send_ipc_message(daemon_socket_path(), {"cmd": "reindex"})
            if not (resp and resp.get("ok")):
                threading.Thread(target=self.engine.index_store.rebuild_index, daemon=True).start()

        def _open_settings(self) -> None:
            dlg = SettingsDialog(self.engine.config, self)
            if dlg.exec() == QDialog.DialogCode.Accepted:
                self.engine.refresh_catalogs()
                self._sync_cutefish_wayland()
                self._trigger_reindex()
                self._execute_search()

        def _move_selection(self, delta: int) -> None:
            count = self.results_list.count()
            if count == 0:
                return
            row = (self.results_list.currentRow() + delta) % count
            self.results_list.setCurrentRow(row)

        def showEvent(self, event: Any) -> None:
            super().showEvent(event)
            QTimer.singleShot(0, self._sync_cutefish_wayland)

        def resizeEvent(self, event: Any) -> None:
            super().resizeEvent(event)
            if self.isVisible():
                self._sync_cutefish_wayland()

        def eventFilter(self, obj: QObject, event: QEvent) -> bool:
            if obj is self.search_input and event.type() == QEvent.Type.KeyPress:
                assert isinstance(event, QKeyEvent)
                key = event.key()
                mods = event.modifiers()

                if key == Qt.Key.Key_Escape:
                    if self.search_input.text():
                        self.search_input.clear()
                    elif self.current_mode != "all":
                        self.set_mode("all")
                    else:
                        self.hide()
                    return True
                if key == Qt.Key.Key_Tab and self._inline_completion:
                    self.search_input.setText(self._inline_completion)
                    return True
                if key == Qt.Key.Key_Down and not (mods & Qt.KeyboardModifier.AltModifier):
                    self._move_selection(1)
                    return True
                if key == Qt.Key.Key_Up and not (mods & Qt.KeyboardModifier.AltModifier):
                    self._move_selection(-1)
                    return True
                if key == Qt.Key.Key_Up and (mods & Qt.KeyboardModifier.AltModifier):
                    if self._history_cache:
                        self._history_index = min(len(self._history_cache) - 1, self._history_index + 1)
                        self.search_input.setText(self._history_cache[self._history_index])
                    return True
                if key == Qt.Key.Key_Down and (mods & Qt.KeyboardModifier.AltModifier):
                    if self._history_cache and self._history_index > 0:
                        self._history_index -= 1
                        self.search_input.setText(self._history_cache[self._history_index])
                    else:
                        self._history_index = -1
                        self.search_input.clear()
                    return True
                if key in (Qt.Key.Key_Return, Qt.Key.Key_Enter):
                    self._activate_current(secondary=bool(mods & Qt.KeyboardModifier.ControlModifier))
                    return True
                if mods & Qt.KeyboardModifier.ControlModifier:
                    mode_map = {
                        Qt.Key.Key_0: "all",
                        Qt.Key.Key_1: "apps",
                        Qt.Key.Key_2: "files",
                        Qt.Key.Key_3: "actions",
                        Qt.Key.Key_4: "clipboard",
                    }
                    if key in mode_map:
                        self.set_mode(mode_map[key])
                        return True
                    if key == Qt.Key.Key_P:
                        self._show_drawer = not self._show_drawer
                        res = self._selected_result()
                        if self._show_drawer and res:
                            self._populate_drawer(res)
                        else:
                            self.preview_drawer.setVisible(False)
                        self._update_layout_state(expanded=self._expanded, target_rows=self.results_list.count())
                        return True
                    if key == Qt.Key.Key_Comma:
                        self._open_settings()
                        return True
            return super().eventFilter(obj, event)

        def changeEvent(self, event: QEvent) -> None:
            if event.type() == QEvent.Type.ActivationChange and not self.isActiveWindow():
                if not any(isinstance(w, SettingsDialog) and w.isVisible() for w in QApplication.topLevelWidgets()):
                    self.hide()
            super().changeEvent(event)

    app = QApplication(sys.argv)
    app.setApplicationName(__app_name__)
    app.setApplicationVersion(__version__)
    app.setQuitOnLastWindowClosed(False)

    # Clean Ctrl+C shutdown (prevents core dump on SIGINT)
    signal.signal(signal.SIGINT, lambda *_a: app.quit())
    signal.signal(signal.SIGTERM, lambda *_a: app.quit())
    sig_timer = QTimer()
    sig_timer.start(250)
    sig_timer.timeout.connect(lambda: None)

    cfg = SpotlightConfig.load()
    engine = SpotlightEngine(cfg)
    window = SpotlightWindow(engine)

    qt_clip = app.clipboard()
    if qt_clip is not None:
        def _on_qt_clip() -> None:
            txt = qt_clip.text()
            if txt:
                engine.clipboard_store.add_text(txt)
        qt_clip.dataChanged.connect(_on_qt_clip)

    bridge = IpcBridge()

    def _on_ipc_cmd(payload: dict[str, Any]) -> None:
        cmd = payload.get("cmd", "toggle")
        q = str(payload.get("query") or "")
        mode = payload.get("mode")
        if cmd == "show":
            window.show_spotlight(query=q, mode=mode)
        elif cmd == "toggle":
            window.toggle_spotlight(query=q, mode=mode)
        elif cmd == "hide":
            window.hide()
        elif cmd == "quit":
            app.quit()

    bridge.command_received.connect(_on_ipc_cmd)

    def _ipc_handler(req: dict[str, Any]) -> dict[str, Any]:
        if req.get("cmd") == "ping":
            return {"ok": True, "app": __app_name__, "version": __version__}
        bridge.command_received.emit(req)
        return {"ok": True}

    ipc_server = UnixIpcServer(ui_socket_path(), _ipc_handler)
    ipc_server.start()

    if not start_hidden:
        window.show_spotlight(query=initial_query, mode=initial_mode)

    try:
        return app.exec()
    finally:
        ipc_server.stop()


def _spawn_detached_ui() -> None:
    exe = sys.executable or "/usr/bin/python3"
    subprocess.Popen(
        [exe, "-m", "cutefish_spotlight.ui", "--background"],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        start_new_session=True,
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="cutefish-spotlight", description="Spotlight Search for Debian 13 & CutefishOS 1.0")
    parser.add_argument("uri", nargs="?", default="", help="Optional spotlight:// URI or search query")
    parser.add_argument("--toggle", action="store_true", help="Toggle Spotlight visibility instantly via IPC")
    parser.add_argument("--background", action="store_true", help="Start pre-warmed resident UI in background")
    parser.add_argument("--foreground", action="store_true", help="Run UI attached to current terminal (for debugging)")
    parser.add_argument("--query", "-q", default="", help="Pre-fill search query")
    parser.add_argument("--mode", "-m", default="all", choices=["all", "apps", "files", "actions", "clipboard"])
    parser.add_argument("--reindex", action="store_true", help="Trigger immediate file reindex")
    parser.add_argument("--status", action="store_true", help="Print Spotlight index & daemon status")
    parser.add_argument("--version", action="version", version=f"%(prog)s {__version__}")
    args = parser.parse_args(argv)

    if args.status:
        cfg = SpotlightConfig.load()
        eng = SpotlightEngine(cfg)
        stats = eng.index_store.get_stats()
        daemon_up = bool(send_ipc_message(daemon_socket_path(), {"cmd": "ping"}))
        ui_up = bool(send_ipc_message(ui_socket_path(), {"cmd": "ping"}))
        print(f"Cutefish Spotlight v{__version__}")
        print(f"  Daemon (cutefish-spotlightd): {'ativo' if daemon_up else 'inativo'}")
        print(f"  UI residente: {'ativa' if ui_up else 'inativa'}")
        print(f"  Arquivos indexados: {stats['total_files']} (status: {'indexando' if stats['indexing'] else 'pronto'})")
        print(f"  Aplicativos encontrados: {len(eng.get_all_apps())}")
        return 0

    if args.reindex:
        resp = send_ipc_message(daemon_socket_path(), {"cmd": "reindex"})
        if resp and resp.get("ok"):
            print("Reindexação solicitada ao daemon cutefish-spotlightd.")
            return 0
        from .indexer import FileIndexStore
        count = FileIndexStore(SpotlightConfig.load()).rebuild_index()
        print(f"Reindexação concluída: {count} itens indexados.")
        return 0

    query = args.query
    mode = args.mode
    if args.uri:
        if args.uri.startswith("spotlight://"):
            query, mode = parse_spotlight_uri(args.uri)
        elif not query:
            query = args.uri

    # Fast IPC path to already-running resident UI (<15ms toggle!)
    if not args.background and not args.foreground:
        cmd = "toggle" if (args.toggle and not query) else "show"
        resp = send_ipc_message(ui_socket_path(), {"cmd": cmd, "query": query, "mode": mode})
        if resp and resp.get("ok"):
            return 0
        # Auto-spawn detached background UI so `--toggle` never blocks the user's terminal
        if args.toggle:
            _spawn_detached_ui()
            deadline = time.monotonic() + 2.5
            while time.monotonic() < deadline:
                resp = send_ipc_message(ui_socket_path(), {"cmd": "show", "query": query, "mode": mode}, timeout=0.3)
                if resp and resp.get("ok"):
                    return 0
                time.sleep(0.08)

    return run_gui(start_hidden=args.background, initial_query=query, initial_mode=mode)


if __name__ == "__main__":
    sys.exit(main())
