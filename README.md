# MAGI System

**MAGI System** adalah simulator jaringan OSI layer berbasis CLI untuk Tugas Besar IF2230 Jaringan Komputer. Simulator ini dibangun dari nol menggunakan **C++17** tanpa API jaringan bawaan OS untuk logika protokol inti.

Rilis final ini mencakup Milestone 0-4: topologi dinamis, Ethernet/ARP/VLAN, IPv4/ICMP/routing, TCP/UDP, `MagiSocket`, DHCP, DNS, dan HTTP. Beberapa fitur bonus Milestone 5 juga tersedia melalui CLI.

## Fitur Utama

| Layer | Fitur |
|-------|-------|
| Core | `Packet`, `Node`, `Interface`, `Link`, propagation delay, MTU, load/save topologi JSON |
| Layer 2 | Ethernet frame, ARP, host L2, switch, MAC table, VLAN access/trunk |
| Layer 3 | IPv4, checksum, ICMP, router, LPM routing, TTL, inter-VLAN routing |
| Layer 4 | UDP, TCP 3-way handshake, TCP state machine, receive buffer, 4-way teardown |
| Layer 7 | `MagiSocket`, DHCP DORA, DNS resolver/server/cache, HTTP static server/client |
| Bonus | Visualizer Graphviz, IP fragmentation/reassembly, ACL firewall, NAT/PAT, RIPv2, GUI PyQt5 |

## Prerequisites

- C++ compiler dengan dukungan C++17, misalnya `g++`
- `make`
- Windows PowerShell, Linux shell, Git Bash, MSYS2, atau environment lain yang bisa menjalankan `make`
- Graphviz `dot` untuk command bonus `visualize`
- Python 3 + PyQt5 hanya jika ingin menjalankan GUI bonus

Install Graphviz jika ingin memakai fitur visualisasi:

```bash
# Windows
winget install Graphviz.Graphviz

# Ubuntu/Debian
sudo apt install graphviz

# macOS
brew install graphviz
```

Pastikan `dot -V` bisa dijalankan dari terminal setelah instalasi. Di Windows, jika `dot` belum dikenali, tambahkan `C:\Program Files\Graphviz\bin` ke `PATH`.

## Build dan Run

```bash
make all       # build saja
make run       # build lalu jalankan CLI
make clean     # hapus build platform aktif
make clean-all # hapus build semua platform
make rebuild   # clean lalu build ulang
```

Output build dipisah per platform:

| Platform | Object files | Executable |
|----------|--------------|------------|
| Windows | `build/windows/` | `bin/windows/magi_system.exe` |
| Linux | `build/linux/` | `bin/linux/magi_system` |

Setelah dijalankan, program masuk ke prompt interaktif:

```text
Magi>
```

Menjalankan dengan topologi awal:

```powershell
make all
.\bin\windows\magi_system.exe topology.json
```

```bash
make all
./bin/linux/magi_system topology.json
```

`save` dan `load` memakai `topology.json` sebagai default jika nama file tidak diberikan.

## Topologi Uji

| File | Fokus |
|------|-------|
| `topology.json` | Topologi default final, sama dengan skenario M3 inter-VLAN + listener TCP/UDP |
| `topologies/topology_m0.json` | Validasi core simulator, JSON load/save, node/link/interface |
| `topologies/topology_m1.json` | Ethernet, ARP, switching, MAC table, VLAN access/trunk |
| `topologies/topology_m2.json` | IPv4, ICMP, router, routing table, inter-VLAN routing |
| `topologies/topology_m3.json` | TCP/UDP dengan listener default di skenario inter-VLAN |
| `topologies/topology_m4.json` | DHCP + DNS + HTTP dalam satu subnet aplikasi |

Load topologi dari CLI:

```text
Magi> load topologies/topology_m4.json
```

## Skenario Uji

### Milestone 1: L2, ARP, VLAN

```text
Magi> load topologies/topology_m1.json
Magi> H1 ping 10.0.0.2 1
Magi> H1 ping 10.0.0.4 1
Magi> H1 arp
Magi> SW1 mac
Magi> SW1 show vlan
```

### Milestone 2: Routing dan ICMP

```text
Magi> load topologies/topology_m2.json
Magi> R1 show ip interface brief
Magi> R1 route
Magi> H1 ping 10.10.20.1 1
Magi> H1 traceroute 10.10.20.1
Magi> H1 ping 10.10.20.1 1 1
```

### Milestone 3: TCP dan UDP

`topology_m3.json` memuat listener default:

| Host | Protocol | Port | Fungsi |
|------|----------|------|--------|
| H1 | TCP | 80 | TCP same-subnet |
| H3 | TCP | 8080 | TCP inter-VLAN |
| H1 | UDP | 5000 | UDP same-subnet |
| H4 | UDP | 5300 | UDP inter-VLAN |

```text
Magi> load topologies/topology_m3.json
Magi> H2 tcp_connect 10.10.10.1 80
Magi> H2 tcp_send 10.10.10.1 80 GET-/
Magi> H1 tcp_read 10.10.10.2 49152
Magi> H2 tcp_send_ooo 10.10.10.1 80 HEL LO
Magi> H1 tcp_read 10.10.10.2 49152
Magi> H2 tcp_close 10.10.10.1 80
Magi> H1 tcp_close 10.10.10.2 49152
Magi> H2 udp_send 10.10.20.2 5300 ping-via-router
Magi> H4 udp_read 5300
```

### Milestone 4: DHCP, DNS, HTTP

`topology_m4.json` berisi `NET` sebagai DHCP/DNS server, `WEB` sebagai HTTP server, serta `PC1` dan `PC2` sebagai client tanpa IP statis. CLI menjalankan service tick setelah command sehingga DORA, DNS query, dan HTTP GET bisa diuji secara sinkron.

```text
Magi> load topologies/topology_m4.json
Magi> NET dhcp_server start 10.10.10.100 10.10.10.200 255.255.255.0 10.10.10.1 10.10.10.1 3600
Magi> PC1 dhcp_discover
Magi> PC1 ipconfig

Magi> NET dns_server start 10.10.10.1 53
Magi> NET dns_server add www.magi.com 10.10.10.2 600
Magi> NET dns_server list
Magi> PC1 dns_query www.magi.com

Magi> WEB http_server start index.html topologies/web_root
Magi> PC1 http_get http://www.magi.com/index.html
Magi> WEB http_server stop
```

HTTP server menyajikan file statis dari `topologies/web_root`. File default adalah `topologies/web_root/index.html`.

### Bonus Milestone 5

```text
Magi> visualize topology.svg
Magi> R1 acl add deny 10.10.10.0/24 10.10.20.0/24 icmp
Magi> R1 acl show
Magi> R1 nat inside 1
Magi> R1 nat outside 2
Magi> R1 nat show
Magi> R1 rip update
Magi> R1 rip show
```

Catatan `visualize`: pastikan Graphviz sudah terpasang dan `dot -V` bisa dijalankan dari terminal.

## Command Reference

| Kategori | Command |
|----------|---------|
| Bantuan | `help`, `help host`, `help switch`, `help router`, `version`, `clear`, `exit`, `quit` |
| Topologi | `create <host\|router\|switch> <name> [args]`, `delete <device>`, `link <a> <b> [delay_ms] [mtu]`, `unlink <a> <b>`, `topology`, `show <topology\|hosts\|switches\|routers\|links\|applications>`, `save [file]`, `load [file]`, `visualize [file.svg\|file.png]` |
| Host L2/L3 | `<host> ipconfig [ip/cidr] [gateway]`, `<host> arp`, `<host> arp -d`, `<host> arping <ip>`, `<host> ping <ip> [count] [ttl]`, `<host> traceroute <ip> [max_hops]`, `<host> show interface` |
| Host L4 | `<host> udp_listen <port>`, `<host> udp_send <ip> <port> <data>`, `<host> udp_read <port>`, `<host> tcp_listen <port>`, `<host> tcp_connect <ip> <port>`, `<host> tcp_send <ip> <port> <data>`, `<host> tcp_send_ooo <ip> <port> <a> <b>`, `<host> tcp_read <ip> <port> [max]`, `<host> tcp_close <ip> <port>`, `<host> sockets` |
| Host L7 | `<host> dhcp_discover`, `<host> dhcp_poll [max]`, `<host> dhcp_server <start\|stop\|poll> ...`, `<host> dns_config <ip> [port]`, `<host> dns_query <name>`, `<host> dns_server <start\|stop\|poll\|add\|remove\|list> ...`, `<host> http_get <url>`, `<host> http_server <start\|stop\|poll> ...` |
| Switch | `<switch> mac`, `<switch> mac -d`, `<switch> vlan <port> access <vlan_id>`, `<switch> vlan <port> trunk`, `<switch> show vlan`, `<switch> show mac`, `<switch> show interfaces` |
| Router | `<router> route`, `<router> show ip route`, `<router> show ip interface brief`, `<router> show interface[s]`, `<router> arp`, `<router> arp -d`, `<router> ip address <port> <ip/cidr> [vlan]`, `<router> ip address remove <port>`, `<router> acl <add\|show\|clear> ...`, `<router> nat <inside\|outside\|show> ...`, `<router> rip <show\|update>` |

## Catatan Implementasi

- Semua protokol inti dibangun di user-space tanpa socket/networking API OS.
- `MagiSocket` menjadi wrapper L7 untuk TCP dan UDP internal simulator.
- ARP cache, MAC table, routing table, DNS cache, NAT/PAT table, dan receive buffer berada di memori simulator.
- TCP menolak/menunda pengiriman PSH sebelum koneksi mencapai `ESTABLISHED`.
- ACL dievaluasi berurutan; rule pertama yang cocok menentukan `permit` atau `deny`.
- NAT/PAT berjalan untuk TCP/UDP dari interface `inside` ke `outside` dan arah balasannya.
- Fragmentation terjadi saat payload IPv4 melewati link dengan MTU kecil, lalu dirakit kembali di host tujuan.
- RIP dapat dipicu manual dengan `rip update` dan juga dipanggil otomatis pada perubahan link/interface tertentu.

## Struktur Repository

```text
.
├── Makefile
├── README.md
├── topology.json
├── topologies
│   ├── topology_m0.json
│   ├── topology_m1.json
│   ├── topology_m2.json
│   ├── topology_m3.json
│   ├── topology_m4.json
│   └── web_root
│       └── index.html
├── include
│   ├── cli.hpp
│   ├── core
│   ├── layer2
│   ├── layer3
│   │   ├── acl.hpp
│   │   ├── ip_fragment.hpp
│   │   ├── nat.hpp
│   │   └── rip.hpp
│   ├── layer4
│   ├── layer7
│   └── lib
│       └── json.hpp
├── src
│   ├── cli.cpp
│   ├── main.cpp
│   ├── core
│   ├── layer2
│   ├── layer3
│   ├── layer4
│   └── layer7
├── gui
│   ├── main.py
│   ├── requirements.txt
│   ├── assets
│   ├── backend
│   ├── model
│   └── widgets
└── bin
    └── .gitkeep
```

`build/<platform>/` dan `bin/<platform>/` dibuat otomatis oleh `make` dan tidak disimpan sebagai source utama.

## Status Milestone

| Milestone | Status | Ringkasan |
|-----------|--------|-----------|
| M0 | Selesai | Core simulator, CLI dasar, topologi JSON, node/interface/link |
| M1 | Selesai | Ethernet, ARP, switch, MAC table, VLAN-aware forwarding |
| M2 | Selesai | IPv4, ICMP, router, routing table, LPM, inter-VLAN routing |
| M3 | Selesai | TCP/UDP, checksum pseudo-header, TCP state machine, receive buffer, teardown |
| M4 | Selesai | `MagiSocket`, DHCP, DNS, HTTP |
| M5 | Parsial/Bonus | Visualizer, fragmentation, ACL, NAT/PAT, RIPv2, GUI |

## Pembagian Tugas

### Milestone 0-3

| Anggota | NIM | Kontribusi Utama |
|---------|-----|------------------|
| Tengku Naufal Saqib | 13524012 | CLI, integrasi command, load/save topologi, skenario uji, command L3/L4 |
| Yusuf Faishal Listyardi | 13524014 | `Interface`, `Link`, `Host`, ARP, ICMP echo/traceroute, demux TCP/UDP di host |
| A. Fawwaz Azam Wicaksono | 13524070 | `Node`, `Switch`, VLAN, MAC table, `Router`, routing table, LPM, TCP state machine |
| Fayyaz Akmal Lauda | 13524076 | `Packet`, Ethernet/ARP/IPv4/ICMP/TCP/UDP serialization, checksum, receive buffer |

### Milestone 4

| Anggota | NIM | Kontribusi Utama |
|---------|-----|------------------|
| Tengku Naufal Saqib | 13524012 | `MagiSocket` TCP, DNS client/cache, CLI L7, `topology_m4.json`, service tick integration |
| Yusuf Faishal Listyardi | 13524014 | `MagiSocket` UDP, DHCP message, DHCP server/client, lease binding, DHCP DNS config hook |
| A. Fawwaz Azam Wicaksono | 13524070 | HTTP server/client, request/response parser, static file serving, TCP teardown HTTP |
| Fayyaz Akmal Lauda | 13524076 | DNS server, zone record handling, DNS response/NXDOMAIN path, integration test DHCP-DNS-HTTP |

### Milestone 5 Bonus

| Anggota | NIM | Kontribusi Utama |
|---------|-----|------------------|
| Tengku Naufal Saqib | 13524012 | GUI PyQt5 |
| Yusuf Faishal Listyardi | 13524014 | RIPv2 dan topology visualizer |
| A. Fawwaz Azam Wicaksono | 13524070 | NAT/PAT dan ACL firewall |
| Fayyaz Akmal Lauda | 13524076 | IP fragmentation dan reassembly |

## GUI Bonus

GUI PyQt5 tersedia di folder `gui/` sebagai dashboard lokal di atas simulator CLI.

```bash
pip install -r gui/requirements.txt
python -m gui.main
```

CLI tetap menjadi entry point utama yang diwajibkan spesifikasi.
