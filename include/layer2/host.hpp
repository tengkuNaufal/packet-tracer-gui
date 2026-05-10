#pragma once

#include "core/node.hpp"

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <string>
#include <unordered_map>
#include <vector>

namespace magi {

struct ARPCacheEntry {
    std::string ipAddress;
    std::string macAddress;
};

enum class IcmpObservationType {
    None,
    EchoReply,
    TimeExceeded,
    DestinationUnreachable
};

struct IcmpObservation {
    IcmpObservationType type = IcmpObservationType::None;
    std::string sourceIp;
    std::string destinationIp;
    std::uint8_t ttl = 0;
    std::uint8_t code = 0;
    std::uint16_t sequenceNumber = 0;
    std::size_t payloadBytes = 0;
    std::string message;
};

class Host : public Node {
public:
    Host(std::string name,
         std::string ipAddress = {},
         std::string defaultGateway = {});

    const std::string& ipAddress() const;
    const std::string& defaultGateway() const;

    void setIpAddress(std::string ipAddress);
    void setDefaultGateway(std::string defaultGateway);
    void clearArpCache();

    std::string getIP() const;
    int getPrefixLen() const;
    bool isSameSubnet(const std::string& targetIp) const;
    std::string getMAC() const;
    std::string resolveNextHop(const std::string& targetIp) const;

    bool hasArpEntry(const std::string& ipAddress) const;
    std::string lookupArp(const std::string& ipAddress) const;
    void updateArpCache(const std::string& ipAddress, const std::string& macAddress);
    void printArpCache(std::ostream& out) const;

    void queuePacket(const std::string& targetIp, const ByteBuffer& l3Bytes);
    void flushQueue(const std::string& targetIp);

    void sendArpRequest(const std::string& targetIp);
    void sendLayer3Packet(const std::string& targetIp, const ByteBuffer& l3Bytes);
    void sendIcmpEchoRequest(const std::string& targetIp,
                             std::uint8_t ttl,
                             std::uint16_t sequenceNumber);
    void sendEthernetFrame(const std::string& dstMac,
                           std::uint16_t etherType,
                           const ByteBuffer& payload);

    void clearLastIcmpObservation();
    bool hasLastIcmpObservation() const;
    const IcmpObservation& lastIcmpObservation() const;

    void handleReceive(Interface* sourceInterface, const ByteBuffer& rawBytes) override;

private:
    std::string ipAddress_;
    std::string defaultGateway_;
    std::unordered_map<std::string, ARPCacheEntry> arpCache_;
    std::unordered_map<std::string, std::vector<ByteBuffer>> arpQueue_;
    bool hasLastIcmpObservation_ = false;
    IcmpObservation lastIcmpObservation_;

    void handleARP(const ByteBuffer& payload);
    void handleIPv4(const ByteBuffer& payload);
    void handleICMP(const class IPv4Packet& packet);
    void recordIcmpObservation(IcmpObservation observation);
};

} // namespace magi
