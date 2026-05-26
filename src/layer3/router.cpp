#include "layer3/router.hpp"

#include "core/interface.hpp"
#include "layer2/arp.hpp"
#include "layer2/ethernet.hpp"
#include "layer3/icmp.hpp"
#include "layer4/tcp.hpp"
#include "layer4/udp.hpp"

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <iostream>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace magi {
    
namespace {

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

std::string cleanIp(const std::string& ip) {
    return IPv4Packet::stripCidr(ip);
}

bool isLimitedBroadcastIp(const std::string& ip) {
    return cleanIp(ip) == "255.255.255.255";
}

constexpr const char* kLimitedBroadcastIp = "255.255.255.255";

std::string cidrNetwork(const std::string& cidr) {
    int prefix = IPv4Packet::prefixLength(cidr);
    std::uint32_t ip = IPv4Packet::ipToUint32(cleanIp(cidr));
    std::uint32_t network = ip & IPv4Packet::prefixMask(prefix);
    return IPv4Packet::uint32ToIp(network) + "/" + std::to_string(prefix);
}

bool routeMatches(const RoutingTableEntry& route, const std::string& destinationIp) {
    std::uint32_t dst = IPv4Packet::ipToUint32(destinationIp);
    std::uint32_t network = IPv4Packet::ipToUint32(cleanIp(route.destinationCidr));
    std::uint32_t mask = IPv4Packet::prefixMask(route.prefixLen);
    return (dst & mask) == (network & mask);
}

bool noNextHop(const std::string& nextHop) {
    return nextHop.empty() || nextHop == "0.0.0.0";
}

const char* routeSourceName(RouteSource source) {
    switch (source) {
        case RouteSource::Connected:
            return "connected";
        case RouteSource::Static:
            return "static";
        case RouteSource::Rip:
            return "rip";
    }
    return "unknown";
}

std::uint32_t incrementRipMetric(std::uint32_t metric) {
    if (metric >= kRIPMaxMetric) return kRIPMaxMetric;
    return std::min<std::uint32_t>(kRIPMaxMetric, metric + 1);
}

ByteBuffer originalHeaderAndEightBytes(const IPv4Packet& packet) {
    ByteBuffer raw = packet.toBytes();
    std::size_t wanted = packet.headerLengthBytes() + 8;
    if (raw.size() > wanted) raw.resize(wanted);
    return raw;
}

ACLPacketInfo aclInfoFromPacket(const IPv4Packet& packet) {
    ACLPacketInfo info;
    info.sourceIp = cleanIp(packet.sourceIp);
    info.destinationIp = cleanIp(packet.destinationIp);
    info.protocol = packet.protocol;

    try {
        if (packet.protocol == kIPProtocolTCP) {
            TCPSegment tcp;
            tcp.fromBytes(packet.payload);
            info.sourcePort = tcp.sourcePort;
            info.destinationPort = tcp.destinationPort;
        } else if (packet.protocol == kIPProtocolUDP) {
            UDPDatagram udp;
            udp.fromBytes(packet.payload);
            info.sourcePort = udp.sourcePort;
            info.destinationPort = udp.destinationPort;
        }
    } catch (const std::exception& e) {
        std::cout << "[ACL] L4 header parse failed: " << e.what()
                  << " (falling back to IP/protocol matching)\n";
    }

    return info;
}

} // namespace

Router::Router(std::string name)
    : Node(std::move(name), NodeType::Router) {}

Router::Router(std::string name,
               std::vector<RouterInterface> interfaces,
               std::vector<RoutingTableEntry> routingTable)
    : Router(std::move(name)) {
    for (const auto& iface : interfaces) {
        addRoutedInterface(iface.port, iface.ipAddress, iface.vlanId);
    }

    for (const auto& route : routingTable) {
        addRoute(route.destinationCidr, route.nextHopIp,
                 route.outInterface, route.vlanId);
    }
}

void Router::addRoutedInterface(int port, std::string ipAddress, int vlanId) {
    if (port <= 0) throw std::invalid_argument("Router port must be positive");
    if (ipAddress.empty()) throw std::invalid_argument("Router interface IP cannot be empty");

    if (vlanId != EthernetFrame::kNoVlan && (vlanId < 1 || vlanId > 4094)) {
        throw std::invalid_argument("Router VLAN ID must be in range 1..4094");
    }

    for (const auto& existing : interfaces_) {
        if (existing.port == port && existing.vlanId == vlanId) {
            throw std::invalid_argument("Router interface already exists on port " +
                                        std::to_string(port) + " VLAN " +
                                        (vlanId == EthernetFrame::kNoVlan ? "-" : std::to_string(vlanId)));
        }
    }

    addInterface(port);

    RouterInterface iface{port, std::move(ipAddress), vlanId};
    interfaces_.push_back(iface);

    RoutingTableEntry connected;
    connected.destinationCidr = cidrNetwork(iface.ipAddress);
    connected.prefixLen = IPv4Packet::prefixLength(iface.ipAddress);
    connected.nextHopIp = "";
    connected.outInterface = port;
    connected.vlanId = vlanId;
    routingTable_.push_back(connected);
    routeRecords_.push_back(RouterRouteRecord{
        connected,
        RouteSource::Connected,
        0
    });
}

bool Router::removeRoutedInterface(int port) {
    auto oldSize = interfaces_.size();
    interfaces_.erase(
        std::remove_if(interfaces_.begin(), interfaces_.end(),
            [port](const RouterInterface& iface) { return iface.port == port; }),
        interfaces_.end());

    routingTable_.erase(
        std::remove_if(routingTable_.begin(), routingTable_.end(),
            [port](const RoutingTableEntry& route) { return route.outInterface == port; }),
        routingTable_.end());

    routeRecords_.erase(
        std::remove_if(routeRecords_.begin(), routeRecords_.end(),
            [port](const RouterRouteRecord& record) {
                return record.entry.outInterface == port;
            }),
        routeRecords_.end());

    ripRoutes_.erase(
        std::remove_if(ripRoutes_.begin(), ripRoutes_.end(),
            [port](const RIPLearnedRoute& route) {
                return route.learnedInterface == port;
            }),
        ripRoutes_.end());

    removeInterface(port);
    return interfaces_.size() != oldSize;
}

const RouterInterface* Router::interfaceByPort(int port) const {
    for (const auto& iface : interfaces_) {
        if (iface.port == port) return &iface;
    }
    return nullptr;
}

const RouterInterface* Router::interfaceForIp(const std::string& ipAddress) const {
    std::string target = cleanIp(ipAddress);
    for (const auto& iface : interfaces_) {
        if (cleanIp(iface.ipAddress) == target) return &iface;
    }
    return nullptr;
}

const std::vector<RouterInterface>& Router::routedInterfaces() const {
    return interfaces_;
}

void Router::addRoute(std::string destinationCidr,
                      std::string nextHopIp,
                      int outInterface,
                      int vlanId) {
    if (destinationCidr.empty()) throw std::invalid_argument("Route destination cannot be empty");
    if (outInterface <= 0) throw std::invalid_argument("Route output interface must be positive");
    if (vlanId != EthernetFrame::kNoVlan && (vlanId < 1 || vlanId > 4094)) {
        throw std::invalid_argument("Route VLAN ID must be in range 1..4094");
    }
    if (getInterface(outInterface) == nullptr) {
        throw std::invalid_argument("Route output interface does not exist: " +
                                    std::to_string(outInterface));
    }

    RoutingTableEntry entry;
    entry.destinationCidr = cidrNetwork(destinationCidr);
    entry.prefixLen = IPv4Packet::prefixLength(destinationCidr);
    entry.nextHopIp = cleanIp(nextHopIp);
    entry.outInterface = outInterface;
    entry.vlanId = vlanId;

    routingTable_.push_back(entry);
    routeRecords_.push_back(RouterRouteRecord{
        entry,
        RouteSource::Static,
        1
    });
}

void Router::clearRoutingTable() {
    routingTable_.clear();
    routeRecords_.clear();
    ripRoutes_.clear();

    for (const auto& iface : interfaces_) {
        RoutingTableEntry connected;
        connected.destinationCidr = cidrNetwork(iface.ipAddress);
        connected.prefixLen = IPv4Packet::prefixLength(iface.ipAddress);
        connected.nextHopIp = "";
        connected.outInterface = iface.port;
        connected.vlanId = iface.vlanId;
        routingTable_.push_back(connected);
        routeRecords_.push_back(RouterRouteRecord{
            connected,
            RouteSource::Connected,
            0
        });
    }
}

const std::vector<RoutingTableEntry>& Router::routingTable() const {
    return routingTable_;
}

const std::vector<RIPLearnedRoute>& Router::ripRoutes() const {
    return ripRoutes_;
}

std::vector<RIPEntry> Router::ripAdvertisedRoutes() const {
    return ripAdvertisedRoutesForInterface(0, EthernetFrame::kNoVlan);
}

std::vector<RIPEntry> Router::ripAdvertisedRoutesForInterface(int outPort,
                                                              int outVlanId) const {
    std::vector<RIPEntry> entries;
    entries.reserve(routeRecords_.size());

    for (const auto& record : routeRecords_) {
        bool splitHorizonSuppressed =
            outPort > 0 &&
            record.source == RouteSource::Rip &&
            record.entry.outInterface == outPort &&
            record.entry.vlanId == outVlanId;
        if (splitHorizonSuppressed) {
            continue;
        }

        RIPEntry entry;
        entry.destinationNetwork = record.entry.destinationCidr;
        entry.prefixLen = record.entry.prefixLen;
        entry.nextHop = record.entry.nextHopIp;
        entry.metric = std::max<std::uint32_t>(1, record.metric);
        entries.push_back(std::move(entry));
    }

    return entries;
}

const RoutingTableEntry* Router::longestPrefixMatch(const std::string& destinationIp) const {
    const RoutingTableEntry* best = nullptr;
    std::string cleanDestination = cleanIp(destinationIp);

    for (const auto& route : routingTable_) {
        if (!routeMatches(route, cleanDestination)) continue;
        if (best == nullptr || route.prefixLen > best->prefixLen) {
            best = &route;
        }
    }

    return best;
}

const RouterRouteRecord* Router::routeRecordFor(const RoutingTableEntry* route) const {
    if (route == nullptr) return nullptr;
    for (const auto& record : routeRecords_) {
        if (record.entry.destinationCidr == route->destinationCidr &&
            record.entry.nextHopIp == route->nextHopIp &&
            record.entry.outInterface == route->outInterface &&
            record.entry.vlanId == route->vlanId) {
            return &record;
        }
    }
    return nullptr;
}

void Router::printRoutingTable(std::ostream& out) const {
    out << "[" << name() << "] Routing Table\n";
    out << "  " << std::left
        << std::setw(20) << "DESTINATION"
        << std::setw(16) << "NEXT_HOP"
        << std::setw(8) << "IFACE"
        << std::setw(8) << "VLAN"
        << std::setw(10) << "SOURCE"
        << "METRIC\n";

    for (const auto& route : routingTable_) {
        const RouterRouteRecord* record = routeRecordFor(&route);
        out << "  " << std::left
            << std::setw(20) << route.destinationCidr
            << std::setw(16) << (route.nextHopIp.empty() ? "connected" : route.nextHopIp)
            << std::setw(8) << route.outInterface
            << std::setw(8) << (route.vlanId == EthernetFrame::kNoVlan ? "-" : std::to_string(route.vlanId))
            << std::setw(10) << (record ? routeSourceName(record->source) : "unknown")
            << (record ? record->metric : 1)
            << '\n';
    }
}

void Router::printRipTable(std::ostream& out) const {
    std::vector<RIPEntry> advertised = ripAdvertisedRoutes();

    out << "[" << name() << "] RIP Table (RIPv2)\n";
    out << "  Local routes ready to advertise (" << advertised.size() << "):\n";
    if (advertised.empty()) {
        out << "    <empty>\n";
    } else {
        out << "    " << std::left
            << std::setw(20) << "DESTINATION"
            << std::setw(16) << "NEXT_HOP"
            << "METRIC\n";
        for (const auto& entry : advertised) {
            out << "    " << std::left
                << std::setw(20) << entry.destinationNetwork
                << std::setw(16) << (entry.nextHop.empty() ? "0.0.0.0" : entry.nextHop)
                << entry.metric << '\n';
        }
    }

    out << "  Learned RIP routes (" << ripRoutes_.size() << "):\n";
    if (ripRoutes_.empty()) {
        out << "    <empty>\n";
        return;
    }

    out << "    " << std::left
        << std::setw(20) << "DESTINATION"
        << std::setw(16) << "NEXT_HOP"
        << std::setw(8) << "METRIC"
        << std::setw(16) << "LEARNED_FROM"
        << "IFACE\n";
    for (const auto& route : ripRoutes_) {
        out << "    " << std::left
            << std::setw(20) << route.entry.destinationNetwork
            << std::setw(16) << (route.entry.nextHop.empty() ? "0.0.0.0" : route.entry.nextHop)
            << std::setw(8) << route.entry.metric
            << std::setw(16) << route.learnedFromIp
            << route.learnedInterface;
        if (route.learnedVlanId != EthernetFrame::kNoVlan) {
            out << "." << route.learnedVlanId;
        }
        out << '\n';
    }
}

void Router::sendRipUpdate() {
    std::size_t sent = 0;
    for (const auto& routedInterface : interfaces_) {
        Interface* iface = getInterface(routedInterface.port);
        if (iface == nullptr || !iface->isConnected()) {
            continue;
        }

        std::string sourceIp = sourceIpForPort(routedInterface.port,
                                               routedInterface.vlanId);
        if (sourceIp.empty()) {
            continue;
        }

        std::vector<RIPEntry> entries =
            ripAdvertisedRoutesForInterface(routedInterface.port,
                                            routedInterface.vlanId);
        RIPMessage message = RIPMessage::response(std::move(entries));
        ByteBuffer ripPayload = message.toBytes();

        UDPDatagram udp(kRIPPort, kRIPPort, ripPayload);
        udp.recomputeChecksum(sourceIp, kLimitedBroadcastIp);

        IPv4Packet ip(sourceIp,
                      kLimitedBroadcastIp,
                      kIPProtocolUDP,
                      udp.toBytes(),
                      1);

        EthernetFrame frame(kBroadcastMac,
                            iface->macAddress(),
                            kEtherTypeIPv4,
                            ip.toBytes(),
                            routedInterface.vlanId);

        std::cout << "[" << name() << ":RIP] Broadcast update "
                  << message.entries.size() << " route(s) from "
                  << sourceIp << " via port " << routedInterface.port;
        if (routedInterface.vlanId != EthernetFrame::kNoVlan) {
            std::cout << " VLAN " << routedInterface.vlanId;
        }
        std::cout << "\n";

        iface->send(frame.toBytes());
        ++sent;
    }

    if (sent == 0) {
        std::cout << "[" << name()
                  << ":RIP] no connected routed interface to broadcast update\n";
    }
}

void Router::purgeRipRoutesForInterface(int port, int vlanId) {
    auto matchesInterface = [port, vlanId](int routePort, int routeVlanId) {
        if (routePort != port) return false;
        return vlanId == EthernetFrame::kNoVlan || routeVlanId == vlanId;
    };

    std::size_t oldLearnedSize = ripRoutes_.size();
    ripRoutes_.erase(
        std::remove_if(ripRoutes_.begin(), ripRoutes_.end(),
            [&](const RIPLearnedRoute& route) {
                return matchesInterface(route.learnedInterface,
                                        route.learnedVlanId);
            }),
        ripRoutes_.end());

    std::size_t oldRecordSize = routeRecords_.size();
    routeRecords_.erase(
        std::remove_if(routeRecords_.begin(), routeRecords_.end(),
            [&](const RouterRouteRecord& record) {
                return record.source == RouteSource::Rip &&
                       matchesInterface(record.entry.outInterface,
                                        record.entry.vlanId);
            }),
        routeRecords_.end());

    std::size_t removedLearned = oldLearnedSize - ripRoutes_.size();
    std::size_t removedRecords = oldRecordSize - routeRecords_.size();
    if (removedRecords > 0) {
        rebuildRoutingTableFromRecords();
    }
    if (removedLearned > 0 || removedRecords > 0) {
        std::cout << "[" << name() << ":RIP] purged "
                  << removedLearned << " learned route(s) on port "
                  << port;
        if (vlanId != EthernetFrame::kNoVlan) {
            std::cout << " VLAN " << vlanId;
        }
        std::cout << "\n";
    }
}

void Router::printInterfaces(std::ostream& out) const {
    out << "[" << name() << "] Interfaces\n";
    out << "  " << std::left
        << std::setw(8) << "PORT"
        << std::setw(20) << "IP/CIDR"
        << std::setw(8) << "VLAN"
        << std::setw(20) << "MAC"
        << "STATUS\n";

    for (const auto& iface : interfaces_) {
        Interface* physical = getInterface(iface.port);
        out << "  " << std::left
            << std::setw(8) << iface.port
            << std::setw(20) << iface.ipAddress
            << std::setw(8) << (iface.vlanId == EthernetFrame::kNoVlan ? "-" : std::to_string(iface.vlanId))
            << std::setw(20) << (physical ? physical->macAddress() : "-")
            << ((physical && physical->isConnected()) ? "up" : "down")
            << '\n';
    }
}

bool Router::hasArpEntry(const std::string& ipAddress) const {
    return arpCache_.count(cleanIp(ipAddress)) > 0;
}

std::string Router::lookupArp(const std::string& ipAddress) const {
    auto found = arpCache_.find(cleanIp(ipAddress));
    return found == arpCache_.end() ? "" : found->second.macAddress;
}

void Router::updateArpCache(const std::string& ipAddress,
                            const std::string& macAddress,
                            int interfacePort) {
    std::string ip = cleanIp(ipAddress);
    arpCache_[ip] = RouterArpEntry{ip, lower(macAddress), interfacePort};
}

void Router::clearArpCache() {
    arpCache_.clear();
    arpQueue_.clear();
}

void Router::printArpCache(std::ostream& out) const {
    out << "[" << name() << "] ARP Cache\n";
    if (arpCache_.empty()) {
        out << "  <empty>\n";
        return;
    }

    for (const auto& item : arpCache_) {
        out << "  " << item.second.ipAddress
            << " -> " << item.second.macAddress
            << " via port " << item.second.interfacePort << '\n';
    }
}

bool Router::ownsIp(const std::string& ipAddress) const {
    return interfaceForIp(ipAddress) != nullptr;
}

bool Router::acceptsVlan(int port, int vlanId) const {
    for (const auto& iface : interfaces_) {
        if (iface.port != port) continue;
        if (iface.vlanId == EthernetFrame::kNoVlan) return true;
        if (iface.vlanId == vlanId) return true;
    }
    return false;
}

const RouterInterface* Router::interfaceByPortAndVlan(int port, int vlanId) const {
    const RouterInterface* untagged = nullptr;

    for (const auto& iface : interfaces_) {
        if (iface.port != port) continue;

        if (iface.vlanId == vlanId) return &iface;
        if (iface.vlanId == EthernetFrame::kNoVlan) untagged = &iface;
    }

    return untagged;
}

int Router::effectiveVlanForRoute(const RoutingTableEntry& route) const {
    if (route.vlanId != EthernetFrame::kNoVlan) return route.vlanId;

    const RouterInterface* iface = interfaceByPort(route.outInterface);
    return iface ? iface->vlanId : EthernetFrame::kNoVlan;
}

std::string Router::interfaceMac(int port) const {
    Interface* iface = getInterface(port);
    if (iface == nullptr) {
        throw std::runtime_error("Router " + name() + " has no interface on port " +
                                 std::to_string(port));
    }
    return iface->macAddress();
}

std::string Router::sourceIpForPort(int port, int vlanId) const {
    if (const RouterInterface* iface = interfaceByPortAndVlan(port, vlanId)) {
        return cleanIp(iface->ipAddress);
    }

    return "";
}

std::string Router::nextHopForRoute(const RoutingTableEntry& route,
                                    const std::string& destinationIp) const {
    return noNextHop(route.nextHopIp) ? cleanIp(destinationIp) : cleanIp(route.nextHopIp);
}

void Router::queuePacket(const std::string& nextHopIp,
                         int outInterface,
                         const ByteBuffer& l3Bytes,
                         int vlanId) {
    arpQueue_[cleanIp(nextHopIp)].push_back(RouterPendingPacket{
        l3Bytes,
        outInterface,
        vlanId
    });
}

void Router::flushQueuedPackets(const std::string& nextHopIp) {
    std::string ip = cleanIp(nextHopIp);
    auto found = arpQueue_.find(ip);
    if (found == arpQueue_.end()) return;

    std::cout << "[" << name() << "] Lepas " << found->second.size()
              << " paket antrean untuk " << ip << "\n";

    auto queued = std::move(found->second);
    arpQueue_.erase(found);

    for (const auto& packet : queued) {
        sendLayer3Packet(ip, packet.outInterface, packet.l3Bytes, packet.vlanId);
    }
}

void Router::sendArpRequest(const std::string& targetIp, int outInterface, int vlanId) {
    Interface* iface = getInterface(outInterface);
    if (iface == nullptr) {
        std::cout << "[" << name() << "] Tidak bisa ARP: interface "
                  << outInterface << " tidak ada\n";
        return;
    }

    std::string sourceIp = sourceIpForPort(outInterface, vlanId);
    if (sourceIp.empty()) {
        std::cout << "[" << name() << "] Tidak bisa ARP: IP source untuk port "
                  << outInterface << " tidak ditemukan\n";
        return;
    }

    ARPPacket arp(ARPOperation::Request,
                  iface->macAddress(),
                  sourceIp,
                  "00:00:00:00:00:00",
                  cleanIp(targetIp));

    EthernetFrame frame(kBroadcastMac,
                        iface->macAddress(),
                        kEtherTypeARP,
                        arp.toBytes(),
                        vlanId);

    std::cout << "[" << name() << "] ARP Request: Who has "
              << cleanIp(targetIp) << "? Tell " << sourceIp
              << " via port " << outInterface;
    if (vlanId != EthernetFrame::kNoVlan) std::cout << " VLAN " << vlanId;
    std::cout << "\n";

    iface->send(frame.toBytes());
}

void Router::sendLayer3Packet(const std::string& nextHopIp,
                              int outInterface,
                              const ByteBuffer& l3Bytes,
                              int vlanId) {
    Interface* iface = getInterface(outInterface);
    if (iface == nullptr) {
        std::cout << "[" << name() << "] Drop packet: interface "
                  << outInterface << " tidak ada\n";
        return;
    }

    std::string cleanNextHop = cleanIp(nextHopIp);
    std::string dstMac = lookupArp(cleanNextHop);

    if (dstMac.empty()) {
        std::cout << "[" << name() << "] ARP cache miss untuk "
                  << cleanNextHop << ", paket diantrekan\n";
        queuePacket(cleanNextHop, outInterface, l3Bytes, vlanId);
        sendArpRequest(cleanNextHop, outInterface, vlanId);
        return;
    }

    EthernetFrame frame(dstMac,
                        iface->macAddress(),
                        kEtherTypeIPv4,
                        l3Bytes,
                        vlanId);

    std::cout << "[" << name() << "] Forward IPv4 ke next-hop "
              << cleanNextHop << " (" << dstMac << ") via port "
              << outInterface;
    if (vlanId != EthernetFrame::kNoVlan) std::cout << " VLAN " << vlanId;
    std::cout << "\n";

    iface->send(frame.toBytes());
}

void Router::routePacket(Interface* ingressInterface,
                         IPv4Packet packet,
                         int ingressVlanId) {
    if (!packet.hasValidChecksum()) {
        std::cout << "[" << name() << "] Drop IPv4: checksum tidak valid\n";
        return;
    }

    int ingressPort = ingressInterface ? ingressInterface->portNumber() : 0;

    if (isLimitedBroadcastIp(packet.destinationIp)) {
        std::cout << "[" << name()
                  << "] Drop IPv4 limited broadcast: router tidak meneruskan "
                  << packet.destinationIp << "\n";
        return;
    }

    ACLPacketInfo aclInfo = aclInfoFromPacket(packet);
    if (!acl_.permits(aclInfo)) {
        std::cout << "[" << name() << "] ACL deny: "
                << aclInfo.sourceIp << " -> " << aclInfo.destinationIp
                << " proto=" << aclProtocolName(aclInfo.protocol)
                << " src_port=" << (aclInfo.sourcePort < 0 ? "any" : std::to_string(aclInfo.sourcePort))
                << " dst_port=" << (aclInfo.destinationPort < 0 ? "any" : std::to_string(aclInfo.destinationPort))
                << " (silent drop)\n";
        return;
    }

    nat_.translateInbound(packet, ingressPort);

    if (ownsIp(packet.destinationIp)) {
        if (packet.protocol != kIPProtocolICMP) {
            std::cout << "[" << name() << "] IPv4 untuk router sendiri, protocol "
                      << static_cast<int>(packet.protocol) << " belum didukung\n";
            return;
        }

        ICMPMessage request;
        try {
            request.fromBytes(packet.payload);
        } catch (const std::exception& e) {
            std::cout << "[" << name() << "] Drop ICMP lokal: " << e.what() << "\n";
            return;
        }

        if (!request.isEchoRequest()) return;

        ICMPMessage reply = ICMPMessage::echoReply(request);
        IPv4Packet ipReply(cleanIp(packet.destinationIp),
                           cleanIp(packet.sourceIp),
                           kIPProtocolICMP,
                           reply.toBytes(),
                           64);

        const RoutingTableEntry* route = longestPrefixMatch(packet.sourceIp);
        if (route == nullptr) {
            std::cout << "[" << name() << "] Tidak ada route balasan ke "
                      << packet.sourceIp << "\n";
            return;
        }

        sendLayer3Packet(nextHopForRoute(*route, packet.sourceIp),
                         route->outInterface,
                         ipReply.toBytes(),
                         effectiveVlanForRoute(*route));
        return;
    }

    if (packet.ttl <= 1) {
        std::cout << "[" << name() << "] TTL habis untuk packet ke "
                  << packet.destinationIp << "\n";
        sendIcmpTimeExceeded(packet, ingressPort, ingressVlanId);
        return;
    }

    packet.ttl -= 1;
    packet.recomputeChecksum();

    const RoutingTableEntry* route = longestPrefixMatch(packet.destinationIp);
    if (route == nullptr) {
        std::cout << "[" << name() << "] Destination unreachable: tidak ada route ke "
                  << packet.destinationIp << "\n";
        sendIcmpDestinationUnreachable(packet, ingressPort, ingressVlanId);
        return;
    }

    int outVlan = effectiveVlanForRoute(*route);
    int outPort = route->outInterface;
    std::string publicIp = sourceIpForPort(outPort, outVlan);

    nat_.translateOutbound(packet, ingressPort, outPort, publicIp);

    sendLayer3Packet(nextHopForRoute(*route, packet.destinationIp),
                     outPort,
                     packet.toBytes(),
                     outVlan);
}

void Router::sendIcmpTimeExceeded(const IPv4Packet& originalPacket,
                                  int ingressPort,
                                  int ingressVlanId) {
    ICMPMessage icmp = ICMPMessage::timeExceeded(originalHeaderAndEightBytes(originalPacket));

    std::string sourceIp = sourceIpForPort(ingressPort, ingressVlanId);
    if (sourceIp.empty()) sourceIp = cleanIp(originalPacket.destinationIp);

    IPv4Packet errorPacket(sourceIp,
                           cleanIp(originalPacket.sourceIp),
                           kIPProtocolICMP,
                           icmp.toBytes(),
                           64);

    const RoutingTableEntry* route = longestPrefixMatch(originalPacket.sourceIp);
    if (route == nullptr) return;

    sendLayer3Packet(nextHopForRoute(*route, originalPacket.sourceIp),
                     route->outInterface,
                     errorPacket.toBytes(),
                     effectiveVlanForRoute(*route));
}

void Router::sendIcmpDestinationUnreachable(const IPv4Packet& originalPacket,
                                            int ingressPort,
                                            int ingressVlanId) {
    ICMPMessage icmp = ICMPMessage::destinationUnreachable(
        originalHeaderAndEightBytes(originalPacket),
        kICMPCodeHostUnreachable);

    std::string sourceIp = sourceIpForPort(ingressPort, ingressVlanId);
    if (sourceIp.empty()) sourceIp = cleanIp(originalPacket.destinationIp);

    IPv4Packet errorPacket(sourceIp,
                           cleanIp(originalPacket.sourceIp),
                           kIPProtocolICMP,
                           icmp.toBytes(),
                           64);

    const RoutingTableEntry* route = longestPrefixMatch(originalPacket.sourceIp);
    if (route == nullptr) return;

    sendLayer3Packet(nextHopForRoute(*route, originalPacket.sourceIp),
                     route->outInterface,
                     errorPacket.toBytes(),
                     effectiveVlanForRoute(*route));
}

void Router::handleReceive(Interface* sourceInterface, const ByteBuffer& rawBytes) {
    if (sourceInterface == nullptr) return;

    EthernetFrame frame;
    try {
        frame.fromBytes(rawBytes);
    } catch (const std::exception& e) {
        std::cout << "[" << name() << "] Drop malformed Ethernet frame: "
                  << e.what() << "\n";
        return;
    }

    int ingressPort = sourceInterface->portNumber();
    int vlanId = frame.vlanId;

    if (!acceptsVlan(ingressPort, vlanId)) {
        std::cout << "[" << name() << "] Drop frame: VLAN tidak cocok pada port "
                  << ingressPort << "\n";
        return;
    }

    std::string ownMac = lower(interfaceMac(ingressPort));
    std::string destMac = lower(frame.destMac);

    if (!frame.isBroadcast() && destMac != ownMac) {
        return;
    }

    if (frame.etherType == kEtherTypeARP) {
        handleARP(sourceInterface, frame.payload, vlanId);
        return;
    }

    if (frame.etherType == kEtherTypeIPv4) {
        handleIPv4(sourceInterface, frame.payload, vlanId);
        return;
    }

    std::cout << "[" << name() << "] Drop unsupported EtherType 0x"
              << std::hex << frame.etherType << std::dec << "\n";
}

void Router::handleARP(Interface* sourceInterface, const ByteBuffer& payload, int vlanId) {
    ARPPacket packet;
    try {
        packet.fromBytes(payload);
    } catch (const std::exception& e) {
        std::cout << "[" << name() << "] Drop invalid ARP: " << e.what() << "\n";
        return;
    }

    int port = sourceInterface->portNumber();
    updateArpCache(packet.senderIp, packet.senderMac, port);

    if (packet.isReply()) {
        std::cout << "[" << name() << "] ARP Reply diterima: "
                  << packet.senderIp << " -> " << packet.senderMac << "\n";
        flushQueuedPackets(packet.senderIp);
        return;
    }

    if (!packet.isRequest()) return;

    const RouterInterface* targetInterface = interfaceByPortAndVlan(port, vlanId);
    if (targetInterface == nullptr ||
        cleanIp(targetInterface->ipAddress) != cleanIp(packet.targetIp)) {
        return;
    }

    ARPPacket reply(ARPOperation::Reply,
                    interfaceMac(port),
                    cleanIp(targetInterface->ipAddress),
                    packet.senderMac,
                    packet.senderIp);

    EthernetFrame frame(packet.senderMac,
                        interfaceMac(port),
                        kEtherTypeARP,
                        reply.toBytes(),
                        vlanId);

    std::cout << "[" << name() << "] ARP Request untuk IP router "
              << packet.targetIp << ", kirim ARP Reply\n";

    sourceInterface->send(frame.toBytes());
}

void Router::handleIPv4(Interface* sourceInterface, const ByteBuffer& payload, int vlanId) {
    IPv4Packet packet;
    try {
        packet.fromBytes(payload);
    } catch (const std::exception& e) {
        std::cout << "[" << name() << "] Drop invalid IPv4: " << e.what() << "\n";
        return;
    }

    std::cout << "[" << name() << "] Terima IPv4 "
              << packet.sourceIp << " -> " << packet.destinationIp
              << " TTL=" << static_cast<int>(packet.ttl) << "\n";

    if (packet.protocol == kIPProtocolUDP &&
        (isLimitedBroadcastIp(packet.destinationIp) || ownsIp(packet.destinationIp)) &&
        handleRipDatagram(sourceInterface, packet, vlanId)) {
        return;
    }

    routePacket(sourceInterface, packet, vlanId);
}

bool Router::handleRipDatagram(Interface* sourceInterface,
                               const IPv4Packet& packet,
                               int vlanId) {
    UDPDatagram datagram;
    try {
        datagram.fromBytes(packet.payload);
    } catch (const std::exception&) {
        return false;
    }

    if (datagram.destinationPort != kRIPPort) {
        return false;
    }

    if (datagram.datagramLengthBytes() != datagram.length) {
        std::cout << "[" << name() << ":RIP] drop invalid UDP length from "
                  << packet.sourceIp << "\n";
        return true;
    }

    if (!datagram.hasValidChecksum(cleanIp(packet.sourceIp),
                                   cleanIp(packet.destinationIp))) {
        std::cout << "[" << name() << ":RIP] drop invalid UDP checksum from "
                  << packet.sourceIp << "\n";
        return true;
    }

    if (ownsIp(packet.sourceIp)) {
        return true;
    }

    RIPMessage message;
    try {
        message.fromBytes(datagram.payload);
    } catch (const std::exception& e) {
        std::cout << "[" << name() << ":RIP] drop invalid RIP message from "
                  << packet.sourceIp << ": " << e.what() << "\n";
        return true;
    }

    int ingressPort = sourceInterface ? sourceInterface->portNumber() : 0;
    if (message.command != RIPCommand::Response) {
        std::cout << "[" << name() << ":RIP] ignore non-response from "
                  << packet.sourceIp << "\n";
        return true;
    }

    std::cout << "[" << name() << ":RIP] Received update from "
              << cleanIp(packet.sourceIp) << " with "
              << message.entries.size() << " route(s)\n";
    applyRipMessage(message, cleanIp(packet.sourceIp), ingressPort, vlanId);
    return true;
}

void Router::applyRipMessage(const RIPMessage& message,
                             const std::string& sourceIp,
                             int ingressPort,
                             int vlanId) {
    for (const auto& advertised : message.entries) {
        bool connectedLocal = false;
        for (const auto& route : routingTable_) {
            if (noNextHop(route.nextHopIp) &&
                route.destinationCidr == advertised.destinationNetwork) {
                connectedLocal = true;
                break;
            }
        }
        if (connectedLocal) {
            std::cout << "[" << name() << ":RIP] ignore local network "
                      << advertised.destinationNetwork << " from "
                      << sourceIp << "\n";
            continue;
        }

        std::uint32_t metric = incrementRipMetric(advertised.metric);
        auto sameDestination = [&](const RIPLearnedRoute& route) {
            return route.entry.destinationNetwork == advertised.destinationNetwork;
        };
        auto existing = std::find_if(ripRoutes_.begin(), ripRoutes_.end(),
                                     sameDestination);

        if (metric >= kRIPMaxMetric) {
            if (existing != ripRoutes_.end() &&
                existing->learnedFromIp == sourceIp) {
                std::cout << "[" << name() << ":RIP] remove unreachable "
                          << advertised.destinationNetwork << " from "
                          << sourceIp << "\n";
                ripRoutes_.erase(existing);
                removeRipRouteRecord(advertised.destinationNetwork, sourceIp);
            } else {
                std::cout << "[" << name() << ":RIP] ignore unreachable "
                          << advertised.destinationNetwork << " from "
                          << sourceIp << "\n";
            }
            continue;
        }

        RIPLearnedRoute learned;
        learned.entry.destinationNetwork = advertised.destinationNetwork;
        learned.entry.prefixLen = advertised.prefixLen;
        learned.entry.nextHop = sourceIp;
        learned.entry.metric = metric;
        learned.learnedFromIp = sourceIp;
        learned.learnedInterface = ingressPort;
        learned.learnedVlanId = vlanId;

        if (existing == ripRoutes_.end()) {
            std::cout << "[" << name() << ":RIP] learn "
                      << learned.entry.destinationNetwork
                      << " via " << learned.entry.nextHop
                      << " metric " << learned.entry.metric << "\n";
            ripRoutes_.push_back(std::move(learned));
            upsertRipRouteRecord(ripRoutes_.back());
            continue;
        }

        bool sameSource = existing->learnedFromIp == sourceIp;
        if (sameSource || metric < existing->entry.metric) {
            std::cout << "[" << name() << ":RIP] update "
                      << learned.entry.destinationNetwork
                      << " via " << learned.entry.nextHop
                      << " metric " << learned.entry.metric << "\n";
            *existing = std::move(learned);
            upsertRipRouteRecord(*existing);
        } else {
            std::cout << "[" << name() << ":RIP] keep existing "
                      << existing->entry.destinationNetwork
                      << " metric " << existing->entry.metric
                      << ", ignore metric " << metric
                      << " from " << sourceIp << "\n";
        }
    }
}

void Router::rebuildRoutingTableFromRecords() {
    routingTable_.clear();
    routingTable_.reserve(routeRecords_.size());
    for (const auto& record : routeRecords_) {
        routingTable_.push_back(record.entry);
    }
}

bool Router::hasNonRipRouteTo(const std::string& destinationCidr) const {
    std::string normalized = cidrNetwork(destinationCidr);
    for (const auto& record : routeRecords_) {
        if (record.entry.destinationCidr == normalized &&
            record.source != RouteSource::Rip) {
            return true;
        }
    }
    return false;
}

void Router::upsertRipRouteRecord(const RIPLearnedRoute& learned) {
    if (hasNonRipRouteTo(learned.entry.destinationNetwork)) {
        return;
    }

    RoutingTableEntry entry;
    entry.destinationCidr = cidrNetwork(learned.entry.destinationNetwork);
    entry.prefixLen = learned.entry.prefixLen;
    entry.nextHopIp = cleanIp(learned.entry.nextHop);
    entry.outInterface = learned.learnedInterface;
    entry.vlanId = learned.learnedVlanId;

    auto sameRipDestination = [&](const RouterRouteRecord& record) {
        return record.source == RouteSource::Rip &&
               record.entry.destinationCidr == entry.destinationCidr;
    };
    auto existing = std::find_if(routeRecords_.begin(), routeRecords_.end(),
                                 sameRipDestination);

    RouterRouteRecord record{entry, RouteSource::Rip, learned.entry.metric};
    if (existing == routeRecords_.end()) {
        routeRecords_.push_back(std::move(record));
    } else if (learned.entry.metric <= existing->metric ||
               existing->entry.nextHopIp == entry.nextHopIp) {
        *existing = std::move(record);
    }

    rebuildRoutingTableFromRecords();
}

void Router::removeRipRouteRecord(const std::string& destinationCidr,
                                  const std::string& nextHopIp) {
    std::string normalizedDestination = cidrNetwork(destinationCidr);
    std::string normalizedNextHop = cleanIp(nextHopIp);
    std::size_t originalSize = routeRecords_.size();

    routeRecords_.erase(std::remove_if(routeRecords_.begin(), routeRecords_.end(),
                                       [&](const RouterRouteRecord& record) {
                                           return record.source == RouteSource::Rip &&
                                                  record.entry.destinationCidr == normalizedDestination &&
                                                  record.entry.nextHopIp == normalizedNextHop;
                                       }),
                        routeRecords_.end());

    if (routeRecords_.size() != originalSize) {
        rebuildRoutingTableFromRecords();
    }
}

void Router::addAclRule(const ACLRule& rule) {
    acl_.addRule(rule);
}

bool Router::removeAclRule(std::size_t index) {
    return acl_.removeRule(index);
}

void Router::clearAclRules() {
    acl_.clear();
}

void Router::printAclRules(std::ostream& out) const {
    acl_.print(out);
}

void Router::markNatInside(int port) {
    if (interfaceByPort(port) == nullptr) {
        throw std::runtime_error("NAT inside requires a routed interface on port " +
                                 std::to_string(port));
    }
    nat_.markInside(port);
}

void Router::markNatOutside(int port) {
    if (interfaceByPort(port) == nullptr) {
        throw std::runtime_error("NAT outside requires a routed interface on port " +
                                 std::to_string(port));
    }
    nat_.markOutside(port);
}

void Router::clearNatTranslations() {
    nat_.clearTranslations();
}

std::size_t Router::natTranslationCount() const {
    return nat_.translationCount();
}

void Router::printNatTable(std::ostream& out) const {
    nat_.print(out);
}

} // namespace magi
