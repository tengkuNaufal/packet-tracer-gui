# MAGI System: OSI Layer Network Simulator

Simulator jaringan berbasis CLI untuk tugas besar IF2230 Jaringan Komputer.
Dibangun dari nol menggunakan **C++17** tanpa API jaringan bawaan OS.

> Release ini mencakup **Milestone 0: Fondasi Simulasi (Packet & Link Core)**.

## Prerequisites

- C++ compiler dengan dukungan C++17 (e.g., `g++`)
- `make`
- Unix-like environment (`find`, `mkdir`, `rm`) — di Windows gunakan WSL, Git Bash, atau MSYS2

## Cara Menjalankan

```bash
make run       # Build lalu jalankan simulator
make all       # Build saja
make clean     # Hapus hasil build
make rebuild   # Build ulang dari awal
```

Program akan masuk ke prompt interaktif:

```
Magi>
```

## Command yang Tersedia (Milestone 0)

```
help
create <host|switch|router> <name> [num_ports]
link <device1[:port]> <device2[:port]> [delay_ms]
unlink <device1[:port]> <device2[:port]>
topology
save [filename]
load [filename]
exit / quit
```

`save` dan `load` menggunakan `topology.json` di root sebagai file default jika nama file tidak diberikan.

Command pengujian jaringan (`ping`, `traceroute`, `tcp_connect`, dll.) sudah dikenali CLI namun belum diimplementasikan — akan aktif pada milestone berikutnya.

## Struktur Repository

```
.
├── Makefile
├── README.md
├── topology.json
├── include/
│   ├── cli.hpp
│   ├── core/
│   │   ├── interface.hpp
│   │   ├── link.hpp
│   │   ├── node.hpp
│   │   ├── packet.hpp
│   │   └── topology.hpp
│   └── lib/
│       └── json.hpp
└── src/
    ├── cli.cpp
    ├── main.cpp
    └── core/
        ├── interface.cpp
        ├── link.cpp
        ├── node.cpp
        ├── packet.cpp
        └── topology.cpp
```

## Status Milestone

- [x] **Milestone 0** — `Packet`, `Node`, `Interface`, `Link`, `Topology`, CLI dasar, load/save JSON
- [ ] **Milestone 1** — Ethernet frame, ARP, Switch, VLAN-aware forwarding
- [ ] **Milestone 2** — IPv4, ICMP, routing table, longest prefix match, TTL, checksum
- [ ] **Milestone 3** — TCP state machine, UDP, receive buffer, teardown
- [ ] **Milestone 4** — MagiSocket, DHCP, DNS, HTTP
- [ ] **Milestone 5** — Bonus (Visualizer, NAT, ACL, RIPv2, Concurrent Engine)

## Pembagian Tugas

| Anggota | NIM | Bagian |
|---------|-----|--------|
| Tengku Naufal Saqib | 13524012 | CLI dan Integrasi |
| Yusuf Faishal Listyardi | 13524014 | Interface dan Link |
| A. Fawwaz Azam Wicaksono | 13524070 | Node |
| Fayyaz Akmal Lauda | 13524076 | Packet |

