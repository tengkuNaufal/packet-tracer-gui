#pragma once

#include "core/node.hpp"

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
    void sendEthernetFrame(const std::string& dstMac,
                           std::uint16_t etherType,
                           const ByteBuffer& payload);

    void handleReceive(Interface* sourceInterface, const ByteBuffer& rawBytes) override;

private:
    std::string ipAddress_;
    std::string defaultGateway_;
    std::unordered_map<std::string, ARPCacheEntry> arpCache_;
    std::unordered_map<std::string, std::vector<ByteBuffer>> arpQueue_;

    void handleARP(const ByteBuffer& payload);
};

} // namespace magi
