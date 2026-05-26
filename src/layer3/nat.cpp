#include "layer3/nat.hpp"

#include "layer4/tcp.hpp"
#include "layer4/udp.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace magi {

namespace {

bool containsPort(const std::vector<int>& ports, int port) {
    return std::find(ports.begin(), ports.end(), port) != ports.end();
}

void addUniquePort(std::vector<int>& ports, int port) {
    if (!containsPort(ports, port)) ports.push_back(port);
}

void removePort(std::vector<int>& ports, int port) {
    ports.erase(std::remove(ports.begin(), ports.end(), port), ports.end());
}

std::string cleanIp(const std::string& ip) {
    return IPv4Packet::stripCidr(ip);
}

bool extractPorts(const IPv4Packet& packet,
                  std::uint16_t& srcPort,
                  std::uint16_t& dstPort) {
    try {
        if (packet.protocol == kIPProtocolTCP) {
            TCPSegment tcp;
            tcp.fromBytes(packet.payload);
            srcPort = tcp.sourcePort;
            dstPort = tcp.destinationPort;
            return true;
        }
        if (packet.protocol == kIPProtocolUDP) {
            UDPDatagram udp;
            udp.fromBytes(packet.payload);
            srcPort = udp.sourcePort;
            dstPort = udp.destinationPort;
            return true;
        }
    } catch (const std::exception&) {
        return false;
    }
    return false;
}

bool rewriteTransport(IPv4Packet& packet,
                      std::optional<std::uint16_t> newSrcPort,
                      std::optional<std::uint16_t> newDstPort) {
    try {
        if (packet.protocol == kIPProtocolTCP) {
            TCPSegment tcp;
            tcp.fromBytes(packet.payload);
            if (newSrcPort) tcp.sourcePort = *newSrcPort;
            if (newDstPort) tcp.destinationPort = *newDstPort;
            tcp.recomputeChecksum(cleanIp(packet.sourceIp), cleanIp(packet.destinationIp));
            packet.payload = tcp.toBytes();
            packet.recomputeChecksum();
            return true;
        }

        if (packet.protocol == kIPProtocolUDP) {
            UDPDatagram udp;
            udp.fromBytes(packet.payload);
            if (newSrcPort) udp.sourcePort = *newSrcPort;
            if (newDstPort) udp.destinationPort = *newDstPort;
            udp.recomputeChecksum(cleanIp(packet.sourceIp), cleanIp(packet.destinationIp));
            packet.payload = udp.toBytes();
            packet.recomputeChecksum();
            return true;
        }
    } catch (const std::exception&) {
        return false;
    }

    return false;
}

} // namespace

void NATTable::markInside(int port) {
    removePort(outsidePorts_, port);
    addUniquePort(insidePorts_, port);
}

void NATTable::markOutside(int port) {
    removePort(insidePorts_, port);
    addUniquePort(outsidePorts_, port);
}

bool NATTable::isInside(int port) const {
    return containsPort(insidePorts_, port);
}

bool NATTable::isOutside(int port) const {
    return containsPort(outsidePorts_, port);
}

std::uint16_t NATTable::allocatePort() {
    std::uint16_t start = nextPatPort_;
    do {
        std::uint16_t candidate = nextPatPort_++;
        if (nextPatPort_ > 60999) nextPatPort_ = 40000;

        bool used = false;
        for (const auto& entry : translations_) {
            if (entry.publicPort == candidate) {
                used = true;
                break;
            }
        }
        if (!used) return candidate;
    } while (nextPatPort_ != start);

    throw std::runtime_error("PAT port pool exhausted");
}

NATTranslation* NATTable::findOutbound(std::uint8_t protocol, 
                                       const std::string& privateIp, 
                                       std::uint16_t privatePort,
                                       const std::string& remoteIp,
                                       std::uint16_t remotePort) {
    for (auto& entry : translations_) {
        if (entry.protocol == protocol &&
            entry.privateIp == privateIp &&
            entry.privatePort == privatePort &&
            entry.remoteIp == remoteIp &&
            entry.remotePort == remotePort) {
            return &entry;
        }
    }
    return nullptr;        
}

NATTranslation* NATTable::findInbound(std::uint8_t protocol,
                                      const std::string& publicIp,
                                      std::uint16_t publicPort) {
    for (auto& entry : translations_) {
        if (entry.protocol == protocol &&
            entry.publicIp == publicIp &&
            entry.publicPort == publicPort) {
            return &entry;
        }
    }
    return nullptr;
}

bool NATTable::translateOutbound(IPv4Packet& packet,
                                 int ingressPort,
                                 int outPort,
                                 const std::string& publicIp) {
    if (!isInside(ingressPort) || !isOutside(outPort)) return false;
    if (publicIp.empty()) return false;

    std::uint16_t srcPort = 0;
    std::uint16_t dstPort = 0;
    if (!extractPorts(packet, srcPort, dstPort)) return false;

    std::string privateIp = cleanIp(packet.sourceIp);
    std::string remoteIp = cleanIp(packet.destinationIp);

    NATTranslation* entry = findOutbound(packet.protocol, privateIp, srcPort,
                                         remoteIp, dstPort);
    if (!entry) {
        NATTranslation created;
        created.protocol = packet.protocol;
        created.privateIp = privateIp;
        created.privatePort = srcPort;
        created.publicIp = cleanIp(publicIp);
        created.publicPort = allocatePort();
        created.remoteIp = remoteIp;
        created.remotePort = dstPort;
        translations_.push_back(created);
        entry = &translations_.back();
    }

    packet.sourceIp = entry->publicIp;
    return rewriteTransport(packet, entry->publicPort, std::nullopt);
}

bool NATTable::translateInbound(IPv4Packet& packet, int ingressPort) {
    if (!isOutside(ingressPort)) return false;

    std::uint16_t srcPort = 0;
    std::uint16_t dstPort = 0;
    if (!extractPorts(packet, srcPort, dstPort)) return false;

    NATTranslation* entry = findInbound(packet.protocol,
                                        cleanIp(packet.destinationIp),
                                        dstPort);
    if (!entry) return false;

    packet.destinationIp = entry->privateIp;
    return rewriteTransport(packet, std::nullopt, entry->privatePort);
}

void NATTable::clearTranslations() {
    translations_.clear();
    nextPatPort_ = 40000;
}

std::size_t NATTable::translationCount() const {
    return translations_.size();
}

void NATTable::print(std::ostream& out) const {
    out << "NAT inside ports:";
    if (insidePorts_.empty()) {
        out << " <none>";
    } else {
        for (int port : insidePorts_) out << " " << port;
    }
    out << "\n";

    out << "NAT outside ports:";
    if (outsidePorts_.empty()) {
        out << " <none>";
    } else {
        for (int port : outsidePorts_) out << " " << port;
    }
    out << "\n";

    out << "NAT/PAT translations (" << translations_.size() << "):\n";
    for (const auto& entry : translations_) {
        out << "  proto=" << static_cast<int>(entry.protocol)
            << " private=" << entry.privateIp << ":" << entry.privatePort
            << " public=" << entry.publicIp << ":" << entry.publicPort
            << " remote=" << entry.remoteIp << ":" << entry.remotePort
            << "\n";
    }
}

} // namespace magi
