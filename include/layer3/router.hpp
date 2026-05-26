#pragma once

#include "core/node.hpp"
#include "layer3/ipv4.hpp"
#include "layer3/rip.hpp"
#include "layer3/acl.hpp"
#include "layer3/nat.hpp"

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <string>
#include <unordered_map>
#include <vector>

namespace magi {

struct RouterInterface {
    int port = 0;
    std::string ipAddress;
    int vlanId = -1;
};

struct RoutingTableEntry {
    std::string destinationCidr;
    int prefixLen = 0;
    std::string nextHopIp;
    int outInterface = 0;
    int vlanId = -1;
};

enum class RouteSource {
    Connected,
    Static,
    Rip
};

struct RouterRouteRecord {
    RoutingTableEntry entry;
    RouteSource source = RouteSource::Static;
    std::uint32_t metric = 1;
};

struct RouterArpEntry {
    std::string ipAddress;
    std::string macAddress;
    int interfacePort = 0;
};

struct RouterPendingPacket {
    ByteBuffer l3Bytes;
    int outInterface = 0;
    int vlanId = -1;
};

class Router : public Node {
public:
    explicit Router(std::string name);
    Router(std::string name,
           std::vector<RouterInterface> interfaces,
           std::vector<RoutingTableEntry> routingTable = {});

    void addRoutedInterface(int port, std::string ipAddress, int vlanId = -1);
    bool removeRoutedInterface(int port);
    const RouterInterface* interfaceByPort(int port) const;
    const RouterInterface* interfaceForIp(const std::string& ipAddress) const;
    const std::vector<RouterInterface>& routedInterfaces() const;

    void addRoute(std::string destinationCidr,
                  std::string nextHopIp,
                  int outInterface,
                  int vlanId = -1);
    void clearRoutingTable();
    const std::vector<RoutingTableEntry>& routingTable() const;
    const RoutingTableEntry* longestPrefixMatch(const std::string& destinationIp) const;
    void printRoutingTable(std::ostream& out) const;
    void printInterfaces(std::ostream& out) const;
    const std::vector<RIPLearnedRoute>& ripRoutes() const;
    std::vector<RIPEntry> ripAdvertisedRoutes() const;
    void printRipTable(std::ostream& out) const;
    void sendRipUpdate();
    void purgeRipRoutesForInterface(int port, int vlanId = -1);

    bool hasArpEntry(const std::string& ipAddress) const;
    std::string lookupArp(const std::string& ipAddress) const;
    void updateArpCache(const std::string& ipAddress,
                        const std::string& macAddress,
                        int interfacePort);
    void clearArpCache();
    void printArpCache(std::ostream& out) const;

    void routePacket(Interface* ingressInterface,
                     IPv4Packet packet,
                     int ingressVlanId = -1);
    void sendLayer3Packet(const std::string& nextHopIp,
                          int outInterface,
                          const ByteBuffer& l3Bytes,
                          int vlanId = -1);
    void sendArpRequest(const std::string& targetIp, int outInterface, int vlanId = -1);
    void sendIcmpTimeExceeded(const IPv4Packet& originalPacket,
                              int ingressPort,
                              int ingressVlanId = -1);
    void sendIcmpDestinationUnreachable(const IPv4Packet& originalPacket,
                                        int ingressPort,
                                        int ingressVlanId = -1);

    void handleReceive(Interface* sourceInterface, const ByteBuffer& rawBytes) override;

    void addAclRule(const ACLRule& rule);
    bool removeAclRule(std::size_t index);
    void clearAclRules();
    void printAclRules(std::ostream& out) const;

    void markNatInside(int port);
    void markNatOutside(int port);
    void clearNatTranslations();
    std::size_t natTranslationCount() const;
    void printNatTable(std::ostream& out) const;

private:
    std::vector<RouterInterface> interfaces_;
    std::vector<RoutingTableEntry> routingTable_;
    std::vector<RouterRouteRecord> routeRecords_;
    std::vector<RIPLearnedRoute> ripRoutes_;
    std::unordered_map<std::string, RouterArpEntry> arpCache_;
    std::unordered_map<std::string, std::vector<RouterPendingPacket>> arpQueue_;
    AccessControlList acl_;
    NATTable nat_;

    bool ownsIp(const std::string& ipAddress) const;
    const RouterRouteRecord* routeRecordFor(const RoutingTableEntry* route) const;
    bool acceptsVlan(int port, int vlanId) const;
    const RouterInterface* interfaceByPortAndVlan(int port, int vlanId) const;
    int effectiveVlanForRoute(const RoutingTableEntry& route) const;
    std::string interfaceMac(int port) const;
    std::string sourceIpForPort(int port, int vlanId = -1) const;
    std::string nextHopForRoute(const RoutingTableEntry& route,
                                const std::string& destinationIp) const;
    void queuePacket(const std::string& nextHopIp,
                     int outInterface,
                     const ByteBuffer& l3Bytes,
                     int vlanId);
    void flushQueuedPackets(const std::string& nextHopIp);
    void handleARP(Interface* sourceInterface, const ByteBuffer& payload, int vlanId);
    void handleIPv4(Interface* sourceInterface, const ByteBuffer& payload, int vlanId);
    bool handleRipDatagram(Interface* sourceInterface,
                           const IPv4Packet& packet,
                           int vlanId);
    void applyRipMessage(const RIPMessage& message,
                         const std::string& sourceIp,
                         int ingressPort,
                         int vlanId);
    void rebuildRoutingTableFromRecords();
    bool hasNonRipRouteTo(const std::string& destinationCidr) const;
    std::vector<RIPEntry> ripAdvertisedRoutesForInterface(int outPort,
                                                          int outVlanId) const;
    void upsertRipRouteRecord(const RIPLearnedRoute& learned);
    void removeRipRouteRecord(const std::string& destinationCidr,
                              const std::string& nextHopIp);
};

} // namespace magi
