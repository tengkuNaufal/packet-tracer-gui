# MAGI System: OSI Layer Network Simulator

Simulator jaringan berbasis CLI untuk tugas besar IF2230 Jaringan Komputer.
Dibangun dari nol menggunakan **C++17** tanpa API jaringan bawaan OS.

> Release ini mencakup **Milestone 3: Transport Layer (TCP State Machine, UDP, Pseudo-Header Checksum, Receive Buffer)** di atas pondasi Milestone 0-2 (Data Link, ARP, IPv4, ICMP, Routing).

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
Magi> load topologies/topology_m3.json
```

Jika ingin langsung memuat topologi saat start:

```bash
make all
./bin/magi_system topology.json
```

## Topologi Default

`topology.json` (M2) berisi skenario Inter-VLAN routing:

- 4 host: `H1`/`H2` di subnet `10.10.10.0/24` (VLAN 10), `H3`/`H4` di subnet `10.10.20.0/24` (VLAN 20)
- 1 switch `SW1` dengan trunk port `8` ke router
- 1 router `R1` dengan dua sub-interface trunk: `10.10.10.254/24` (VLAN 10) dan `10.10.20.254/24` (VLAN 20)
- Routing antar VLAN dilakukan oleh `R1` lewat Longest Prefix Match terhadap directly-connected routes
- Tidak ada route ke `192.168.99.0/24` - sengaja untuk menguji **Destination Unreachable**

`topologies/topology_m3.json` memperluas topologi yang sama dengan seksi `applications` — daftar
listener default (TCP/UDP) yang otomatis aktif setelah `load`:

| Host | Protocol | Port  | Catatan                                    |
|------|----------|-------|--------------------------------------------|
| H1   | tcp      | 80    | Web server tiruan (target `tcp_connect`)   |
| H3   | tcp      | 8080  | Listener TCP inter-VLAN                    |
| H1   | udp      | 5000  | UDP listener (datagram one-shot)           |
| H4   | udp      | 5300  | UDP listener inter-VLAN                    |

Contoh pengujian Milestone 2 (Layer 3):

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

Contoh pengujian Milestone 3 (Layer 4):

```text
Magi> load topologies/topology_m3.json
Magi> show applications                 # listener default per host

# Skenario A — Same-subnet TCP (handshake + PSH + teardown)
Magi> H2 tcp_connect 10.10.10.1 80      # SYN -> SYN-ACK -> ACK
Magi> H2 tcp_send 10.10.10.1 80 GET-/   # PSH data (hanya valid setelah ESTABLISHED)
Magi> H1 tcp_read 10.10.10.2 49152      # baca receive buffer server
Magi> H2 tcp_send_ooo 10.10.10.1 80 HEL LO   # kirim PSH out-of-order; terbaca "HELLO"
Magi> H1 tcp_read 10.10.10.2 49152
Magi> H2 tcp_close 10.10.10.1 80        # FIN -> ACK
Magi> H1 tcp_close 10.10.10.2 49152     # FIN -> ACK (4-way selesai)
Magi> H2 tcp_connect 10.10.10.1 80      # socket CLOSED lama sudah dibersihkan, reconnect bisa
Magi> H1 sockets                        # state: CLOSED / LISTEN

# Skenario B — Inter-VLAN TCP (lewat R1)
Magi> H2 tcp_connect 10.10.20.1 8080
Magi> H2 tcp_send 10.10.20.1 8080 hello-from-h2
Magi> H2 tcp_close 10.10.20.1 8080
Magi> H3 tcp_close 10.10.10.2 49152

# Skenario C — UDP one-shot inter-VLAN
Magi> H2 udp_send 10.10.20.2 5300 ping-via-router
Magi> H4 udp_read 5300

# Skenario D — Error handling (CLI tidak crash)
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

## Status Milestone

- [x] **Milestone 0** - `Packet`, `Node`, `Interface`, `Link`, `Topology`, CLI dasar, load/save JSON
- [x] **Milestone 1** - Ethernet frame, ARP, Host L2, Switch, MAC table, VLAN-aware forwarding
- [x] **Milestone 2** - IPv4, ICMP, Router + Routing Table, Longest Prefix Match, TTL decrement + IPv4 Header Checksum, Inter-VLAN routing via trunk sub-interface
- [x] **Milestone 3** - TCP state machine, UDP, receive buffer, teardown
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

### Milestone 3
| Anggota | NIM | Tanggung Jawab |
|---------|-----|----------------|
| Tengku Naufal Saqib | 13524012 | CLI L4 + integrasi end-to-end + loader/saver `applications` di topology JSON |
| Yusuf Faishal Listyardi | 13524014 | Ekstensi Host ke L4: port demux (TCP/UDP), socket table 4-tuple/2-tuple, ephemeral port (49152-65535), encapsulation/decapsulation UDP, glue Host ↔ TCPSocket |
| A. Fawwaz Azam Wicaksono | 13524070 | `TCPSocket` State Machine: Strict 3-Way Handshake, 4-Way Teardown, ISN acak, PSH-before-ESTABLISHED queue/reject, logging transisi state |
| Fayyaz Akmal Lauda | 13524076 | `TCPSegment`, `UDPDatagram`, Pseudo-Header Checksum (TCP & UDP), `ReceiveBuffer` reassembly out-of-order |
