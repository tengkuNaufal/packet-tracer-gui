"""Cisco-Packet-Tracer-style dialog showing the synthesised header layers of
an in-flight packet sprite.

We don't have access to the raw bytes the simulator pushed onto the wire (the
GUI is decoupled from the C++ engine over stdin/stdout), so the dialog
renders a *representative* PDU built from the canvas state: source/destination
device names + IP/MAC, plus protocol-specific fields that match the labels we
animate (ARP REQ/REPLY, ICMP Echo, TCP SYN, DHCP DORA stages, ...).
"""

from __future__ import annotations

import hashlib
from typing import Any, Dict, List, Tuple

from PyQt5.QtCore import Qt
from PyQt5.QtGui import QFont, QPixmap
from PyQt5.QtWidgets import (
    QDialog,
    QFormLayout,
    QFrame,
    QHBoxLayout,
    QLabel,
    QPushButton,
    QScrollArea,
    QTabWidget,
    QTextEdit,
    QVBoxLayout,
    QWidget,
)

from .assets import packet_icon


# Per-protocol accent colour used in the dialog header strip.
_PROTO_ACCENT = {
    "arp":      "#ca8a04",
    "icmp":     "#16a34a",
    "tcp":      "#1d4ed8",
    "udp":      "#7c3aed",
    "dhcp":     "#d97706",
    "dns":      "#db2777",
    "http":     "#0e7490",
    "ipv4":     "#1d4ed8",
    "ethernet": "#475569",
    "rip":      "#65a30d",
}


def synth_mac(name: str) -> str:
    """Deterministic 02:xx:xx:xx:xx:xx MAC derived from a device name."""
    h = hashlib.md5(name.encode("utf-8")).digest()
    octets = ["02"] + [f"{b:02X}" for b in h[:5]]
    return ":".join(octets)


def _section_box(title: str, accent: str = "#475569") -> Tuple[QFrame, QFormLayout]:
    box = QFrame()
    box.setStyleSheet(
        "QFrame { background: #ffffff; border: 1px solid #e2e8f0;"
        " border-radius: 8px; }")
    outer = QVBoxLayout(box)
    outer.setContentsMargins(10, 8, 10, 10)
    outer.setSpacing(6)
    header = QLabel(title)
    header.setStyleSheet(
        f"color: #ffffff; background: {accent}; padding: 2px 8px;"
        f" border-radius: 4px; font-weight: 700; font-size: 11px;"
        f" letter-spacing: 0.04em;")
    header.setFixedHeight(20)
    outer.addWidget(header)
    form = QFormLayout()
    form.setContentsMargins(4, 0, 4, 0)
    form.setHorizontalSpacing(12)
    form.setVerticalSpacing(4)
    outer.addLayout(form)
    return box, form


def _kv(form: QFormLayout, key: str, value: str) -> None:
    k = QLabel(key)
    k.setStyleSheet("color: #64748b; font-size: 11px;")
    v = QLabel(value)
    v.setStyleSheet(
        "color: #0f172a; font-family: Consolas, 'Courier New', monospace;"
        " font-size: 11px;")
    v.setTextInteractionFlags(Qt.TextSelectableByMouse)
    form.addRow(k, v)


class PacketInspectorDialog(QDialog):
    """Modal dialog rendered when the user clicks a flying packet sprite."""

    def __init__(self,
                 info: Dict[str, Any],
                 parent: QWidget | None = None):
        super().__init__(parent)
        proto = (info.get("protocol") or "ipv4").lower()
        label = info.get("label") or proto.upper()
        self.setWindowTitle(f"Packet Inspector — {label}")
        self.setMinimumWidth(520)
        self.setMinimumHeight(520)
        self.setStyleSheet("QDialog { background: #f1f5f9; }")

        root = QVBoxLayout(self)
        root.setContentsMargins(14, 14, 14, 12)
        root.setSpacing(10)

        root.addWidget(self._build_header(info, proto, label))

        # Layered details inside a scroll area so even busy packets fit.
        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QScrollArea.NoFrame)
        body = QWidget()
        body_layout = QVBoxLayout(body)
        body_layout.setContentsMargins(0, 0, 0, 0)
        body_layout.setSpacing(8)

        # Tab: OSI Model (default), Raw bytes.
        tabs = QTabWidget()
        tabs.addTab(self._build_osi_tab(info, proto), "OSI Layers")
        tabs.addTab(self._build_raw_tab(info, proto, label), "Raw bytes")
        tabs.addTab(self._build_path_tab(info), "Path")
        body_layout.addWidget(tabs)
        scroll.setWidget(body)
        root.addWidget(scroll, 1)

        # Close button.
        btn_row = QHBoxLayout()
        btn_row.addStretch(1)
        close_btn = QPushButton("Close")
        close_btn.clicked.connect(self.accept)
        close_btn.setStyleSheet(
            "QPushButton { background: #1e293b; color: white;"
            " border: 0; padding: 6px 18px; border-radius: 6px; }"
            "QPushButton:hover { background: #334155; }")
        btn_row.addWidget(close_btn)
        root.addLayout(btn_row)

    # ------------------------------------------------------------ header

    def _build_header(self, info: Dict[str, Any], proto: str, label: str) -> QWidget:
        bar = QFrame()
        bar.setStyleSheet(
            "QFrame { background: white; border: 1px solid #e2e8f0;"
            " border-radius: 10px; }")
        bar.setFixedHeight(64)
        layout = QHBoxLayout(bar)
        layout.setContentsMargins(12, 8, 12, 8)
        layout.setSpacing(12)

        pix = packet_icon(proto, 36)
        if pix is not None:
            icon = QLabel()
            icon.setPixmap(pix)
            icon.setFixedSize(40, 40)
            icon.setAlignment(Qt.AlignCenter)
            layout.addWidget(icon)

        title_col = QVBoxLayout()
        title_col.setSpacing(0)
        title = QLabel(label)
        title.setStyleSheet(
            "color: #0f172a; font-size: 16px; font-weight: 700;")
        path = info.get("path") or []
        subtitle = QLabel(" → ".join(path) if path else f"{info.get('src_name','?')} → {info.get('dst_name','?')}")
        subtitle.setStyleSheet("color: #475569; font-size: 11px;")
        title_col.addWidget(title)
        title_col.addWidget(subtitle)
        layout.addLayout(title_col, 1)

        proto_chip = QLabel(proto.upper())
        proto_chip.setStyleSheet(
            f"background: {_PROTO_ACCENT.get(proto, '#475569')}; color: white;"
            f" padding: 4px 12px; border-radius: 999px;"
            f" font-size: 11px; font-weight: 700;")
        layout.addWidget(proto_chip)
        return bar

    # ------------------------------------------------------------ OSI tab

    def _build_osi_tab(self, info: Dict[str, Any], proto: str) -> QWidget:
        page = QWidget()
        layout = QVBoxLayout(page)
        layout.setContentsMargins(6, 8, 6, 6)
        layout.setSpacing(8)

        for box in self._build_layer_sections(info, proto):
            layout.addWidget(box)
        layout.addStretch(1)
        return page

    def _build_layer_sections(self, info: Dict[str, Any],
                              proto: str) -> List[QWidget]:
        sections: List[QWidget] = []

        src_name = info.get("src_name", "?")
        dst_name = info.get("dst_name", "?")
        src_ip = info.get("src_ip") or "0.0.0.0"
        dst_ip = info.get("dst_ip") or "0.0.0.0"
        src_mac = info.get("src_mac") or synth_mac(src_name)
        dst_mac = info.get("dst_mac") or synth_mac(dst_name)

        # Layer 2 - Ethernet
        ether_type = {
            "arp": "0x0806 (ARP)",
        }.get(proto, "0x0800 (IPv4)")
        box, form = _section_box("Layer 2 · Ethernet II", "#64748b")
        _kv(form, "Destination MAC", dst_mac if proto != "arp" else "FF:FF:FF:FF:FF:FF")
        _kv(form, "Source MAC",      src_mac)
        _kv(form, "EtherType",       ether_type)
        sections.append(box)

        # Layer 3 - ARP or IPv4
        if proto == "arp":
            box, form = _section_box("Layer 2.5 · ARP", _PROTO_ACCENT["arp"])
            _kv(form, "Hardware type", "Ethernet (1)")
            _kv(form, "Protocol type", "IPv4 (0x0800)")
            _kv(form, "Opcode",        "1 (REQUEST)" if "REQ" in (info.get("label") or "").upper()
                                       else "2 (REPLY)")
            _kv(form, "Sender MAC",    src_mac)
            _kv(form, "Sender IP",     src_ip)
            _kv(form, "Target MAC",    "00:00:00:00:00:00" if "REQ" in (info.get("label") or "").upper()
                                       else dst_mac)
            _kv(form, "Target IP",     dst_ip)
            sections.append(box)
            return sections

        box, form = _section_box("Layer 3 · IPv4", _PROTO_ACCENT["ipv4"])
        _kv(form, "Version",         "4")
        _kv(form, "TTL",             "64")
        _kv(form, "Protocol",        self._ip_protocol(proto))
        _kv(form, "Source IP",       src_ip)
        _kv(form, "Destination IP",  dst_ip)
        _kv(form, "Flags",           "DF=0 MF=0")
        _kv(form, "Fragment offset", "0")
        sections.append(box)

        # Layer 4 - ICMP / TCP / UDP
        label_upper = (info.get("label") or "").upper()
        if proto == "icmp":
            box, form = _section_box("Layer 3 · ICMP", _PROTO_ACCENT["icmp"])
            if "REPLY" in label_upper:
                _kv(form, "Type", "0 (Echo Reply)")
            else:
                _kv(form, "Type", "8 (Echo Request)")
            _kv(form, "Code", "0")
            _kv(form, "Identifier", str(info.get("icmp_id", 1)))
            _kv(form, "Sequence",   str(info.get("icmp_seq", 1)))
            sections.append(box)

        elif proto == "tcp":
            box, form = _section_box("Layer 4 · TCP", _PROTO_ACCENT["tcp"])
            _kv(form, "Source port",      str(info.get("src_port") or self._ephemeral(src_name)))
            _kv(form, "Destination port", str(info.get("dst_port") or 80))
            _kv(form, "Sequence",         str(info.get("seq", 0)))
            _kv(form, "Acknowledgement",  str(info.get("ack", 0)))
            flags = "SYN" if "SYN" in label_upper else (
                    "FIN" if "FIN" in label_upper else "PSH,ACK")
            _kv(form, "Flags",            flags)
            _kv(form, "Window",           "65535")
            sections.append(box)

        elif proto in ("udp", "dhcp", "dns"):
            box, form = _section_box("Layer 4 · UDP", _PROTO_ACCENT["udp"])
            default_src = 68 if proto == "dhcp" else (
                          53 if proto == "dns" else self._ephemeral(src_name))
            default_dst = 67 if proto == "dhcp" else (
                          53 if proto == "dns" else 5000)
            _kv(form, "Source port",      str(info.get("src_port") or default_src))
            _kv(form, "Destination port", str(info.get("dst_port") or default_dst))
            _kv(form, "Length",           "—")
            _kv(form, "Checksum",         "0x0000 (skipped)")
            sections.append(box)

        elif proto == "http":
            box, form = _section_box("Layer 4 · TCP", _PROTO_ACCENT["tcp"])
            _kv(form, "Source port",      str(info.get("src_port") or self._ephemeral(src_name)))
            _kv(form, "Destination port", str(info.get("dst_port") or 80))
            _kv(form, "Flags",            "PSH,ACK")
            sections.append(box)

        # Layer 7 — application data.
        l7 = self._layer7_section(info, proto)
        if l7 is not None:
            sections.append(l7)

        return sections

    def _layer7_section(self, info: Dict[str, Any], proto: str) -> QWidget | None:
        label_upper = (info.get("label") or "").upper()
        if proto == "dhcp":
            box, form = _section_box("Layer 7 · DHCP", _PROTO_ACCENT["dhcp"])
            stage = "DISCOVER"
            for keyword in ("ACK", "REQUEST", "OFFER", "DISCOVER"):
                if keyword in label_upper or keyword in (info.get("label") or "").upper():
                    stage = keyword
                    break
            _kv(form, "Message type", stage)
            _kv(form, "Transaction ID", info.get("xid", "0x1A2B3C4D"))
            _kv(form, "Client identifier", info.get("src_mac") or synth_mac(info.get("src_name", "")))
            _kv(form, "Requested IP", info.get("requested_ip", "—"))
            return box

        if proto == "dns":
            box, form = _section_box("Layer 7 · DNS", _PROTO_ACCENT["dns"])
            _kv(form, "Transaction ID", info.get("xid", "0x4242"))
            _kv(form, "Type",   "Query" if "QUERY" in label_upper or "REQ" in label_upper else "Response")
            _kv(form, "QName",  info.get("dns_name", "www.example.com"))
            _kv(form, "QType",  "A (1)")
            _kv(form, "Answer", info.get("dns_answer", "—"))
            return box

        if proto == "http":
            box, form = _section_box("Layer 7 · HTTP", _PROTO_ACCENT["http"])
            method = info.get("http_method", "GET")
            url = info.get("http_url", "/index.html")
            _kv(form, "Method",         method)
            _kv(form, "Request URI",    url)
            _kv(form, "Host",           info.get("http_host", info.get("dst_name", "")))
            _kv(form, "User-Agent",     "Magi/1.0")
            if "REPLY" in label_upper or "RESP" in label_upper:
                _kv(form, "Status",     info.get("http_status", "200 OK"))
            return box

        return None

    # ------------------------------------------------------------ helpers

    @staticmethod
    def _ip_protocol(proto: str) -> str:
        return {
            "icmp": "1 (ICMP)",
            "tcp":  "6 (TCP)",
            "udp":  "17 (UDP)",
            "dns":  "17 (UDP)",
            "dhcp": "17 (UDP)",
            "http": "6 (TCP)",
            "rip":  "17 (UDP)",
        }.get(proto, "6 (TCP)")

    @staticmethod
    def _ephemeral(name: str) -> int:
        # Deterministic ephemeral source port per device for the display.
        h = sum(name.encode("utf-8")) % 16384
        return 49152 + h

    # ------------------------------------------------------------ Raw tab

    def _build_raw_tab(self, info: Dict[str, Any],
                       proto: str, label: str) -> QWidget:
        page = QWidget()
        layout = QVBoxLayout(page)
        layout.setContentsMargins(6, 8, 6, 6)
        layout.setSpacing(6)

        hint = QLabel(
            "Synthetic hex dump (the simulator never serialises real packets;"
            " these bytes are reconstructed from the canvas state).")
        hint.setStyleSheet("color: #64748b; font-size: 11px;")
        hint.setWordWrap(True)
        layout.addWidget(hint)

        editor = QTextEdit()
        editor.setReadOnly(True)
        editor.setFont(QFont("Consolas", 9))
        editor.setStyleSheet(
            "QTextEdit { background: #0b1220; color: #e2e8f0;"
            " border: 1px solid #1e293b; }")

        body_bytes = self._mock_payload(info, proto, label)
        editor.setPlainText(self._format_hex_dump(body_bytes))
        layout.addWidget(editor, 1)
        return page

    @staticmethod
    def _mock_payload(info: Dict[str, Any], proto: str, label: str) -> bytes:
        seed = (proto + "|" + label + "|" +
                str(info.get("src_name", "")) + "->" +
                str(info.get("dst_name", "")))
        digest = hashlib.sha256(seed.encode("utf-8")).digest()
        # 64 byte representative payload.
        return digest + digest

    @staticmethod
    def _format_hex_dump(data: bytes) -> str:
        out: List[str] = []
        for offset in range(0, len(data), 16):
            chunk = data[offset:offset + 16]
            hex_part = " ".join(f"{b:02x}" for b in chunk)
            ascii_part = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
            out.append(f"{offset:04x}  {hex_part:<48}  {ascii_part}")
        return "\n".join(out)

    # ------------------------------------------------------------ Path tab

    def _build_path_tab(self, info: Dict[str, Any]) -> QWidget:
        page = QWidget()
        layout = QVBoxLayout(page)
        layout.setContentsMargins(6, 8, 6, 6)
        layout.setSpacing(6)

        path = info.get("path") or []
        if not path:
            empty = QLabel("Path not available.")
            empty.setStyleSheet("color: #64748b;")
            layout.addWidget(empty)
            layout.addStretch(1)
            return page

        for idx, name in enumerate(path, start=1):
            row = QFrame()
            row.setStyleSheet(
                "QFrame { background: white; border: 1px solid #e2e8f0;"
                " border-radius: 6px; }")
            inner = QHBoxLayout(row)
            inner.setContentsMargins(10, 6, 10, 6)
            idx_label = QLabel(f"{idx}.")
            idx_label.setStyleSheet(
                "color: #94a3b8; font-weight: 700; min-width: 22px;")
            name_label = QLabel(name)
            name_label.setStyleSheet("color: #0f172a; font-weight: 600;")
            inner.addWidget(idx_label)
            inner.addWidget(name_label)
            inner.addStretch(1)
            layout.addWidget(row)
        layout.addStretch(1)
        return page
