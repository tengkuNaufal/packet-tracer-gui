"""Properties panel shown on the right when an item is selected.

The panel hosts a stacked widget that swaps between specialised editors for
hosts, switches, routers, and links. Each editor emits high-level signals that
the main window translates into simulator CLI commands.
"""

from __future__ import annotations

from typing import List, Optional

from PyQt5.QtCore import Qt, pyqtSignal
from PyQt5.QtWidgets import QCheckBox
from PyQt5.QtGui import QFont
from PyQt5.QtWidgets import (
    QComboBox,
    QFormLayout,
    QGroupBox,
    QHBoxLayout,
    QHeaderView,
    QLabel,
    QLineEdit,
    QMessageBox,
    QPushButton,
    QScrollArea,
    QSpinBox,
    QStackedWidget,
    QTabWidget,
    QTableWidget,
    QTableWidgetItem,
    QTextEdit,
    QVBoxLayout,
    QWidget,
)

from ..model.topology import HostServiceState, RouterRipState
from .device_item import DeviceItem
from .link_item import LinkItem


def _section_title(text: str) -> QLabel:
    lbl = QLabel(text)
    f = lbl.font()
    f.setBold(True)
    f.setPointSize(f.pointSize() + 1)
    lbl.setFont(f)
    lbl.setStyleSheet("color: #0f172a; padding-top: 6px;")
    return lbl


class _EmptyEditor(QWidget):
    """Overview panel shown when no device is selected.

    Surfaces a quick summary of the current topology (counts, running L7
    services, last command status) so the right-hand pane is never blank.
    """

    def __init__(self, parent: Optional[QWidget] = None):
        super().__init__(parent)
        layout = QVBoxLayout(self)
        layout.setContentsMargins(12, 12, 12, 12)
        layout.setSpacing(10)

        self.title = QLabel("Overview")
        f = self.title.font()
        f.setBold(True)
        f.setPointSize(f.pointSize() + 2)
        self.title.setFont(f)
        self.title.setStyleSheet("color: #0f172a;")
        layout.addWidget(self.title)

        self.summary = QLabel(
            "Drop devices from the bottom palette, then wire them with the\n"
            "Link tool. Select any node or cable to inspect or change it.")
        self.summary.setWordWrap(True)
        self.summary.setStyleSheet("color: #475569;")
        layout.addWidget(self.summary)

        stats_box = QGroupBox("Topology")
        stats_form = QFormLayout(stats_box)
        self.lbl_hosts = QLabel("0")
        self.lbl_switches = QLabel("0")
        self.lbl_routers = QLabel("0")
        self.lbl_links = QLabel("0")
        self.lbl_services = QLabel("—")
        self.lbl_services.setWordWrap(True)
        stats_form.addRow("Hosts:", self.lbl_hosts)
        stats_form.addRow("Switches:", self.lbl_switches)
        stats_form.addRow("Routers:", self.lbl_routers)
        stats_form.addRow("Links:", self.lbl_links)
        stats_form.addRow("Running L7:", self.lbl_services)
        layout.addWidget(stats_box)

        cmd_box = QGroupBox("Last command")
        cmd_layout = QVBoxLayout(cmd_box)
        self.last_cmd = QLabel("<idle>")
        self.last_cmd.setStyleSheet(
            "font-family: Consolas, monospace; color: #1e293b;")
        self.last_cmd.setWordWrap(True)
        self.last_cmd_status = QLabel("")
        self.last_cmd_status.setStyleSheet("color: #64748b; font-size: 11px;")
        self.last_cmd_status.setWordWrap(True)
        cmd_layout.addWidget(self.last_cmd)
        cmd_layout.addWidget(self.last_cmd_status)
        layout.addWidget(cmd_box)

        hints = QLabel(
            "<b>Shortcuts</b><br>"
            "  • <code>S</code> — Select tool<br>"
            "  • <code>L</code> — Link tool<br>"
            "  • <code>D</code> — Delete tool<br>"
            "  • <code>Ctrl+0</code> — Fit topology to view<br>"
            "  • <code>↑/↓</code> in the console — command history"
        )
        hints.setTextFormat(Qt.RichText)
        hints.setStyleSheet("color: #475569;")
        layout.addWidget(hints)

        layout.addStretch(1)

    def update_stats(self, hosts: int, switches: int, routers: int, links: int,
                     services_text: str) -> None:
        self.lbl_hosts.setText(str(hosts))
        self.lbl_switches.setText(str(switches))
        self.lbl_routers.setText(str(routers))
        self.lbl_links.setText(str(links))
        self.lbl_services.setText(services_text or "—")

    def set_last_command(self, command: str, status: str) -> None:
        self.last_cmd.setText(command or "<idle>")
        self.last_cmd_status.setText(status or "")


class HostEditor(QWidget):
    """Configuration & quick-test panel for hosts."""

    command_requested = pyqtSignal(str)

    def __init__(self, parent: Optional[QWidget] = None):
        super().__init__(parent)
        self._device: Optional[DeviceItem] = None
        self._services: Optional[HostServiceState] = None
        self._build()

    def _build(self) -> None:
        outer = QVBoxLayout(self)
        outer.setContentsMargins(8, 8, 8, 8)
        outer.setSpacing(6)

        self.title = QLabel()
        title_font = QFont()
        title_font.setBold(True)
        title_font.setPointSize(12)
        self.title.setFont(title_font)
        outer.addWidget(self.title)

        self.status_label = QLabel("")
        self.status_label.setStyleSheet("color: #335c8a; font-size: 11px;")
        self.status_label.setWordWrap(True)
        outer.addWidget(self.status_label)

        tabs = QTabWidget(self)
        outer.addWidget(tabs, 1)

        # ---------------------------- Tab 1: L2/L3/L4 ("Network")
        net_tab = QWidget()
        net_layout = QVBoxLayout(net_tab)
        net_layout.setContentsMargins(4, 4, 4, 4)
        net_layout.setSpacing(6)

        net_scroll = QScrollArea()
        net_scroll.setWidgetResizable(True)
        net_scroll.setFrameShape(QScrollArea.NoFrame)
        net_inner = QWidget()
        layout = QVBoxLayout(net_inner)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(6)
        net_scroll.setWidget(net_inner)
        net_layout.addWidget(net_scroll)
        tabs.addTab(net_tab, "Network")

        cfg = QGroupBox("L3 configuration")
        form = QFormLayout(cfg)
        self.ip = QLineEdit()
        self.ip.setPlaceholderText("e.g. 192.168.1.10/24")
        self.gw = QLineEdit()
        self.gw.setPlaceholderText("e.g. 192.168.1.1")
        form.addRow("IP / CIDR:", self.ip)
        form.addRow("Default gateway:", self.gw)
        apply_btn = QPushButton("Apply")
        apply_btn.clicked.connect(self._apply_ip)
        form.addRow("", apply_btn)
        layout.addWidget(cfg)

        tests = QGroupBox("Layer 3 tests")
        t = QVBoxLayout(tests)
        ping_row = QHBoxLayout()
        self.ping_target = QLineEdit()
        self.ping_target.setPlaceholderText("target IP")
        self.ping_count = QSpinBox()
        self.ping_count.setRange(1, 100)
        self.ping_count.setValue(4)
        ping_btn = QPushButton("Ping")
        ping_btn.clicked.connect(self._ping)
        ping_row.addWidget(QLabel("To:"))
        ping_row.addWidget(self.ping_target, 1)
        ping_row.addWidget(QLabel("n:"))
        ping_row.addWidget(self.ping_count)
        ping_row.addWidget(ping_btn)
        t.addLayout(ping_row)

        tr_row = QHBoxLayout()
        self.tr_target = QLineEdit()
        self.tr_target.setPlaceholderText("target IP")
        tr_btn = QPushButton("Traceroute")
        tr_btn.clicked.connect(self._traceroute)
        tr_row.addWidget(QLabel("To:"))
        tr_row.addWidget(self.tr_target, 1)
        tr_row.addWidget(tr_btn)
        t.addLayout(tr_row)

        arping_row = QHBoxLayout()
        self.arping_target = QLineEdit()
        self.arping_target.setPlaceholderText("target IP")
        arping_btn = QPushButton("ARPing")
        arping_btn.clicked.connect(self._arping)
        arping_row.addWidget(QLabel("To:"))
        arping_row.addWidget(self.arping_target, 1)
        arping_row.addWidget(arping_btn)
        t.addLayout(arping_row)

        layout.addWidget(tests)

        l4 = QGroupBox("Layer 4 quick actions")
        ll = QVBoxLayout(l4)
        udp_row = QHBoxLayout()
        self.udp_ip = QLineEdit()
        self.udp_ip.setPlaceholderText("dst IP")
        self.udp_port = QSpinBox()
        self.udp_port.setRange(1, 65535)
        self.udp_port.setValue(5000)
        self.udp_data = QLineEdit()
        self.udp_data.setPlaceholderText("payload text")
        udp_send = QPushButton("UDP send")
        udp_send.clicked.connect(self._udp_send)
        udp_row.addWidget(self.udp_ip, 2)
        udp_row.addWidget(self.udp_port)
        udp_row.addWidget(self.udp_data, 2)
        udp_row.addWidget(udp_send)
        ll.addLayout(udp_row)

        tcp_row = QHBoxLayout()
        self.tcp_ip = QLineEdit()
        self.tcp_ip.setPlaceholderText("dst IP")
        self.tcp_port = QSpinBox()
        self.tcp_port.setRange(1, 65535)
        self.tcp_port.setValue(80)
        tcp_connect = QPushButton("TCP connect")
        tcp_connect.clicked.connect(self._tcp_connect)
        tcp_row.addWidget(self.tcp_ip, 2)
        tcp_row.addWidget(self.tcp_port)
        tcp_row.addWidget(tcp_connect)
        ll.addLayout(tcp_row)

        listen_row = QHBoxLayout()
        self.listen_port = QSpinBox()
        self.listen_port.setRange(1, 65535)
        self.listen_port.setValue(80)
        udp_listen = QPushButton("UDP listen")
        udp_listen.clicked.connect(self._udp_listen)
        tcp_listen = QPushButton("TCP listen")
        tcp_listen.clicked.connect(self._tcp_listen)
        listen_row.addWidget(QLabel("Port:"))
        listen_row.addWidget(self.listen_port)
        listen_row.addWidget(udp_listen)
        listen_row.addWidget(tcp_listen)
        ll.addLayout(listen_row)

        layout.addWidget(l4)

        diag = QGroupBox("Diagnostics")
        d = QHBoxLayout(diag)
        for label, cmd_action in [
            ("Show ARP", "arp"),
            ("Clear ARP", "arp -d"),
            ("Sockets", "sockets"),
            ("ipconfig", "ipconfig"),
        ]:
            btn = QPushButton(label)
            btn.clicked.connect(lambda _=False, c=cmd_action: self._emit_action(c))
            d.addWidget(btn)
        layout.addWidget(diag)

        layout.addStretch(1)

        # ---------------------------- Tab 2: Layer 7 (DHCP/DNS/HTTP)
        l7_tab = QWidget()
        l7_layout = QVBoxLayout(l7_tab)
        l7_layout.setContentsMargins(4, 4, 4, 4)
        l7_layout.setSpacing(6)

        l7_scroll = QScrollArea()
        l7_scroll.setWidgetResizable(True)
        l7_scroll.setFrameShape(QScrollArea.NoFrame)
        l7_inner = QWidget()
        l7_inner_layout = QVBoxLayout(l7_inner)
        l7_inner_layout.setContentsMargins(0, 0, 0, 0)
        l7_inner_layout.setSpacing(8)
        l7_scroll.setWidget(l7_inner)
        l7_layout.addWidget(l7_scroll)
        tabs.addTab(l7_tab, "Layer 7")

        # ----------- DHCP client + server
        dhcp_box = QGroupBox("DHCP")
        dhcp_layout = QVBoxLayout(dhcp_box)
        dhcp_layout.setSpacing(4)

        client_row = QHBoxLayout()
        discover_btn = QPushButton("dhcp_discover")
        discover_btn.setToolTip("Send DHCPDISCOVER to obtain IP/gateway/DNS via DORA")
        discover_btn.clicked.connect(lambda: self._emit_action("dhcp_discover"))
        client_row.addWidget(discover_btn)
        poll_btn = QPushButton("dhcp_poll")
        poll_btn.setToolTip("Manually drain pending DHCP datagrams")
        poll_btn.clicked.connect(lambda: self._emit_action("dhcp_poll"))
        client_row.addWidget(poll_btn)
        client_row.addStretch(1)
        dhcp_layout.addLayout(client_row)

        self.dhcp_lease_label = QLabel("Lease: <none>")
        self.dhcp_lease_label.setStyleSheet("color: #555; font-size: 11px;")
        self.dhcp_lease_label.setWordWrap(True)
        dhcp_layout.addWidget(self.dhcp_lease_label)

        server_form = QFormLayout()
        server_form.setContentsMargins(0, 6, 0, 0)
        self.dhcp_pool_start = QLineEdit()
        self.dhcp_pool_start.setPlaceholderText("10.0.0.100")
        self.dhcp_pool_end = QLineEdit()
        self.dhcp_pool_end.setPlaceholderText("10.0.0.200")
        self.dhcp_mask = QLineEdit()
        self.dhcp_mask.setPlaceholderText("255.255.255.0")
        self.dhcp_gw = QLineEdit()
        self.dhcp_gw.setPlaceholderText("10.0.0.1")
        self.dhcp_dns = QLineEdit()
        self.dhcp_dns.setPlaceholderText("10.0.0.1")
        self.dhcp_lease_seconds = QSpinBox()
        self.dhcp_lease_seconds.setRange(60, 86400)
        self.dhcp_lease_seconds.setValue(3600)
        self.dhcp_lease_seconds.setSuffix(" s")
        server_form.addRow("Pool start:", self.dhcp_pool_start)
        server_form.addRow("Pool end:", self.dhcp_pool_end)
        server_form.addRow("Subnet mask:", self.dhcp_mask)
        server_form.addRow("Gateway:", self.dhcp_gw)
        server_form.addRow("DNS server:", self.dhcp_dns)
        server_form.addRow("Lease time:", self.dhcp_lease_seconds)
        dhcp_layout.addLayout(server_form)

        dhcp_btn_row = QHBoxLayout()
        start_dhcp_btn = QPushButton("Start DHCP server")
        start_dhcp_btn.clicked.connect(self._start_dhcp_server)
        stop_dhcp_btn = QPushButton("Stop")
        stop_dhcp_btn.clicked.connect(lambda: self._emit_action("dhcp_server stop"))
        dhcp_btn_row.addWidget(start_dhcp_btn)
        dhcp_btn_row.addWidget(stop_dhcp_btn)
        dhcp_btn_row.addStretch(1)
        dhcp_layout.addLayout(dhcp_btn_row)
        l7_inner_layout.addWidget(dhcp_box)

        # ----------- DNS resolver (client-side config)
        dns_resolver_box = QGroupBox("DNS resolver")
        dns_resolver_layout = QVBoxLayout(dns_resolver_box)
        dns_resolver_layout.setSpacing(4)

        resolver_row = QHBoxLayout()
        resolver_row.addWidget(QLabel("Server:"))
        self.dns_resolver_ip = QLineEdit()
        self.dns_resolver_ip.setPlaceholderText("DNS server IP")
        resolver_row.addWidget(self.dns_resolver_ip, 1)
        resolver_row.addWidget(QLabel("Port:"))
        self.dns_resolver_port = QSpinBox()
        self.dns_resolver_port.setRange(1, 65535)
        self.dns_resolver_port.setValue(53)
        resolver_row.addWidget(self.dns_resolver_port)
        set_resolver_btn = QPushButton("Set")
        set_resolver_btn.clicked.connect(self._set_dns_resolver)
        resolver_row.addWidget(set_resolver_btn)
        dns_resolver_layout.addLayout(resolver_row)

        query_row = QHBoxLayout()
        query_row.addWidget(QLabel("Query:"))
        self.dns_query_name = QLineEdit()
        self.dns_query_name.setPlaceholderText("hostname (e.g. www.magi.com)")
        query_row.addWidget(self.dns_query_name, 1)
        query_btn = QPushButton("dns_query")
        query_btn.clicked.connect(self._dns_query)
        query_row.addWidget(query_btn)
        dns_resolver_layout.addLayout(query_row)
        l7_inner_layout.addWidget(dns_resolver_box)

        # ----------- DNS server (zone editor)
        dns_server_box = QGroupBox("DNS server")
        dns_server_layout = QVBoxLayout(dns_server_box)
        dns_server_layout.setSpacing(4)

        bind_row = QHBoxLayout()
        bind_row.addWidget(QLabel("Bind:"))
        self.dns_bind_ip = QLineEdit()
        self.dns_bind_ip.setPlaceholderText("0.0.0.0 (default = own IP)")
        bind_row.addWidget(self.dns_bind_ip, 1)
        bind_row.addWidget(QLabel("Port:"))
        self.dns_bind_port = QSpinBox()
        self.dns_bind_port.setRange(1, 65535)
        self.dns_bind_port.setValue(53)
        bind_row.addWidget(self.dns_bind_port)
        dns_server_layout.addLayout(bind_row)

        dns_btn_row = QHBoxLayout()
        start_dns_btn = QPushButton("Start DNS server")
        start_dns_btn.clicked.connect(self._start_dns_server)
        stop_dns_btn = QPushButton("Stop")
        stop_dns_btn.clicked.connect(lambda: self._emit_action("dns_server stop"))
        list_dns_btn = QPushButton("List zone")
        list_dns_btn.clicked.connect(lambda: self._emit_action("dns_server list"))
        dns_btn_row.addWidget(start_dns_btn)
        dns_btn_row.addWidget(stop_dns_btn)
        dns_btn_row.addWidget(list_dns_btn)
        dns_btn_row.addStretch(1)
        dns_server_layout.addLayout(dns_btn_row)

        # Add-record row
        add_row = QHBoxLayout()
        self.dns_add_name = QLineEdit()
        self.dns_add_name.setPlaceholderText("hostname")
        self.dns_add_ip = QLineEdit()
        self.dns_add_ip.setPlaceholderText("A-record IP")
        self.dns_add_ttl = QSpinBox()
        self.dns_add_ttl.setRange(1, 86400)
        self.dns_add_ttl.setValue(600)
        self.dns_add_ttl.setSuffix(" s")
        add_btn = QPushButton("Add")
        add_btn.clicked.connect(self._dns_add_record)
        add_row.addWidget(self.dns_add_name, 2)
        add_row.addWidget(self.dns_add_ip, 2)
        add_row.addWidget(self.dns_add_ttl)
        add_row.addWidget(add_btn)
        dns_server_layout.addLayout(add_row)

        # Zone table preview (read-only, populated by main window)
        self.dns_zone_table = QTableWidget(0, 4)
        self.dns_zone_table.setHorizontalHeaderLabels(["Name", "IP", "TTL", ""])
        self.dns_zone_table.horizontalHeader().setStretchLastSection(False)
        self.dns_zone_table.horizontalHeader().setSectionResizeMode(0, QHeaderView.Stretch)
        self.dns_zone_table.horizontalHeader().setSectionResizeMode(1, QHeaderView.ResizeToContents)
        self.dns_zone_table.horizontalHeader().setSectionResizeMode(2, QHeaderView.ResizeToContents)
        self.dns_zone_table.horizontalHeader().setSectionResizeMode(3, QHeaderView.ResizeToContents)
        self.dns_zone_table.verticalHeader().setVisible(False)
        self.dns_zone_table.setSelectionBehavior(QTableWidget.SelectRows)
        self.dns_zone_table.setEditTriggers(QTableWidget.NoEditTriggers)
        self.dns_zone_table.setMaximumHeight(120)
        dns_server_layout.addWidget(self.dns_zone_table)
        l7_inner_layout.addWidget(dns_server_box)

        # ----------- HTTP server + client
        http_box = QGroupBox("HTTP")
        http_layout = QVBoxLayout(http_box)
        http_layout.setSpacing(4)

        http_server_form = QFormLayout()
        self.http_default_file = QLineEdit("index.html")
        self.http_default_file.setPlaceholderText("index.html")
        self.http_web_root = QLineEdit("topologies/web_root")
        self.http_web_root.setPlaceholderText("topologies/web_root")
        http_server_form.addRow("Default file:", self.http_default_file)
        http_server_form.addRow("Web root:", self.http_web_root)
        http_layout.addLayout(http_server_form)

        http_btn_row = QHBoxLayout()
        start_http_btn = QPushButton("Start HTTP server (:80)")
        start_http_btn.clicked.connect(self._start_http_server)
        stop_http_btn = QPushButton("Stop")
        stop_http_btn.clicked.connect(lambda: self._emit_action("http_server stop"))
        poll_http_btn = QPushButton("Poll")
        poll_http_btn.setToolTip("Manually drain pending HTTP requests")
        poll_http_btn.clicked.connect(lambda: self._emit_action("http_server poll"))
        http_btn_row.addWidget(start_http_btn)
        http_btn_row.addWidget(stop_http_btn)
        http_btn_row.addWidget(poll_http_btn)
        http_btn_row.addStretch(1)
        http_layout.addLayout(http_btn_row)

        get_row = QHBoxLayout()
        get_row.addWidget(QLabel("GET:"))
        self.http_url = QLineEdit()
        self.http_url.setPlaceholderText("http://www.magi.com/index.html")
        get_row.addWidget(self.http_url, 1)
        get_btn = QPushButton("http_get")
        get_btn.clicked.connect(self._http_get)
        get_row.addWidget(get_btn)
        http_layout.addLayout(get_row)
        l7_inner_layout.addWidget(http_box)

        l7_inner_layout.addStretch(1)

    # ------------------------------------------------------------ binding

    def bind(self, device: DeviceItem,
             services: Optional[HostServiceState] = None) -> None:
        self._device = device
        self._services = services
        self.title.setText(f"Host  ·  {device.device_name}")
        # Populate the L3 form from the device's stored topology metadata so
        # the user immediately sees the IP/gateway carried over from the
        # loaded topology JSON.
        ip = device.ip_address()
        gw = device.default_gateway()
        if not self.ip.hasFocus():
            self.ip.setText(ip)
        if not self.gw.hasFocus():
            self.gw.setText(gw)
        self.refresh_services()

    def refresh_services(self) -> None:
        if self._services is None:
            self.status_label.setText("")
            self.dhcp_lease_label.setText("Lease: <none>")
            self.dns_zone_table.setRowCount(0)
            return

        services = self._services
        tags = services.active_service_tags()
        if tags:
            self.status_label.setText("Active L7 services: " + ", ".join(tags))
        else:
            self.status_label.setText("No L7 services running")

        lease = services.dhcp_lease
        if lease.state == "BOUND" and lease.ip_address:
            extras = []
            if lease.gateway:
                extras.append(f"gw={lease.gateway}")
            if lease.dns_server:
                extras.append(f"dns={lease.dns_server}")
            if lease.lease_seconds:
                extras.append(f"lease={lease.lease_seconds}s")
            extras_text = f"  ({', '.join(extras)})" if extras else ""
            self.dhcp_lease_label.setText(
                f"Lease: {lease.ip_address}/{lease.subnet_mask or '?'}{extras_text}")
        elif lease.state != "INIT":
            self.dhcp_lease_label.setText(f"Lease state: {lease.state}")
        else:
            self.dhcp_lease_label.setText("Lease: <none>")

        if not self.dns_resolver_ip.hasFocus():
            self.dns_resolver_ip.setText(services.dns_resolver.server_ip)
            self.dns_resolver_port.setValue(services.dns_resolver.server_port or 53)

        # Refresh zone table only when not currently editing a row.
        self.dns_zone_table.setRowCount(len(services.dns_server.records))
        for row, (name, (ip, ttl)) in enumerate(sorted(services.dns_server.records.items())):
            self.dns_zone_table.setItem(row, 0, QTableWidgetItem(name))
            self.dns_zone_table.setItem(row, 1, QTableWidgetItem(ip))
            self.dns_zone_table.setItem(row, 2, QTableWidgetItem(f"{ttl}s"))
            remove_btn = QPushButton("Remove")
            remove_btn.setStyleSheet("padding: 2px 6px;")
            remove_btn.clicked.connect(
                lambda _=False, n=name: self._emit_action(f"dns_server remove {n}"))
            self.dns_zone_table.setCellWidget(row, 3, remove_btn)

    # ------------------------------------------------------------ actions

    def _emit_action(self, action: str) -> None:
        if not self._device:
            return
        self.command_requested.emit(f"{self._device.device_name} {action}")

    def _apply_ip(self) -> None:
        if not self._device:
            return
        ip = self.ip.text().strip()
        gw = self.gw.text().strip()
        if not ip:
            QMessageBox.warning(self, "Missing IP", "Specify an IP/CIDR first.")
            return
        cmd = f"{self._device.device_name} ipconfig {ip}"
        if gw:
            cmd += f" {gw}"
        self.command_requested.emit(cmd)

    def _ping(self) -> None:
        target = self.ping_target.text().strip()
        if not self._device or not target:
            return
        n = self.ping_count.value()
        self.command_requested.emit(f"{self._device.device_name} ping {target} {n}")

    def _traceroute(self) -> None:
        target = self.tr_target.text().strip()
        if not self._device or not target:
            return
        self.command_requested.emit(f"{self._device.device_name} traceroute {target}")

    def _arping(self) -> None:
        target = self.arping_target.text().strip()
        if not self._device or not target:
            return
        self.command_requested.emit(f"{self._device.device_name} arping {target}")

    def _udp_listen(self) -> None:
        if not self._device:
            return
        self.command_requested.emit(
            f"{self._device.device_name} udp_listen {self.listen_port.value()}")

    def _tcp_listen(self) -> None:
        if not self._device:
            return
        self.command_requested.emit(
            f"{self._device.device_name} tcp_listen {self.listen_port.value()}")

    def _udp_send(self) -> None:
        if not self._device:
            return
        ip = self.udp_ip.text().strip()
        data = self.udp_data.text() or "hello"
        if not ip:
            return
        self.command_requested.emit(
            f"{self._device.device_name} udp_send {ip} {self.udp_port.value()} {data}")

    def _tcp_connect(self) -> None:
        if not self._device:
            return
        ip = self.tcp_ip.text().strip()
        if not ip:
            return
        self.command_requested.emit(
            f"{self._device.device_name} tcp_connect {ip} {self.tcp_port.value()}")

    # ------------------------------------------------------------ Layer 7

    def _start_dhcp_server(self) -> None:
        if not self._device:
            return
        start = self.dhcp_pool_start.text().strip()
        end = self.dhcp_pool_end.text().strip()
        mask = self.dhcp_mask.text().strip()
        gw = self.dhcp_gw.text().strip()
        dns = self.dhcp_dns.text().strip()
        if not (start and end and mask and gw and dns):
            QMessageBox.warning(
                self, "Missing DHCP config",
                "Specify pool start, end, subnet mask, gateway, and DNS server.")
            return
        lease = self.dhcp_lease_seconds.value()
        self.command_requested.emit(
            f"{self._device.device_name} dhcp_server start "
            f"{start} {end} {mask} {gw} {dns} {lease}")

    def _set_dns_resolver(self) -> None:
        if not self._device:
            return
        ip = self.dns_resolver_ip.text().strip()
        port = self.dns_resolver_port.value()
        if not ip:
            QMessageBox.warning(self, "Missing DNS server",
                                "Specify the DNS server IP first.")
            return
        self.command_requested.emit(
            f"{self._device.device_name} dns_config {ip} {port}")

    def _dns_query(self) -> None:
        if not self._device:
            return
        name = self.dns_query_name.text().strip()
        if not name:
            return
        self.command_requested.emit(
            f"{self._device.device_name} dns_query {name}")

    def _start_dns_server(self) -> None:
        if not self._device:
            return
        ip = self.dns_bind_ip.text().strip() or "0.0.0.0"
        port = self.dns_bind_port.value()
        self.command_requested.emit(
            f"{self._device.device_name} dns_server start {ip} {port}")

    def _dns_add_record(self) -> None:
        if not self._device:
            return
        name = self.dns_add_name.text().strip()
        ip = self.dns_add_ip.text().strip()
        ttl = self.dns_add_ttl.value()
        if not name or not ip:
            QMessageBox.warning(self, "Missing record",
                                "Specify hostname and IP for the A-record.")
            return
        self.command_requested.emit(
            f"{self._device.device_name} dns_server add {name} {ip} {ttl}")
        self.dns_add_name.clear()
        self.dns_add_ip.clear()

    def _start_http_server(self) -> None:
        if not self._device:
            return
        default_file = self.http_default_file.text().strip() or "index.html"
        web_root = self.http_web_root.text().strip() or "topologies/web_root"
        self.command_requested.emit(
            f"{self._device.device_name} http_server start {default_file} {web_root}")

    def _http_get(self) -> None:
        if not self._device:
            return
        url = self.http_url.text().strip()
        if not url:
            QMessageBox.warning(self, "Missing URL",
                                "Specify a URL (e.g. http://www.magi.com/index.html).")
            return
        self.command_requested.emit(
            f"{self._device.device_name} http_get {url}")


class SwitchEditor(QWidget):
    """VLAN editor and MAC-table viewer for switches."""

    command_requested = pyqtSignal(str)

    def __init__(self, parent: Optional[QWidget] = None):
        super().__init__(parent)
        self._device: Optional[DeviceItem] = None
        self._build()

    def _build(self) -> None:
        layout = QVBoxLayout(self)
        layout.setContentsMargins(8, 8, 8, 8)
        layout.setSpacing(6)

        self.title = QLabel()
        title_font = QFont()
        title_font.setBold(True)
        title_font.setPointSize(12)
        self.title.setFont(title_font)
        layout.addWidget(self.title)

        vlan = QGroupBox("VLAN configuration")
        v = QVBoxLayout(vlan)
        row = QHBoxLayout()
        self.port = QSpinBox()
        self.port.setRange(1, 64)
        self.port.setValue(1)
        self.mode = QComboBox()
        self.mode.addItems(["access", "trunk"])
        self.vlan_id = QSpinBox()
        self.vlan_id.setRange(1, 4094)
        self.vlan_id.setValue(10)
        self.mode.currentTextChanged.connect(
            lambda t: self.vlan_id.setEnabled(t == "access"))
        apply_btn = QPushButton("Apply")
        apply_btn.clicked.connect(self._apply_vlan)
        row.addWidget(QLabel("Port:"))
        row.addWidget(self.port)
        row.addWidget(QLabel("Mode:"))
        row.addWidget(self.mode)
        row.addWidget(QLabel("VLAN id:"))
        row.addWidget(self.vlan_id)
        row.addWidget(apply_btn)
        v.addLayout(row)
        layout.addWidget(vlan)

        diag = QGroupBox("Diagnostics")
        d = QHBoxLayout(diag)
        for label, action in [
            ("Show VLANs", "show vlan"),
            ("Show MAC table", "mac"),
            ("Clear MAC table", "mac -d"),
            ("Show interfaces", "show interfaces"),
        ]:
            btn = QPushButton(label)
            btn.clicked.connect(lambda _=False, a=action: self._emit_action(a))
            d.addWidget(btn)
        layout.addWidget(diag)

        layout.addStretch(1)

    def bind(self, device: DeviceItem) -> None:
        self._device = device
        self.title.setText(f"Switch  ·  {device.device_name}")

    def _emit_action(self, action: str) -> None:
        if not self._device:
            return
        self.command_requested.emit(f"{self._device.device_name} {action}")

    def _apply_vlan(self) -> None:
        if not self._device:
            return
        port = self.port.value()
        mode = self.mode.currentText()
        if mode == "access":
            self.command_requested.emit(
                f"{self._device.device_name} vlan {port} access {self.vlan_id.value()}")
        else:
            self.command_requested.emit(
                f"{self._device.device_name} vlan {port} trunk")


class RouterEditor(QWidget):
    """Routing-table inspection plus ACL/NAT/RIP/interface editors."""

    command_requested = pyqtSignal(str)
    # Emitted when the user adds or removes a router interface from the
    # inspector. The MainWindow listens, mutates the canvas device, and
    # re-syncs the whole topology because the CLI has no command for it.
    interface_add_requested = pyqtSignal(object, int, str, int)  # device, port, ip, vlan
    interface_remove_requested = pyqtSignal(object, int)         # device, port

    def __init__(self, parent: Optional[QWidget] = None):
        super().__init__(parent)
        self._device: Optional[DeviceItem] = None
        self._build()

    def _build(self) -> None:
        outer = QVBoxLayout(self)
        outer.setContentsMargins(8, 8, 8, 8)
        outer.setSpacing(6)

        self.title = QLabel()
        title_font = QFont()
        title_font.setBold(True)
        title_font.setPointSize(12)
        self.title.setFont(title_font)
        outer.addWidget(self.title)

        tabs = QTabWidget(self)
        outer.addWidget(tabs, 1)

        # ---- Tab: Routing / interfaces / diagnostics
        net_tab = QWidget()
        layout = QVBoxLayout(net_tab)
        layout.setContentsMargins(4, 4, 4, 4)
        layout.setSpacing(6)
        tabs.addTab(net_tab, "Routing")

        if_box = QGroupBox("Interfaces")
        if_layout = QVBoxLayout(if_box)
        self.if_table = QTableWidget(0, 4)
        self.if_table.setHorizontalHeaderLabels(["Port", "IP / CIDR", "VLAN", ""])
        self.if_table.horizontalHeader().setSectionResizeMode(0, QHeaderView.ResizeToContents)
        self.if_table.horizontalHeader().setSectionResizeMode(1, QHeaderView.Stretch)
        self.if_table.horizontalHeader().setSectionResizeMode(2, QHeaderView.ResizeToContents)
        self.if_table.horizontalHeader().setSectionResizeMode(3, QHeaderView.ResizeToContents)
        self.if_table.verticalHeader().setVisible(False)
        self.if_table.setEditTriggers(QTableWidget.NoEditTriggers)
        self.if_table.setMaximumHeight(160)
        if_layout.addWidget(self.if_table)

        # Inline "add interface" row. The C++ CLI exposes no command for
        # adding a router interface, so the MainWindow handles this by
        # mutating the canvas state and re-syncing the topology JSON.
        add_row = QHBoxLayout()
        add_row.setSpacing(4)
        self.add_port = QSpinBox()
        self.add_port.setRange(1, 64)
        self.add_port.setValue(1)
        self.add_port.setPrefix("port ")
        self.add_ip = QLineEdit()
        self.add_ip.setPlaceholderText("e.g. 192.168.1.1/24")
        self.add_vlan = QSpinBox()
        self.add_vlan.setRange(0, 4094)
        self.add_vlan.setValue(0)
        self.add_vlan.setPrefix("vlan ")
        self.add_vlan.setToolTip("0 = no VLAN (untagged)")
        add_btn = QPushButton("Add interface")
        add_btn.clicked.connect(self._emit_add_interface)
        add_row.addWidget(self.add_port)
        add_row.addWidget(self.add_ip, 1)
        add_row.addWidget(self.add_vlan)
        add_row.addWidget(add_btn)
        if_layout.addLayout(add_row)

        add_hint = QLabel(
            "Dispatches `<r> ip address <port> <ip/cidr> [vlan]` directly,\n"
            "so live ARP / RIP / NAT / ACL state is preserved.")
        add_hint.setStyleSheet("color: #94a3b8; font-size: 10px;")
        add_hint.setWordWrap(True)
        if_layout.addWidget(add_hint)
        layout.addWidget(if_box)

        diag = QGroupBox("Diagnostics")
        d = QVBoxLayout(diag)
        for label, action in [
            ("Show routing table", "route"),
            ("Show ip interface brief", "show ip interface brief"),
            ("Show interfaces", "show interfaces"),
            ("Show ARP cache", "arp"),
            ("Clear ARP cache", "arp -d"),
        ]:
            btn = QPushButton(label)
            btn.clicked.connect(lambda _=False, a=action: self._emit_action(a))
            d.addWidget(btn)
        layout.addWidget(diag)
        layout.addStretch(1)

        # ---- Tab: ACL
        acl_tab = QWidget()
        acl_layout = QVBoxLayout(acl_tab)
        acl_layout.setContentsMargins(4, 4, 4, 4)
        acl_layout.setSpacing(6)
        tabs.addTab(acl_tab, "ACL")

        acl_form_box = QGroupBox("Add ACL rule")
        form = QFormLayout(acl_form_box)
        self.acl_action = QComboBox()
        self.acl_action.addItems(["permit", "deny"])
        self.acl_src = QLineEdit()
        self.acl_src.setPlaceholderText("e.g. 192.168.1.0/24 or any")
        self.acl_dst = QLineEdit()
        self.acl_dst.setPlaceholderText("e.g. 10.0.0.0/8 or any")
        self.acl_proto = QComboBox()
        self.acl_proto.addItems(["any", "icmp", "tcp", "udp"])
        self.acl_src_port = QLineEdit()
        self.acl_src_port.setPlaceholderText("(optional)")
        self.acl_dst_port = QLineEdit()
        self.acl_dst_port.setPlaceholderText("(optional)")
        form.addRow("Action:",   self.acl_action)
        form.addRow("Source:",   self.acl_src)
        form.addRow("Dest:",     self.acl_dst)
        form.addRow("Protocol:", self.acl_proto)
        form.addRow("Src port:", self.acl_src_port)
        form.addRow("Dst port:", self.acl_dst_port)
        add_btn = QPushButton("Add rule")
        add_btn.clicked.connect(self._add_acl_rule)
        form.addRow("", add_btn)
        acl_layout.addWidget(acl_form_box)

        acl_btn_row = QHBoxLayout()
        show_acl_btn = QPushButton("Show rules")
        show_acl_btn.clicked.connect(lambda: self._emit_action("acl show"))
        clear_acl_btn = QPushButton("Clear all")
        clear_acl_btn.setStyleSheet(
            "QPushButton { background: #fde68a; color: #92400e; }"
            "QPushButton:hover { background: #fcd34d; }")
        clear_acl_btn.clicked.connect(lambda: self._emit_action("acl clear"))
        acl_btn_row.addWidget(show_acl_btn)
        acl_btn_row.addWidget(clear_acl_btn)
        acl_btn_row.addStretch(1)
        acl_layout.addLayout(acl_btn_row)

        hint = QLabel(
            "Rules are evaluated top-to-bottom. Use “any” to match every host."
            " Click <b>Show rules</b> to dump the current ACL into the console.")
        hint.setWordWrap(True)
        hint.setStyleSheet("color: #64748b; font-size: 11px;")
        acl_layout.addWidget(hint)
        acl_layout.addStretch(1)

        # ---- Tab: RIP
        rip_tab = QWidget()
        rip_layout = QVBoxLayout(rip_tab)
        rip_layout.setContentsMargins(4, 4, 4, 4)
        rip_layout.setSpacing(6)
        tabs.addTab(rip_tab, "RIP")

        rip_btn_row = QHBoxLayout()
        rip_refresh_btn = QPushButton("Refresh now")
        rip_refresh_btn.clicked.connect(lambda: self._emit_action("rip show"))
        rip_update_btn = QPushButton("Broadcast update")
        rip_update_btn.setToolTip(
            "Send an unsolicited RIPv2 response from this router "
            "to all neighbours.")
        rip_update_btn.clicked.connect(lambda: self._emit_action("rip update"))
        self.rip_auto = QCheckBox("Auto-refresh on link change")
        self.rip_auto.setChecked(True)
        self.rip_auto.setToolTip(
            "When the simulator emits [RIP] Auto update after link/unlink,\n"
            "automatically issue `rip show` on every router so the table\n"
            "stays in sync with the topology.")
        rip_btn_row.addWidget(rip_refresh_btn)
        rip_btn_row.addWidget(rip_update_btn)
        rip_btn_row.addWidget(self.rip_auto)
        rip_btn_row.addStretch(1)
        rip_layout.addLayout(rip_btn_row)

        adv_label = QLabel("Local routes ready to advertise")
        adv_label.setStyleSheet("color: #64748b; font-size: 11px; font-weight: 600;")
        rip_layout.addWidget(adv_label)
        self.rip_adv_table = QTableWidget(0, 3)
        self.rip_adv_table.setHorizontalHeaderLabels(
            ["Destination", "Next hop", "Metric"])
        self.rip_adv_table.horizontalHeader().setSectionResizeMode(
            0, QHeaderView.Stretch)
        self.rip_adv_table.horizontalHeader().setSectionResizeMode(
            1, QHeaderView.ResizeToContents)
        self.rip_adv_table.horizontalHeader().setSectionResizeMode(
            2, QHeaderView.ResizeToContents)
        self.rip_adv_table.verticalHeader().setVisible(False)
        self.rip_adv_table.setEditTriggers(QTableWidget.NoEditTriggers)
        self.rip_adv_table.setMaximumHeight(140)
        rip_layout.addWidget(self.rip_adv_table)

        learn_label = QLabel("Learned RIP routes")
        learn_label.setStyleSheet("color: #64748b; font-size: 11px; font-weight: 600;")
        rip_layout.addWidget(learn_label)
        self.rip_learn_table = QTableWidget(0, 5)
        self.rip_learn_table.setHorizontalHeaderLabels(
            ["Destination", "Next hop", "Metric", "Learned from", "Iface"])
        self.rip_learn_table.horizontalHeader().setSectionResizeMode(
            0, QHeaderView.Stretch)
        for col in (1, 2, 3, 4):
            self.rip_learn_table.horizontalHeader().setSectionResizeMode(
                col, QHeaderView.ResizeToContents)
        self.rip_learn_table.verticalHeader().setVisible(False)
        self.rip_learn_table.setEditTriggers(QTableWidget.NoEditTriggers)
        rip_layout.addWidget(self.rip_learn_table, 1)

        self.rip_status = QLabel("RIP table not yet captured.")
        self.rip_status.setStyleSheet("color: #94a3b8; font-size: 11px;")
        rip_layout.addWidget(self.rip_status)

        # ---- Tab: NAT
        nat_tab = QWidget()
        nat_layout = QVBoxLayout(nat_tab)
        nat_layout.setContentsMargins(4, 4, 4, 4)
        nat_layout.setSpacing(6)
        tabs.addTab(nat_tab, "NAT")

        nat_form = QGroupBox("Interface roles")
        nf = QFormLayout(nat_form)
        self.nat_inside_port = QSpinBox()
        self.nat_inside_port.setRange(1, 64)
        nat_inside_btn = QPushButton("Mark as inside")
        nat_inside_btn.clicked.connect(self._mark_nat_inside)
        nat_inside_row = QHBoxLayout()
        nat_inside_row.addWidget(self.nat_inside_port)
        nat_inside_row.addWidget(nat_inside_btn)
        nf.addRow("Inside port:", _wrap(nat_inside_row))

        self.nat_outside_port = QSpinBox()
        self.nat_outside_port.setRange(1, 64)
        nat_outside_btn = QPushButton("Mark as outside")
        nat_outside_btn.clicked.connect(self._mark_nat_outside)
        nat_outside_row = QHBoxLayout()
        nat_outside_row.addWidget(self.nat_outside_port)
        nat_outside_row.addWidget(nat_outside_btn)
        nf.addRow("Outside port:", _wrap(nat_outside_row))
        nat_layout.addWidget(nat_form)

        show_nat_btn = QPushButton("Show NAT / PAT table")
        show_nat_btn.clicked.connect(lambda: self._emit_action("nat show"))
        nat_layout.addWidget(show_nat_btn)

        hint2 = QLabel(
            "Outbound traffic on the outside interface is translated using\n"
            "PAT (Port Address Translation) to the outside-interface IP.")
        hint2.setWordWrap(True)
        hint2.setStyleSheet("color: #64748b; font-size: 11px;")
        nat_layout.addWidget(hint2)
        nat_layout.addStretch(1)

    def bind(self, device: DeviceItem) -> None:
        self._device = device
        self.title.setText(f"Router  ·  {device.device_name}")
        self._refresh_interfaces()
        # Default the "add interface" port spinner to the next free port.
        used_ports = {i.port for i in device.router_interfaces()}
        nxt = 1
        while nxt in used_ports:
            nxt += 1
        self.add_port.setValue(nxt)
        self.add_ip.clear()
        self.add_vlan.setValue(0)

    def _refresh_interfaces(self) -> None:
        if self._device is None:
            self.if_table.setRowCount(0)
            return
        interfaces = self._device.router_interfaces()
        self.if_table.setRowCount(len(interfaces))
        for row, iface in enumerate(interfaces):
            self.if_table.setItem(row, 0, QTableWidgetItem(str(iface.port)))
            self.if_table.setItem(row, 1, QTableWidgetItem(iface.ip_address))
            vlan_txt = str(iface.vlan_id) if iface.vlan_id else "—"
            self.if_table.setItem(row, 2, QTableWidgetItem(vlan_txt))
            rm_btn = QPushButton("Remove")
            rm_btn.setStyleSheet("padding: 2px 8px;")
            rm_btn.clicked.connect(
                lambda _=False, p=iface.port: self._emit_remove_interface(p))
            self.if_table.setCellWidget(row, 3, rm_btn)

    def _emit_add_interface(self) -> None:
        if self._device is None:
            return
        ip = self.add_ip.text().strip()
        if not ip:
            QMessageBox.warning(self, "Missing IP",
                                "Specify an IP/CIDR for the new interface.")
            return
        if "/" not in ip:
            QMessageBox.warning(self, "Missing CIDR",
                                "Use the form 192.168.1.1/24 (with prefix length).")
            return
        port = self.add_port.value()
        vlan = self.add_vlan.value()
        self.interface_add_requested.emit(self._device, port, ip, vlan)

    def _emit_remove_interface(self, port: int) -> None:
        if self._device is None:
            return
        self.interface_remove_requested.emit(self._device, port)

    def set_rip_state(self, state: Optional[RouterRipState],
                      captured_at: str = "") -> None:
        """Push parsed `rip show` output into the RIP tab tables."""
        if state is None:
            self.rip_adv_table.setRowCount(0)
            self.rip_learn_table.setRowCount(0)
            self.rip_status.setText("RIP table not yet captured.")
            return
        self.rip_adv_table.setRowCount(len(state.advertised))
        for row, r in enumerate(state.advertised):
            self.rip_adv_table.setItem(row, 0, QTableWidgetItem(r.destination))
            self.rip_adv_table.setItem(row, 1, QTableWidgetItem(r.next_hop or "0.0.0.0"))
            self.rip_adv_table.setItem(row, 2, QTableWidgetItem(str(r.metric)))
        self.rip_learn_table.setRowCount(len(state.learned))
        for row, r in enumerate(state.learned):
            self.rip_learn_table.setItem(row, 0, QTableWidgetItem(r.destination))
            self.rip_learn_table.setItem(row, 1, QTableWidgetItem(r.next_hop or "0.0.0.0"))
            self.rip_learn_table.setItem(row, 2, QTableWidgetItem(str(r.metric)))
            self.rip_learn_table.setItem(row, 3, QTableWidgetItem(r.learned_from))
            self.rip_learn_table.setItem(row, 4, QTableWidgetItem(r.iface))
        adv_n = len(state.advertised)
        learn_n = len(state.learned)
        when = f" · {captured_at}" if captured_at else ""
        self.rip_status.setText(
            f"Last refresh{when} — {adv_n} advertised, {learn_n} learned")

    def auto_refresh_enabled(self) -> bool:
        return self.rip_auto.isChecked()

    def _emit_action(self, action: str) -> None:
        if not self._device:
            return
        self.command_requested.emit(f"{self._device.device_name} {action}")

    # ------------------------------------------------------------ ACL

    def _add_acl_rule(self) -> None:
        if not self._device:
            return
        src = self.acl_src.text().strip() or "any"
        dst = self.acl_dst.text().strip() or "any"
        action = self.acl_action.currentText()
        cmd_parts = [self._device.device_name, "acl", "add", action, src, dst]
        proto = self.acl_proto.currentText()
        if proto != "any":
            cmd_parts.append(proto)
            sp = self.acl_src_port.text().strip()
            dp = self.acl_dst_port.text().strip()
            if sp:
                cmd_parts.append(sp)
                if dp:
                    cmd_parts.append(dp)
        self.command_requested.emit(" ".join(cmd_parts))

    # ------------------------------------------------------------ NAT

    def _mark_nat_inside(self) -> None:
        if not self._device:
            return
        port = self.nat_inside_port.value()
        self.command_requested.emit(
            f"{self._device.device_name} nat inside {port}")

    def _mark_nat_outside(self) -> None:
        if not self._device:
            return
        port = self.nat_outside_port.value()
        self.command_requested.emit(
            f"{self._device.device_name} nat outside {port}")


def _wrap(layout) -> QWidget:
    """Wrap a layout into a QWidget so QFormLayout.addRow accepts it."""
    w = QWidget()
    w.setLayout(layout)
    layout.setContentsMargins(0, 0, 0, 0)
    return w


class LinkEditor(QWidget):
    """Edit cable properties (propagation delay + MTU)."""

    cable_changed = pyqtSignal(object, int, int)   # LinkItem, delay, mtu
    unlink_requested = pyqtSignal(object)          # LinkItem

    def __init__(self, parent: Optional[QWidget] = None):
        super().__init__(parent)
        self._link: Optional[LinkItem] = None
        self._build()

    def _build(self) -> None:
        layout = QVBoxLayout(self)
        layout.setContentsMargins(8, 8, 8, 8)
        layout.setSpacing(6)

        self.title = QLabel()
        title_font = QFont()
        title_font.setBold(True)
        title_font.setPointSize(12)
        self.title.setFont(title_font)
        layout.addWidget(self.title)

        self.endpoints_label = QLabel()
        self.endpoints_label.setStyleSheet("color: #444;")
        layout.addWidget(self.endpoints_label)

        cfg = QGroupBox("Cable properties")
        form = QFormLayout(cfg)
        self.delay = QSpinBox()
        self.delay.setRange(0, 1000)
        self.delay.setSuffix(" ms")
        self.mtu = QSpinBox()
        self.mtu.setRange(64, 65535)
        self.mtu.setSingleStep(50)
        self.mtu.setSuffix(" B")
        self.mtu.setToolTip(
            "Maximum Transmission Unit. Packets larger than the MTU on the\n"
            "outgoing link will be fragmented at the IPv4 layer.")
        form.addRow("Propagation delay:", self.delay)
        form.addRow("MTU:", self.mtu)
        apply_btn = QPushButton("Apply")
        apply_btn.clicked.connect(self._apply)
        form.addRow("", apply_btn)
        layout.addWidget(cfg)

        rm = QPushButton("Remove cable")
        rm.setStyleSheet("background: #c0392b; color: white; padding: 6px;")
        rm.clicked.connect(self._unlink)
        layout.addWidget(rm)

        layout.addStretch(1)

    def bind(self, link: LinkItem) -> None:
        self._link = link
        self.title.setText("Cable")
        self.endpoints_label.setText(
            f"{link.device_a.device_name}:{link.port_a}  ↔  "
            f"{link.device_b.device_name}:{link.port_b}")
        self.delay.blockSignals(True)
        self.delay.setValue(link.delay_ms)
        self.delay.blockSignals(False)
        self.mtu.blockSignals(True)
        self.mtu.setValue(link.mtu)
        self.mtu.blockSignals(False)

    def _apply(self) -> None:
        if not self._link:
            return
        self.cable_changed.emit(self._link, self.delay.value(), self.mtu.value())

    def _unlink(self) -> None:
        if not self._link:
            return
        self.unlink_requested.emit(self._link)


class PropertiesPanel(QWidget):
    """Stacked editor that swaps in the right widget for the selected item."""

    command_requested = pyqtSignal(str)
    cable_changed = pyqtSignal(object, int, int)
    unlink_requested = pyqtSignal(object)
    interface_add_requested = pyqtSignal(object, int, str, int)
    interface_remove_requested = pyqtSignal(object, int)

    def __init__(self, parent: Optional[QWidget] = None):
        super().__init__(parent)
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)

        self.stack = QStackedWidget(self)
        layout.addWidget(self.stack)

        self.empty = _EmptyEditor()
        self.host = HostEditor()
        self.switch = SwitchEditor()
        self.router = RouterEditor()
        self.link = LinkEditor()

        for ed in (self.host, self.switch, self.router):
            ed.command_requested.connect(self.command_requested)
        self.link.cable_changed.connect(self.cable_changed)
        self.link.unlink_requested.connect(self.unlink_requested)
        self.router.interface_add_requested.connect(self.interface_add_requested)
        self.router.interface_remove_requested.connect(self.interface_remove_requested)

        self.stack.addWidget(self.empty)
        self.stack.addWidget(self.host)
        self.stack.addWidget(self.switch)
        self.stack.addWidget(self.router)
        self.stack.addWidget(self.link)

    def show_device(self,
                    device: Optional[DeviceItem],
                    services: Optional[HostServiceState] = None) -> None:
        if device is None:
            self.stack.setCurrentWidget(self.empty)
            return
        kind = device.device_kind
        if kind == "host":
            self.host.bind(device, services=services)
            self.stack.setCurrentWidget(self.host)
        elif kind == "switch":
            self.switch.bind(device)
            self.stack.setCurrentWidget(self.switch)
        elif kind == "router":
            self.router.bind(device)
            self.stack.setCurrentWidget(self.router)
        else:
            self.stack.setCurrentWidget(self.empty)

    def show_link(self, link: LinkItem) -> None:
        self.link.bind(link)
        self.stack.setCurrentWidget(self.link)

    def refresh_host_services(self,
                              services: Optional[HostServiceState] = None) -> None:
        """Refresh the Layer 7 readouts on the host editor if it is visible."""
        if self.stack.currentWidget() is self.host:
            if services is not None:
                self.host._services = services
            self.host.refresh_services()

    def refresh_router_rip(self,
                           router_name: str,
                           state: Optional[RouterRipState],
                           captured_at: str = "") -> None:
        """Update the visible router's RIP tab if it's the named one."""
        if self.stack.currentWidget() is self.router and \
                self.router._device is not None and \
                self.router._device.device_name == router_name:
            self.router.set_rip_state(state, captured_at)

    def router_auto_refresh_enabled(self) -> bool:
        return self.router.auto_refresh_enabled()

    # ---------------------------------------------------------- overview API

    def update_overview(self, hosts: int, switches: int, routers: int,
                        links: int, services_text: str) -> None:
        self.empty.update_stats(hosts, switches, routers, links, services_text)

    def set_last_command(self, command: str, status: str = "") -> None:
        self.empty.set_last_command(command, status)
