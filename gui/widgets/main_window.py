"""The top-level QMainWindow that ties everything together."""

from __future__ import annotations

import datetime
import json
import os
import re
import tempfile
from pathlib import Path
from typing import Dict, List, Optional, Tuple

from PyQt5.QtCore import QPointF, Qt
from PyQt5.QtGui import QKeySequence
from PyQt5.QtWidgets import (
    QAction,
    QActionGroup,
    QDockWidget,
    QFileDialog,
    QFrame,
    QHBoxLayout,
    QInputDialog,
    QLabel,
    QMainWindow,
    QMessageBox,
    QPushButton,
    QSlider,
    QStatusBar,
    QToolBar,
    QVBoxLayout,
    QWidget,
)

from ..backend.simulator import SimulatorBackend
from ..model.topology import HostServiceState, RipRoute, RouterRipState, Topology
from .canvas import CanvasView
from .console_panel import ConsolePanel
from .device_item import (
    DEVICE_SIZE,
    DeviceItem,
    RouterInterfaceInfo,
    kind_for_subtype,
)
from .device_palette import DevicePalette
from .link_item import LinkItem
from .properties_panel import PropertiesPanel


# Commands whose output we care about for the canvas/animation logic.
_PING_CMD_RE = re.compile(r"^([A-Za-z0-9_\-]+)\s+ping\b")
_TRACE_CMD_RE = re.compile(r"^([A-Za-z0-9_\-]+)\s+traceroute\b")
_ARPING_CMD_RE = re.compile(r"^([A-Za-z0-9_\-]+)\s+arping\b")
_DHCP_DISCOVER_CMD_RE = re.compile(r"^([A-Za-z0-9_\-]+)\s+dhcp_discover\b")
_DNS_QUERY_CMD_RE = re.compile(r"^([A-Za-z0-9_\-]+)\s+dns_query\b")
_HTTP_GET_CMD_RE = re.compile(r"^([A-Za-z0-9_\-]+)\s+http_get\b")
_TCP_CONNECT_CMD_RE = re.compile(r"^([A-Za-z0-9_\-]+)\s+tcp_connect\b")
_UDP_SEND_CMD_RE = re.compile(r"^([A-Za-z0-9_\-]+)\s+udp_send\b")

# Fragmentation: simulator emits "[IP] Fragmentasi …" followed by one
# "[IP] Fragment N: offset=X" line per piece. We count the pieces so the
# canvas can spawn one envelope per fragment.
_IP_FRAGMENT_LINE_RE = re.compile(r"\[IP\]\s+Fragment\s+\d+:")

# RIP wiring: the simulator emits "[RIP] Auto update after link" /
# "[RIP] Auto update after unlink" whenever the topology changes, then
# each router prints "[Rn] RIP Table (RIPv2)" when `rip show` is run.
_RIP_AUTO_UPDATE_RE = re.compile(r"\[RIP\]\s+Auto update after\s+(\S+)")
_RIP_SHOW_CMD_RE = re.compile(r"^([A-Za-z0-9_\-]+)\s+rip\s+show", re.IGNORECASE)
_RIP_TABLE_HEADER_RE = re.compile(r"\[([^\]]+)\]\s+RIP Table")
_RIP_LOCAL_SECTION_RE = re.compile(r"Local routes ready to advertise")
_RIP_LEARNED_SECTION_RE = re.compile(r"Learned RIP routes")

# Topology-mutating commands we mirror onto the canvas so console-typed
# commands keep the GUI state in sync with the simulator.
_CREATE_CMD_RE_FOR_MIRROR = re.compile(
    r"^create\s+(host|switch|router)\s+([A-Za-z0-9_\-]+)", re.IGNORECASE)
_LINK_CMD_RE_FOR_MIRROR = re.compile(
    r"^link\s+(\S+)\s+(\S+)(?:\s+(\d+))?(?:\s+(\d+))?\s*$", re.IGNORECASE)
_UNLINK_CMD_RE_FOR_MIRROR = re.compile(
    r"^unlink\s+(\S+)\s+(\S+)", re.IGNORECASE)
_IPCONFIG_CMD_RE_FOR_MIRROR = re.compile(
    r"^([A-Za-z0-9_\-]+)\s+ipconfig\s+(\S+)(?:\s+(\S+))?", re.IGNORECASE)

# Tag scraper that prefixes most simulator log lines.
_DEVICE_TAG_RE = re.compile(r"^\[([A-Za-z0-9_\-]+)(?::[A-Za-z0-9_\-]+)?\]")

# Log-line scrapers used to mirror C++ server state into the GUI.
_DHCP_SERVER_UP_RE = re.compile(
    r"\[(?P<host>[^\]]+):DHCP\]\s+Server listening on\s+(?P<ip>\S+):(?P<port>\d+)"
    r"\s+pool=(?P<start>\S+?)-(?P<end>\S+?)\s+lease=(?P<lease>\d+)s")
_DHCP_SERVER_DOWN_RE = re.compile(
    r"\[(?P<host>[^\]]+):DHCP\]\s+Server stopped")
_DHCP_BOUND_RE = re.compile(
    r"\[(?P<host>[^\]]+):DHCP\]\s+REQUESTING\s+->\s+BOUND"
    r"\s+ip=(?P<ip>[\d\.]+)/(?P<mask>\d+)"
    r"(?:\s+gw=(?P<gw>[\d\.]+))?"
    r"(?:\s+dns=(?P<dns>[\d\.]+))?"
    r"\s+lease=(?P<lease>\d+)s")
_DHCP_STATE_RE = re.compile(
    r"\[(?P<host>[^\]]+):DHCP\]\s+(?P<prev>INIT|SELECTING|REQUESTING|BOUND)\s+->\s+"
    r"(?P<next>INIT|SELECTING|REQUESTING|BOUND)")

_DNS_SERVER_UP_RE = re.compile(
    r"\[(?P<host>[^\]]+):DNS\]\s+Server listening on\s+(?P<ip>\S+):(?P<port>\d+)")
_DNS_SERVER_DOWN_RE = re.compile(
    r"\[(?P<host>[^\]]+):DNS\]\s+Server stopped")
_DNS_RECORD_ADD_RE = re.compile(
    r"\[(?P<host>[^\]]+):DNS\]\s+Zone record:\s+(?P<name>\S+)\s+->\s+(?P<ip>\S+)"
    r"\s+\(ttl=(?P<ttl>\d+)s\)")
_DNS_RECORD_DEL_RE = re.compile(
    r"\[(?P<host>[^\]]+):DNS\]\s+Zone record dihapus:\s+(?P<name>\S+)")
_DNS_RESOLVER_SET_RE = re.compile(
    r"\[(?P<host>[^\]]+)\]\s+DNS server set to\s+(?P<ip>[\d\.]+):(?P<port>\d+)")

_HTTP_SERVER_UP_RE = re.compile(
    r"\[(?P<host>[^\]]+):HTTP\]\s+Listening on\s+(?P<ip>\S+):(?P<port>\d+)"
    r"\s+web_root=(?P<root>\S+)")
_HTTP_SERVER_DOWN_RE = re.compile(
    r"\[(?P<host>[^\]]+):HTTP\]\s+Server stopped")


# Subtypes that imply an L7 service which should turn on automatically when
# the device is dropped (visual badge only — the user still has to start the
# server with the proper config to actually serve traffic).
_AUTO_SERVICE_BADGE = {
    "http_server": "HTTP",
    "dns_server":  "DNS",
    "dhcp_server": "DHCP",
}


class _StatusBadge(QLabel):
    """Pill-style status badge used in the top bar."""

    _STYLES = {
        "running": ("#dcfce7", "#166534", "● Running"),
        "idle":    ("#f1f5f9", "#475569", "● Idle"),
        "busy":    ("#fef3c7", "#92400e", "● Busy"),
        "error":   ("#fee2e2", "#991b1b", "● Error"),
    }

    def __init__(self, parent: Optional[QWidget] = None):
        super().__init__(parent)
        self.set_state("idle")

    def set_state(self, state: str) -> None:
        bg, fg, text = self._STYLES.get(state, self._STYLES["idle"])
        self.setText(text)
        self.setStyleSheet(
            f"QLabel {{"
            f"  background: {bg}; color: {fg};"
            f"  border-radius: 10px; padding: 2px 10px;"
            f"  font-size: 11px; font-weight: 600;"
            f"}}"
        )


class MainWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("Magi System — OSI Layer Network Simulator")
        # Allow the window to be shrunk freely; the dock widgets used to push
        # the global minimum size above ~1200×700 because of their own
        # setMinimumWidth/Height constraints.
        self.setMinimumSize(640, 420)
        self.resize(1024, 640)

        # ---------------------------------------------------------- backend
        self.backend = SimulatorBackend(parent=self)
        self.backend.started.connect(self._on_backend_started)
        self.backend.stopped.connect(self._on_backend_stopped)
        self.backend.log_line.connect(self._on_log_line)
        self.backend.command_done.connect(self._on_command_done)
        self.backend.error.connect(self._on_backend_error)

        # ---------------------------------------------------------- widgets
        self.canvas = CanvasView()
        self.canvas.device_added.connect(self._on_device_dropped)
        self.canvas.device_selected.connect(self._on_device_selected)
        self.canvas.link_selected.connect(self._on_link_selected)
        self.canvas.request_link.connect(self._on_request_link)
        self.canvas.request_unlink.connect(self._on_request_unlink)
        self.canvas.request_delete_device.connect(self._on_request_delete_device)

        central = QWidget()
        central_layout = QVBoxLayout(central)
        central_layout.setContentsMargins(0, 0, 0, 0)
        central_layout.setSpacing(0)
        central_layout.addWidget(self._build_top_bar())
        central_layout.addWidget(self.canvas, 1)
        self.setCentralWidget(central)

        # Left dock: palette (Figma-style asset rail)
        self.palette = DevicePalette()
        palette_dock = QDockWidget("Devices", self)
        palette_dock.setObjectName("PaletteDock")
        palette_dock.setAllowedAreas(Qt.LeftDockWidgetArea | Qt.RightDockWidgetArea)
        palette_dock.setWidget(self.palette)
        self.addDockWidget(Qt.LeftDockWidgetArea, palette_dock)

        # Right dock: properties
        self.props = PropertiesPanel()
        self.props.command_requested.connect(self._dispatch_command)
        self.props.cable_changed.connect(self._on_cable_changed)
        self.props.unlink_requested.connect(self._on_request_unlink)
        self.props.interface_add_requested.connect(self._on_interface_add)
        self.props.interface_remove_requested.connect(self._on_interface_remove)
        props_dock = QDockWidget("Inspector", self)
        props_dock.setObjectName("PropertiesDock")
        props_dock.setAllowedAreas(Qt.LeftDockWidgetArea | Qt.RightDockWidgetArea)
        props_dock.setWidget(self.props)
        self.addDockWidget(Qt.RightDockWidgetArea, props_dock)
        props_dock.setMinimumWidth(220)

        # Bottom dock: console / event log / packet trace / JSON
        self.console = ConsolePanel()
        self.console.command_entered.connect(self._dispatch_command)
        self.console.json_apply_requested.connect(self._on_json_apply)
        self.console.json_export_requested.connect(self._on_json_export)
        console_dock = QDockWidget("Console & Logs", self)
        console_dock.setObjectName("ConsoleDock")
        console_dock.setAllowedAreas(Qt.TopDockWidgetArea | Qt.BottomDockWidgetArea)
        console_dock.setWidget(self.console)
        self.addDockWidget(Qt.BottomDockWidgetArea, console_dock)
        console_dock.setMinimumHeight(120)

        # Tool toolbar (left)
        self._build_tool_toolbar()
        # File menu
        self._build_menu()

        # Status bar
        self.setStatusBar(QStatusBar())
        self.statusBar().showMessage("Starting simulator…")

        # Lookups
        self._port_assignment: Dict[Tuple[str, int], int] = {}
        self._last_command: Optional[str] = None
        self._services: Dict[str, HostServiceState] = {}
        self._selected_host_name: Optional[str] = None
        self._current_topology: Optional[Topology] = None
        self._current_topology_name: str = "(unsaved)"
        # Remember the visual subtype the user picked when dropping a device,
        # so we can re-render with the same artwork (e.g. Firewall, Hub) when
        # the topology is reloaded from disk.
        self._device_subtypes: Dict[str, str] = {}
        # Per-router RIPv2 state mirrored from `rip show` output.
        self._rip_states: Dict[str, RouterRipState] = {}
        # Whenever the simulator prints "[RIP] Auto update after link/unlink"
        # we flip this dirty bit; the next command_done re-fetches RIP
        # tables on every router so the inspector stays in sync.
        self._rip_dirty: bool = False
        # Flipped to True when the simulator reports it doesn't know the
        # `rip` action (i.e. the binary was built before the RIPv2 CLI
        # landed). Stops the auto-refresh from spamming failing commands.
        self._rip_supported: bool = True
        # When True, _dispatch_command will not block ipconfig / `ip address`
        # commands that re-use IPs already on the canvas. Set during topology
        # reload (see _reapply_host_ipconfig) so we don't reject every host
        # whose IP is already mirrored in the canvas state.
        self._silence_ip_validation: bool = False

        self._refresh_overview()
        self._refresh_topology_label()

        # Kick off backend
        if not self.backend.start():
            self.statusBar().showMessage("Simulator failed to start.")
            self._status_badge.set_state("error")

    # ============================================================ top bar

    def _build_top_bar(self) -> QWidget:
        bar = QFrame(self)
        bar.setObjectName("TopBar")
        bar.setStyleSheet(
            "#TopBar { background: #ffffff; border-bottom: 1px solid #e5e7eb; }"
        )
        bar.setFixedHeight(56)
        layout = QHBoxLayout(bar)
        layout.setContentsMargins(14, 6, 14, 6)
        layout.setSpacing(10)

        logo = QLabel("Magi System")
        logo.setStyleSheet(
            "font-weight: 700; font-size: 15px; color: #0f172a; letter-spacing: -0.01em;")
        subtitle = QLabel("OSI Layer Network Simulator")
        subtitle.setStyleSheet("color: #64748b; font-size: 11px;")
        layout.addWidget(logo)
        layout.addWidget(subtitle)

        sep = QFrame()
        sep.setFrameShape(QFrame.VLine)
        sep.setFrameShadow(QFrame.Plain)
        sep.setStyleSheet("color: #e5e7eb;")
        layout.addWidget(sep)

        self._topology_label = QLabel("Topology: <none>")
        self._topology_label.setStyleSheet(
            "color: #1e293b; font-size: 12px; font-weight: 500;")
        layout.addWidget(self._topology_label)

        self._status_badge = _StatusBadge()
        layout.addWidget(self._status_badge)

        layout.addStretch(1)

        # Speed slider for packet animation.
        speed_box = QFrame()
        speed_layout = QHBoxLayout(speed_box)
        speed_layout.setContentsMargins(0, 0, 0, 0)
        speed_layout.setSpacing(6)
        speed_lbl = QLabel("Speed")
        speed_lbl.setStyleSheet("color: #475569; font-size: 11px;")
        self._speed_slider = QSlider(Qt.Horizontal)
        self._speed_slider.setRange(25, 400)   # 0.25x .. 4x of normal speed
        self._speed_slider.setValue(100)
        self._speed_slider.setFixedWidth(110)
        self._speed_slider.setToolTip(
            "Animation speed (drag right = faster). 1.0× = default.")
        self._speed_slider.valueChanged.connect(self._on_speed_changed)
        self._speed_value = QLabel("1.00×")
        self._speed_value.setStyleSheet(
            "color: #1e293b; font-size: 11px; font-weight: 600; min-width: 32px;")
        speed_layout.addWidget(speed_lbl)
        speed_layout.addWidget(self._speed_slider)
        speed_layout.addWidget(self._speed_value)
        layout.addWidget(speed_box)

        # Quick action buttons.
        def _btn(text: str, callback, primary: bool = False) -> QPushButton:
            b = QPushButton(text)
            if primary:
                b.setProperty("primary", "true")
            b.clicked.connect(callback)
            return b

        self._anim_toggle = QPushButton("Animation: On")
        self._anim_toggle.setCheckable(True)
        self._anim_toggle.setChecked(True)
        self._anim_toggle.clicked.connect(self._on_toggle_animation)
        self._style_toggle_button(self._anim_toggle, True)
        layout.addWidget(self._anim_toggle)

        layout.addWidget(_btn("Load", self._on_open))
        layout.addWidget(_btn("Save", self._on_save))
        layout.addWidget(_btn("Reset", self._on_new, primary=False))
        layout.addWidget(_btn("Fit", self.canvas.fit_to_content))
        layout.addWidget(_btn("Visualize", self._on_visualize))
        layout.addWidget(_btn("Export Logs", self._on_export_logs))

        return bar

    @staticmethod
    def _style_toggle_button(btn: QPushButton, on: bool) -> None:
        if on:
            btn.setStyleSheet(
                "QPushButton { background: #ecfeff; color: #0e7490;"
                " border: 1px solid #a5f3fc; border-radius: 6px;"
                " padding: 5px 12px; font-weight: 600; }")
        else:
            btn.setStyleSheet(
                "QPushButton { background: #f1f5f9; color: #475569;"
                " border: 1px solid #cbd5e1; border-radius: 6px;"
                " padding: 5px 12px; }")

    def _on_toggle_animation(self) -> None:
        on = self._anim_toggle.isChecked()
        self.canvas.set_animation_enabled(on)
        self._anim_toggle.setText(f"Animation: {'On' if on else 'Off'}")
        self._style_toggle_button(self._anim_toggle, on)

    def _on_speed_changed(self, value: int) -> None:
        # Slider value is the "shown" speed multiplier (100 = 1.0×).
        # The animator multiplies its base duration by speed_factor, so a 2×
        # speed corresponds to factor 0.5 (half the duration).
        shown = max(0.1, value / 100.0)
        self.canvas.set_animation_speed_factor(1.0 / shown)
        self._speed_value.setText(f"{shown:.2f}×")

    def _refresh_topology_label(self) -> None:
        self._topology_label.setText(f"Topology: {self._current_topology_name}")

    # ============================================================ menus

    def _build_menu(self) -> None:
        menubar = self.menuBar()

        file_menu = menubar.addMenu("&File")
        act_new = QAction("&New topology", self)
        act_new.setShortcut(QKeySequence.New)
        act_new.triggered.connect(self._on_new)
        file_menu.addAction(act_new)

        act_open = QAction("&Open topology…", self)
        act_open.setShortcut(QKeySequence.Open)
        act_open.triggered.connect(self._on_open)
        file_menu.addAction(act_open)

        act_save = QAction("&Save topology…", self)
        act_save.setShortcut(QKeySequence.Save)
        act_save.triggered.connect(self._on_save)
        file_menu.addAction(act_save)

        file_menu.addSeparator()
        act_export = QAction("Export console &logs…", self)
        act_export.triggered.connect(self._on_export_logs)
        file_menu.addAction(act_export)

        file_menu.addSeparator()
        act_quit = QAction("&Quit", self)
        act_quit.setShortcut(QKeySequence.Quit)
        act_quit.triggered.connect(self.close)
        file_menu.addAction(act_quit)

        view_menu = menubar.addMenu("&View")
        act_fit = QAction("Fit to content", self)
        act_fit.setShortcut("Ctrl+0")
        act_fit.triggered.connect(self.canvas.fit_to_content)
        view_menu.addAction(act_fit)

        act_clear_console = QAction("Clear console", self)
        act_clear_console.triggered.connect(self.console.log.clear)
        view_menu.addAction(act_clear_console)

        act_toggle_anim = QAction("Toggle packet animation", self)
        act_toggle_anim.setShortcut("Ctrl+P")
        act_toggle_anim.triggered.connect(self._anim_toggle.click)
        view_menu.addAction(act_toggle_anim)

        templates = menubar.addMenu("&Templates")
        for label, path in [
            ("Milestone 0 sample", "topologies/topology_m0.json"),
            ("Milestone 1 sample", "topologies/topology_m1.json"),
            ("Milestone 2 sample", "topologies/topology_m2.json"),
            ("Milestone 3 sample", "topologies/topology_m3.json"),
            ("Milestone 4 sample (DHCP + DNS + HTTP)", "topologies/topology_m4.json"),
        ]:
            act = QAction(label, self)
            act.triggered.connect(lambda _=False, p=path: self._load_template(p))
            templates.addAction(act)
        templates.addSeparator()
        demo_act = QAction("Run M4 demo  (DORA → DNS → HTTP)", self)
        demo_act.triggered.connect(self._run_m4_demo)
        templates.addAction(demo_act)

        help_menu = menubar.addMenu("&Help")
        act_about = QAction("&About", self)
        act_about.triggered.connect(self._show_about)
        help_menu.addAction(act_about)

    def _build_tool_toolbar(self) -> None:
        tb = QToolBar("Tools", self)
        tb.setObjectName("ToolsToolBar")
        tb.setMovable(False)
        tb.setIconSize(self.iconSize())
        self.addToolBar(Qt.LeftToolBarArea, tb)

        group = QActionGroup(self)
        group.setExclusive(True)

        def make(name: str, tool: str, shortcut: str, tip: str) -> QAction:
            act = QAction(name, self, checkable=True)
            act.setToolTip(f"{tip}  ({shortcut})")
            act.setShortcut(shortcut)
            act.triggered.connect(lambda _=False, t=tool, a=act: self._select_tool(t, a))
            group.addAction(act)
            tb.addAction(act)
            return act

        self.act_select = make("Select", CanvasView.TOOL_SELECT, "S",
                               "Click to select, drag to move")
        self.act_link = make("Link", CanvasView.TOOL_LINK, "L",
                             "Click two devices to wire them")
        self.act_delete = make("Delete", CanvasView.TOOL_DELETE, "D",
                               "Click a device or cable to delete it")
        self.act_select.setChecked(True)

        tb.addSeparator()
        fit_act = QAction("Fit", self)
        fit_act.setToolTip("Fit topology in view")
        fit_act.triggered.connect(self.canvas.fit_to_content)
        tb.addAction(fit_act)

    def _select_tool(self, tool: str, action: QAction) -> None:
        action.setChecked(True)
        self.canvas.set_tool(tool)
        self.statusBar().showMessage(f"Tool: {tool}", 1500)

    # ============================================================ backend events

    def _on_backend_started(self) -> None:
        self.statusBar().showMessage("Simulator ready.", 3000)
        self.console.append_system(f"# simulator started ({self.backend.binary_path()})")
        self._status_badge.set_state("running")

    def _on_backend_stopped(self, code: int) -> None:
        self.statusBar().showMessage(f"Simulator exited (code {code}).")
        self.console.append_system(f"# simulator exited (code {code})")
        self._status_badge.set_state("error" if code != 0 else "idle")

    def _on_backend_error(self, msg: str) -> None:
        self.statusBar().showMessage(msg, 5000)
        self.console.append_error(f"[backend] {msg}")
        self._status_badge.set_state("error")

    def _on_log_line(self, line: str) -> None:
        self.console.append_log(line)
        self._scrape_l7_state(line)
        if _RIP_AUTO_UPDATE_RE.search(line):
            self._rip_dirty = True

    def _on_command_done(self, command: str, lines: List[str]) -> None:
        self.props.set_last_command(command, status="ok")
        hops = self._extract_hops(lines)
        if hops:
            self.console.show_packet_trace(command, hops)

        # When the simulator reports IP fragmentation in this command's
        # output, replace the normal single-envelope animation with a
        # multi-sprite "fragment train" that follows the same path.
        fragment_count = sum(1 for ln in lines if _IP_FRAGMENT_LINE_RE.search(ln))

        # Animate based on the captured log if relevant.
        tokens = command.strip().split()
        info: Dict[str, str] = {"command": command}
        if fragment_count > 1:
            info["fragment_total"] = str(fragment_count)
        if _PING_CMD_RE.match(command):
            if len(tokens) >= 3:
                info["dst_ip"] = tokens[2]
            if fragment_count > 1:
                self.canvas.animate_fragmented_from_log(
                    lines, protocol="icmp",
                    num_fragments=fragment_count, packet_info=info)
            else:
                self.canvas.animate_round_trip_from_log(
                    lines, protocol="icmp", packet_info=info)
        elif _ARPING_CMD_RE.match(command):
            if len(tokens) >= 3:
                info["dst_ip"] = tokens[2]
            self.canvas.animate_round_trip_from_log(lines, protocol="arp",
                                                    packet_info=info)
        elif _TRACE_CMD_RE.match(command):
            if len(tokens) >= 3:
                info["dst_ip"] = tokens[2]
            self.canvas.animate_path_from_log(lines, protocol="icmp",
                                              label="TRACE",
                                              packet_info=info)
        elif _DHCP_DISCOVER_CMD_RE.match(command):
            self.canvas.animate_l7_flow_from_log(lines, "dhcp", label="DORA",
                                                 packet_info=info)
        elif _DNS_QUERY_CMD_RE.match(command):
            if len(tokens) >= 3:
                info["dns_name"] = tokens[2]
            self.canvas.animate_l7_flow_from_log(lines, "dns", label="DNS",
                                                 packet_info=info)
        elif _HTTP_GET_CMD_RE.match(command):
            if len(tokens) >= 3:
                url = tokens[2]
                info["http_url"] = url
                info["http_method"] = "GET"
                if "://" in url:
                    host_path = url.split("://", 1)[1]
                    host, _, path = host_path.partition("/")
                    info["http_host"] = host
                    info["http_url"] = "/" + path if path else "/"
            self.canvas.animate_l7_flow_from_log(lines, "http", label="HTTP",
                                                 packet_info=info)
        elif _TCP_CONNECT_CMD_RE.match(command):
            if len(tokens) >= 4:
                info["dst_ip"] = tokens[2]
                info["dst_port"] = tokens[3]
            self.canvas.animate_l7_flow_from_log(lines, "tcp", label="TCP SYN",
                                                 packet_info=info)
        elif _UDP_SEND_CMD_RE.match(command):
            if len(tokens) >= 4:
                info["dst_ip"] = tokens[2]
                info["dst_port"] = tokens[3]
            self.canvas.animate_l7_flow_from_log(lines, "udp", label="UDP",
                                                 packet_info=info)

        # RIP wiring -------------------------------------------------------
        # Older simulator binaries don't know the `rip` action. If the
        # response says so, latch it off so we stop firing background
        # refreshes (which would only echo the same error over and over).
        if any("action 'rip' is not supported" in ln for ln in lines):
            if self._rip_supported:
                self._rip_supported = False
                self._rip_dirty = False
                self.console.append_system(
                    "# RIP not supported by this simulator binary —"
                    " auto-refresh disabled. Rebuild with `make` to enable.")
            return

        # Parse a `<r> rip show` payload (whether the user typed it, the
        # inspector "Refresh now" button issued it, or our auto-refresh fired
        # it after a link/unlink) and push the table into the inspector.
        rip_match = _RIP_SHOW_CMD_RE.match(command)
        if rip_match:
            parsed = self._parse_rip_show(lines)
            if parsed is not None:
                router_name, state = parsed
                self._rip_states[router_name] = state
                ts = datetime.datetime.now().strftime("%H:%M:%S")
                self.props.refresh_router_rip(router_name, state, ts)

        # If a link/unlink — or any other command — triggered the simulator
        # to print "[RIP] Auto update after …", refetch every router's RIP
        # table so the inspector shows the new distance-vector state.
        if self._rip_dirty and self._rip_supported:
            self._rip_dirty = False
            self._refresh_all_rip_tables()

    def _refresh_all_rip_tables(self) -> None:
        if not self._rip_supported:
            return
        if not self.props.router_auto_refresh_enabled():
            return
        for name, item in self.canvas.devices().items():
            if item.device_kind == "router":
                # Send via backend directly so the console isn't spammed with
                # `Magi> R1 rip show` for these silent background fetches.
                self.backend.send_command(f"{name} rip show")

    @staticmethod
    def _parse_rip_show(lines: List[str]) -> Optional[Tuple[str, RouterRipState]]:
        router_name: Optional[str] = None
        section: Optional[str] = None     # 'adv' | 'learn'
        state = RouterRipState()
        for line in lines:
            stripped = line.strip()
            if not stripped:
                continue
            m = _RIP_TABLE_HEADER_RE.search(stripped)
            if m:
                router_name = m.group(1)
                continue
            if _RIP_LOCAL_SECTION_RE.search(stripped):
                section = "adv"
                continue
            if _RIP_LEARNED_SECTION_RE.search(stripped):
                section = "learn"
                continue
            if stripped.startswith("DESTINATION"):
                continue
            if stripped == "<empty>":
                continue
            if section is None:
                continue
            parts = stripped.split()
            if section == "adv" and len(parts) >= 3:
                try:
                    state.advertised.append(RipRoute(
                        destination=parts[0],
                        next_hop=parts[1],
                        metric=int(parts[2])))
                except ValueError:
                    pass
            elif section == "learn" and len(parts) >= 5:
                try:
                    state.learned.append(RipRoute(
                        destination=parts[0],
                        next_hop=parts[1],
                        metric=int(parts[2]),
                        learned_from=parts[3],
                        iface=parts[4]))
                except ValueError:
                    pass
        if router_name is None:
            return None
        return router_name, state

    @staticmethod
    def _extract_hops(lines: List[str]) -> List[Tuple[str, str]]:
        ordered: List[str] = []
        for line in lines:
            m = _DEVICE_TAG_RE.match(line.strip())
            if not m:
                continue
            name = m.group(1)
            if ordered and ordered[-1] == name:
                continue
            ordered.append(name)
        if len(ordered) < 2:
            return []
        return list(zip(ordered, ordered[1:]))

    # ============================================================ L7 scraping

    def _service_state(self, host_name: str) -> HostServiceState:
        if host_name not in self._services:
            self._services[host_name] = HostServiceState()
        return self._services[host_name]

    def _push_service_badges(self, host_name: str) -> None:
        services = self._services.get(host_name)
        tags = services.active_service_tags() if services else []
        self.canvas.set_host_services(host_name, tags)
        if self._selected_host_name == host_name:
            self.props.refresh_host_services(services)
        self._refresh_overview()

    def _scrape_l7_state(self, line: str) -> None:
        stripped = line.strip()
        if not stripped:
            return

        m = _DHCP_SERVER_UP_RE.search(stripped)
        if m:
            st = self._service_state(m.group("host"))
            st.dhcp_server.running = True
            st.dhcp_server.pool_start = m.group("start")
            st.dhcp_server.pool_end = m.group("end")
            st.dhcp_server.lease_seconds = int(m.group("lease"))
            self._push_service_badges(m.group("host"))
            return
        m = _DHCP_SERVER_DOWN_RE.search(stripped)
        if m:
            st = self._service_state(m.group("host"))
            st.dhcp_server.running = False
            self._push_service_badges(m.group("host"))
            return
        m = _DHCP_BOUND_RE.search(stripped)
        if m:
            host_name = m.group("host")
            st = self._service_state(host_name)
            st.dhcp_lease.state = "BOUND"
            st.dhcp_lease.ip_address = m.group("ip")
            st.dhcp_lease.subnet_mask = m.group("mask")
            st.dhcp_lease.gateway = m.group("gw") or ""
            st.dhcp_lease.dns_server = m.group("dns") or ""
            st.dhcp_lease.lease_seconds = int(m.group("lease"))
            if st.dhcp_lease.dns_server:
                st.dns_resolver.server_ip = st.dhcp_lease.dns_server
                st.dns_resolver.server_port = 53
            device = self.canvas.get_device(host_name)
            if device is not None:
                device.set_ip_address(f"{m.group('ip')}/{m.group('mask')}")
                if m.group("gw"):
                    device.set_default_gateway(m.group("gw"))
            self._push_service_badges(host_name)
            return
        m = _DHCP_STATE_RE.search(stripped)
        if m:
            st = self._service_state(m.group("host"))
            st.dhcp_lease.state = m.group("next")
            self._push_service_badges(m.group("host"))
            return

        m = _DNS_SERVER_UP_RE.search(stripped)
        if m:
            st = self._service_state(m.group("host"))
            st.dns_server.running = True
            st.dns_server.bind_ip = m.group("ip")
            st.dns_server.port = int(m.group("port"))
            self._push_service_badges(m.group("host"))
            return
        m = _DNS_SERVER_DOWN_RE.search(stripped)
        if m:
            st = self._service_state(m.group("host"))
            st.dns_server.running = False
            self._push_service_badges(m.group("host"))
            return
        m = _DNS_RECORD_ADD_RE.search(stripped)
        if m:
            st = self._service_state(m.group("host"))
            st.dns_server.records[m.group("name")] = (m.group("ip"), int(m.group("ttl")))
            self._push_service_badges(m.group("host"))
            return
        m = _DNS_RECORD_DEL_RE.search(stripped)
        if m:
            st = self._service_state(m.group("host"))
            st.dns_server.records.pop(m.group("name"), None)
            self._push_service_badges(m.group("host"))
            return
        m = _DNS_RESOLVER_SET_RE.search(stripped)
        if m:
            st = self._service_state(m.group("host"))
            st.dns_resolver.server_ip = m.group("ip")
            st.dns_resolver.server_port = int(m.group("port"))
            self._push_service_badges(m.group("host"))
            return

        m = _HTTP_SERVER_UP_RE.search(stripped)
        if m:
            st = self._service_state(m.group("host"))
            st.http_server.running = True
            st.http_server.bind_ip = m.group("ip")
            st.http_server.port = int(m.group("port"))
            st.http_server.web_root = m.group("root")
            self._push_service_badges(m.group("host"))
            return
        m = _HTTP_SERVER_DOWN_RE.search(stripped)
        if m:
            st = self._service_state(m.group("host"))
            st.http_server.running = False
            self._push_service_badges(m.group("host"))
            return

    # ============================================================ user commands

    def _dispatch_command(self, command: str) -> None:
        if not self.backend.is_running():
            self.console.append_error("[backend] simulator is not running.")
            return
        # Reject IP-assignment commands that would create a duplicate IP
        # within the current topology before they ever reach the simulator.
        if not self._silence_ip_validation:
            conflict = self._validate_no_duplicate_ip(command)
            if conflict is not None:
                self.console.append_error(f"[gui] {conflict}")
                QMessageBox.warning(self, "Duplicate IP", conflict)
                return
        self._last_command = command
        self.console.append_command_echo(command)
        self.props.set_last_command(command, status="…")
        # Mirror topology-mutating commands on the canvas BEFORE sending so
        # the GUI stays in sync whether the command came from the console
        # input box or from a UI interaction. The mirror is idempotent (it
        # checks for existing devices/links), so dropping a device on the
        # canvas — which adds it then dispatches `create …` — does not
        # double-create on this pass.
        self._mirror_topology_command(command)
        self.backend.send_command(command)

    # ---------------------------------------------------------- IP validator

    _IP_ADDRESS_CMD_RE = re.compile(
        r"^(\S+)\s+ip\s+address\s+(?!remove\b)(\d+)\s+(\S+)",
        re.IGNORECASE)

    def _ip_owner_in_use(self,
                         ip_with_cidr: str,
                         *,
                         exclude_device: Optional[DeviceItem] = None,
                         exclude_port: Optional[int] = None) -> Optional[str]:
        """Return a human-readable owner if ``ip_with_cidr`` is already
        assigned to a host or router interface on the canvas, else None."""
        new_ip = ip_with_cidr.split("/", 1)[0].strip()
        if not new_ip:
            return None
        for name, dev in self.canvas.devices().items():
            if dev.device_kind == "host":
                if dev is exclude_device:
                    continue
                existing = (dev.ip_address() or "").split("/", 1)[0].strip()
                if existing and existing == new_ip:
                    return f"{name} (host)"
            elif dev.device_kind == "router":
                for iface in dev.router_interfaces():
                    if (dev is exclude_device
                            and exclude_port is not None
                            and iface.port == exclude_port):
                        continue
                    existing = (iface.ip_address or "").split("/", 1)[0].strip()
                    if existing and existing == new_ip:
                        return f"{name}:{iface.port} (router)"
        return None

    def _validate_no_duplicate_ip(self, command: str) -> Optional[str]:
        """Return an error string if the command would create a duplicate
        IP on the canvas, else None. Validates `<host> ipconfig <ip/cidr>`
        and `<router> ip address <port> <ip/cidr> [vlan]`."""
        cmd = command.strip()

        m = _IPCONFIG_CMD_RE_FOR_MIRROR.match(cmd)
        if m:
            host_name = m.group(1)
            ip = m.group(2)
            host_dev = self.canvas.get_device(host_name)
            owner = self._ip_owner_in_use(ip, exclude_device=host_dev)
            if owner:
                return (f"IP {ip.split('/')[0]} is already assigned to "
                        f"{owner}. Use a unique address.")
            return None

        m = self._IP_ADDRESS_CMD_RE.match(cmd)
        if m:
            rname = m.group(1)
            try:
                port = int(m.group(2))
            except ValueError:
                return None
            ip = m.group(3)
            router_dev = self.canvas.get_device(rname)
            owner = self._ip_owner_in_use(ip,
                                          exclude_device=router_dev,
                                          exclude_port=port)
            if owner:
                return (f"IP {ip.split('/')[0]} is already assigned to "
                        f"{owner}. Use a unique address.")
        return None

    def _mirror_topology_command(self, command: str) -> None:
        cmd = command.strip()

        m = _CREATE_CMD_RE_FOR_MIRROR.match(cmd)
        if m:
            kind = m.group(1).lower()
            name = m.group(2)
            if self.canvas.get_device(name) is not None:
                return
            try:
                self.canvas.add_device(kind, name)
            except ValueError:
                return
            self._device_subtypes.setdefault(name, kind)
            self._refresh_overview()
            return

        m = _LINK_CMD_RE_FOR_MIRROR.match(cmd)
        if m:
            a_token = m.group(1)
            b_token = m.group(2)
            delay = int(m.group(3) or 0)
            mtu = int(m.group(4) or 1500)
            name_a, port_a = self._parse_endpoint(a_token)
            name_b, port_b = self._parse_endpoint(b_token)
            da = self.canvas.get_device(name_a)
            db = self.canvas.get_device(name_b)
            if da is None or db is None:
                return
            for link in self.canvas.links():
                if {link.device_a, link.device_b} == {da, db}:
                    return  # link already on canvas
            try:
                self.canvas.add_link(da, port_a, db, port_b, delay, mtu)
            except Exception:
                return
            self._refresh_overview()
            return

        m = _UNLINK_CMD_RE_FOR_MIRROR.match(cmd)
        if m:
            a_token, b_token = m.group(1), m.group(2)
            name_a, _ = self._parse_endpoint(a_token)
            name_b, _ = self._parse_endpoint(b_token)
            da = self.canvas.get_device(name_a)
            db = self.canvas.get_device(name_b)
            if da is None or db is None:
                return
            for link in self.canvas.links():
                if {link.device_a, link.device_b} == {da, db}:
                    self.canvas.remove_link(link)
                    self._refresh_overview()
                    return
            return

        m = _IPCONFIG_CMD_RE_FOR_MIRROR.match(cmd)
        if m:
            host_name = m.group(1)
            ip_with_cidr = m.group(2)
            gw = m.group(3) or ""
            device = self.canvas.get_device(host_name)
            if device is not None:
                device.set_ip_address(ip_with_cidr)
                if gw:
                    device.set_default_gateway(gw)
                if self._selected_host_name == host_name:
                    self.props.show_device(
                        device,
                        services=self._service_state(host_name))
            return

    # ============================================================ canvas events

    def _on_device_dropped(self, subtype: str, name: str, scene_pos: QPointF) -> None:
        kind = kind_for_subtype(subtype)
        try:
            item = self.canvas.add_device(subtype, name, scene_pos)
        except ValueError as exc:
            QMessageBox.warning(self, "Cannot add device", str(exc))
            return
        self._device_subtypes[name] = subtype
        # Show the service badge straight away for service hosts so the visual
        # tag is consistent with the subtype the user picked. The badge will
        # be confirmed/refined once the user actually starts the L7 server.
        badge = _AUTO_SERVICE_BADGE.get(subtype)
        if badge:
            st = self._service_state(name)
            if badge == "HTTP":
                st.http_server.running = True
            elif badge == "DNS":
                st.dns_server.running = True
            elif badge == "DHCP":
                st.dhcp_server.running = True
            self._push_service_badges(name)
        self._dispatch_command(f"create {kind} {name}")
        self._refresh_overview()

    def _on_device_selected(self, device: Optional[DeviceItem]) -> None:
        if device is None:
            self._selected_host_name = None
            self.props.show_device(None)
            self._refresh_overview()
            return
        if device.device_kind == "host":
            self._selected_host_name = device.device_name
            self.props.show_device(device, services=self._service_state(device.device_name))
        else:
            self._selected_host_name = None
            self.props.show_device(device)
            # Push the cached RIP table (if any) into the router inspector.
            if device.device_kind == "router":
                cached = self._rip_states.get(device.device_name)
                self.props.refresh_router_rip(device.device_name, cached)
                # If nothing cached yet, kick off a one-shot refresh so the
                # user sees the table the first time they open the inspector
                # — but only if the binary actually supports `rip`.
                if (cached is None and self._rip_supported
                        and self.backend.is_running()):
                    self.backend.send_command(f"{device.device_name} rip show")

    def _on_link_selected(self, link: LinkItem) -> None:
        self.props.show_link(link)

    def _on_request_link(self,
                         device_a: DeviceItem, port_a: int,
                         device_b: DeviceItem, port_b: int) -> None:
        delay, ok = QInputDialog.getInt(
            self, "Cable delay",
            "Propagation delay (ms):",
            value=5, min=0, max=1000)
        if not ok:
            return
        mtu, ok = QInputDialog.getInt(
            self, "MTU",
            "Maximum Transmission Unit (bytes):",
            value=1500, min=64, max=65535)
        if not ok:
            mtu = 1500
        self.canvas.add_link(device_a, port_a, device_b, port_b, delay, mtu)
        token_a = f"{device_a.device_name}:{port_a}" if device_a.device_kind != "host" else device_a.device_name
        token_b = f"{device_b.device_name}:{port_b}" if device_b.device_kind != "host" else device_b.device_name
        self._dispatch_command(f"link {token_a} {token_b} {delay} {mtu}")
        self._refresh_overview()

    def _on_request_unlink(self, link: LinkItem) -> None:
        a, b = link.device_a, link.device_b
        token_a = f"{a.device_name}:{link.port_a}" if a.device_kind != "host" else a.device_name
        token_b = f"{b.device_name}:{link.port_b}" if b.device_kind != "host" else b.device_name
        self.canvas.remove_link(link)
        self.props.show_device(None)
        self._dispatch_command(f"unlink {token_a} {token_b}")
        self._refresh_overview()

    def _on_request_delete_device(self, device: DeviceItem) -> None:
        confirm = QMessageBox.question(
            self, "Delete device",
            f"Delete {device.device_name} and all its cables?",
            QMessageBox.Yes | QMessageBox.No)
        if confirm != QMessageBox.Yes:
            return
        for link in list(device.links()):
            self._on_request_unlink(link)
        name = device.device_name
        self.canvas.remove_device(name)
        self._device_subtypes.pop(name, None)
        self.props.show_device(None)
        self._resync_topology_from_canvas()
        self._refresh_overview()

    def _on_interface_add(self, device: DeviceItem, port: int,
                          ip_with_cidr: str, vlan_id: int) -> None:
        """Add a routed interface via the simulator's `ip address` command.

        Live state on the router (ARP, RIP, NAT, ACL) is preserved because
        we don't reload the topology — only the new interface is appended.
        """
        interfaces = list(device.router_interfaces())
        for existing in interfaces:
            if existing.port == port and (existing.vlan_id or 0) == vlan_id:
                QMessageBox.warning(
                    self, "Interface already exists",
                    f"Port {port} on {device.device_name} already has an "
                    f"interface in VLAN {vlan_id or '-'}.")
                return
        interfaces.append(RouterInterfaceInfo(
            port=port, ip_address=ip_with_cidr,
            vlan_id=vlan_id if vlan_id else 0))
        device.set_router_interfaces(interfaces)
        if self._selected_host_name is None:
            self.props.show_device(device)
        cmd = f"{device.device_name} ip address {port} {ip_with_cidr}"
        if vlan_id:
            cmd += f" {vlan_id}"
        self._dispatch_command(cmd)
        self.statusBar().showMessage(
            f"Added interface port={port} ip={ip_with_cidr} to {device.device_name}",
            4000)

    def _on_interface_remove(self, device: DeviceItem, port: int) -> None:
        interfaces = [i for i in device.router_interfaces() if i.port != port]
        device.set_router_interfaces(interfaces)
        if self._selected_host_name is None:
            self.props.show_device(device)
        self._dispatch_command(
            f"{device.device_name} ip address remove {port}")
        self.statusBar().showMessage(
            f"Removed interface port={port} from {device.device_name}", 4000)

    def _on_cable_changed(self, link: LinkItem,
                          new_delay: int, new_mtu: int) -> None:
        a, b = link.device_a, link.device_b
        token_a = f"{a.device_name}:{link.port_a}" if a.device_kind != "host" else a.device_name
        token_b = f"{b.device_name}:{link.port_b}" if b.device_kind != "host" else b.device_name
        link.set_delay_ms(new_delay)
        link.set_mtu(new_mtu)
        self._dispatch_command(f"unlink {token_a} {token_b}")
        self._dispatch_command(f"link {token_a} {token_b} {new_delay} {new_mtu}")

    # ============================================================ topology IO

    def _on_new(self) -> None:
        confirm = QMessageBox.question(
            self, "New topology",
            "Discard the current topology and start fresh?",
            QMessageBox.Yes | QMessageBox.No)
        if confirm != QMessageBox.Yes:
            return
        self.canvas.clear_all()
        self.props.show_device(None)
        self._services.clear()
        self._device_subtypes.clear()
        self._selected_host_name = None
        self._current_topology = Topology()
        self._current_topology_name = "(empty)"
        self._refresh_topology_label()
        tmp = Path(tempfile.gettempdir()) / "magi_empty_topology.json"
        tmp.write_text('{"hosts":[],"switches":[],"routers":[],"links":[],"applications":[]}\n',
                       encoding="utf-8")
        self._dispatch_command(f"load {self._shell_path(tmp)}")
        self._refresh_json_tab()
        self._refresh_overview()

    def _on_open(self) -> None:
        path, _ = QFileDialog.getOpenFileName(
            self, "Open topology",
            os.getcwd(),
            "JSON files (*.json);;All files (*)")
        if not path:
            return
        self.canvas.clear_all()
        self.props.show_device(None)
        self._services.clear()
        self._device_subtypes.clear()
        self._selected_host_name = None
        try:
            topo = Topology.from_json(Path(path))
        except Exception as exc:
            QMessageBox.critical(self, "Open failed", f"Could not read JSON: {exc}")
            return
        self._current_topology = topo
        self._current_topology_name = Path(path).name
        self._refresh_topology_label()
        self._render_topology(topo)
        self._dispatch_command(f"load {self._shell_path(Path(path))}")
        self._reapply_host_ipconfig(topo)
        self.statusBar().showMessage(f"Loaded {path}", 3000)
        self._refresh_json_tab()
        self._refresh_overview()

    def _on_save(self) -> None:
        path, _ = QFileDialog.getSaveFileName(
            self, "Save topology",
            os.path.join(os.getcwd(), "topology.json"),
            "JSON files (*.json)")
        if not path:
            return
        self._dispatch_command(f"save {self._shell_path(Path(path))}")
        self._current_topology_name = Path(path).name
        self._refresh_topology_label()
        self.statusBar().showMessage(f"Saved {path}", 3000)

    def _on_visualize(self) -> None:
        """Dispatch the simulator's `visualize <filename>` command.

        The C++ CLI shells out to Graphviz `dot` which must be on PATH (in
        WSL too if the GUI is driving the Linux binary via wsl).
        """
        if not self.canvas.devices():
            QMessageBox.information(
                self, "Nothing to visualize",
                "The canvas is empty. Add devices and links first.")
            return
        path, _ = QFileDialog.getSaveFileName(
            self, "Visualize topology",
            os.path.join(os.getcwd(), "topology.png"),
            "PNG image (*.png);;SVG vector (*.svg)")
        if not path:
            return
        if not Path(path).suffix:
            path += ".png"
        self._dispatch_command(f"visualize {self._shell_path(Path(path))}")
        self.statusBar().showMessage(f"visualize → {path}", 4000)

    def _on_export_logs(self) -> None:
        path, _ = QFileDialog.getSaveFileName(
            self, "Export console logs",
            os.path.join(os.getcwd(), "magi_logs.txt"),
            "Text files (*.txt);;All files (*)")
        if not path:
            return
        try:
            Path(path).write_text(self.console.log.toPlainText(), encoding="utf-8")
            self.statusBar().showMessage(f"Logs exported to {path}", 3000)
        except OSError as exc:
            QMessageBox.warning(self, "Export failed", str(exc))

    def _resync_topology_from_canvas(self) -> None:
        topo = Topology()
        for name, item in self.canvas.devices().items():
            kind = item.device_kind
            if kind == "host":
                from ..model.topology import HostInfo
                topo.hosts[name] = HostInfo(
                    name=name,
                    ip_address=item.ip_address(),
                    default_gateway=item.default_gateway(),
                )
            elif kind == "switch":
                from ..model.topology import SwitchInfo
                topo.switches[name] = SwitchInfo(name=name, num_ports=24)
            elif kind == "router":
                from ..model.topology import RouterInfo, RouterInterface
                interfaces = [RouterInterface(port=i.port,
                                              ip_address=i.ip_address,
                                              vlan_id=i.vlan_id)
                              for i in item.router_interfaces()]
                topo.routers[name] = RouterInfo(name=name, interfaces=interfaces)
        for link in self.canvas.links():
            a = link.device_a
            b = link.device_b
            token_a = f"{a.device_name}:{link.port_a}" if a.device_kind != "host" else a.device_name
            token_b = f"{b.device_name}:{link.port_b}" if b.device_kind != "host" else b.device_name
            from ..model.topology import LinkInfo
            topo.links.append(LinkInfo(token_a, token_b, link.delay_ms))

        self._current_topology = topo
        tmp = Path(tempfile.gettempdir()) / "magi_gui_snapshot.json"
        tmp.write_text(json.dumps(topo.to_json_dict(), indent=2), encoding="utf-8")
        self._dispatch_command(f"load {self._shell_path(tmp)}")
        self._refresh_json_tab()

    def _render_topology(self, topo: Topology) -> None:
        layers = [
            ("host", list(topo.hosts.keys())),
            ("switch", list(topo.switches.keys())),
            ("router", list(topo.routers.keys())),
        ]
        y = 120.0
        for kind, names in layers:
            if not names:
                continue
            step = max(160.0, 1000.0 / max(1, len(names)))
            x = 160.0
            for name in names:
                ip = ""
                gw = ""
                interfaces: List[RouterInterfaceInfo] = []
                subtype = kind  # default subtype = simulator kind
                if kind == "host":
                    host_info = topo.hosts[name]
                    ip = host_info.ip_address
                    gw = host_info.default_gateway
                    subtype = self._device_subtypes.get(name, "pc")
                elif kind == "switch":
                    subtype = self._device_subtypes.get(name, "switch")
                elif kind == "router":
                    router_info = topo.routers[name]
                    interfaces = [
                        RouterInterfaceInfo(port=i.port,
                                            ip_address=i.ip_address,
                                            vlan_id=i.vlan_id)
                        for i in router_info.interfaces
                    ]
                    subtype = self._device_subtypes.get(name, "router")
                self.canvas.add_device(
                    subtype, name, QPointF(x, y),
                    ip_address=ip, default_gateway=gw,
                    interfaces=interfaces or None,
                )
                x += step
            y += 240.0

        for link_info in topo.links:
            name_a, port_a = self._parse_endpoint(link_info.endpoint_a)
            name_b, port_b = self._parse_endpoint(link_info.endpoint_b)
            da = self.canvas.get_device(name_a)
            db = self.canvas.get_device(name_b)
            if da is None or db is None:
                continue
            self.canvas.add_link(da, port_a, db, port_b, link_info.delay)

        self.canvas.fit_to_content()

    def _reapply_host_ipconfig(self, topo: Topology) -> None:
        # The canvas already mirrors every host's IP from the loaded JSON, so
        # the duplicate-IP validator would flag every command here as a
        # conflict (with itself). Silence the check for this batch.
        self._silence_ip_validation = True
        try:
            for host in topo.hosts.values():
                if not host.ip_address:
                    continue
                cmd = f"{host.name} ipconfig {host.ip_address}"
                if host.default_gateway:
                    cmd += f" {host.default_gateway}"
                self._dispatch_command(cmd)
        finally:
            self._silence_ip_validation = False

    @staticmethod
    def _parse_endpoint(token: str) -> Tuple[str, int]:
        if ":" in token:
            name, port = token.split(":", 1)
            try:
                return name, int(port)
            except ValueError:
                return name, 1
        return token, 1

    def _shell_path(self, path: Path) -> str:
        s = self.backend.translate_path_for_simulator(path)
        if " " in s:
            return f'"{s}"'
        return s

    # ============================================================ overview

    def _refresh_overview(self) -> None:
        hosts = sum(1 for d in self.canvas.devices().values() if d.device_kind == "host")
        switches = sum(1 for d in self.canvas.devices().values() if d.device_kind == "switch")
        routers = sum(1 for d in self.canvas.devices().values() if d.device_kind == "router")
        links = len(self.canvas.links())
        running = []
        for name, st in self._services.items():
            tags = st.active_service_tags()
            if tags:
                running.append(f"{name}: " + ", ".join(tags))
        services_text = " · ".join(running) if running else ""
        self.props.update_overview(hosts, switches, routers, links, services_text)

    # ============================================================ JSON tab

    def _refresh_json_tab(self) -> None:
        topo = self._current_topology
        if topo is None:
            self.console.set_topology_json("")
            return
        try:
            self.console.set_topology_json(json.dumps(topo.to_json_dict(), indent=2))
        except (TypeError, ValueError):
            self.console.set_topology_json("")

    def _on_json_apply(self, text: str) -> None:
        try:
            data = json.loads(text)
        except json.JSONDecodeError as exc:
            QMessageBox.warning(self, "Invalid JSON",
                                f"Could not parse the topology JSON:\n{exc}")
            return
        tmp = Path(tempfile.gettempdir()) / "magi_gui_apply.json"
        tmp.write_text(json.dumps(data, indent=2), encoding="utf-8")
        try:
            topo = Topology.from_json(tmp)
        except Exception as exc:
            QMessageBox.warning(self, "Invalid topology",
                                f"Topology rejected: {exc}")
            return
        self.canvas.clear_all()
        self.props.show_device(None)
        self._services.clear()
        self._selected_host_name = None
        self._current_topology = topo
        self._current_topology_name = "(JSON tab)"
        self._refresh_topology_label()
        self._render_topology(topo)
        self._dispatch_command(f"load {self._shell_path(tmp)}")
        self._reapply_host_ipconfig(topo)
        self._refresh_overview()

    def _on_json_export(self) -> None:
        text = self.console.topology_json()
        if not text.strip():
            QMessageBox.information(self, "Nothing to export",
                                    "Load or build a topology first.")
            return
        path, _ = QFileDialog.getSaveFileName(
            self, "Export topology JSON",
            os.path.join(os.getcwd(), "topology.json"),
            "JSON files (*.json)")
        if not path:
            return
        try:
            Path(path).write_text(text, encoding="utf-8")
            self.statusBar().showMessage(f"Topology exported to {path}", 3000)
        except OSError as exc:
            QMessageBox.warning(self, "Export failed", str(exc))

    # ============================================================ misc

    def _show_about(self) -> None:
        QMessageBox.about(
            self, "About Magi System",
            "<h3>Magi System — OSI Layer Network Simulator</h3>"
            "<p>Modern Figma/Linear-style dashboard for the IF2230 network "
            "simulator. Drives the C++ CLI binary as a subprocess and "
            "mirrors live state from its logs.</p>"
            "<p>Drag devices from the left palette (PC, Switch, Router, "
            "Server, Firewall, Hub, ...) onto the canvas. Packet animations "
            "use the colour-coded envelope icons: yellow = ARP/DHCP, "
            "blue = IPv4/TCP, green = ICMP/HTTP, purple = UDP/DNS.</p>")

    # ============================================================ templates

    def _load_template(self, relative_path: str) -> None:
        path = Path(relative_path)
        if not path.exists():
            QMessageBox.warning(self, "Template missing",
                                f"Template file not found: {relative_path}")
            return
        self.canvas.clear_all()
        self.props.show_device(None)
        self._services.clear()
        self._device_subtypes.clear()
        self._selected_host_name = None
        try:
            topo = Topology.from_json(path)
        except Exception as exc:
            QMessageBox.critical(self, "Open failed",
                                 f"Could not read JSON: {exc}")
            return
        self._current_topology = topo
        self._current_topology_name = path.name
        self._refresh_topology_label()
        self._render_topology(topo)
        self._dispatch_command(f"load {self._shell_path(path)}")
        self._reapply_host_ipconfig(topo)
        self.statusBar().showMessage(f"Loaded template: {relative_path}", 3000)
        self._refresh_json_tab()
        self._refresh_overview()

    def _run_m4_demo(self) -> None:
        m4_path = Path("topologies/topology_m4.json")
        if not m4_path.exists():
            QMessageBox.warning(
                self, "Demo unavailable",
                "topologies/topology_m4.json was not found. Cannot run the demo.")
            return
        self._load_template("topologies/topology_m4.json")

        steps = [
            "NET dhcp_server start 10.10.10.100 10.10.10.200 255.255.255.0 10.10.10.1 10.10.10.1 3600",
            "NET dns_server start 10.10.10.1 53",
            "NET dns_server add www.internet.com 10.10.10.2 600",
            "NET dns_server add www.magi.com    10.10.10.2 600",
            "WEB http_server start index.html topologies/web_root",
            "PC1 dhcp_discover",
            "PC1 http_get http://www.internet.com/index.html",
        ]
        for cmd in steps:
            self._dispatch_command(cmd)

    def closeEvent(self, event) -> None:
        self.backend.stop()
        super().closeEvent(event)
