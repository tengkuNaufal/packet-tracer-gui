#include "layer2/host.hpp"

#include "core/interface.hpp"
#include "layer2/arp.hpp"
#include "layer2/ethernet.hpp"
#include "layer3/icmp.hpp"
#include "layer3/ip_fragment.hpp"
#include "layer3/ipv4.hpp"
#include "layer4/tcp.hpp"
#include "layer4/udp.hpp"
#include "layer7/dhcp_client.hpp"
#include "layer7/dhcp_server.hpp"
#include "layer7/dns_client.hpp"
#include "layer7/dns_server.hpp"
#include "layer7/http_client.hpp"
#include "layer7/http_server.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace magi {

namespace {

std::string stripCidr(const std::string& ipAddress) {
    auto slash = ipAddress.find('/');
    return slash == std::string::npos ? ipAddress : ipAddress.substr(0, slash);
}

bool isLimitedBroadcastIp(const std::string& ipAddress) {
    return stripCidr(ipAddress) == "255.255.255.255";
}

std::string displayIpOrZero(const std::string& ipAddress) {
    return ipAddress.empty() ? "0.0.0.0" : ipAddress;
}

std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

std::array<int, 4> parseIPv4Address(const std::string& value) {
    std::array<int, 4> octets{};
    std::istringstream stream(stripCidr(value));
    std::string token;

    for (int i = 0; i < 4; ++i) {
        if (!std::getline(stream, token, '.')) {
            throw std::invalid_argument("Invalid IPv4 address: " + value);
        }

        std::size_t consumed = 0;
        int octet = std::stoi(token, &consumed);
        if (consumed != token.size() || octet < 0 || octet > 255) {
            throw std::invalid_argument("Invalid IPv4 address: " + value);
        }

        octets[i] = octet;
    }

    if (std::getline(stream, token, '.')) {
        throw std::invalid_argument("Invalid IPv4 address: " + value);
    }

    return octets;
}

std::uint32_t ipToUint32(const std::string& ipAddress) {
    auto octets = parseIPv4Address(ipAddress);
    return (static_cast<std::uint32_t>(octets[0]) << 24) |
           (static_cast<std::uint32_t>(octets[1]) << 16) |
           (static_cast<std::uint32_t>(octets[2]) << 8) |
           static_cast<std::uint32_t>(octets[3]);
}

std::uint32_t prefixMask(int prefixLen) {
    if (prefixLen <= 0) {
        return 0;
    }

    if (prefixLen >= 32) {
        return 0xFFFFFFFFu;
    }

    return 0xFFFFFFFFu << (32 - prefixLen);
}

ByteBuffer makePingPayload() {
    ByteBuffer payload(32);
    const std::string pattern = "MAGI-PING";
    for (std::size_t i = 0; i < payload.size(); ++i) {
        payload[i] = static_cast<std::uint8_t>(pattern[i % pattern.size()]);
    }
    return payload;
}

std::string icmpTypeName(IcmpObservationType type) {
    switch (type) {
        case IcmpObservationType::EchoReply:
            return "Echo Reply";
        case IcmpObservationType::TimeExceeded:
            return "Time Exceeded";
        case IcmpObservationType::DestinationUnreachable:
            return "Destination Unreachable";
        case IcmpObservationType::None:
            break;
    }
    return "None";
}

} // namespace

Host::Host(std::string name, std::string ipAddress, std::string defaultGateway)
    : Node(std::move(name), NodeType::Host),
      ipAddress_(std::move(ipAddress)),
      defaultGateway_(std::move(defaultGateway)) {
    addInterface(1);
}

const std::string& Host::ipAddress() const {
    return ipAddress_;
}

const std::string& Host::defaultGateway() const {
    return defaultGateway_;
}

void Host::setIpAddress(std::string ipAddress) {
    if (!ipAddress.empty() && ipAddress != "0.0.0.0/0" && ipAddress != "0.0.0.0") {
        std::string bareIp = IPv4Packet::stripCidr(ipAddress);
        std::istringstream ss(bareIp);
        std::string octet;
        int count = 0;
        while (std::getline(ss, octet, '.')) {
            if (octet.empty()) {
                throw std::invalid_argument("Invalid IP: empty octet in '" + ipAddress + "'");
            }
            for (char c : octet) {
                if (c < '0' || c > '9') {
                    throw std::invalid_argument(
                        "Invalid IP: non-numeric octet in '" + ipAddress + "'");
                }
            }
            int value = std::stoi(octet);
            if (value < 0 || value > 255) {
                throw std::invalid_argument(
                    "Invalid IP: octet out of range in '" + ipAddress + "'");
            }
            ++count;
        }
        if (count != 4) {
            throw std::invalid_argument(
                "Invalid IP: expected 4 octets in '" + ipAddress + "'");
        }
        auto slash = ipAddress.find('/');
        if (slash != std::string::npos) {
            std::string p = ipAddress.substr(slash + 1);
            if (p.empty()) {
                throw std::invalid_argument(
                    "Invalid CIDR: empty prefix in '" + ipAddress + "'");
            }
            for (char c : p) {
                if (c < '0' || c > '9') {
                    throw std::invalid_argument(
                        "Invalid CIDR: non-numeric prefix in '" + ipAddress + "'");
                }
            }
            int prefix = std::stoi(p);
            if (prefix < 0 || prefix > 32) {
                throw std::invalid_argument(
                    "Invalid CIDR: prefix must be 0..32 in '" + ipAddress + "'");
            }
        }
    }
    ipAddress_ = std::move(ipAddress);
}

void Host::setDefaultGateway(std::string defaultGateway) {
    defaultGateway_ = std::move(defaultGateway);
}

void Host::clearArpCache() {
    arpCache_.clear();
    arpQueue_.clear();
}

std::string Host::getIP() const {
    return stripCidr(ipAddress_);
}

int Host::getPrefixLen() const {
    auto slash = ipAddress_.find('/');
    if (slash == std::string::npos) {
        return 32;
    }

    std::string prefix = ipAddress_.substr(slash + 1);
    if (prefix.empty()) {
        throw std::invalid_argument("CIDR prefix cannot be empty: " + ipAddress_);
    }

    std::size_t consumed = 0;
    int prefixLen = std::stoi(prefix, &consumed);
    if (consumed != prefix.size() || prefixLen < 0 || prefixLen > 32) {
        throw std::invalid_argument("Invalid CIDR prefix: " + ipAddress_);
    }

    return prefixLen;
}

bool Host::isSameSubnet(const std::string& targetIp) const {
    if (ipAddress_.empty() || targetIp.empty()) {
        return false;
    }

    std::uint32_t ownIp = ipToUint32(getIP());
    std::uint32_t target = ipToUint32(targetIp);
    std::uint32_t mask = prefixMask(getPrefixLen());
    return (ownIp & mask) == (target & mask);
}

std::string Host::getMAC() const {
    Interface* iface = getInterface(1);
    if (iface == nullptr) {
        throw std::runtime_error("Host " + name() + " has no interface on port 1");
    }

    return iface->macAddress();
}

std::string Host::resolveNextHop(const std::string& targetIp) const {
    if (isSameSubnet(targetIp)) {
        return stripCidr(targetIp);
    }

    if (defaultGateway_.empty()) {
        throw std::runtime_error("Host " + name() +
                                 " has no default gateway for " + targetIp);
    }

    return stripCidr(defaultGateway_);
}

bool Host::hasArpEntry(const std::string& ipAddress) const {
    return arpCache_.count(stripCidr(ipAddress)) > 0;
}

std::string Host::lookupArp(const std::string& ipAddress) const {
    auto found = arpCache_.find(stripCidr(ipAddress));
    return found == arpCache_.end() ? "" : found->second.macAddress;
}

void Host::updateArpCache(const std::string& ipAddress, const std::string& macAddress) {
    std::string normalizedIp = stripCidr(ipAddress);
    arpCache_[normalizedIp] = ARPCacheEntry{normalizedIp, lowercase(macAddress)};
}

void Host::printArpCache(std::ostream& out) const {
    out << "[" << name() << "] ARP cache";
    if (arpCache_.empty()) {
        out << " is empty\n";
        return;
    }

    out << ":\n";
    for (const auto& entry : arpCache_) {
        out << "  " << entry.second.ipAddress
            << " -> " << entry.second.macAddress << '\n';
    }
}

void Host::queuePacket(const std::string& targetIp, const ByteBuffer& l3Bytes) {
    arpQueue_[stripCidr(targetIp)].push_back(l3Bytes);
}

void Host::flushQueue(const std::string& targetIp) {
    std::string nextHopIp = stripCidr(targetIp);
    std::string dstMac = lookupArp(nextHopIp);
    if (dstMac.empty()) {
        return;
    }

    auto found = arpQueue_.find(nextHopIp);
    if (found == arpQueue_.end()) {
        return;
    }

    std::cout << "[" << name() << "] Lepas " << found->second.size()
              << " paket dari antrean untuk " << nextHopIp << "\n";

    for (const ByteBuffer& packet : found->second) {
        std::cout << "[" << name() << "] Kirim Ethernet Frame unicast ke "
                  << dstMac << "\n";
        sendEthernetFrame(dstMac, kEtherTypeIPv4, packet);
    }

    arpQueue_.erase(found);
}

void Host::sendArpRequest(const std::string& targetIp) {
    std::string cleanTargetIp = stripCidr(targetIp);
    ARPPacket packet(ARPOperation::Request,
                     getMAC(),
                     getIP(),
                     "00:00:00:00:00:00",
                     cleanTargetIp);

    std::cout << "[" << name() << "] Broadcast ARP Request: Who has "
              << cleanTargetIp << "? Tell " << getIP() << " (" << getMAC() << ")\n";
    sendEthernetFrame(kBroadcastMac, kEtherTypeARP, packet.toBytes());
}

void Host::sendLayer3Packet(const std::string& targetIp, const ByteBuffer& l3Bytes) {
    if (isLimitedBroadcastIp(targetIp)) {
        std::cout << "[" << name()
                  << "] Kirim IPv4 limited broadcast via Ethernet broadcast"
                  << " (" << l3Bytes.size() << " byte)\n";
        sendEthernetFrame(kBroadcastMac, kEtherTypeIPv4, l3Bytes);
        return;
    }

    std::string nextHopIp = resolveNextHop(targetIp);
    std::string dstMac = lookupArp(nextHopIp);

    if (dstMac.empty()) {
        std::cout << "[" << name() << "] ARP cache miss untuk " << nextHopIp << "\n";
        std::cout << "[" << name() << "] Queue IP packet untuk " << nextHopIp
                  << " (" << l3Bytes.size() << " byte)\n";
        queuePacket(nextHopIp, l3Bytes);
        sendArpRequest(nextHopIp);
        return;
    }

    std::cout << "[" << name() << "] ARP cache hit: " << nextHopIp
              << " -> " << dstMac << "\n";
    std::cout << "[" << name() << "] Kirim Ethernet Frame unicast ke "
              << dstMac << "\n";
    sendEthernetFrame(dstMac, kEtherTypeIPv4, l3Bytes);
}

void Host::sendIcmpEchoRequest(const std::string& targetIp,
                               std::uint8_t ttl,
                               std::uint16_t sequenceNumber) {
    if (ipAddress_.empty()) {
        throw std::runtime_error("Host " + name() + " has no IP address");
    }

    std::string cleanTargetIp = stripCidr(targetIp);
    ICMPMessage icmp = ICMPMessage::echoRequest(
        0x4D47,
        sequenceNumber,
        makePingPayload());

    IPv4Packet packet(getIP(),
                      cleanTargetIp,
                      kIPProtocolICMP,
                      icmp.toBytes(),
                      ttl);

    std::cout << "[" << name() << "] Kirim ICMP Echo Request ke "
              << cleanTargetIp << " TTL=" << static_cast<int>(ttl)
              << " seq=" << sequenceNumber << "\n";

    if (cleanTargetIp == getIP()) {
        handleIPv4(packet.toBytes());
        return;
    }

    sendLayer3Packet(cleanTargetIp, packet.toBytes());
}

bool Host::udpListen(std::uint16_t port) {
    if (!isValidPort(port)) {
        std::cout << "[" << name() << ":UDP] listen gagal: port tidak valid\n";
        return false;
    }

    auto found = udpSockets_.find(port);
    if (found != udpSockets_.end() && found->second.listener) {
        std::cout << "[" << name() << ":UDP] port " << port
                  << " sudah listening\n";
        return false;
    }

    ensureUdpSocket(port, true, false);

    std::cout << "[" << name() << ":UDP] Listening on "
              << displayIpOrZero(getIP()) << ":" << port << "\n";
    return true;
}

std::uint16_t Host::udpSend(const std::string& destinationIp,
                            std::uint16_t destinationPort,
                            ByteBuffer payload,
                            std::uint16_t sourcePort) {
    std::string cleanDestinationIp = stripCidr(destinationIp);
    bool limitedBroadcast = isLimitedBroadcastIp(cleanDestinationIp);
    if (ipAddress_.empty() && !limitedBroadcast) {
        throw std::runtime_error("Host " + name() + " has no IP address");
    }
    if (!isValidPort(destinationPort)) {
        throw std::invalid_argument("UDP destination port must be non-zero");
    }

    if (sourcePort == 0) {
        sourcePort = allocateEphemeralPort();
        ensureUdpSocket(sourcePort, false, true);
    } else if (!isValidPort(sourcePort)) {
        throw std::invalid_argument("UDP source port must be non-zero");
    } else {
        ensureUdpSocket(sourcePort, false, false);
    }

    std::string sourceIp = ipAddress_.empty() ? "0.0.0.0" : getIP();
    UDPDatagram datagram(sourcePort, destinationPort, std::move(payload));
    datagram.recomputeChecksum(sourceIp, cleanDestinationIp);

    IPv4Packet packet(sourceIp,
                      cleanDestinationIp,
                      kIPProtocolUDP,
                      datagram.toBytes(),
                      64);

    std::cout << "[" << name() << ":UDP] Kirim datagram "
              << sourceIp << ":" << sourcePort
              << " -> " << cleanDestinationIp << ":" << destinationPort
              << " bytes=" << datagram.payload.size() << "\n";

    sendLayer3Packet(cleanDestinationIp, packet.toBytes());
    return sourcePort;
}

ByteBuffer Host::udpRead(std::uint16_t port) {
    auto found = udpSockets_.find(port);
    if (found == udpSockets_.end() || found->second.receiveBuffer.empty()) {
        return {};
    }

    ByteBuffer payload = std::move(found->second.receiveBuffer.front().payload);
    found->second.receiveBuffer.pop_front();
    return payload;
}

std::optional<UdpDatagramRecord> Host::udpReadFrom(std::uint16_t port) {
    auto found = udpSockets_.find(port);
    if (found == udpSockets_.end() || found->second.receiveBuffer.empty()) {
        return std::nullopt;
    }

    UdpDatagramRecord record = std::move(found->second.receiveBuffer.front());
    found->second.receiveBuffer.pop_front();
    return record;
}

bool Host::tcpListen(std::uint16_t port) {
    cleanupClosedTcpSockets();

    if (!isValidPort(port)) {
        std::cout << "[" << name() << ":TCP] listen gagal: port tidak valid\n";
        return false;
    }

    std::string key = tcpSocketKey(getIP(), port, "", 0);
    if (tcpSockets_.count(key) > 0) {
        std::cout << "[" << name() << ":TCP] port " << port
                  << " sudah listening\n";
        return false;
    }

    TCPEndpoint local{getIP(), port};
    auto socket = makeTcpSocket(local);
    socket->bind(local.ipAddress, local.port);
    socket->listen();

    TcpSocketEntry entry;
    entry.tuple = TCPFourTuple{local, TCPEndpoint{"", 0}};
    entry.listener = true;
    entry.socket = std::move(socket);
    tcpSockets_.emplace(key, std::move(entry));

    std::cout << "[" << name() << ":TCP] Listening on "
              << getIP() << ":" << port << "\n";
    return true;
}

std::optional<TCPFourTuple> Host::tcpAccept(const std::string& localIp,
                                            std::uint16_t localPort) {
    cleanupClosedTcpSockets();

    std::string cleanLocalIp = stripCidr(localIp);
    for (auto& item : tcpSockets_) {
        TcpSocketEntry& entry = item.second;
        if (entry.listener) continue;
        if (entry.acceptedByApp) continue;
        if (!entry.socket) continue;
        if (entry.tuple.local.ipAddress != cleanLocalIp) continue;
        if (entry.tuple.local.port != localPort) continue;

        TCPState state = entry.socket->state();
        if (state != TCPState::Established &&
            state != TCPState::CloseWait &&
            state != TCPState::FinWait1 &&
            state != TCPState::FinWait2) {
            continue;
        }

        entry.acceptedByApp = true;
        std::cout << "[" << name() << ":TCP] Accept "
                  << entry.tuple.remote.ipAddress << ":"
                  << entry.tuple.remote.port
                  << " -> " << entry.tuple.local.ipAddress << ":"
                  << entry.tuple.local.port << "\n";
        return entry.tuple;
    }

    return std::nullopt;
}

bool Host::tcpConnect(const std::string& destinationIp, std::uint16_t destinationPort) {
    cleanupClosedTcpSockets();

    if (ipAddress_.empty()) {
        throw std::runtime_error("Host " + name() + " has no IP address");
    }
    if (!isValidPort(destinationPort)) {
        std::cout << "[" << name() << ":TCP] connect gagal: port tujuan tidak valid\n";
        return false;
    }

    std::string cleanDestinationIp = stripCidr(destinationIp);
    if (findTcpConnection(cleanDestinationIp, destinationPort) != nullptr) {
        std::cout << "[" << name() << ":TCP] koneksi ke "
                  << cleanDestinationIp << ":" << destinationPort
                  << " sudah ada\n";
        return false;
    }

    std::uint16_t localPort = allocateEphemeralPort();
    TCPEndpoint local{getIP(), localPort};
    TCPEndpoint remote{cleanDestinationIp, destinationPort};
    auto socket = makeTcpSocket(local);
    socket->bind(local.ipAddress, local.port);
    socket->setRemoteEndpoint(remote);

    TcpSocketEntry entry;
    entry.tuple = TCPFourTuple{local, remote};
    entry.listener = false;
    entry.socket = std::move(socket);
    std::string key = tcpSocketKey(local.ipAddress, local.port,
                                   remote.ipAddress, remote.port);
    TCPSocket* rawSocket = entry.socket.get();
    tcpSockets_.emplace(key, std::move(entry));

    std::cout << "[" << name() << ":TCP] Connect "
              << local.ipAddress << ":" << local.port
              << " -> " << remote.ipAddress << ":" << remote.port << "\n";
    rawSocket->connect(remote.ipAddress, remote.port);
    return true;
}

bool Host::tcpSend(const std::string& destinationIp,
                   std::uint16_t destinationPort,
                   ByteBuffer payload) {
    cleanupClosedTcpSockets();

    TcpSocketEntry* entry = findTcpConnection(stripCidr(destinationIp),
                                              destinationPort);
    if (entry == nullptr || entry->socket == nullptr) {
        std::cout << "[" << name() << ":TCP] send gagal: socket tidak ditemukan\n";
        return false;
    }

    return entry->socket->send(std::move(payload));
}

bool Host::tcpSendOutOfOrder(const std::string& destinationIp,
                             std::uint16_t destinationPort,
                             ByteBuffer firstPayload,
                             ByteBuffer secondPayload) {
    cleanupClosedTcpSockets();

    TcpSocketEntry* entry = findTcpConnection(stripCidr(destinationIp),
                                              destinationPort);
    if (entry == nullptr || entry->socket == nullptr) {
        std::cout << "[" << name() << ":TCP] send_ooo gagal: socket tidak ditemukan\n";
        return false;
    }

    return entry->socket->sendOutOfOrder(std::move(firstPayload),
                                         std::move(secondPayload));
}

ByteBuffer Host::tcpRead(const std::string& destinationIp,
                         std::uint16_t destinationPort,
                         std::size_t maxBytes) {
    cleanupClosedTcpSockets();

    TcpSocketEntry* entry = findTcpConnection(stripCidr(destinationIp),
                                              destinationPort);
    if (entry == nullptr || entry->socket == nullptr) {
        std::cout << "[" << name() << ":TCP] read gagal: socket tidak ditemukan\n";
        return {};
    }

    return entry->socket->read(maxBytes);
}

bool Host::tcpClose(const std::string& destinationIp, std::uint16_t destinationPort) {
    cleanupClosedTcpSockets();

    TcpSocketEntry* entry = findTcpConnection(stripCidr(destinationIp),
                                              destinationPort);
    if (entry == nullptr || entry->socket == nullptr) {
        std::cout << "[" << name() << ":TCP] close gagal: socket tidak ditemukan\n";
        return false;
    }

    entry->socket->close();
    cleanupClosedTcpSockets();
    return true;
}

void Host::printSockets(std::ostream& out) {
    cleanupClosedTcpSockets();

    out << "[" << name() << "] Transport sockets\n";

    out << "  UDP\n";
    if (udpSockets_.empty()) {
        out << "    <empty>\n";
    } else {
        out << "    " << std::left
            << std::setw(10) << "LOCAL"
            << std::setw(12) << "MODE"
            << "QUEUED\n";
        for (const auto& item : udpSockets_) {
            const UdpSocketEntry& entry = item.second;
            std::string mode = entry.listener
                ? "LISTEN"
                : (entry.ephemeral ? "EPHEMERAL" : "BOUND");
            out << "    " << std::left
                << std::setw(10) << udpSocketKey(item.first)
                << std::setw(12) << mode
                << entry.receiveBuffer.size() << '\n';
        }
    }

    out << "  TCP\n";
    if (tcpSockets_.empty()) {
        out << "    <empty>\n";
        return;
    }

    out << "    " << std::left
        << std::setw(22) << "LOCAL"
        << std::setw(22) << "REMOTE"
        << std::setw(10) << "ROLE"
        << "STATE\n";
    for (const auto& item : tcpSockets_) {
        const TcpSocketEntry& entry = item.second;
        const TCPEndpoint& local = entry.tuple.local;
        const TCPEndpoint& remote = entry.tuple.remote;
        std::string localText = local.ipAddress + ":" + std::to_string(local.port);
        std::string remoteText = remote.ipAddress.empty()
            ? "*:*"
            : remote.ipAddress + ":" + std::to_string(remote.port);
        out << "    " << std::left
            << std::setw(22) << localText
            << std::setw(22) << remoteText
            << std::setw(10) << (entry.listener ? "LISTEN" : "CONN")
            << (entry.socket ? TCPSocket::stateName(entry.socket->state()) : "-")
            << '\n';
    }
}

void Host::sendEthernetFrame(const std::string& dstMac,
                             std::uint16_t etherType,
                             const ByteBuffer& payload) {
    Interface* iface = getInterface(1);
    if (iface == nullptr) {
        throw std::runtime_error("Host " + name() + " has no interface on port 1");
    }

    EthernetFrame frame(dstMac, getMAC(), etherType, payload);
    iface->send(frame.toBytes());
}

void Host::clearLastIcmpObservation() {
    hasLastIcmpObservation_ = false;
    lastIcmpObservation_ = IcmpObservation{};
}

bool Host::hasLastIcmpObservation() const {
    return hasLastIcmpObservation_;
}

const IcmpObservation& Host::lastIcmpObservation() const {
    return lastIcmpObservation_;
}

void Host::handleReceive(Interface* sourceInterface, const ByteBuffer& rawBytes) {
    (void)sourceInterface;

    EthernetFrame frame;
    try {
        frame.fromBytes(rawBytes);
    } catch (const std::exception& e) {
        std::cout << "[" << name() << "] dropped invalid Ethernet frame: "
                  << e.what() << "\n";
        return;
    }

    std::string ownMac = lowercase(getMAC());
    std::string destMac = lowercase(frame.destMac);
    if (!frame.isBroadcast() && destMac != ownMac) {
        return;
    }

    if (frame.etherType == kEtherTypeARP) {
        handleARP(frame.payload);
        return;
    }

    if (frame.etherType == kEtherTypeIPv4) {
        std::cout << "[" << name() << "] Terima IPv4 frame dari "
                  << frame.srcMac << " (" << frame.payload.size()
                  << " byte payload)\n";
        handleIPv4(frame.payload);
        return;
    }

    std::cout << "[" << name() << "] dropped unsupported EtherType 0x"
              << std::hex << frame.etherType << std::dec << "\n";
}

void Host::handleARP(const ByteBuffer& payload) {
    ARPPacket packet;
    try {
        packet.fromBytes(payload);
    } catch (const std::exception& e) {
        std::cout << "[" << name() << "] dropped invalid ARP packet: "
                  << e.what() << "\n";
        return;
    }

    if (packet.isRequest()) {
        std::cout << "[" << name() << "] Receive ARP Request dari "
                  << packet.senderIp << " (" << packet.senderMac << ")"
                  << " untuk " << packet.targetIp << "\n";
    } else if (packet.isReply()) {
        std::cout << "[" << name() << "] Receive ARP Reply dari "
                  << packet.senderIp << " (" << packet.senderMac << ")\n";
    }

    std::cout << "[" << name() << "] Save ARP entry: "
              << packet.senderIp << " -> " << packet.senderMac << "\n";
    updateArpCache(packet.senderIp, packet.senderMac);
    flushQueue(packet.senderIp);

    if (packet.isRequest() && stripCidr(packet.targetIp) == getIP()) {
        ARPPacket reply(ARPOperation::Reply,
                        getMAC(),
                        getIP(),
                        packet.senderMac,
                        packet.senderIp);

        std::cout << "[" << name() << "] Kirim ARP Reply ke "
                  << packet.senderIp << " (" << packet.senderMac << ")\n";
        sendEthernetFrame(packet.senderMac, kEtherTypeARP, reply.toBytes());
        return;
    }
}

void Host::handleIPv4(const ByteBuffer& payload) {
    IPv4Packet packet;
    try {
        packet.fromBytes(payload);
    } catch (const std::exception& e) {
        std::cout << "[" << name() << "] dropped invalid IPv4 packet: "
                  << e.what() << "\n";
        return;
    }

    std::cout << "[" << name() << "] IPv4 "
              << packet.sourceIp << " -> " << packet.destinationIp
              << " TTL=" << static_cast<int>(packet.ttl) << "\n";

    if (!packet.hasValidChecksum()) {
        std::cout << "[" << name() << "] Drop IPv4: checksum tidak valid\n";
        return;
    }

    if (packet.isFragmented()) {
        auto complete = reassembler_.insert(packet);
        if (!complete.has_value()) return;
        handleIPv4(complete->toBytes());
        return;
    }

    std::string cleanDestinationIp = stripCidr(packet.destinationIp);
    if (cleanDestinationIp != getIP() && !isLimitedBroadcastIp(cleanDestinationIp)) {
        std::cout << "[" << name() << "] Drop IPv4: destination "
                  << packet.destinationIp << " bukan IP host ini\n";
        return;
    }

    if (packet.protocol == kIPProtocolICMP) {
        handleICMP(packet);
        return;
    }

    if (packet.protocol == kIPProtocolUDP) {
        handleUDP(packet);
        return;
    }

    if (packet.protocol == kIPProtocolTCP) {
        handleTCP(packet);
        return;
    }

    std::cout << "[" << name() << "] Drop IPv4: protocol "
              << static_cast<int>(packet.protocol)
              << " belum didukung host\n";
}

void Host::handleICMP(const IPv4Packet& packet) {
    ICMPMessage icmp;
    try {
        icmp.fromBytes(packet.payload);
    } catch (const std::exception& e) {
        std::cout << "[" << name() << "] dropped invalid ICMP message: "
                  << e.what() << "\n";
        return;
    }

    if (!icmp.hasValidChecksum()) {
        std::cout << "[" << name() << "] Drop ICMP: checksum tidak valid\n";
        return;
    }

    if (icmp.isEchoRequest()) {
        std::cout << "[" << name() << "] ICMP Echo Request diterima dari "
                  << packet.sourceIp << ", kirim Echo Reply\n";

        ICMPMessage reply = ICMPMessage::echoReply(icmp);
        IPv4Packet ipReply(getIP(),
                           IPv4Packet::stripCidr(packet.sourceIp),
                           kIPProtocolICMP,
                           reply.toBytes(),
                           64);
        sendLayer3Packet(packet.sourceIp, ipReply.toBytes());
        return;
    }

    if (icmp.isEchoReply()) {
        IcmpObservation observation;
        observation.type = IcmpObservationType::EchoReply;
        observation.sourceIp = IPv4Packet::stripCidr(packet.sourceIp);
        observation.destinationIp = IPv4Packet::stripCidr(packet.destinationIp);
        observation.ttl = packet.ttl;
        observation.code = icmp.code;
        observation.sequenceNumber = icmp.sequenceNumber;
        observation.payloadBytes = icmp.payload.size();
        observation.message = "Reply from " + observation.sourceIp;
        recordIcmpObservation(std::move(observation));

        std::cout << "[" << name() << "] ICMP Echo Reply diterima dari "
                  << packet.sourceIp << " seq=" << icmp.sequenceNumber
                  << "\n";
        return;
    }

    if (icmp.messageType == ICMPType::TimeExceeded ||
        icmp.messageType == ICMPType::DestinationUnreachable) {
        IcmpObservation observation;
        observation.type = (icmp.messageType == ICMPType::TimeExceeded)
            ? IcmpObservationType::TimeExceeded
            : IcmpObservationType::DestinationUnreachable;
        observation.sourceIp = IPv4Packet::stripCidr(packet.sourceIp);
        observation.destinationIp = IPv4Packet::stripCidr(packet.destinationIp);
        observation.ttl = packet.ttl;
        observation.code = icmp.code;
        observation.sequenceNumber = icmp.sequenceNumber;
        observation.payloadBytes = icmp.payload.size();
        observation.message = icmpTypeName(observation.type) +
                              " from " + observation.sourceIp;
        recordIcmpObservation(std::move(observation));

        std::cout << "[" << name() << "] ICMP "
                  << lastIcmpObservation_.message
                  << " code=" << static_cast<int>(icmp.code) << "\n";
        return;
    }

    std::cout << "[" << name() << "] Drop ICMP: type "
              << static_cast<int>(icmp.messageType)
              << " belum didukung\n";
}

void Host::handleUDP(const IPv4Packet& packet) {
    UDPDatagram datagram;
    try {
        datagram.fromBytes(packet.payload);
    } catch (const std::exception& e) {
        std::cout << "[" << name() << ":UDP] drop datagram invalid: "
                  << e.what() << "\n";
        return;
    }

    if (datagram.length != datagram.datagramLengthBytes()) {
        std::cout << "[" << name() << ":UDP] drop datagram: length field "
                  << datagram.length << " tidak cocok dengan ukuran "
                  << datagram.datagramLengthBytes() << "\n";
        return;
    }

    if (!datagram.hasValidChecksum(packet.sourceIp, packet.destinationIp)) {
        std::cout << "[" << name() << ":UDP] drop datagram: checksum tidak valid\n";
        return;
    }

    auto listener = udpSockets_.find(datagram.destinationPort);
    if (listener == udpSockets_.end()) {
        return;
    }

    UdpDatagramRecord record;
    record.payload = datagram.payload;
    record.sourceIp = IPv4Packet::stripCidr(packet.sourceIp);
    record.sourcePort = datagram.sourcePort;
    listener->second.receiveBuffer.push_back(std::move(record));
    std::cout << "[" << name() << ":UDP] Terima datagram "
              << packet.sourceIp << ":" << datagram.sourcePort
              << " -> " << displayIpOrZero(getIP()) << ":"
              << datagram.destinationPort
              << " bytes=" << datagram.payload.size() << "\n";
}

void Host::handleTCP(const IPv4Packet& packet) {
    TCPSegment segment;
    try {
        segment.fromBytes(packet.payload);
    } catch (const std::exception& e) {
        std::cout << "[" << name() << ":TCP] drop segment invalid: "
                  << e.what() << "\n";
        return;
    }

    if (!segment.hasValidChecksum(packet.sourceIp, packet.destinationIp)) {
        std::cout << "[" << name() << ":TCP] drop segment: checksum tidak valid\n";
        return;
    }

    TCPFourTuple tuple{
        TCPEndpoint{IPv4Packet::stripCidr(packet.destinationIp), segment.destinationPort},
        TCPEndpoint{IPv4Packet::stripCidr(packet.sourceIp), segment.sourcePort}
    };

    std::string exactKey = tcpSocketKey(tuple.local.ipAddress,
                                        tuple.local.port,
                                        tuple.remote.ipAddress,
                                        tuple.remote.port);
    auto exact = tcpSockets_.find(exactKey);
    TcpSocketEntry* entry = exact == tcpSockets_.end() ? nullptr : &exact->second;

    if (entry == nullptr) {
        std::string listenerKey = tcpSocketKey(tuple.local.ipAddress,
                                               tuple.local.port,
                                               "",
                                               0);
        auto listener = tcpSockets_.find(listenerKey);
        if (listener != tcpSockets_.end() &&
            listener->second.listener &&
            segment.hasFlag(kTCPFlagSYN)) {
            auto childSocket = makeTcpSocket(tuple.local);
            childSocket->bind(tuple.local.ipAddress, tuple.local.port);
            childSocket->listen();
            childSocket->setRemoteEndpoint(tuple.remote);

            TcpSocketEntry child;
            child.tuple = tuple;
            child.listener = false;
            child.socket = std::move(childSocket);
            auto inserted = tcpSockets_.emplace(exactKey, std::move(child));
            entry = &inserted.first->second;
        }
    }

    if (entry == nullptr || entry->socket == nullptr) {
        std::cout << "[" << name() << ":TCP] drop segment: no socket for "
                  << tuple.local.ipAddress << ":" << tuple.local.port
                  << " <- " << tuple.remote.ipAddress << ":"
                  << tuple.remote.port << "\n";
        return;
    }

    std::cout << "[" << name() << ":TCP] Terima segment "
              << tuple.remote.ipAddress << ":" << tuple.remote.port
              << " -> " << tuple.local.ipAddress << ":" << tuple.local.port
              << " flags=0x" << std::hex << static_cast<int>(segment.flags)
              << std::dec << " bytes=" << segment.payload.size() << "\n";
    entry->socket->handleIncomingSegment(segment);
}

void Host::recordIcmpObservation(IcmpObservation observation) {
    lastIcmpObservation_ = std::move(observation);
    hasLastIcmpObservation_ =
        lastIcmpObservation_.type != IcmpObservationType::None;
}

std::uint16_t Host::allocateEphemeralPort() {
    constexpr std::uint16_t kFirstEphemeralPort = 49152;
    constexpr std::uint16_t kLastEphemeralPort = 65535;
    constexpr int kEphemeralPortCount =
        static_cast<int>(kLastEphemeralPort) -
        static_cast<int>(kFirstEphemeralPort) + 1;

    for (int attempts = 0; attempts < kEphemeralPortCount; ++attempts) {
        std::uint16_t candidate = nextEphemeralPort_;
        if (nextEphemeralPort_ == kLastEphemeralPort) {
            nextEphemeralPort_ = kFirstEphemeralPort;
        } else {
            ++nextEphemeralPort_;
        }

        if (udpSockets_.count(candidate) == 0 &&
            !isTcpLocalPortInUse(candidate)) {
            return candidate;
        }
    }

    throw std::runtime_error("No UDP ephemeral ports available");
}

UdpSocketEntry& Host::ensureUdpSocket(std::uint16_t port, bool listener, bool ephemeral) {
    auto result = udpSockets_.emplace(port, UdpSocketEntry{});
    UdpSocketEntry& entry = result.first->second;
    entry.listener = entry.listener || listener;
    entry.ephemeral = entry.ephemeral || ephemeral;
    return entry;
}

std::unique_ptr<TCPSocket> Host::makeTcpSocket(TCPEndpoint localEndpoint) {
    auto socket = std::make_unique<TCPSocket>(localEndpoint);
    socket->setSegmentSender(
        [this](const TCPSegment& segment,
               const TCPEndpoint& local,
               const TCPEndpoint& remote) {
            sendTcpSegment(segment, local, remote);
        });
    socket->setLogger(
        [this, localEndpoint](const std::string& message) {
            std::cout << "[" << name() << ":TCP "
                      << localEndpoint.ipAddress << ":"
                      << localEndpoint.port << "] "
                      << message << "\n";
        });
    return socket;
}

TcpSocketEntry* Host::findTcpSocket(const TCPFourTuple& tuple) {
    std::string exactKey = tcpSocketKey(tuple.local.ipAddress,
                                        tuple.local.port,
                                        tuple.remote.ipAddress,
                                        tuple.remote.port);
    auto exact = tcpSockets_.find(exactKey);
    if (exact != tcpSockets_.end()) {
        return &exact->second;
    }

    std::string listenerKey = tcpSocketKey(tuple.local.ipAddress,
                                           tuple.local.port,
                                           "",
                                           0);
    auto listener = tcpSockets_.find(listenerKey);
    if (listener != tcpSockets_.end() && listener->second.listener) {
        return &listener->second;
    }

    for (auto& item : tcpSockets_) {
        if (item.second.socket && item.second.socket->matches(tuple)) {
            return &item.second;
        }
    }

    return nullptr;
}

const TcpSocketEntry* Host::findTcpSocket(const TCPFourTuple& tuple) const {
    return const_cast<Host*>(this)->findTcpSocket(tuple);
}

TcpSocketEntry* Host::findTcpConnection(const std::string& destinationIp,
                                        std::uint16_t destinationPort) {
    std::string cleanDestinationIp = stripCidr(destinationIp);
    for (auto& item : tcpSockets_) {
        TcpSocketEntry& entry = item.second;
        if (entry.listener) continue;
        if (entry.socket && entry.socket->state() == TCPState::Closed) continue;
        if (entry.tuple.remote.ipAddress == cleanDestinationIp &&
            entry.tuple.remote.port == destinationPort) {
            return &entry;
        }
    }
    return nullptr;
}

void Host::cleanupClosedTcpSockets() {
    for (auto it = tcpSockets_.begin(); it != tcpSockets_.end(); ) {
        const TcpSocketEntry& entry = it->second;
        if (!entry.listener &&
            entry.socket &&
            entry.socket->state() == TCPState::Closed) {
            std::cout << "[" << name() << ":TCP] cleanup closed socket "
                      << entry.tuple.local.ipAddress << ":"
                      << entry.tuple.local.port << " -> "
                      << entry.tuple.remote.ipAddress << ":"
                      << entry.tuple.remote.port << "\n";
            it = tcpSockets_.erase(it);
        } else {
            ++it;
        }
    }
}

void Host::sendTcpSegment(const TCPSegment& segment,
                          const TCPEndpoint& local,
                          const TCPEndpoint& remote) {
    if (remote.ipAddress.empty() || remote.port == 0) {
        std::cout << "[" << name() << ":TCP] drop outbound segment: remote endpoint kosong\n";
        return;
    }

    TCPSegment outgoing = segment;
    outgoing.sourcePort = local.port;
    outgoing.destinationPort = remote.port;
    outgoing.recomputeChecksum(local.ipAddress, remote.ipAddress);

    IPv4Packet packet(local.ipAddress,
                      remote.ipAddress,
                      kIPProtocolTCP,
                      outgoing.toBytes(),
                      64);

    std::cout << "[" << name() << ":TCP] Kirim segment "
              << local.ipAddress << ":" << local.port
              << " -> " << remote.ipAddress << ":" << remote.port
              << " flags=0x" << std::hex << static_cast<int>(outgoing.flags)
              << std::dec << " bytes=" << outgoing.payload.size() << "\n";
    sendLayer3Packet(remote.ipAddress, packet.toBytes());
}

bool Host::isTcpLocalPortInUse(std::uint16_t port) const {
    for (const auto& item : tcpSockets_) {
        if (!item.second.listener &&
            item.second.socket &&
            item.second.socket->state() == TCPState::Closed) {
            continue;
        }
        if (item.second.tuple.local.port == port) {
            return true;
        }
    }
    return false;
}

bool Host::isValidPort(std::uint16_t port) {
    return port != 0;
}

std::string Host::udpSocketKey(std::uint16_t port) {
    return "*:" + std::to_string(port);
}

std::string Host::tcpSocketKey(const std::string& localIp,
                               std::uint16_t localPort,
                               const std::string& remoteIp,
                               std::uint16_t remotePort) {
    return localIp + ":" + std::to_string(localPort) + "->" +
           remoteIp + ":" + std::to_string(remotePort);
}

void Host::setDnsServer(const std::string& ipAddress, std::uint16_t port) {
    if (!dnsClient_) {
        dnsClient_ = std::make_unique<DNSClient>(this);
    }
    dnsClient_->setDnsServer(ipAddress, port == 0 ? 53 : port);
    std::cout << "[" << name() << "] DNS server set to "
              << ipAddress << ":" << (port == 0 ? 53 : port) << "\n";
}

DNSClient* Host::dnsClient() {
    return dnsClient_.get();
}

void Host::dhcpDiscover() {
    if (!dhcpClient_) {
        dhcpClient_ = std::make_unique<DHCPClient>(this);
    }
    dhcpClient_->discover();
}

std::size_t Host::dhcpClientPoll(std::size_t maxDatagrams) {
    if (!dhcpClient_) {
        return 0;
    }
    return dhcpClient_->poll(maxDatagrams);
}

DHCPClientState Host::dhcpClientState() const {
    return dhcpClient_ ? dhcpClient_->state() : DHCPClientState::Init;
}

const std::optional<DHCPClientLease>& Host::dhcpLease() const {
    static const std::optional<DHCPClientLease> kNoLease;
    return dhcpClient_ ? dhcpClient_->lease() : kNoLease;
}

void Host::dhcpServerStart(DHCPPoolConfig poolConfig,
                           const std::string& listenIpAddress) {
    if (!dhcpServer_) {
        dhcpServer_ = std::make_unique<DHCPServer>(this, std::move(poolConfig));
    } else if (dhcpServer_->isRunning()) {
        std::cout << "[" << name() << ":DHCP] server already running\n";
        return;
    }

    dhcpServer_->start(listenIpAddress);
}

void Host::dhcpServerStop() {
    if (!dhcpServer_) {
        std::cout << "[" << name() << ":DHCP] server is not configured\n";
        return;
    }
    dhcpServer_->stop();
}

bool Host::dhcpServerRunning() const {
    return dhcpServer_ && dhcpServer_->isRunning();
}

std::size_t Host::dhcpServerPoll(std::size_t maxDatagrams) {
    if (!dhcpServer_) {
        return 0;
    }
    return dhcpServer_->poll(maxDatagrams);
}

DHCPServer* Host::dhcpServer() {
    return dhcpServer_.get();
}

const DHCPServer* Host::dhcpServer() const {
    return dhcpServer_.get();
}

void Host::dnsServerStart(const std::string& listenIpAddress, std::uint16_t port) {
    if (!dnsServer_) {
        dnsServer_ = std::make_unique<DNSServer>(this);
    } else if (dnsServer_->isRunning()) {
        std::cout << "[" << name() << ":DNS] server already running\n";
        return;
    }

    std::string ip = listenIpAddress.empty() ? "0.0.0.0" : listenIpAddress;
    dnsServer_->bind(ip, port == 0 ? 53 : port);
    dnsServer_->start();
}

void Host::dnsServerStop() {
    if (!dnsServer_) {
        std::cout << "[" << name() << ":DNS] server is not configured\n";
        return;
    }
    dnsServer_->stop();
}

bool Host::dnsServerRunning() const {
    return dnsServer_ && dnsServer_->isRunning();
}

std::size_t Host::dnsServerPoll(std::size_t maxDatagrams) {
    if (!dnsServer_) {
        return 0;
    }
    return dnsServer_->poll(maxDatagrams);
}

void Host::dnsServerAddRecord(const std::string& hostname,
                              const std::string& ipAddress,
                              std::uint32_t ttlSeconds) {
    if (!dnsServer_) {
        dnsServer_ = std::make_unique<DNSServer>(this);
    }
    dnsServer_->addARecord(hostname, ipAddress, ttlSeconds);
}

void Host::dnsServerRemoveRecord(const std::string& hostname) {
    if (!dnsServer_) {
        return;
    }
    dnsServer_->removeRecord(hostname);
}

DNSServer* Host::dnsServer() {
    return dnsServer_.get();
}

const DNSServer* Host::dnsServer() const {
    return dnsServer_.get();
}

void Host::httpServerStart(HTTPServerConfig config) {
    if (httpServer_ && httpServer_->isRunning()) {
        std::cout << "[" << name() << ":HTTP] server already running\n";
        return;
    }

    if (config.bindIpAddress.empty()) {
        config.bindIpAddress = getIP();
    }
    if (config.port == 0) {
        config.port = 80;
    }

    httpServer_ = std::make_unique<HTTPServer>(this, std::move(config));
    httpServer_->start();
}

void Host::httpServerStop() {
    if (!httpServer_) {
        std::cout << "[" << name() << ":HTTP] server is not configured\n";
        return;
    }
    httpServer_->stop();
}

bool Host::httpServerRunning() const {
    return httpServer_ && httpServer_->isRunning();
}

std::size_t Host::httpServerPoll(std::size_t maxAccepts) {
    if (!httpServer_) {
        return 0;
    }
    return httpServer_->poll(maxAccepts);
}

HTTPServer* Host::httpServer() {
    return httpServer_.get();
}

const HTTPServer* Host::httpServer() const {
    return httpServer_.get();
}

HTTPClientResult Host::httpGet(const std::string& url) {
    if (!dnsClient_) {
        dnsClient_ = std::make_unique<DNSClient>(this);
    }
    HTTPClient client(this, dnsClient_.get());
    return client.get(url);
}

void Host::setServiceTickHook(std::function<void()> hook) {
    serviceTickHook_ = std::move(hook);
}

void Host::runServiceTick() {
    if (serviceTickHook_) {
        serviceTickHook_();
    }
}

} // namespace magi