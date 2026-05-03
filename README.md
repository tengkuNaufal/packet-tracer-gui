# MAGI System: OSI Layer Network Simulator

Simulator jaringan berbasis CLI untuk tugas besar IF2230 Jaringan Komputer.
Dibangun dari nol menggunakan **C++17** tanpa API jaringan bawaan OS.

> Release ini mencakup **Milestone 1: Data Link Layer (Ethernet, ARP, Switching, dan VLAN-aware forwarding)**.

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

`save` dan `load` menggunakan `topology.json` di root sebagai file default jika nama file tidak diberikan. Untuk memuat skenario Milestone 1:

```text
Magi> load
```

Jika ingin langsung memuat topologi saat start:

```bash
make all
./bin/magi_system topology.json
```

## Topologi Default

`topology.json` berisi skenario Milestone 1:

- 5 host: `H1`, `H2`, `H3`, `H4`, `H5`
- 2 switch: `SW1`, `SW2`
- Access port VLAN 10 untuk host
- Trunk link antara `SW1:4` dan `SW2:1`
- Tidak ada router, karena routing masuk Milestone 2

Contoh pengujian:

```text
Magi> load
Magi> H1 ping 10.0.0.2
Magi> H1 ping 10.0.0.4
Magi> SW1 mac
Magi> SW2 mac
Magi> H1 arp
```

Pada Milestone 1, `ping` digunakan untuk memicu ARP resolution, ARP queue, dan pengiriman frame Layer 2. ICMP Echo Reply penuh akan tersedia pada Milestone 2.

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
<host> ping <ip>
<host> show interface

<switch> mac
<switch> mac -d
<switch> vlan <port> access <vlan_id>
<switch> vlan <port> trunk
<switch> show vlan
<switch> show mac
<switch> show interfaces

<router> route
<router> show ip interface brief
```

Command Layer 3 ke atas seperti `traceroute`, `tcp_connect`, `http_get`, DHCP, DNS, dan HTTP belum menjadi target Milestone 1.

## Struktur Repository

```text
.
|-- Makefile
|-- README.md
|-- topology.json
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
|   `-- layer2/
|       |-- arp.cpp
|       |-- ethernet.cpp
|       |-- host.cpp
|       `-- switch.cpp
`-- bin/
    `-- .gitkeep
```

## Status Milestone

- [x] **Milestone 0** - `Packet`, `Node`, `Interface`, `Link`, `Topology`, CLI dasar, load/save JSON
- [x] **Milestone 1** - Ethernet frame, ARP, Host L2, Switch, MAC table, VLAN-aware forwarding
- [ ] **Milestone 2** - IPv4, ICMP, routing table, longest prefix match, TTL, checksum
- [ ] **Milestone 3** - TCP state machine, UDP, receive buffer, teardown
- [ ] **Milestone 4** - MagiSocket, DHCP, DNS, HTTP
- [ ] **Milestone 5** - Bonus (Visualizer, NAT, ACL, RIPv2, Concurrent Engine)

## Pembagian Tugas

| Anggota | NIM | Bagian |
|---------|-----|--------|
| Tengku Naufal Saqib | 13524012 | CLI dan Integrasi |
| Yusuf Faishal Listyardi | 13524014 | Interface, Link, Host |
| A. Fawwaz Azam Wicaksono | 13524070 | Node dan Switch |
| Fayyaz Akmal Lauda | 13524076 | Packet, Ethernet, ARP |
