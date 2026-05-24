"""QGraphicsItem subclasses representing devices on the canvas.

Each device renders one of the PNG icons in :mod:`gui/assets` (PC, Server,
Switch, Hub, Router, Firewall, ...). The ``device_kind`` field is the
simulator-facing kind (``host``/``switch``/``router``) used to talk to the
C++ CLI, while ``device_subtype`` chooses which artwork and badge to draw.
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import List, Optional

from PyQt5.QtCore import QPointF, QRectF, Qt
from PyQt5.QtGui import (
    QBrush,
    QColor,
    QFont,
    QPainter,
    QPen,
)
from PyQt5.QtWidgets import QGraphicsItem, QGraphicsObject

from .assets import device_icon


DEVICE_SIZE = 64.0  # bounding box (square) for each device icon
LABEL_HEIGHT = 18.0
BADGE_HEIGHT = 14.0


@dataclass
class RouterInterfaceInfo:
    port: int
    ip_address: str = ""
    vlan_id: Optional[int] = None


# Colour palette for the L7 service badges drawn above hosts.
_SERVICE_BADGE_COLOURS = {
    "DHCP": (QColor("#1e7ec8"), QColor("#0d3f6c")),
    "DNS":  (QColor("#8e44ad"), QColor("#5b2d72")),
    "HTTP": (QColor("#27ae60"), QColor("#13643b")),
}

# Subtype-specific accent badges drawn below the icon (e.g. "FW", "NAT").
# Independent from the L7 service badges (which live above the icon).
_SUBTYPE_BADGES = {
    "firewall":    ("FW",   QColor("#dc2626"), QColor("#7f1d1d")),
    "nat":         ("NAT",  QColor("#ea580c"), QColor("#7c2d12")),
    "hub":         ("HUB",  QColor("#0891b2"), QColor("#155e75")),
    "cloud":       ("WAN",  QColor("#64748b"), QColor("#1e293b")),
    "server":      ("SRV",  QColor("#16a34a"), QColor("#14532d")),
    "http_server": ("HTTP", QColor("#27ae60"), QColor("#14532d")),
    "dns_server":  ("DNS",  QColor("#8e44ad"), QColor("#5b2d72")),
    "dhcp_server": ("DHCP", QColor("#1e7ec8"), QColor("#0d3f6c")),
    "laptop":      ("LAP",  QColor("#475569"), QColor("#1e293b")),
}


def kind_for_subtype(subtype: str) -> str:
    """Map a visual subtype to the simulator ``create`` kind."""
    s = subtype.lower()
    if s in {"host", "pc", "laptop", "server",
             "http_server", "dns_server", "dhcp_server", "cloud"}:
        return "host"
    if s in {"switch", "hub"}:
        return "switch"
    if s in {"router", "firewall", "nat"}:
        return "router"
    return "host"


class DeviceItem(QGraphicsObject):
    """Base class for selectable, movable devices.

    Subclasses pick a ``device_subtype`` which selects both the PNG asset to
    render and any accent badge shown below the icon.
    """

    _HALO_PEN = QPen(QColor("#2563eb"), 2.4)
    _HALO_PEN.setCosmetic(True)

    def __init__(self, name: str, kind: str, subtype: Optional[str] = None):
        super().__init__()
        self._name = name
        self._kind = kind
        self._subtype = (subtype or kind).lower()
        self._links: List["LinkItem"] = []
        self._hovered = False
        self._services: List[str] = []
        self._ip_address: str = ""
        self._default_gateway: str = ""
        self._router_interfaces: List[RouterInterfaceInfo] = []

        self.setFlag(QGraphicsItem.ItemIsMovable, True)
        self.setFlag(QGraphicsItem.ItemIsSelectable, True)
        self.setFlag(QGraphicsItem.ItemSendsGeometryChanges, True)
        self.setAcceptHoverEvents(True)
        self.setZValue(2.0)

    # ------------------------------------------------------------ services

    def set_services(self, services: List[str]) -> None:
        normalized = [s.upper() for s in services if s and s.upper() in _SERVICE_BADGE_COLOURS]
        if normalized == self._services:
            return
        self.prepareGeometryChange()
        self._services = normalized
        self.update()

    def services(self) -> List[str]:
        return list(self._services)

    # ------------------------------------------------------------ identity

    @property
    def device_name(self) -> str:
        return self._name

    @property
    def device_kind(self) -> str:
        return self._kind

    @property
    def device_subtype(self) -> str:
        return self._subtype

    def set_device_name(self, name: str) -> None:
        self._name = name
        self.update()

    def set_subtype(self, subtype: str) -> None:
        self._subtype = subtype.lower()
        self.update()

    # ------------------------------------------------------------ L3 metadata

    def ip_address(self) -> str:
        return self._ip_address

    def set_ip_address(self, ip: str) -> None:
        self._ip_address = ip or ""
        self.update()

    def default_gateway(self) -> str:
        return self._default_gateway

    def set_default_gateway(self, gw: str) -> None:
        self._default_gateway = gw or ""

    def router_interfaces(self) -> List[RouterInterfaceInfo]:
        return list(self._router_interfaces)

    def set_router_interfaces(self, interfaces: List[RouterInterfaceInfo]) -> None:
        self._router_interfaces = list(interfaces or [])

    # ------------------------------------------------------------ links

    def register_link(self, link: "LinkItem") -> None:
        if link not in self._links:
            self._links.append(link)

    def unregister_link(self, link: "LinkItem") -> None:
        if link in self._links:
            self._links.remove(link)

    def links(self) -> List["LinkItem"]:
        return list(self._links)

    def center_scene_pos(self) -> QPointF:
        return self.mapToScene(QPointF(DEVICE_SIZE / 2, DEVICE_SIZE / 2))

    # ------------------------------------------------------------ Qt

    def boundingRect(self) -> QRectF:
        extra_top = BADGE_HEIGHT + 4 if self._services else 0
        extra_bottom = 0
        if self._subtype in _SUBTYPE_BADGES:
            extra_bottom = BADGE_HEIGHT + 2
        # Extra room for IP label too.
        if self._ip_address:
            extra_bottom += 12
        return QRectF(-14, -4 - extra_top,
                      DEVICE_SIZE + 28,
                      DEVICE_SIZE + LABEL_HEIGHT + 8 + extra_top + extra_bottom)

    def paint(self, painter: QPainter, option, widget=None) -> None:
        painter.setRenderHint(QPainter.Antialiasing, True)
        painter.setRenderHint(QPainter.SmoothPixmapTransform, True)

        icon_rect = QRectF(0, 0, DEVICE_SIZE, DEVICE_SIZE)

        if self.isSelected() or self._hovered:
            painter.save()
            painter.setPen(self._HALO_PEN)
            painter.setBrush(QColor(37, 99, 235, 18))
            painter.drawRoundedRect(icon_rect.adjusted(-4, -4, 4, 4), 10, 10)
            painter.restore()

        pix = device_icon(self._subtype, int(DEVICE_SIZE))
        if pix is None:
            painter.setBrush(QColor("#e2e8f0"))
            painter.setPen(QPen(QColor("#94a3b8"), 1.4))
            painter.drawRoundedRect(icon_rect, 8, 8)
            painter.setPen(QColor("#475569"))
            painter.setFont(QFont("Segoe UI", 8, QFont.DemiBold))
            painter.drawText(icon_rect, Qt.AlignCenter, self._subtype.upper())
        else:
            # Center the pixmap inside the icon rect (PNG aspect ratios vary).
            cx = icon_rect.left() + (icon_rect.width() - pix.width()) / 2.0
            cy = icon_rect.top() + (icon_rect.height() - pix.height()) / 2.0
            painter.drawPixmap(int(cx), int(cy), pix)

        if self._services:
            self._paint_service_badges(painter)

        next_y = DEVICE_SIZE + 2
        label_rect = QRectF(-14, next_y, DEVICE_SIZE + 28, LABEL_HEIGHT)
        painter.setPen(QColor("#0f172a"))
        painter.setFont(QFont("Segoe UI", 9, QFont.DemiBold))
        painter.drawText(label_rect, Qt.AlignHCenter | Qt.AlignVCenter, self._name)
        next_y += LABEL_HEIGHT

        if self._ip_address:
            ip_rect = QRectF(-14, next_y, DEVICE_SIZE + 28, 12)
            painter.setPen(QColor("#475569"))
            painter.setFont(QFont("Segoe UI", 7))
            painter.drawText(ip_rect, Qt.AlignHCenter | Qt.AlignVCenter,
                             self._ip_address)
            next_y += 12

        if self._subtype in _SUBTYPE_BADGES:
            self._paint_subtype_badge(painter, next_y)

    def _paint_service_badges(self, painter: QPainter) -> None:
        painter.save()
        font = QFont("Segoe UI", 7, QFont.DemiBold)
        painter.setFont(font)
        metrics = painter.fontMetrics()
        pad_x = 6
        gap = 4
        widths = [metrics.horizontalAdvance(tag) + pad_x * 2 for tag in self._services]
        total_w = sum(widths) + gap * (len(self._services) - 1)
        start_x = DEVICE_SIZE / 2 - total_w / 2
        y = -BADGE_HEIGHT - 2
        for tag, w in zip(self._services, widths):
            fill, edge = _SERVICE_BADGE_COLOURS[tag]
            rect = QRectF(start_x, y, w, BADGE_HEIGHT)
            painter.setBrush(QBrush(fill))
            painter.setPen(QPen(edge, 1))
            painter.drawRoundedRect(rect, 4, 4)
            painter.setPen(QColor("#ffffff"))
            painter.drawText(rect, Qt.AlignCenter, tag)
            start_x += w + gap
        painter.restore()

    def _paint_subtype_badge(self, painter: QPainter, y: float) -> None:
        text, fill, edge = _SUBTYPE_BADGES[self._subtype]
        painter.save()
        painter.setFont(QFont("Segoe UI", 7, QFont.Bold))
        metrics = painter.fontMetrics()
        w = metrics.horizontalAdvance(text) + 12
        x = DEVICE_SIZE / 2 - w / 2
        rect = QRectF(x, y, w, BADGE_HEIGHT)
        painter.setBrush(QBrush(fill))
        painter.setPen(QPen(edge, 1))
        painter.drawRoundedRect(rect, 4, 4)
        painter.setPen(QColor("#ffffff"))
        painter.drawText(rect, Qt.AlignCenter, text)
        painter.restore()

    def hoverEnterEvent(self, event) -> None:
        self._hovered = True
        self.update()
        super().hoverEnterEvent(event)

    def hoverLeaveEvent(self, event) -> None:
        self._hovered = False
        self.update()
        super().hoverLeaveEvent(event)

    def itemChange(self, change, value):
        if change == QGraphicsItem.ItemPositionHasChanged:
            for link in self._links:
                link.refresh_geometry()
            scene = self.scene()
            if scene is not None:
                view = scene.views()[0] if scene.views() else None
                if view is not None and hasattr(view, "on_device_moved"):
                    view.on_device_moved(self)  # type: ignore[arg-type]
        return super().itemChange(change, value)


class HostDeviceItem(DeviceItem):
    def __init__(self, name: str, subtype: str = "pc"):
        super().__init__(name, "host", subtype)


class SwitchDeviceItem(DeviceItem):
    def __init__(self, name: str, subtype: str = "switch"):
        super().__init__(name, "switch", subtype)


class RouterDeviceItem(DeviceItem):
    def __init__(self, name: str, subtype: str = "router"):
        super().__init__(name, "router", subtype)


def make_device(subtype: str, name: str) -> DeviceItem:
    """Construct the correct DeviceItem subclass for ``subtype``."""
    kind = kind_for_subtype(subtype)
    if kind == "host":
        return HostDeviceItem(name, subtype=subtype)
    if kind == "switch":
        return SwitchDeviceItem(name, subtype=subtype)
    if kind == "router":
        return RouterDeviceItem(name, subtype=subtype)
    return HostDeviceItem(name, subtype=subtype)
