# MAGI System: OSI Layer Network Simulator

Simulator jaringan berbasis CLI untuk tugas besar IF2230 Jaringan Komputer.
Dibangun dari nol menggunakan **C++17** tanpa API jaringan bawaan OS.

> Release ini mencakup **Milestone 3: Transport Layer (TCP State Machine, UDP, Pseudo-Header Checksum, Receive Buffer)** di atas pondasi Milestone 0-2 (Data Link, ARP, IPv4, ICMP, Routing).

## Prerequisites

- C++ compiler dengan dukungan C++17, misalnya `g++`
- `make`
- Windows PowerShell, Linux shell, Git Bash, MSYS2, atau environment lain yang bisa menjalankan `make`.

## Cara Menjalankan

```bash
make run       # Build lalu jalankan simulator sesuai platform
make all       # Build saja
make clean     # Hapus hasil build platform aktif
make clean-all # Hapus hasil build semua platform
make rebuild   # Build ulang dari awal
```

Output build dipisah per platform agar hasil kompilasi Windows dan Linux tidak saling bertabrakan:

| Platform | Object files | Executable |
|----------|--------------|------------|
| Windows | `build/windows/` | `bin/windows/magi_system.exe` |
| Linux   | `build/linux/` | `bin/linux/magi_system` |

Program akan masuk ke prompt interaktif:

```text
Magi>
```

`save` dan `load` menggunakan `topology.json` di root sebagai file default jika nama file tidak diberikan. Untuk rilis ini, `topology.json` adalah skenario default Milestone 3.

Untuk memuat skenario default Milestone 3:

```text
Magi> load
```

Snapshot topologi per milestone disimpan di folder `topologies/`:

```text
Magi> load topologies/topology_m0.json
Magi> load topologies/topology_m1.json
Magi> load topologies/topology_m2.json
Magi> load topologies/topology_m3.json
```

Jika ingin langsung memuat topologi saat start:

Windows:

```powershell
make all
.\bin\windows\magi_system.exe topology.json
```

Linux:

```bash
make all
./bin/linux/magi_system topology.json
```

## Topologi Default

`topology.json` (M3) berisi skenario Inter-VLAN routing dengan listener TCP/UDP default:

- 4 host: `H1`/`H2` di subnet `10.10.10.0/24` (VLAN 10), `H3`/`H4` di subnet `10.10.20.0/24` (VLAN 20)
- 1 switch `SW1` dengan trunk port `8` ke router
- 1 router `R1` dengan dua sub-interface trunk: `10.10.10.254/24` (VLAN 10) dan `10.10.20.254/24` (VLAN 20)
- Routing antar VLAN dilakukan oleh `R1` lewat Longest Prefix Match terhadap directly-connected routes
- Listener TCP/UDP otomatis aktif dari seksi `applications`

`topologies/topology_m3.json` adalah salinan skenario M3 dengan seksi `applications` - daftar
listener default (TCP/UDP) yang otomatis aktif setelah `load`:

| Host | Protocol | Port  | Catatan                                    |
|------|----------|-------|--------------------------------------------|
| H1   | tcp      | 80    | Listener TCP same-subnet                   |
| H3   | tcp      | 8080  | Listener TCP inter-VLAN                    |
| H1   | udp      | 5000  | UDP listener (datagram one-shot)           |
| H4   | udp      | 5300  | UDP listener inter-VLAN                    |

Contoh pengujian Milestone 2 (Layer 3):

```text
Magi> load topologies/topology_m2.json
Magi> R1 show ip interface brief        # IP/CIDR per port
Magi> R1 route                          # Routing table + LPM
Magi> H1 ping 10.10.10.2 1              # Same-VLAN ping
Magi> H1 ping 10.10.20.1 1              # Inter-VLAN ping (lewat R1)
Magi> H1 traceroute 10.10.20.1          # Hop-by-hop: 10.10.10.254 -> 10.10.20.1
Magi> H1 ping 192.168.99.5 1            # ICMP Destination Unreachable dari R1
Magi> H1 ping 10.10.20.1 1 1            # TTL=1 -> ICMP Time Exceeded dari R1
Magi> R1 arp                            # ARP cache router
```

Contoh pengujian Milestone 3 (Layer 4):

```text
Magi> load topologies/topology_m3.json
Magi> show applications                 # listener default per host

# Skenario A - Same-subnet TCP (handshake + PSH + teardown)
Magi> H2 tcp_connect 10.10.10.1 80      # SYN -> SYN-ACK -> ACK
Magi> H2 tcp_send 10.10.10.1 80 GET-/   # PSH data (hanya valid setelah ESTABLISHED)
Magi> H1 tcp_read 10.10.10.2 49152      # baca receive buffer server
Magi> H2 tcp_send_ooo 10.10.10.1 80 HEL LO   # kirim PSH out-of-order; terbaca "HELLO"
Magi> H1 tcp_read 10.10.10.2 49152
Magi> H2 tcp_close 10.10.10.1 80        # FIN -> ACK
Magi> H1 tcp_close 10.10.10.2 49152     # FIN -> ACK (4-way selesai)
Magi> H1 sockets                        # child CLOSED dibersihkan, listener tetap aktif
Magi> H2 tcp_connect 10.10.10.1 80      # socket CLOSED lama sudah dibersihkan, reconnect bisa
Magi> H2 sockets                        # koneksi baru ESTABLISHED

# Skenario B - Inter-VLAN TCP (lewat R1)
Magi> load topologies/topology_m3.json
Magi> H2 tcp_connect 10.10.20.1 8080
Magi> H2 tcp_send 10.10.20.1 8080 hello-from-h2
Magi> H2 tcp_close 10.10.20.1 8080
Magi> H3 tcp_close 10.10.10.2 49152

# Skenario C - UDP one-shot inter-VLAN
Magi> load topologies/topology_m3.json
Magi> H2 udp_send 10.10.20.2 5300 ping-via-router
Magi> H4 udp_read 5300

# Skenario D - Error handling (CLI tidak crash)
Magi> load topologies/topology_m3.json
Magi> H2 tcp_send 1.2.3.4 99 hello      # warning, bukan exit
Magi> H2 tcp_connect 10.10.20.1 99      # SYN tanpa listener -> tidak ESTABLISHED
```

## Arsip Topologi

Selain `topology.json` sebagai default rilis aktif, repository menyimpan snapshot topologi milestone di `topologies/`:

| File | Fungsi |
|------|--------|
| `topologies/topology_m0.json` | Snapshot topologi default pada rilis v0.0.1 untuk validasi load/save JSON dan struktur node/link awal. |
| `topologies/topology_m1.json` | Skenario Milestone 1 untuk regresi Ethernet, ARP, switching, MAC table, dan VLAN trunk/access. |
| `topologies/topology_m2.json` | Salinan skenario default Milestone 2 untuk arsip rilis dan regresi L3. |
| `topologies/topology_m3.json` | Skenario Milestone 3: 4 host + R1 inter-VLAN + seksi `applications` (listener TCP/UDP default). |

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
show <topology|hosts|switches|routers|links|applications>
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

<host> udp_listen <port>
<host> udp_send <ip> <port> <data>
<host> udp_read <port>
<host> tcp_listen <port>
<host> tcp_connect <ip> <port>
<host> tcp_send <ip> <port> <data>
<host> tcp_send_ooo <ip> <port> <first> <second>
<host> tcp_read <ip> <port> [max_bytes]
<host> tcp_close <ip> <port>
<host> sockets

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

Command Layer 7 (HTTP/DHCP/DNS) belum menjadi target Milestone 3.

## Struktur Repository

```text
.
|-- Makefile
|-- README.md
|-- topology.json
|-- topologies/
|   |-- topology_m0.json
|   |-- topology_m1.json
|   |-- topology_m2.json
|   `-- topology_m3.json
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
|   |-- layer4/
|   |   |-- receive_buffer.hpp
|   |   |-- tcp.hpp
|   |   |-- tcp_socket.hpp
|   |   `-- udp.hpp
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
|   |-- layer3/
|   |   |-- icmp.cpp
|   |   |-- ipv4.cpp
|   |   `-- router.cpp
|   `-- layer4/
|       |-- receive_buffer.cpp
|       |-- tcp.cpp
|       |-- tcp_socket.cpp
|       `-- udp.cpp
`-- bin/
    `-- .gitkeep
```

Direktori `build/<platform>/` dan `bin/<platform>/` dibuat otomatis oleh `make` dan tidak disimpan ke git.

## Status Milestone

- [x] **Milestone 0** - `Packet`, `Node`, `Interface`, `Link`, `Topology`, CLI dasar, load/save JSON
- [x] **Milestone 1** - Ethernet frame, ARP, Host L2, Switch, MAC table, VLAN-aware forwarding
- [x] **Milestone 2** - IPv4, ICMP, Router + Routing Table, Longest Prefix Match, TTL decrement + IPv4 Header Checksum, Inter-VLAN routing via trunk sub-interface
- [x] **Milestone 3** - TCP/UDP, pseudo-header checksum, strict TCP state machine, receive buffer reassembly, 4-way teardown, dan cleanup socket `CLOSED`
- [ ] **Milestone 4** - MagiSocket, DHCP, DNS, HTTP
- [ ] **Milestone 5** - Bonus (Visualizer, NAT, ACL, RIPv2, Concurrent Engine)

## Pembagian Tugas

Untuk rilis M3, pembagian tugas disusun sebagai fondasi sebelumnya (M0-M2) dan kontribusi spesifik M3. Format ini menjaga README tetap ringkas, tetapi bagian yang dinilai pada rilis ini tetap terlihat detail.

### Milestone 0-2: Fondasi Simulator
| Anggota | NIM | Tanggung Jawab |
|---------|-----|----------------|
| Tengku Naufal Saqib | 13524012 | CLI dasar sampai L3, integrasi end-to-end, command `ping`/`traceroute`/inspeksi router, dan load/save topologi |
| Yusuf Faishal Listyardi | 13524014 | `Interface`, `Link`, `Host`, ARP queue, IP send via gateway, ICMP echo handler, traceroute probe, dan RTT |
| A. Fawwaz Azam Wicaksono | 13524070 | `Node`, `Switch`, MAC table, VLAN-aware forwarding, `Router`, routing table, LPM, dan Inter-VLAN routing |
| Fayyaz Akmal Lauda | 13524076 | `Packet`, `EthernetFrame`, `ARPPacket`, `IPv4Packet`, `ICMPMessage`, checksum IPv4, dan checksum ICMP |

### Milestone 3: Transport Layer
| Anggota | NIM | Tanggung Jawab |
|---------|-----|----------------|
| Tengku Naufal Saqib | 13524012 | CLI L4, command `udp_*`/`tcp_*`, command demo `tcp_read` dan `tcp_send_ooo`, integrasi end-to-end, serta loader/saver `applications` di topology JSON |
| Yusuf Faishal Listyardi | 13524014 | Ekstensi Host ke L4: port demux TCP/UDP, socket table 4-tuple/2-tuple, ephemeral port `49152-65535`, encapsulation/decapsulation UDP, cleanup socket `CLOSED`, dan glue Host ke `TCPSocket` |
| A. Fawwaz Azam Wicaksono | 13524070 | `TCPSocket` state machine: strict 3-way handshake, 4-way teardown, ISN acak, PSH sebelum `ESTABLISHED` queue/reject, logging transisi state, dan pengiriman PSH out-of-order untuk demo receive buffer |
| Fayyaz Akmal Lauda | 13524076 | `TCPSegment`, `UDPDatagram`, pseudo-header checksum TCP/UDP, dan `ReceiveBuffer` untuk reassembly segmen out-of-order |
