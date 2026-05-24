"""Animate coloured packet sprites along a sequence of links."""

from __future__ import annotations

from typing import Any, Callable, Dict, List, Optional

from PyQt5.QtCore import (
    QEasingCurve,
    QObject,
    QPointF,
    QRectF,
    QPropertyAnimation,
    QSequentialAnimationGroup,
    Qt,
    QTimer,
    pyqtProperty,
)
from PyQt5.QtGui import QBrush, QColor, QFont, QPainter, QPen, QPixmap
from PyQt5.QtWidgets import QGraphicsItem, QGraphicsObject, QGraphicsScene

from .assets import packet_icon
from .device_item import DeviceItem
from .link_item import LinkItem


# Per-protocol tint used as a fallback (and for the label background).
PROTOCOL_COLORS = {
    "icmp": QColor("#16a34a"),
    "arp":  QColor("#ca8a04"),
    "dhcp": QColor("#d97706"),
    "dns":  QColor("#db2777"),
    "http": QColor("#0e7490"),
    "tcp":  QColor("#1d4ed8"),
    "udp":  QColor("#7c3aed"),
    "ipv4": QColor("#1d4ed8"),
    "rip":  QColor("#16a34a"),
    "error": QColor("#dc2626"),
}

# Default per-direction protocols when we round-trip (request/reply).
_REPLY_PROTOCOL = {
    "icmp": "icmp",
    "arp":  "arp",
    "dhcp": "dhcp",
    "dns":  "dns",
    "http": "http",
    "tcp":  "tcp",
    "udp":  "udp",
    "ipv4": "ipv4",
}


class _PacketSprite(QGraphicsObject):
    """A clickable pixmap envelope with optional protocol label."""

    def __init__(self,
                 pixmap: QPixmap,
                 tint: QColor,
                 label: str = "",
                 size: int = 28,
                 packet_info: Optional[Dict[str, Any]] = None,
                 on_click: Optional[Callable[[Dict[str, Any]], None]] = None):
        super().__init__()
        self._pixmap = pixmap
        self._tint = tint
        self._label = label
        self._size = size
        self._packet_info = packet_info or {}
        self._on_click = on_click
        self._hovered = False
        self.setZValue(5.0)
        self.setAcceptHoverEvents(True)
        # Receive left-clicks; do *not* enable ItemIsMovable so the sprite
        # keeps following its animation track.
        self.setFlag(QGraphicsItem.ItemIsSelectable, False)
        self.setCursor(Qt.PointingHandCursor)

    def boundingRect(self) -> QRectF:
        w = self._size
        h = self._size + (14 if self._label else 0)
        return QRectF(-w / 2 - 24, -h / 2 - 6, w + 48, h + 12)

    def paint(self, painter: QPainter, option, widget=None) -> None:
        painter.setRenderHint(QPainter.Antialiasing, True)
        painter.setRenderHint(QPainter.SmoothPixmapTransform, True)
        pw, ph = self._pixmap.width(), self._pixmap.height()
        if pw == 0 or ph == 0:
            return
        scale = self._size / max(pw, ph)
        w, h = pw * scale, ph * scale
        target = QRectF(-w / 2, -h / 2, w, h)
        # Hover halo for affordance.
        if self._hovered:
            painter.setBrush(QColor(37, 99, 235, 50))
            painter.setPen(QPen(QColor("#2563eb"), 1.4))
            painter.drawEllipse(target.center(), w * 0.7, h * 0.95)
        else:
            painter.setBrush(QColor(15, 23, 42, 50))
            painter.setPen(Qt.NoPen)
            painter.drawEllipse(target.center(), w * 0.55, h * 0.55)
        painter.drawPixmap(target, self._pixmap, QRectF(self._pixmap.rect()))
        if self._label:
            painter.setFont(QFont("Segoe UI", 7, QFont.DemiBold))
            metrics = painter.fontMetrics()
            text_w = metrics.horizontalAdvance(self._label) + 10
            rect = QRectF(-text_w / 2, self._size / 2 + 2, text_w, 13)
            painter.setBrush(self._tint)
            painter.setPen(QPen(self._tint.darker(140), 0.8))
            painter.drawRoundedRect(rect, 4, 4)
            painter.setPen(QColor("#ffffff"))
            painter.drawText(rect, Qt.AlignCenter, self._label)

    def get_pos(self) -> QPointF:  # type: ignore[override]
        return self.pos()

    def set_pos(self, p: QPointF) -> None:
        self.setPos(p)

    animated_pos = pyqtProperty(QPointF, fget=get_pos, fset=set_pos)

    # ------------------------------------------------------------ events

    def hoverEnterEvent(self, event):
        self._hovered = True
        self.update()
        super().hoverEnterEvent(event)

    def hoverLeaveEvent(self, event):
        self._hovered = False
        self.update()
        super().hoverLeaveEvent(event)

    def mousePressEvent(self, event):
        if event.button() == Qt.LeftButton and self._on_click is not None:
            self._on_click(self._packet_info)
            event.accept()
            return
        super().mousePressEvent(event)


class PacketAnimator(QObject):
    """Schedule packet sprite animations on a QGraphicsScene."""

    DEFAULT_SEGMENT_MS = 350

    def __init__(self, scene: QGraphicsScene, parent: Optional[QObject] = None):
        super().__init__(parent)
        self._scene = scene
        self._active_groups: List[QSequentialAnimationGroup] = []
        self._active_sprites: List[_PacketSprite] = []
        self._speed_factor = 1.0  # 1.0 = default; smaller = faster animation.
        self._on_click: Optional[Callable[[Dict[str, Any]], None]] = None

    # ------------------------------------------------------------ public

    def set_speed_factor(self, factor: float) -> None:
        self._speed_factor = max(0.1, min(10.0, float(factor)))

    def speed_factor(self) -> float:
        return self._speed_factor

    def set_packet_click_handler(
            self, handler: Optional[Callable[[Dict[str, Any]], None]]) -> None:
        self._on_click = handler

    def animate_path(self,
                     devices: List[DeviceItem],
                     protocol: str = "ipv4",
                     label: str = "",
                     color: Optional[QColor] = None,
                     packet_info: Optional[Dict[str, Any]] = None) -> None:
        """Animate a single packet visiting ``devices`` in order."""
        if len(devices) < 2:
            return

        proto_key = (protocol or "ipv4").lower()
        tint = color or PROTOCOL_COLORS.get(proto_key, QColor("#1d4ed8"))
        pixmap = packet_icon(proto_key, size=32)
        if pixmap is None:
            return

        info = self._build_info(devices, proto_key, label, packet_info)

        sprite = _PacketSprite(pixmap, tint,
                               label=label or proto_key.upper(),
                               size=30,
                               packet_info=info,
                               on_click=self._on_click)
        sprite.setPos(devices[0].center_scene_pos())
        self._scene.addItem(sprite)
        self._active_sprites.append(sprite)

        group = QSequentialAnimationGroup(self)
        ok = False
        for i in range(len(devices) - 1):
            src = devices[i]
            dst = devices[i + 1]
            link = self._find_link(src, dst)
            if link is None:
                continue
            base = max(120, min(1200, 220 + link.delay_ms * 20))
            duration = max(60, int(base * self._speed_factor))
            anim = QPropertyAnimation(sprite, b"animated_pos", self)
            anim.setStartValue(src.center_scene_pos())
            anim.setEndValue(dst.center_scene_pos())
            anim.setDuration(duration)
            anim.setEasingCurve(QEasingCurve.InOutSine)
            group.addAnimation(anim)
            ok = True

        if not ok:
            self._remove_sprite(sprite)
            return

        self._active_groups.append(group)

        def _cleanup():
            self._remove_sprite(sprite)
            if group in self._active_groups:
                self._active_groups.remove(group)

        group.finished.connect(_cleanup)
        group.start(QPropertyAnimation.DeleteWhenStopped)

    def animate_fragmented_path(self,
                                devices: List[DeviceItem],
                                protocol: str = "ipv4",
                                num_fragments: int = 2,
                                label_prefix: str = "frag",
                                packet_info: Optional[Dict[str, Any]] = None,
                                stagger_ms: int = 140) -> None:
        """Animate ``num_fragments`` smaller sprites trailing each other.

        Used when the simulator splits an oversized packet into IP fragments
        because the outgoing link's MTU was smaller than the packet size.
        Each sprite carries a labelled badge like ``frag 1/3`` so the user
        can see all the pieces walking the same path.
        """
        if num_fragments <= 1:
            self.animate_path(devices, protocol=protocol,
                              packet_info=packet_info)
            return
        for i in range(num_fragments):
            fragment_label = f"{label_prefix} {i + 1}/{num_fragments}"
            info = dict(packet_info or {})
            info["fragment_index"] = i + 1
            info["fragment_total"] = num_fragments
            info["label"] = fragment_label

            QTimer.singleShot(
                i * stagger_ms,
                lambda p=devices, pr=protocol, fl=fragment_label, fi=info:
                    self.animate_path(p, protocol=pr, label=fl,
                                      packet_info=fi))

    def schedule_round_trip(self,
                            devices: List[DeviceItem],
                            request_protocol: str = "icmp",
                            reply_protocol: Optional[str] = None,
                            request_label: str = "",
                            reply_label: str = "",
                            packet_info: Optional[Dict[str, Any]] = None) -> None:
        if len(devices) < 2:
            return
        reply_protocol = (reply_protocol
                          or _REPLY_PROTOCOL.get(request_protocol.lower(),
                                                 request_protocol))
        self.animate_path(devices, request_protocol,
                          label=request_label or f"{request_protocol.upper()} REQ",
                          packet_info=packet_info)

        total = 0
        for i in range(len(devices) - 1):
            link = self._find_link(devices[i], devices[i + 1])
            delay = link.delay_ms if link else 0
            base = max(120, min(1200, 220 + delay * 20))
            total += max(60, int(base * self._speed_factor))

        # Build a complementary reply-info dict (swap src/dst).
        reply_info: Dict[str, Any] = {}
        if packet_info:
            reply_info = dict(packet_info)
            reply_info["src_name"], reply_info["dst_name"] = (
                packet_info.get("dst_name"), packet_info.get("src_name"))
            reply_info["src_ip"], reply_info["dst_ip"] = (
                packet_info.get("dst_ip"), packet_info.get("src_ip"))
            reply_info["src_mac"], reply_info["dst_mac"] = (
                packet_info.get("dst_mac"), packet_info.get("src_mac"))
            path = packet_info.get("path") or []
            reply_info["path"] = list(reversed(path))
            reply_info["label"] = reply_label or f"{reply_protocol.upper()} REPLY"

        QTimer.singleShot(
            total + 80,
            lambda: self.animate_path(
                list(reversed(devices)),
                reply_protocol,
                label=reply_label or f"{reply_protocol.upper()} REPLY",
                packet_info=reply_info or None))

    def clear(self) -> None:
        """Stop every in-flight animation and remove its sprite."""
        for group in list(self._active_groups):
            group.stop()
        self._active_groups.clear()
        for sprite in list(self._active_sprites):
            if sprite.scene() is self._scene:
                self._scene.removeItem(sprite)
        self._active_sprites.clear()

    def clear_for_device(self, device: DeviceItem) -> None:
        """Remove any sprite whose remembered path mentions ``device``."""
        name = device.device_name
        for sprite in list(self._active_sprites):
            info = sprite._packet_info or {}
            path = info.get("path") or []
            if (name in path
                    or info.get("src_name") == name
                    or info.get("dst_name") == name):
                if sprite.scene() is self._scene:
                    self._scene.removeItem(sprite)
                self._active_sprites.remove(sprite)
        # The animation groups will be GC'd when their sprites disappear, but
        # stopping them is cheap insurance against dangling callbacks.
        for group in list(self._active_groups):
            group.stop()
        self._active_groups.clear()

    # ------------------------------------------------------------ helpers

    def _remove_sprite(self, sprite: _PacketSprite) -> None:
        if sprite.scene() is self._scene:
            self._scene.removeItem(sprite)
        if sprite in self._active_sprites:
            self._active_sprites.remove(sprite)

    @staticmethod
    def _find_link(a: DeviceItem, b: DeviceItem) -> Optional[LinkItem]:
        for link in a.links():
            if link.involves(b):
                return link
        return None

    @staticmethod
    def _build_info(devices: List[DeviceItem],
                    proto: str,
                    label: str,
                    seed: Optional[Dict[str, Any]]) -> Dict[str, Any]:
        info: Dict[str, Any] = dict(seed or {})
        info.setdefault("protocol", proto)
        info.setdefault("label", label or proto.upper())
        info.setdefault("path", [d.device_name for d in devices])
        info.setdefault("src_name", devices[0].device_name)
        info.setdefault("dst_name", devices[-1].device_name)
        if not info.get("src_ip"):
            info["src_ip"] = devices[0].ip_address() or "0.0.0.0"
        if not info.get("dst_ip"):
            info["dst_ip"] = devices[-1].ip_address() or "0.0.0.0"
        return info
