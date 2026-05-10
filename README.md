# MAGI System: OSI Layer Network Simulator

Simulator jaringan berbasis CLI untuk tugas besar IF2230 Jaringan Komputer.
Dibangun dari nol menggunakan **C++17** tanpa API jaringan bawaan OS.

> Release ini mencakup **Milestone 2: Network Layer (IPv4, ICMP, Routing, Inter-VLAN Routing)** di atas pondasi Milestone 1 (Data Link, Ethernet, ARP, Switching, VLAN).

## Prerequisites

- C++ compiler dengan dukungan C++17, misalnya `g++`
- `make`
- Unix-like environment (`find`, `mkdir`, `rm`). Di Windows gunakan WSL, Git Bash, atau MSYS2.

## Cara Menjalankan

```bash
make run       # Build lalu jalankan simulator
make all       # Build saja
make clean     # Hapus hasil build
make rebuild   # Build ulang dari awal
```

Program akan masuk ke prompt interaktif:

```text
Magi>
```

`save` dan `load` menggunakan `topology.json` di root sebagai file default jika nama file tidak diberikan. Untuk rilis ini, `topology.json` adalah skenario default Milestone 2.

Untuk memuat skenario default Milestone 2:

```text
Magi> load
```

Snapshot topologi per milestone disimpan di folder `topologies/`:

```text
Magi> load topologies/topology_m0.json
Magi> load topologies/topology_m1.json
Magi> load topologies/topology_m2.json
```

Jika ingin langsung memuat topologi saat start:

```bash
make all
./bin/magi_system topology.json
```

## Topologi Default

`topology.json` berisi skenario Milestone 2 (Inter-VLAN routing):

- 4 host: `H1`/`H2` di subnet `10.10.10.0/24` (VLAN 10), `H3`/`H4` di subnet `10.10.20.0/24` (VLAN 20)
- 1 switch `SW1` dengan trunk port `8` ke router
- 1 router `R1` dengan dua sub-interface trunk: `10.10.10.254/24` (VLAN 10) dan `10.10.20.254/24` (VLAN 20)
- Routing antar VLAN dilakukan oleh `R1` lewat Longest Prefix Match terhadap directly-connected routes
- Tidak ada route ke `192.168.99.0/24` - sengaja untuk menguji **Destination Unreachable**

Contoh pengujian Milestone 2:

```text
Magi> load
Magi> R1 show ip interface brief        # IP/CIDR per port
Magi> R1 route                          # Routing table + LPM
Magi> H1 ping 10.10.10.2 1              # Same-VLAN ping
Magi> H1 ping 10.10.20.1 1              # Inter-VLAN ping (lewat R1)
Magi> H1 traceroute 10.10.20.1          # Hop-by-hop: 10.10.10.254 -> 10.10.20.1
Magi> H1 ping 192.168.99.5 1            # ICMP Destination Unreachable dari R1
Magi> H1 ping 10.10.20.1 1 1            # TTL=1 -> ICMP Time Exceeded dari R1
Magi> R1 arp                            # ARP cache router
```

## Arsip Topologi

Selain `topology.json` sebagai default rilis aktif, repository menyimpan snapshot topologi milestone di `topologies/`:

| File | Fungsi |
|------|--------|
| `topologies/topology_m0.json` | Snapshot topologi default pada rilis v0.0.1 untuk validasi load/save JSON dan struktur node/link awal. |
| `topologies/topology_m1.json` | Skenario Milestone 1 untuk regresi Ethernet, ARP, switching, MAC table, dan VLAN trunk/access. |
| `topologies/topology_m2.json` | Salinan skenario default Milestone 2 untuk arsip rilis dan regresi L3. |

`topologies/topology_m1.json` berisi skenario:

- 5 host: `H1`, `H2`, `H3`, `H4`, `H5`
- 2 switch: `SW1`, `SW2`
- Access port VLAN 10 untuk host
- Trunk link antara `SW1:4` dan `SW2:1`
- Tidak ada router

Contoh pengujian Milestone 1:

```text
Magi> load topologies/topology_m1.json
Magi> H1 ping 10.0.0.2
Magi> H1 ping 10.0.0.4
Magi> SW1 mac
Magi> SW2 mac
Magi> H1 arp
```

`topologies/topology_m0.json` mengikuti topologi default pada rilis v0.0.1:

- 2 host: `H1` di subnet `192.168.1.0/24` dan `H2` di subnet `10.0.0.0/8`
- 1 switch `SW1`
- 1 router `R1` dengan interface menuju kedua subnet
- 3 link dengan delay berbeda untuk validasi struktur topologi dan serialisasi JSON

Contoh inspeksi Milestone 0:

```text
Magi> load topologies/topology_m0.json
Magi> topology
Magi> save tmp_m0.json
```

## Command yang Tersedia

```text
help
help <host|switch|router>
version

create <host|switch|router> <name> [num_ports]
link <device1[:port]> <device2[:port]> [delay_ms]
unlink <device1[:port]> <device2[:port]>
topology
show <topology|hosts|switches|routers|links>
save [filename]
load [filename]
clear / cls
exit / quit

<host> ipconfig
<host> ipconfig <ip/cidr> [gateway]
<host> arp
<host> arp -d
<host> arping <ip>
<host> ping <ip> [count] [ttl]
<host> traceroute <ip> [max_hops]
<host> show interface

<switch> mac
<switch> mac -d
<switch> vlan <port> access <vlan_id>
<switch> vlan <port> trunk
<switch> show vlan
<switch> show mac
<switch> show interfaces

<router> route
<router> show ip route
<router> show ip interface brief
<router> show interface[s]
<router> show arp
<router> arp
<router> arp -d
```

Command Layer 4 ke atas (TCP/UDP) dan aplikasi (HTTP/DHCP/DNS) belum menjadi target Milestone 2.

## Struktur Repository

```text
.
|-- Makefile
|-- README.md
|-- topology.json
|-- topologies/
|   |-- topology_m0.json
|   |-- topology_m1.json
|   `-- topology_m2.json
|-- include/
|   |-- cli.hpp
|   |-- core/
|   |   |-- interface.hpp
|   |   |-- link.hpp
|   |   |-- node.hpp
|   |   |-- packet.hpp
|   |   `-- topology.hpp
|   |-- layer2/
|   |   |-- arp.hpp
|   |   |-- ethernet.hpp
|   |   |-- host.hpp
|   |   `-- switch.hpp
|   |-- layer3/
|   |   |-- icmp.hpp
|   |   |-- ipv4.hpp
|   |   `-- router.hpp
|   `-- lib/
|       `-- json.hpp
|-- src/
|   |-- cli.cpp
|   |-- main.cpp
|   |-- core/
|   |   |-- interface.cpp
|   |   |-- link.cpp
|   |   |-- node.cpp
|   |   |-- packet.cpp
|   |   `-- topology.cpp
|   |-- layer2/
|   |   |-- arp.cpp
|   |   |-- ethernet.cpp
|   |   |-- host.cpp
|   |   `-- switch.cpp
|   `-- layer3/
|       |-- icmp.cpp
|       |-- ipv4.cpp
|       `-- router.cpp
`-- bin/
    `-- .gitkeep
```

## Status Milestone

- [x] **Milestone 0** - `Packet`, `Node`, `Interface`, `Link`, `Topology`, CLI dasar, load/save JSON
- [x] **Milestone 1** - Ethernet frame, ARP, Host L2, Switch, MAC table, VLAN-aware forwarding
- [x] **Milestone 2** - IPv4, ICMP, Router + Routing Table, Longest Prefix Match, TTL decrement + IPv4 Header Checksum, Inter-VLAN routing via trunk sub-interface
- [ ] **Milestone 3** - TCP state machine, UDP, receive buffer, teardown
- [ ] **Milestone 4** - MagiSocket, DHCP, DNS, HTTP
- [ ] **Milestone 5** - Bonus (Visualizer, NAT, ACL, RIPv2, Concurrent Engine)

## Pembagian Tugas

### Milestone 0 / 1
| Anggota | NIM | Tanggung Jawab |
|---------|-----|----------------|
| Tengku Naufal Saqib | 13524012 | CLI dan Integrasi |
| Yusuf Faishal Listyardi | 13524014 | Interface, Link, Host |
| A. Fawwaz Azam Wicaksono | 13524070 | Node dan Switch |
| Fayyaz Akmal Lauda | 13524076 | Packet, Ethernet, ARP |

### Milestone 2
| Anggota | NIM | Tanggung Jawab |
|---------|-----|----------------|
| Tengku Naufal Saqib | 13524012 | CLI L3 (`ping`, `traceroute`, `route`, `show ip interface brief`) & integrasi end-to-end + topology M2 loader/saver |
| Yusuf Faishal Listyardi | 13524014 | Ekstensi Host ke L3 (IP send via gateway, ICMP echo handler, traceroute probe, RTT) |
| A. Fawwaz Azam Wicaksono | 13524070 | Entitas `Router` + Routing Table + Longest Prefix Match + Inter-VLAN routing via trunk |
| Fayyaz Akmal Lauda | 13524076 | `IPv4Packet`, `ICMPMessage`, IPv4 Header Checksum, ICMP Checksum |
