#include "layer2/host.hpp"

#include "core/interface.hpp"
#include "layer2/arp.hpp"
#include "layer2/ethernet.hpp"

#include <algorithm>
#include <array>
#include <cctype>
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
                  << " byte payload). Layer 3 handler hadir di Milestone 2.\n";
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

} // namespace magi
