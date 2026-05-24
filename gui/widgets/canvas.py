"""The topology workspace: a QGraphicsView that hosts devices and links."""

from __future__ import annotations

import re
from typing import Dict, List, Optional

from PyQt5.QtCore import QPointF, QRectF, Qt, pyqtSignal
from PyQt5.QtGui import (
    QBrush,
    QColor,
    QDragEnterEvent,
    QDragMoveEvent,
    QDropEvent,
    QMouseEvent,
    QPainter,
)
from PyQt5.QtWidgets import (
    QGraphicsScene,
    QGraphicsView,
    QInputDialog,
    QMessageBox,
)

from .device_item import (
    DEVICE_SIZE,
    DeviceItem,
    RouterInterfaceInfo,
    kind_for_subtype,
    make_device,
)
from .link_item import LinkItem
from .packet_animator import PROTOCOL_COLORS, PacketAnimator
from .packet_inspector import PacketInspectorDialog


# Patterns used to extract a device hop from a CLI log line.
_DEVICE_TAG_RE = re.compile(r"^\[([A-Za-z0-9_\-]+)(?::[A-Za-z0-9_\-]+)?\]")


class CanvasView(QGraphicsView):
    """Figma-style topology workspace.

    Signals
    -------
    device_added(str, str, QPointF)
        subtype, name, scene position -- emitted after a device drop.
    device_selected(DeviceItem|None)
    link_selected(LinkItem|None)
    request_link(DeviceItem, int, DeviceItem, int)
    request_unlink(LinkItem)
    request_delete_device(DeviceItem)
    """

    device_added = pyqtSignal(str, str, QPointF)
    device_selected = pyqtSignal(object)
    link_selected = pyqtSignal(object)
    request_link = pyqtSignal(object, int, object, int)
    request_unlink = pyqtSignal(object)
    request_delete_device = pyqtSignal(object)

    TOOL_SELECT = "select"
    TOOL_LINK = "link"
    TOOL_DELETE = "delete"

    def __init__(self, parent=None):
        super().__init__(parent)
        self._scene = QGraphicsScene(self)
        self._scene.setSceneRect(QRectF(0, 0, 1800, 1200))
        self.setScene(self._scene)
        self.setRenderHint(QPainter.Antialiasing, True)
        self.setRenderHint(QPainter.SmoothPixmapTransform, True)
        self.setBackgroundBrush(QBrush(QColor("#fafafa")))
        self._animation_enabled = True
        self.setDragMode(QGraphicsView.RubberBandDrag)
        self.setAcceptDrops(True)
        self.setMouseTracking(True)

        self._devices: Dict[str, DeviceItem] = {}
        self._links: List[LinkItem] = []

        self._tool = self.TOOL_SELECT
        self._link_pending: Optional[DeviceItem] = None

        self._next_anonymous = {"host": 1, "switch": 1, "router": 1,
                                "server": 1, "firewall": 1, "hub": 1,
                                "cloud": 1, "laptop": 1, "pc": 1,
                                "http_server": 1, "dns_server": 1,
                                "dhcp_server": 1, "nat": 1}

        self.animator = PacketAnimator(self._scene, self)
        self.animator.set_packet_click_handler(self._on_packet_clicked)

        self._scene.selectionChanged.connect(self._emit_selection)

    # ============================================================ scene IO

    def scene_obj(self) -> QGraphicsScene:
        return self._scene

    def set_tool(self, tool: str) -> None:
        self._tool = tool
        self._link_pending = None
        if tool == self.TOOL_SELECT:
            self.setCursor(Qt.ArrowCursor)
        elif tool == self.TOOL_LINK:
            self.setCursor(Qt.CrossCursor)
        elif tool == self.TOOL_DELETE:
            self.setCursor(Qt.ForbiddenCursor)

    def current_tool(self) -> str:
        return self._tool

    # ============================================================ devices

    def devices(self) -> Dict[str, DeviceItem]:
        return dict(self._devices)

    def get_device(self, name: str) -> Optional[DeviceItem]:
        return self._devices.get(name)

    def add_device(self, subtype: str, name: str,
                   pos: Optional[QPointF] = None,
                   ip_address: str = "",
                   default_gateway: str = "",
                   interfaces: Optional[List[RouterInterfaceInfo]] = None,
                   ) -> DeviceItem:
        if name in self._devices:
            raise ValueError(f"device '{name}' already exists")
        item = make_device(subtype, name)
        if pos is None:
            pos = QPointF(80 + len(self._devices) * 30,
                          80 + len(self._devices) * 30)
        item.setPos(pos - QPointF(DEVICE_SIZE / 2, DEVICE_SIZE / 2))
        if ip_address:
            item.set_ip_address(ip_address)
        if default_gateway:
            item.set_default_gateway(default_gateway)
        if interfaces:
            item.set_router_interfaces(interfaces)
        self._scene.addItem(item)
        self._devices[name] = item
        return item

    def set_animation_enabled(self, enabled: bool) -> None:
        self._animation_enabled = bool(enabled)

    def animation_enabled(self) -> bool:
        return self._animation_enabled

    def set_animation_speed_factor(self, factor: float) -> None:
        self.animator.set_speed_factor(factor)

    def remove_device(self, name: str) -> None:
        item = self._devices.pop(name, None)
        if item is None:
            return
        # Drop any in-flight packet sprite whose remembered path touches the
        # device being removed — otherwise the envelope stays floating in
        # mid-air after its endpoints disappear.
        self.animator.clear_for_device(item)
        for link in list(item.links()):
            self.remove_link(link)
        self._scene.removeItem(item)

    def rename_device(self, old: str, new: str) -> None:
        if old == new:
            return
        if new in self._devices:
            raise ValueError(f"device '{new}' already exists")
        item = self._devices.pop(old)
        item.set_device_name(new)
        self._devices[new] = item

    # ============================================================ links

    def links(self) -> List[LinkItem]:
        return list(self._links)

    def add_link(self,
                 device_a: DeviceItem,
                 port_a: int,
                 device_b: DeviceItem,
                 port_b: int,
                 delay_ms: int = 0,
                 mtu: int = 1500) -> LinkItem:
        link = LinkItem(device_a, port_a, device_b, port_b, delay_ms, mtu)
        self._scene.addItem(link)
        self._links.append(link)
        return link

    def remove_link(self, link: LinkItem) -> None:
        if link not in self._links:
            return
        self._links.remove(link)
        link.detach()
        self._scene.removeItem(link)

    def clear_all(self) -> None:
        for link in list(self._links):
            self.remove_link(link)
        for name in list(self._devices):
            self.remove_device(name)
        self.animator.clear()

    def fit_to_content(self) -> None:
        if not self._devices:
            return
        rect = self._scene.itemsBoundingRect().adjusted(-80, -80, 80, 80)
        self.fitInView(rect, Qt.KeepAspectRatio)

    # ============================================================ animation

    def animate_path_from_log(self, lines: List[str],
                              protocol: str = "icmp",
                              label: str = "",
                              packet_info: Optional[dict] = None) -> None:
        if not self._animation_enabled:
            return
        path = self._path_from_log(lines)
        if len(path) >= 2:
            self.animator.animate_path(path, protocol=protocol, label=label,
                                       packet_info=packet_info)

    def animate_round_trip_from_log(self, lines: List[str],
                                    protocol: str = "icmp",
                                    packet_info: Optional[dict] = None) -> None:
        if not self._animation_enabled:
            return
        path = self._path_from_log(lines)
        if len(path) >= 2:
            self.animator.schedule_round_trip(path, request_protocol=protocol,
                                              packet_info=packet_info)

    def animate_l7_flow_from_log(self,
                                 lines: List[str],
                                 protocol: str,
                                 label: str = "",
                                 packet_info: Optional[dict] = None) -> None:
        if not self._animation_enabled:
            return
        path = self._path_from_log(lines)
        if len(path) < 2:
            return
        self.animator.animate_path(path,
                                   protocol=protocol,
                                   label=label or protocol.upper(),
                                   packet_info=packet_info)

    def animate_fragmented_from_log(self,
                                    lines: List[str],
                                    protocol: str = "ipv4",
                                    num_fragments: int = 2,
                                    packet_info: Optional[dict] = None) -> None:
        if not self._animation_enabled:
            return
        path = self._path_from_log(lines)
        if len(path) < 2:
            return
        self.animator.animate_fragmented_path(
            path,
            protocol=protocol,
            num_fragments=num_fragments,
            packet_info=packet_info)

    def _path_from_log(self, lines: List[str]) -> List[DeviceItem]:
        path: List[DeviceItem] = []
        for line in lines:
            m = _DEVICE_TAG_RE.match(line.strip())
            if not m:
                continue
            item = self._devices.get(m.group(1))
            if item is None:
                continue
            if path and path[-1] is item:
                continue
            path.append(item)
        return path

    def set_host_services(self, name: str, services: List[str]) -> None:
        device = self._devices.get(name)
        if device is not None:
            device.set_services(services)

    # ============================================================ packet click

    def _on_packet_clicked(self, info: dict) -> None:
        dlg = PacketInspectorDialog(info, parent=self)
        dlg.exec_()

    # ============================================================ DnD

    def dragEnterEvent(self, event: QDragEnterEvent) -> None:
        if event.mimeData().hasFormat("application/x-magi-device"):
            event.acceptProposedAction()
        else:
            super().dragEnterEvent(event)

    def dragMoveEvent(self, event: QDragMoveEvent) -> None:
        if event.mimeData().hasFormat("application/x-magi-device"):
            event.acceptProposedAction()
        else:
            super().dragMoveEvent(event)

    def dropEvent(self, event: QDropEvent) -> None:
        data = event.mimeData().data("application/x-magi-device")
        if not data:
            super().dropEvent(event)
            return
        subtype = bytes(data).decode("utf-8")
        if kind_for_subtype(subtype) not in {"host", "switch", "router"}:
            super().dropEvent(event)
            return
        name = self._propose_name(subtype)
        if not name:
            return
        scene_pos = self.mapToScene(event.pos())
        self.device_added.emit(subtype, name, scene_pos)
        event.acceptProposedAction()

    # ============================================================ mouse

    def mousePressEvent(self, event: QMouseEvent) -> None:
        if event.button() == Qt.LeftButton:
            item = self._device_at(event.pos())
            link = None if item else self._link_at(event.pos())

            if self._tool == self.TOOL_LINK and item is not None:
                self._handle_link_click(item)
                return
            if self._tool == self.TOOL_DELETE:
                if item is not None:
                    self.request_delete_device.emit(item)
                    return
                if link is not None:
                    self.request_unlink.emit(link)
                    return
        super().mousePressEvent(event)

    # ============================================================ helpers

    def _device_at(self, viewport_pos) -> Optional[DeviceItem]:
        for item in self.items(viewport_pos):
            if isinstance(item, DeviceItem):
                return item
        return None

    def _link_at(self, viewport_pos) -> Optional[LinkItem]:
        for item in self.items(viewport_pos):
            if isinstance(item, LinkItem):
                return item
        return None

    def _handle_link_click(self, item: DeviceItem) -> None:
        if self._link_pending is None:
            self._link_pending = item
            item.setSelected(True)
            return
        if self._link_pending is item:
            self._link_pending = None
            return
        a = self._link_pending
        b = item
        self._link_pending = None

        port_a = self._ask_port(a, "source")
        if port_a is None:
            return
        port_b = self._ask_port(b, "target")
        if port_b is None:
            return
        self.request_link.emit(a, port_a, b, port_b)

    def _ask_port(self, device: DeviceItem, role: str) -> Optional[int]:
        if device.device_kind == "host":
            return 1
        port, ok = QInputDialog.getInt(
            self, "Pick port",
            f"Choose {role} port on {device.device_name}:",
            value=1, min=1, max=64)
        if not ok:
            return None
        for link in device.links():
            taken = link.port_a if link.device_a is device else link.port_b
            if taken == port:
                QMessageBox.warning(self, "Port busy",
                                    f"Port {port} on {device.device_name} is already in use.")
                return None
        return port

    def _propose_name(self, subtype: str) -> Optional[str]:
        prefix_map = {
            "host": "H", "pc": "PC", "laptop": "L",
            "switch": "SW", "hub": "HUB",
            "router": "R", "firewall": "FW", "nat": "NAT",
            "server": "SRV", "http_server": "WEB",
            "dns_server": "DNS", "dhcp_server": "DHCP",
            "cloud": "CLD",
        }
        prefix = prefix_map.get(subtype, "D")
        n = self._next_anonymous.get(subtype, 1)
        while f"{prefix}{n}" in self._devices:
            n += 1
        default = f"{prefix}{n}"
        name, ok = QInputDialog.getText(
            self, "New device",
            f"Name for new {subtype}:",
            text=default)
        if not ok or not name.strip():
            return None
        self._next_anonymous[subtype] = n + 1
        return name.strip()

    def _emit_selection(self) -> None:
        items = self._scene.selectedItems()
        device = next((i for i in items if isinstance(i, DeviceItem)), None)
        link = next((i for i in items if isinstance(i, LinkItem)), None)
        if device is not None:
            self.device_selected.emit(device)
        elif link is not None:
            self.link_selected.emit(link)
        else:
            self.device_selected.emit(None)

    # ============================================================ background

    def drawBackground(self, painter: QPainter, rect: QRectF) -> None:
        super().drawBackground(painter, rect)
        grid = 24
        left = int(rect.left()) - (int(rect.left()) % grid)
        top = int(rect.top()) - (int(rect.top()) % grid)
        painter.setRenderHint(QPainter.Antialiasing, True)
        painter.setPen(Qt.NoPen)
        painter.setBrush(QBrush(QColor(15, 23, 42, 38)))
        y = top
        while y < rect.bottom():
            x = left
            while x < rect.right():
                painter.drawEllipse(QPointF(x, y), 0.9, 0.9)
                x += grid
            y += grid

    # ============================================================ device-moved hook

    def on_device_moved(self, device: DeviceItem) -> None:
        self.device_selected.emit(device)
