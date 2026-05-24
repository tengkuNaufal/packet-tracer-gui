"""Python mirror of the simulator topology.

The GUI keeps a lightweight Python model whose shape matches the JSON files the
C++ simulator already understands. We refresh the model from the simulator by
asking it to dump its state with ``save <tmpfile>`` and reading the file back,
so the GUI never re-implements simulator state.
"""

from __future__ import annotations

import json
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Optional, Tuple


@dataclass
class HostInfo:
    name: str
    ip_address: str = ""
    default_gateway: str = ""


@dataclass
class VlanConfig:
    port: int
    mode: str  # "access" | "trunk"
    vlan_id: int = 0


@dataclass
class SwitchInfo:
    name: str
    num_ports: int = 24
    vlans: List[VlanConfig] = field(default_factory=list)


@dataclass
class RouterInterface:
    port: int
    ip_address: str
    vlan_id: int = 0


@dataclass
class RouteEntry:
    destination: str
    next_hop: str
    interface: int


@dataclass
class RouterInfo:
    name: str
    interfaces: List[RouterInterface] = field(default_factory=list)
    routing_table: List[RouteEntry] = field(default_factory=list)


@dataclass
class LinkInfo:
    """A cable between two endpoints, formatted as ``Name:Port`` strings."""
    endpoint_a: str
    endpoint_b: str
    delay: int = 0

    def involves(self, device: str) -> bool:
        return self.endpoint_a.split(":", 1)[0] == device or \
               self.endpoint_b.split(":", 1)[0] == device


@dataclass
class ApplicationInfo:
    host: str
    protocol: str
    port: int


# --- Layer 7 service state (GUI mirror only, not persisted to JSON) ---


@dataclass
class DhcpServerState:
    running: bool = False
    pool_start: str = ""
    pool_end: str = ""
    subnet_mask: str = ""
    gateway: str = ""
    dns_server: str = ""
    lease_seconds: int = 3600


@dataclass
class DhcpLeaseState:
    state: str = "INIT"            # INIT / SELECTING / REQUESTING / BOUND
    ip_address: str = ""
    subnet_mask: str = ""
    gateway: str = ""
    dns_server: str = ""
    lease_seconds: int = 0


@dataclass
class DnsServerState:
    running: bool = False
    bind_ip: str = ""
    port: int = 53
    records: Dict[str, Tuple[str, int]] = field(default_factory=dict)  # name -> (ip, ttl)


@dataclass
class DnsResolverState:
    server_ip: str = ""
    server_port: int = 53


@dataclass
class HttpServerState:
    running: bool = False
    bind_ip: str = ""
    port: int = 80
    default_file: str = "index.html"
    web_root: str = "topologies/web_root"


@dataclass
class RipRoute:
    """One row from a router's RIPv2 advertised or learned route list."""
    destination: str
    next_hop: str
    metric: int
    learned_from: str = ""    # only set for learned routes
    iface: str = ""           # "<port>" or "<port>.<vlan>" — learned only


@dataclass
class RouterRipState:
    """Mirror of a router's `rip show` output, populated by log scraping."""
    advertised: List[RipRoute] = field(default_factory=list)
    learned: List[RipRoute] = field(default_factory=list)


@dataclass
class HostServiceState:
    """All Layer 7 state we mirror per host for the GUI."""
    dhcp_server: DhcpServerState = field(default_factory=DhcpServerState)
    dhcp_lease: DhcpLeaseState = field(default_factory=DhcpLeaseState)
    dns_server: DnsServerState = field(default_factory=DnsServerState)
    dns_resolver: DnsResolverState = field(default_factory=DnsResolverState)
    http_server: HttpServerState = field(default_factory=HttpServerState)

    def active_service_tags(self) -> List[str]:
        tags: List[str] = []
        if self.dhcp_server.running:
            tags.append("DHCP")
        if self.dns_server.running:
            tags.append("DNS")
        if self.http_server.running:
            tags.append("HTTP")
        return tags


@dataclass
class Topology:
    hosts: Dict[str, HostInfo] = field(default_factory=dict)
    switches: Dict[str, SwitchInfo] = field(default_factory=dict)
    routers: Dict[str, RouterInfo] = field(default_factory=dict)
    links: List[LinkInfo] = field(default_factory=list)
    applications: List[ApplicationInfo] = field(default_factory=list)

    # Visual-only metadata maintained by the GUI canvas.
    positions: Dict[str, Tuple[float, float]] = field(default_factory=dict)

    # Layer 7 service state mirrored from CLI log scraping. Not persisted.
    services: Dict[str, HostServiceState] = field(default_factory=dict)

    def services_for(self, host_name: str) -> HostServiceState:
        if host_name not in self.services:
            self.services[host_name] = HostServiceState()
        return self.services[host_name]

    # --------------------------------------------------------------- lookups

    def device_kind(self, name: str) -> Optional[str]:
        if name in self.hosts:
            return "host"
        if name in self.switches:
            return "switch"
        if name in self.routers:
            return "router"
        return None

    def all_device_names(self) -> List[str]:
        return list(self.hosts) + list(self.switches) + list(self.routers)

    def link_between(self, device_a: str, device_b: str) -> Optional[LinkInfo]:
        for link in self.links:
            a = link.endpoint_a.split(":", 1)[0]
            b = link.endpoint_b.split(":", 1)[0]
            if {a, b} == {device_a, device_b}:
                return link
        return None

    # --------------------------------------------------------------- IO

    @classmethod
    def from_json(cls, path: Path) -> "Topology":
        data = json.loads(Path(path).read_text(encoding="utf-8"))
        topo = cls()
        for h in data.get("hosts", []):
            topo.hosts[h["name"]] = HostInfo(
                name=h["name"],
                ip_address=h.get("ip_address", ""),
                default_gateway=h.get("default_gateway", ""),
            )
        for s in data.get("switches", []):
            topo.switches[s["name"]] = SwitchInfo(
                name=s["name"],
                num_ports=int(s.get("num_ports", 24)),
                vlans=[VlanConfig(port=int(v["port"]),
                                  mode=v.get("mode", "access"),
                                  vlan_id=int(v.get("vlan_id", 0)))
                       for v in s.get("vlans", [])],
            )
        for r in data.get("routers", []):
            topo.routers[r["name"]] = RouterInfo(
                name=r["name"],
                interfaces=[RouterInterface(port=int(i["port"]),
                                            ip_address=i.get("ip_address", ""),
                                            vlan_id=int(i.get("vlan_id", 0)))
                            for i in r.get("interfaces", [])],
                routing_table=[RouteEntry(destination=e.get("destination", ""),
                                          next_hop=e.get("next_hop", ""),
                                          interface=int(e.get("interface", 0)))
                               for e in r.get("routing_table", [])],
            )
        for link in data.get("links", []):
            endpoints = link.get("endpoints", [])
            if len(endpoints) != 2:
                continue
            topo.links.append(LinkInfo(
                endpoint_a=endpoints[0],
                endpoint_b=endpoints[1],
                delay=int(link.get("delay", 0)),
            ))
        for app in data.get("applications", []):
            topo.applications.append(ApplicationInfo(
                host=app.get("host", ""),
                protocol=app.get("protocol", ""),
                port=int(app.get("port", 0)),
            ))
        return topo

    def to_json_dict(self) -> dict:
        return {
            "hosts": [
                {"name": h.name,
                 "ip_address": h.ip_address,
                 "default_gateway": h.default_gateway}
                for h in self.hosts.values()
            ],
            "switches": [
                {"name": s.name, "num_ports": s.num_ports,
                 "vlans": [{"port": v.port, "mode": v.mode,
                            **({"vlan_id": v.vlan_id} if v.mode == "access" else {})}
                           for v in s.vlans]}
                for s in self.switches.values()
            ],
            "routers": [
                {"name": r.name,
                 "interfaces": [{"port": i.port, "ip_address": i.ip_address,
                                 **({"vlan_id": i.vlan_id} if i.vlan_id else {})}
                                for i in r.interfaces],
                 "routing_table": [{"destination": e.destination,
                                    "next_hop": e.next_hop,
                                    "interface": e.interface}
                                   for e in r.routing_table]}
                for r in self.routers.values()
            ],
            "links": [
                {"endpoints": [link.endpoint_a, link.endpoint_b],
                 "delay": link.delay}
                for link in self.links
            ],
            "applications": [
                {"host": a.host, "protocol": a.protocol, "port": a.port}
                for a in self.applications
            ],
        }
