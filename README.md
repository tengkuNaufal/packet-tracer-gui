# MAGI System: OSI Layer Network Simulator

Simulator jaringan berbasis CLI untuk tugas besar IF2230 Jaringan Komputer.
Dibangun dari nol menggunakan **C++17** tanpa API jaringan bawaan OS.

> Release ini adalah **rilis final Milestone 4: Socket API & Application Layer (MagiSocket, DHCP DORA, DNS, HTTP)** di atas pondasi Milestone 0-3 (Data Link, ARP, IPv4, ICMP, Routing, TCP/UDP).

## Prerequisites

- C++ compiler dengan dukungan C++17, misalnya `g++`
- `make`
- Graphviz (`dot`) untuk command bonus `visualize`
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

Snapshot topologi per milestone disimpan di folder `topologies/`:

```text
Magi> load topologies/topology_m0.json
Magi> load topologies/topology_m1.json
Magi> load topologies/topology_m2.json
Magi> load topologies/topology_m3.json
Magi> load topologies/topology_m4.json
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

Contoh pengujian Milestone 4 (Layer 7):

`topologies/topology_m4.json` menyiapkan 1 subnet `10.10.10.0/24` dengan
`NET` (DHCP + DNS server), `WEB` (HTTP server), serta dua klien `PC1`/`PC2`
yang belum memiliki IP statis. Semua dihubungkan ke `SW1` (semua port access
VLAN 10) sehingga skenario DORA + DNS + HTTP dapat dijalankan tanpa router.

CLI otomatis menjalankan _service tick_ pada setiap host yang punya server
(DHCP/DNS/HTTP) setelah tiap command, sehingga alur seperti DORA,
DNS resolve, dan HTTP GET selesai dalam satu perintah saja. Lihat juga
`DNSClient`/`HTTPClient` yang memanggil `runServiceTick()` di antara
`send()` dan `recv()` agar peer server dapat melayani permintaan secara
sinkron.

```text
Magi> load topologies/topology_m4.json

# Skenario A - DHCP DORA (Discover -> Offer -> Request -> Ack)
Magi> NET dhcp_server start 10.10.10.100 10.10.10.200 255.255.255.0 10.10.10.1 10.10.10.1 3600
Magi> PC1 dhcp_discover            # DORA jalan otomatis lewat service tick
Magi> PC1 ipconfig                 # IP, gateway, dan DNS server sudah ter-set

# Skenario B - DNS resolution (UDP port 53, label-encoded)
Magi> NET dns_server start 10.10.10.1 53
Magi> NET dns_server add www.magi.com    10.10.10.2 600
Magi> NET dns_server add www.internet.com 10.10.10.2 600
Magi> NET dns_server list                # Zone records
Magi> PC1 dns_query www.magi.com         # cache miss -> query -> NOERROR
Magi> PC1 dns_query www.unknown.com      # NXDOMAIN, CLI tidak crash
Magi> PC1 dns_query www.magi.com         # cache hit (TTL aware)

# Skenario C - HTTP GET end-to-end (DNS + TCP 3-way handshake + GET + 4-way teardown)
Magi> WEB http_server start index.html topologies/web_root
Magi> PC1 http_get http://www.magi.com/index.html
Magi> WEB http_server stop

# Skenario D - DHCP + DNS + HTTP digabung dalam satu sesi
Magi> load topologies/topology_m4.json
Magi> NET dhcp_server start 10.10.10.100 10.10.10.200 255.255.255.0 10.10.10.1 10.10.10.1 3600
Magi> NET dns_server start 10.10.10.1 53
Magi> NET dns_server add www.internet.com 10.10.10.2 600
Magi> WEB http_server start index.html topologies/web_root
Magi> PC1 dhcp_discover                          # otomatis set IP + DNS
Magi> PC1 http_get http://www.internet.com/      # DNS + handshake + GET dalam satu command

# Skenario E - Error handling Layer 7 (CLI tidak crash)
Magi> PC2 dns_query www.magi.com                 # error: DNS belum dikonfigurasi
Magi> PC2 dns_config 10.10.10.1
Magi> PC2 http_get http://does-not-exist.tld/    # DNS NXDOMAIN -> pesan error
Magi> WEB http_server stop
Magi> PC1 http_get http://www.internet.com/      # connection reset (server mati)
```

Catatan: HTTP server menyajikan file statis dari `webRoot` (default
`topologies/web_root`). File `topologies/web_root/index.html` sudah
disediakan sebagai resource demo. Tambahkan file lain (mis. `magi.html`)
untuk menguji path lain via `http_get`.

## Arsip Topologi

Selain `topology.json` sebagai default rilis aktif, repository menyimpan snapshot topologi milestone di `topologies/`:

| File | Fungsi |
|------|--------|
| `topologies/topology_m0.json` | Snapshot topologi default pada rilis v0.0.1 untuk validasi load/save JSON dan struktur node/link awal. |
| `topologies/topology_m1.json` | Skenario Milestone 1 untuk regresi Ethernet, ARP, switching, MAC table, dan VLAN trunk/access. |
| `topologies/topology_m2.json` | Salinan skenario default Milestone 2 untuk arsip rilis dan regresi L3. |
| `topologies/topology_m3.json` | Skenario Milestone 3: 4 host + R1 inter-VLAN + seksi `applications` (listener TCP/UDP default). |
| `topologies/topology_m4.json` | Skenario Milestone 4: 4 host (NET / WEB / PC1 / PC2) di satu VLAN, siap untuk demo DHCP DORA + DNS + HTTP. |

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

create <host|router|switch> <name> [args]
delete <device>
link <device1> <device2> [delay_ms]
unlink <device1> <device2>
topology
show <topology|hosts|switches|routers|links|applications>
visualize [filename.svg|.png]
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

<host> dhcp_discover
<host> dhcp_poll [max_datagrams]
<host> dhcp_server start <start_ip> <end_ip> <mask> <gateway> <dns> [lease_seconds]
<host> dhcp_server stop
<host> dhcp_server poll [max_datagrams]

<host> dns_config <ip> [port]
<host> dns_query <hostname>
<host> dns_server start [ip] [port]
<host> dns_server stop
<host> dns_server poll [max_datagrams]
<host> dns_server add <hostname> <ip> [ttl_seconds]
<host> dns_server remove <hostname>
<host> dns_server list

<host> http_get <url>
<host> http_server start [file] [web_root]
<host> http_server stop
<host> http_server poll [max_accepts]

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

Catatan Manajemen Topologi Dinamis:

- `create host <name> [ip/cidr] [gateway]` membuat host baru, dengan konfigurasi IP opsional.
- `create switch <name> [num_ports]` membuat switch baru; default jumlah port adalah 24.
- `create router <name> [args]` membuat router baru. Interface dan route router tetap dapat dimuat dari JSON topologi.
- `delete <device>` menghapus host, switch, atau router beserta link yang tersambung.
- `link <device1> <device2> [delay_ms]` otomatis memilih interface kosong pertama. Format eksplisit `device:port` tetap didukung jika perlu memilih port tertentu.

Catatan Layer 7:

- Semua protokol L7 dibangun di atas `MagiSocket` (`AF_INET`, `SOCK_STREAM`/`SOCK_DGRAM`) sehingga tidak ada bypass langsung ke `TCPSocket`/`UDPDatagram`.
- DHCP server mendengar di UDP `67` dan klien di UDP `68`; alur DORA menggunakan broadcast `255.255.255.255` (DST MAC `FF:FF:FF:FF:FF:FF`).
- DNS server mendengar di UDP `53` dan tetap menggunakan listener tunggal yang sama untuk balasan agar source port tetap `53`.
- HTTP server mendengar di TCP `80` (`http_server start`) dan melakukan teardown mandiri (`conn.close()`) setelah mengirim response sesuai spec.
- `dns_config`/DHCP-ACK akan otomatis mengisi resolver pada host klien sehingga `http_get` dapat memanggil DNS.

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
|   |-- topology_m3.json
|   |-- topology_m4.json
|   `-- web_root/
|       `-- index.html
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
|   |-- layer7/
|   |   |-- dhcp_client.hpp
|   |   |-- dhcp_message.hpp
|   |   |-- dhcp_server.hpp
|   |   |-- dns_client.hpp
|   |   |-- dns_message.hpp
|   |   |-- dns_server.hpp
|   |   |-- http_client.hpp
|   |   |-- http_message.hpp
|   |   |-- http_server.hpp
|   |   `-- magi_socket.hpp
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
|   |-- layer4/
|   |   |-- receive_buffer.cpp
|   |   |-- tcp.cpp
|   |   |-- tcp_socket.cpp
|   |   `-- udp.cpp
|   `-- layer7/
|       |-- dhcp_client.cpp
|       |-- dhcp_message.cpp
|       |-- dhcp_server.cpp
|       |-- dns_client.cpp
|       |-- dns_message.cpp
|       |-- dns_server.cpp
|       |-- http_client.cpp
|       |-- http_message.cpp
|       |-- http_server.cpp
|       `-- magi_socket.cpp
`-- bin/
    `-- .gitkeep
```

Direktori `build/<platform>/` dan `bin/<platform>/` dibuat otomatis oleh `make` dan tidak disimpan ke git.

## Status Milestone

- [x] **Milestone 0** - `Packet`, `Node`, `Interface`, `Link`, `Topology`, CLI dasar, load/save JSON
- [x] **Milestone 1** - Ethernet frame, ARP, Host L2, Switch, MAC table, VLAN-aware forwarding
- [x] **Milestone 2** - IPv4, ICMP, Router + Routing Table, Longest Prefix Match, TTL decrement + IPv4 Header Checksum, Inter-VLAN routing via trunk sub-interface
- [x] **Milestone 3** - TCP/UDP, pseudo-header checksum, strict TCP state machine, receive buffer reassembly, 4-way teardown, dan cleanup socket `CLOSED`
- [x] **Milestone 4** - `MagiSocket` (`AF_INET`, `SOCK_STREAM`/`SOCK_DGRAM`), DHCP (DORA penuh + lease), DNS (resolver + zone + cache TTL), HTTP (server statis + client GET dengan teardown mandiri)
- [ ] **Milestone 5** - Bonus (Visualizer, NAT, ACL, RIPv2, Concurrent Engine)

## Pembagian Tugas

Untuk rilis final M4, pembagian tugas disusun sebagai fondasi sebelumnya (M0-M3) dan kontribusi spesifik M4. Format ini menjaga README tetap ringkas, tetapi bagian yang dinilai pada rilis ini tetap terlihat detail.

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

### Milestone 4: Socket API & Application Layer
| Anggota | NIM | Tanggung Jawab |
|---------|-----|----------------|
| Tengku Naufal Saqib | 13524012 | `MagiSocket` TCP path (`bind`/`listen`/`accept`/`connect`/`send`/`recv`/`close`), `DNSClient` resolver + cache TTL, `DNSMessage` format wire (label-encoded QNAME, header/question/answer), CLI L7 (`http_get`, `http_server`, `dns_*`, `dns_query`, `dns_config`), `topology_m4.json`, service-tick hook untuk DORA/DNS/HTTP end-to-end |
| Yusuf Faishal Listyardi | 13524014 | `MagiSocket` UDP path (`bind`/`sendTo`/`recvFrom`) termasuk broadcast `255.255.255.255`, `DHCPMessage` (op/htype/xid/yiaddr/chaddr/options 53/54/55/1/3/6/51), `DHCPServer` (lease pool, listener `:67`) dan `DHCPClient` state machine `INIT -> SELECTING -> REQUESTING -> BOUND`, hook DHCP-ACK ke `setDnsServer` host |
| A. Fawwaz Azam Wicaksono | 13524070 | `HTTPServer` (bind `:80`, `accept` loop, parser request, static file serving dari `web_root`, teardown mandiri), `HTTPClient` (`http_get`, build request `GET / HTTP/1.1`, integrasi `dns_client.resolve`, parser response + status line), helper `HTTPMessage` (parse URL, builder request/response, percent-decode path), serta resource demo `topologies/web_root/index.html` |
| Fayyaz Akmal Lauda | 13524076 | `DNSServer` (zone in-memory, listener UDP `:53` long-lived, `recvFrom` -> `handleDatagram` -> `responseFor`/`nxdomainFor` -> `sendTo` lewat listener), `DNSCache` (TTL-aware) pada Host yang dipakai resolver Naufal, dan skenario integration tests end-to-end DHCP -> DNS -> HTTP pada `topology_m4.json` |
