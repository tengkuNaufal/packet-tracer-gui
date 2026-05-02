#pragma once

#include "core/node.hpp"

#include <iosfwd>
#include <string>
#include <unordered_map>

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

    bool hasArpEntry(const std::string& ipAddress) const;
    std::string lookupArp(const std::string& ipAddress) const;
    void updateArpCache(const std::string& ipAddress, const std::string& macAddress);
    void printArpCache(std::ostream& out) const;

    void sendArpRequest(const std::string& targetIp);
    void handleReceive(Interface* sourceInterface, const ByteBuffer& rawBytes) override;

private:
    std::string ipAddress_;
    std::string defaultGateway_;
    std::unordered_map<std::string, ARPCacheEntry> arpCache_;
};

} // namespace magi
