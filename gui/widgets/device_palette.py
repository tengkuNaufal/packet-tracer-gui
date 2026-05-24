"""Device palette shown as a vertical sidebar on the left.

Organised into sections (End Devices, Network Devices, Services, Middleboxes)
with a short description on each card, mirroring Figma's left asset panel.
"""

from __future__ import annotations

from typing import Optional

from PyQt5.QtCore import QByteArray, QMimeData, QPoint, QSize, Qt
from PyQt5.QtGui import QDrag, QIcon, QMouseEvent, QPixmap
from PyQt5.QtWidgets import (
    QFrame,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QScrollArea,
    QSizePolicy,
    QToolButton,
    QVBoxLayout,
    QWidget,
)

from .assets import device_icon


# section -> list of (subtype, label, description)
# Per project brief (CLAUDE.md): only PC, Switch and Router are required.
# Layer-7 service roles (DHCP / DNS / HTTP) and middleboxes (NAT, ACL) are
# configured per-device through the inspector instead of being separate
# palette entries.
_DEVICE_DEFS = [
    ("End Devices", [
        ("pc",     "PC",     "Host with IP, ARP cache, L7 services"),
    ]),
    ("Network Devices", [
        ("switch", "Switch", "Layer 2 device with MAC table & VLAN ports"),
        ("router", "Router", "Layer 3 device with routing table, NAT & ACL"),
    ]),
]


class _DeviceCard(QToolButton):
    """A draggable card for one device subtype."""

    def __init__(self,
                 subtype: str,
                 label: str,
                 description: str,
                 parent: Optional[QWidget] = None):
        super().__init__(parent)
        self._subtype = subtype
        self._drag_start: Optional[QPoint] = None
        self._label_text = label
        self._description = description

        self.setAutoRaise(True)
        self.setToolButtonStyle(Qt.ToolButtonTextBesideIcon)
        self.setText(f"  {label}\n  {description}")
        pix = device_icon(subtype, 40) or QPixmap(40, 40)
        self.setIcon(QIcon(pix))
        self.setIconSize(QSize(40, 40))
        self.setMinimumHeight(56)
        self.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Fixed)
        self.setToolTip(f"{label}\n{description}\n\nDrag onto the canvas.")
        self.setStyleSheet(
            "QToolButton {"
            "  background: white; border: 1px solid #e5e7eb;"
            "  border-radius: 8px; color: #0f172a;"
            "  font-size: 11px; padding: 6px 8px; text-align: left;"
            "}"
            "QToolButton:hover {"
            "  border: 1px solid #2563eb; background: #eff6ff;"
            "}"
        )

    def matches(self, query: str) -> bool:
        q = query.strip().lower()
        if not q:
            return True
        return (q in self._subtype.lower()
                or q in self._label_text.lower()
                or q in self._description.lower())

    def mousePressEvent(self, event: QMouseEvent) -> None:
        if event.button() == Qt.LeftButton:
            self._drag_start = event.pos()
        super().mousePressEvent(event)

    def mouseMoveEvent(self, event: QMouseEvent) -> None:
        if not (event.buttons() & Qt.LeftButton):
            return
        if self._drag_start is None:
            return
        if (event.pos() - self._drag_start).manhattanLength() < 8:
            return

        drag = QDrag(self)
        mime = QMimeData()
        mime.setData("application/x-magi-device",
                     QByteArray(self._subtype.encode("utf-8")))
        drag.setMimeData(mime)

        pix = device_icon(self._subtype, 56) or QPixmap(56, 56)
        drag.setPixmap(pix)
        drag.setHotSpot(QPoint(pix.width() // 2, pix.height() // 2))
        drag.exec_(Qt.CopyAction)


class DevicePalette(QFrame):
    """Vertical, scrollable left-rail device palette."""

    def __init__(self, parent: Optional[QWidget] = None):
        super().__init__(parent)
        self.setObjectName("DevicePalette")
        self.setStyleSheet(
            "#DevicePalette { background: #f8fafc; border-right: 1px solid #e5e7eb; }"
        )
        self.setMinimumWidth(240)
        self.setMaximumWidth(320)

        outer = QVBoxLayout(self)
        outer.setContentsMargins(10, 10, 10, 10)
        outer.setSpacing(6)

        title = QLabel("Devices")
        title.setStyleSheet(
            "color: #0f172a; font-weight: 700; font-size: 13px;")
        outer.addWidget(title)

        hint = QLabel("Drag a card onto the canvas to add it.")
        hint.setWordWrap(True)
        hint.setStyleSheet("color: #64748b; font-size: 11px;")
        outer.addWidget(hint)

        self._search = QLineEdit()
        self._search.setPlaceholderText("Search devices…")
        self._search.setStyleSheet(
            "QLineEdit {"
            "  background: white; border: 1px solid #e5e7eb;"
            "  border-radius: 6px; padding: 5px 8px; font-size: 11px;"
            "}"
            "QLineEdit:focus { border: 1px solid #2563eb; }"
        )
        self._search.textChanged.connect(self._apply_search)
        outer.addWidget(self._search)

        scroll = QScrollArea(self)
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QScrollArea.NoFrame)

        body = QWidget()
        body_layout = QVBoxLayout(body)
        body_layout.setContentsMargins(0, 4, 0, 0)
        body_layout.setSpacing(10)

        self._sections: list[tuple[QLabel, list[_DeviceCard]]] = []
        for section, devices in _DEVICE_DEFS:
            section_label = QLabel(section.upper())
            section_label.setStyleSheet(
                "color: #94a3b8; font-size: 10px; font-weight: 700;"
                " letter-spacing: 0.08em; padding-top: 4px;")
            body_layout.addWidget(section_label)
            cards: list[_DeviceCard] = []
            for subtype, label, desc in devices:
                card = _DeviceCard(subtype, label, desc, self)
                body_layout.addWidget(card)
                cards.append(card)
            self._sections.append((section_label, cards))

        body_layout.addStretch(1)
        scroll.setWidget(body)
        outer.addWidget(scroll, 1)

    def _apply_search(self, text: str) -> None:
        for section_label, cards in self._sections:
            any_visible = False
            for card in cards:
                visible = card.matches(text)
                card.setVisible(visible)
                any_visible = any_visible or visible
            section_label.setVisible(any_visible)
