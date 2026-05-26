"""A cable connecting two device items on the canvas."""

from __future__ import annotations

import math
from typing import Optional

from PyQt5.QtCore import QPointF, QRectF, Qt
from PyQt5.QtGui import QColor, QFont, QPainter, QPainterPath, QPen
from PyQt5.QtWidgets import QGraphicsItem, QGraphicsObject

from .device_item import DeviceItem


class LinkItem(QGraphicsObject):
    """A coloured line with end-dots and a delay/port label.

    The cable knows which physical port on each device it occupies so the
    canvas can convert it back into the ``"Name:Port"`` form the simulator
    expects.
    """

    def __init__(self,
                 device_a: DeviceItem,
                 port_a: int,
                 device_b: DeviceItem,
                 port_b: int,
                 delay_ms: int = 0,
                 mtu: int = 1500):
        super().__init__()
        self._device_a = device_a
        self._device_b = device_b
        self._port_a = port_a
        self._port_b = port_b
        self._delay_ms = delay_ms
        self._mtu = mtu
        self._hovered = False

        self.setFlag(QGraphicsItem.ItemIsSelectable, True)
        self.setAcceptHoverEvents(True)
        self.setZValue(1.0)

        device_a.register_link(self)
        device_b.register_link(self)

    # ------------------------------------------------------------ accessors

    @property
    def device_a(self) -> DeviceItem:
        return self._device_a

    @property
    def device_b(self) -> DeviceItem:
        return self._device_b

    @property
    def port_a(self) -> int:
        return self._port_a

    @property
    def port_b(self) -> int:
        return self._port_b

    @property
    def delay_ms(self) -> int:
        return self._delay_ms

    def set_delay_ms(self, delay: int) -> None:
        self._delay_ms = max(0, int(delay))
        self.update()

    @property
    def mtu(self) -> int:
        return self._mtu

    def set_mtu(self, mtu: int) -> None:
        self._mtu = max(64, int(mtu))
        self.update()

    def involves(self, device: DeviceItem) -> bool:
        return device is self._device_a or device is self._device_b

    def endpoint_token(self, device: DeviceItem) -> str:
        """Return the ``"Name:Port"`` token the simulator expects."""
        if device is self._device_a:
            return f"{device.device_name}:{self._port_a}"
        if device is self._device_b:
            return f"{device.device_name}:{self._port_b}"
        raise ValueError("device not part of this link")

    # ------------------------------------------------------------ geometry

    def _endpoints(self) -> "tuple[QPointF, QPointF]":
        return self._device_a.center_scene_pos(), self._device_b.center_scene_pos()

    def refresh_geometry(self) -> None:
        self.prepareGeometryChange()
        self.update()

    def boundingRect(self) -> QRectF:
        p1, p2 = self._endpoints()
        return QRectF(p1, p2).normalized().adjusted(-20, -20, 20, 20)

    def shape(self) -> QPainterPath:
        p1, p2 = self._endpoints()
        path = QPainterPath()
        path.moveTo(p1)
        path.lineTo(p2)
        stroker_pen = QPen()
        stroker_pen.setWidthF(10.0)
        from PyQt5.QtGui import QPainterPathStroker
        stroker = QPainterPathStroker(stroker_pen)
        return stroker.createStroke(path)

    # ------------------------------------------------------------ paint

    def paint(self, painter: QPainter, option, widget=None) -> None:
        p1, p2 = self._endpoints()
        painter.setRenderHint(QPainter.Antialiasing, True)

        if self.isSelected():
            color = QColor("#2563eb")
            width = 3.0
        elif self._hovered:
            color = QColor("#475569")
            width = 2.6
        else:
            color = QColor("#94a3b8")
            width = 2.0

        pen = QPen(color, width)
        pen.setCapStyle(Qt.RoundCap)
        painter.setPen(pen)
        painter.drawLine(p1, p2)

        # End dots help the user spot which ports a cable plugs into.
        painter.setBrush(color)
        painter.setPen(Qt.NoPen)
        painter.drawEllipse(p1, 4, 4)
        painter.drawEllipse(p2, 4, 4)

        # Port labels near each end.
        painter.setPen(QColor("#444"))
        painter.setFont(QFont("Segoe UI", 7))
        self._draw_port_label(painter, p1, p2, str(self._port_a))
        self._draw_port_label(painter, p2, p1, str(self._port_b))

        # Delay + MTU label in the middle.
        mid = QPointF((p1.x() + p2.x()) / 2.0, (p1.y() + p2.y()) / 2.0)
        label_text = f"{self._delay_ms} ms · MTU {self._mtu}"
        painter.setFont(QFont("Segoe UI", 8, QFont.DemiBold))
        metrics = painter.fontMetrics()
        rw = max(80, metrics.horizontalAdvance(label_text) + 14)
        rect = QRectF(mid.x() - rw / 2, mid.y() - 12, rw, 18)
        painter.setBrush(QColor(255, 255, 255, 230))
        painter.setPen(QPen(QColor("#aaa"), 0.8))
        painter.drawRoundedRect(rect, 6, 6)
        painter.setPen(QColor("#222"))
        painter.drawText(rect, Qt.AlignCenter, label_text)

    @staticmethod
    def _draw_port_label(painter: QPainter, near: QPointF, far: QPointF,
                         text: str) -> None:
        dx = far.x() - near.x()
        dy = far.y() - near.y()
        dist = math.hypot(dx, dy) or 1.0
        ox = dx / dist * 18
        oy = dy / dist * 18
        # offset perpendicular to keep label off the cable line
        px = -dy / dist * 8
        py = dx / dist * 8
        anchor = QPointF(near.x() + ox + px, near.y() + oy + py)
        rect = QRectF(anchor.x() - 14, anchor.y() - 8, 28, 16)
        painter.setBrush(QColor(255, 255, 255, 200))
        painter.setPen(QPen(QColor("#bbb"), 0.6))
        painter.drawRoundedRect(rect, 4, 4)
        painter.setPen(QColor("#222"))
        painter.drawText(rect, Qt.AlignCenter, text)

    # ------------------------------------------------------------ events

    def hoverEnterEvent(self, event) -> None:
        self._hovered = True
        self.update()
        super().hoverEnterEvent(event)

    def hoverLeaveEvent(self, event) -> None:
        self._hovered = False
        self.update()
        super().hoverLeaveEvent(event)

    def detach(self) -> None:
        self._device_a.unregister_link(self)
        self._device_b.unregister_link(self)
