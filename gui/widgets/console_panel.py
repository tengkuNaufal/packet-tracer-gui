"""Bottom drawer: command console, event log, packet trace, JSON topology."""

from __future__ import annotations

import re
from typing import Iterable, List, Optional, Sequence, Tuple

from PyQt5.QtCore import Qt, pyqtSignal
from PyQt5.QtGui import QColor, QFont, QKeyEvent, QTextCharFormat, QTextCursor
from PyQt5.QtWidgets import (
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QPlainTextEdit,
    QPushButton,
    QTabWidget,
    QTextEdit,
    QVBoxLayout,
    QWidget,
)


# ---------------------------------------------------------------------------
# Filter chips
# ---------------------------------------------------------------------------


_PROTO_TAG_RE = re.compile(r"\[(?:[^\]]+):([A-Z0-9_]+)\]")
_ERROR_HINT_RE = re.compile(r"\b(error|denied|failed|dropped|timeout|unreachable)\b",
                            re.IGNORECASE)


def _classify_log(line: str) -> str:
    """Return the canonical protocol bucket for an emitted log line."""
    m = _PROTO_TAG_RE.search(line)
    if m:
        proto = m.group(1).upper()
        if proto in {"ARP", "IPV4", "IP", "ICMP", "TCP", "UDP",
                     "DHCP", "DNS", "HTTP", "RIP", "ETHERNET"}:
            if proto == "IP":
                return "IPV4"
            return proto
    if _ERROR_HINT_RE.search(line):
        return "ERROR"
    return "OTHER"


_PROTO_COLORS = {
    "ARP":      "#facc15",
    "ETHERNET": "#94a3b8",
    "IPV4":     "#60a5fa",
    "ICMP":     "#4ade80",
    "TCP":      "#3b82f6",
    "UDP":      "#a855f7",
    "DHCP":     "#fb923c",
    "DNS":      "#f472b6",
    "HTTP":     "#22d3ee",
    "RIP":      "#84cc16",
    "ERROR":    "#f87171",
    "OTHER":    "#cbd5e1",
}


class _FilterChip(QPushButton):
    def __init__(self, label: str, parent: Optional[QWidget] = None):
        super().__init__(label, parent)
        self.setCheckable(True)
        self.setCursor(Qt.PointingHandCursor)
        color = _PROTO_COLORS.get(label.upper(), "#cbd5e1")
        self.setStyleSheet(
            "QPushButton {"
            "  background: #f1f5f9; color: #475569;"
            "  border: 1px solid #e2e8f0; border-radius: 999px;"
            "  padding: 2px 10px; font-size: 11px; font-weight: 500;"
            "}"
            "QPushButton:checked {"
            f"  background: {color}; color: #0f172a;"
            f"  border: 1px solid {color};"
            "}"
        )


class ConsolePanel(QWidget):
    """Tabbed bottom drawer with console, event log, packet trace, JSON."""

    command_entered = pyqtSignal(str)
    json_apply_requested = pyqtSignal(str)
    json_export_requested = pyqtSignal()

    def __init__(self, parent: Optional[QWidget] = None):
        super().__init__(parent)
        self._history: list[str] = []
        self._history_index = -1
        self._all_log_lines: list[tuple[str, str]] = []   # (proto, line)
        self._active_filter: str = "ALL"
        self._build_ui()

    # ------------------------------------------------------------ build

    def _build_ui(self) -> None:
        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(0)

        self.tabs = QTabWidget(self)
        self.tabs.addTab(self._build_console_tab(), "Console")
        self.tabs.addTab(self._build_event_log_tab(), "Event Log")
        self.tabs.addTab(self._build_packet_trace_tab(), "Packet Trace")
        self.tabs.addTab(self._build_json_tab(), "JSON Topology")
        root.addWidget(self.tabs)

    def _mono_font(self) -> QFont:
        font = QFont("Consolas", 9)
        if not font.exactMatch():
            font = QFont("Courier New", 9)
        return font

    def _build_console_tab(self) -> QWidget:
        page = QWidget(self)
        layout = QVBoxLayout(page)
        layout.setContentsMargins(4, 4, 4, 4)
        layout.setSpacing(4)

        self.log = QTextEdit(page)
        self.log.setReadOnly(True)
        self.log.setLineWrapMode(QTextEdit.NoWrap)
        self.log.setFont(self._mono_font())
        self.log.setStyleSheet(
            "QTextEdit { background: #111418; color: #d6dde6;"
            " border: 1px solid #2a2f37; }"
        )

        input_row = QHBoxLayout()
        input_row.setSpacing(4)
        prompt = QLabel("Magi&gt;")
        prompt.setStyleSheet("color: #1f3344; font-family: Consolas; font-weight: 600;")
        self.input = QLineEdit(page)
        self.input.setPlaceholderText("Type a raw CLI command, e.g. 'H1 ping 10.10.10.2'")
        self.input.returnPressed.connect(self._submit)
        send_btn = QPushButton("Send", page)
        send_btn.clicked.connect(self._submit)
        clear_btn = QPushButton("Clear", page)
        clear_btn.clicked.connect(self.log.clear)

        input_row.addWidget(prompt)
        input_row.addWidget(self.input, 1)
        input_row.addWidget(send_btn)
        input_row.addWidget(clear_btn)

        layout.addWidget(self.log, 1)
        layout.addLayout(input_row)
        return page

    def _build_event_log_tab(self) -> QWidget:
        page = QWidget(self)
        layout = QVBoxLayout(page)
        layout.setContentsMargins(4, 4, 4, 4)
        layout.setSpacing(6)

        # Filter chip row.
        chip_row = QHBoxLayout()
        chip_row.setSpacing(4)
        self._filter_chips: dict[str, _FilterChip] = {}
        filters = ["ALL", "ARP", "ETHERNET", "IPV4", "ICMP",
                   "TCP", "UDP", "DHCP", "DNS", "HTTP", "RIP", "ERROR"]
        for label in filters:
            chip = _FilterChip(label, page)
            chip.clicked.connect(lambda _=False, f=label: self._set_filter(f))
            chip_row.addWidget(chip)
            self._filter_chips[label] = chip
        chip_row.addStretch(1)
        clear_events = QPushButton("Clear")
        clear_events.clicked.connect(self._clear_events)
        chip_row.addWidget(clear_events)
        layout.addLayout(chip_row)

        self._filter_chips["ALL"].setChecked(True)

        # Event log view.
        self.event_log = QTextEdit(page)
        self.event_log.setReadOnly(True)
        self.event_log.setLineWrapMode(QTextEdit.NoWrap)
        self.event_log.setFont(self._mono_font())
        self.event_log.setStyleSheet(
            "QTextEdit { background: #0b1220; color: #e2e8f0;"
            " border: 1px solid #1e293b; selection-background-color: #1e40af; }"
        )
        layout.addWidget(self.event_log, 1)
        return page

    def _build_packet_trace_tab(self) -> QWidget:
        page = QWidget(self)
        layout = QVBoxLayout(page)
        layout.setContentsMargins(4, 4, 4, 4)
        layout.setSpacing(4)

        self.trace_header = QLabel("No packet trace yet.", page)
        self.trace_header.setStyleSheet("color: #555; padding: 2px 4px;")

        self.trace_view = QTextEdit(page)
        self.trace_view.setReadOnly(True)
        self.trace_view.setFont(self._mono_font())
        self.trace_view.setStyleSheet(
            "QTextEdit { background: #fafafa; color: #1a1a1a;"
            " border: 1px solid #e5e7eb; }"
        )

        layout.addWidget(self.trace_header)
        layout.addWidget(self.trace_view, 1)
        return page

    def _build_json_tab(self) -> QWidget:
        page = QWidget(self)
        layout = QVBoxLayout(page)
        layout.setContentsMargins(4, 4, 4, 4)
        layout.setSpacing(4)

        self.json_edit = QPlainTextEdit(page)
        self.json_edit.setPlaceholderText(
            "Topology JSON appears here once a topology is loaded or built.")
        self.json_edit.setFont(self._mono_font())

        button_row = QHBoxLayout()
        apply_btn = QPushButton("Apply", page)
        apply_btn.clicked.connect(
            lambda: self.json_apply_requested.emit(self.json_edit.toPlainText()))
        export_btn = QPushButton("Export…", page)
        export_btn.clicked.connect(self.json_export_requested.emit)
        button_row.addStretch(1)
        button_row.addWidget(apply_btn)
        button_row.addWidget(export_btn)

        layout.addWidget(self.json_edit, 1)
        layout.addLayout(button_row)
        return page

    # --------------------------------------------------------------- API

    def append_log(self, line: str, color: Optional[str] = None) -> None:
        cursor = self.log.textCursor()
        cursor.movePosition(QTextCursor.End)
        fmt = QTextCharFormat()
        if color:
            fmt.setForeground(QColor(color))
        else:
            fmt.setForeground(QColor(self._auto_color(line)))
        cursor.insertText(line + "\n", fmt)
        self.log.setTextCursor(cursor)
        self.log.ensureCursorVisible()

        proto = _classify_log(line)
        self._all_log_lines.append((proto, line))
        if self._should_show(proto):
            self._append_to_event_log(proto, line)

    @staticmethod
    def _auto_color(line: str) -> str:
        if ":DHCP]" in line:
            return "#fb923c"
        if ":DNS]" in line:
            return "#f472b6"
        if ":HTTP]" in line:
            return "#22d3ee"
        if ":ICMP]" in line:
            return "#4ade80"
        if ":ARP]" in line:
            return "#facc15"
        if ":TCP]" in line:
            return "#60a5fa"
        if ":UDP]" in line:
            return "#a855f7"
        if ":RIP]" in line:
            return "#84cc16"
        return "#d6dde6"

    def append_command_echo(self, command: str) -> None:
        self.append_log(f"Magi> {command}", color="#ffd479")

    def append_system(self, line: str) -> None:
        self.append_log(line, color="#8be9fd")

    def append_error(self, line: str) -> None:
        self.append_log(line, color="#ff6b6b")

    # ---------------------------------------------------- Event Log helpers

    def _set_filter(self, label: str) -> None:
        # Make filter exclusive (radio-style).
        for name, chip in self._filter_chips.items():
            chip.setChecked(name == label)
        self._active_filter = label
        self._rebuild_event_log()

    def _should_show(self, proto: str) -> bool:
        if self._active_filter == "ALL":
            return True
        return self._active_filter == proto

    def _append_to_event_log(self, proto: str, line: str) -> None:
        cursor = self.event_log.textCursor()
        cursor.movePosition(QTextCursor.End)
        fmt = QTextCharFormat()
        fmt.setForeground(QColor(_PROTO_COLORS.get(proto, "#cbd5e1")))
        cursor.insertText(line + "\n", fmt)
        self.event_log.setTextCursor(cursor)
        self.event_log.ensureCursorVisible()

    def _rebuild_event_log(self) -> None:
        self.event_log.clear()
        for proto, line in self._all_log_lines:
            if self._should_show(proto):
                self._append_to_event_log(proto, line)

    def _clear_events(self) -> None:
        self._all_log_lines.clear()
        self.event_log.clear()

    # ---------------------------------------------------- JSON topology tab

    def set_topology_json(self, text: str) -> None:
        if self.json_edit.toPlainText() == text:
            return
        cursor = self.json_edit.textCursor()
        pos = cursor.position()
        self.json_edit.setPlainText(text)
        cursor = self.json_edit.textCursor()
        cursor.setPosition(min(pos, len(text)))
        self.json_edit.setTextCursor(cursor)

    def topology_json(self) -> str:
        return self.json_edit.toPlainText()

    # ---------------------------------------------------- Packet Trace tab

    def show_packet_trace(self,
                          command: str,
                          hops: Sequence[Tuple[str, str, str]] | Iterable) -> None:
        lines: list[str] = []
        for idx, hop in enumerate(hops, start=1):
            if isinstance(hop, str):
                lines.append(f"{idx}. {hop}")
                continue
            if not isinstance(hop, (tuple, list)):
                lines.append(f"{idx}. {hop!r}")
                continue
            if len(hop) >= 3:
                src, dst, label = hop[0], hop[1], hop[2]
                lines.append(f"{idx}. {src} → {dst}: {label}")
            elif len(hop) == 2:
                src, dst = hop[0], hop[1]
                lines.append(f"{idx}. {src} → {dst}")
            else:
                lines.append(f"{idx}. {hop[0]}")

        self.trace_header.setText(
            f"Last command: {command}" if command else "No packet trace yet.")
        self.trace_view.setPlainText("\n".join(lines))

    # --------------------------------------------------------------- events

    def keyPressEvent(self, event: QKeyEvent) -> None:
        if self.input.hasFocus():
            if event.key() == Qt.Key_Up:
                self._history_back()
                return
            if event.key() == Qt.Key_Down:
                self._history_forward()
                return
        super().keyPressEvent(event)

    def _submit(self) -> None:
        text = self.input.text().strip()
        if not text:
            return
        self._history.append(text)
        self._history_index = len(self._history)
        self.input.clear()
        self.command_entered.emit(text)

    def _history_back(self) -> None:
        if not self._history:
            return
        self._history_index = max(0, self._history_index - 1)
        self.input.setText(self._history[self._history_index])

    def _history_forward(self) -> None:
        if not self._history:
            return
        self._history_index = min(len(self._history), self._history_index + 1)
        if self._history_index >= len(self._history):
            self.input.clear()
        else:
            self.input.setText(self._history[self._history_index])
