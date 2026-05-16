#pragma once

#include "core/packet.hpp"
#include "layer7/magi_socket.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>

namespace magi {

class Host;

struct DNSCacheEntry {
    std::string hostname;
    std::string ipAddress;
    std::uint32_t ttlSeconds = 0;
    std::uint64_t expiresAtTick = 0;
};

class DNSClient {
public:
    explicit DNSClient(Host* hostNode);

    void setDnsServer(std::string ipAddress, std::uint16_t port = 53);
    const MagiSocketAddress& dnsServer() const;

    std::optional<std::string> resolve(const std::string& hostname);
    void cache(const std::string& hostname,
               const std::string& ipAddress,
               std::uint32_t ttlSeconds);
    void clearCache();

private:
    Host* hostNode_ = nullptr;
    MagiSocketAddress dnsServer_;
    std::unordered_map<std::string, DNSCacheEntry> cache_;
};

} // namespace magi
