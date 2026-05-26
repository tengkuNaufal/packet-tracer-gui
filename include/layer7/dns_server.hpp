#pragma once

#include "layer7/dns_message.hpp"
#include "layer7/magi_socket.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>

namespace magi {

class Host;

struct DNSZoneRecord {
    std::string hostname;
    std::string ipAddress;
    std::uint32_t ttlSeconds = 300;
};

class DNSServer {
public:
    explicit DNSServer(Host* hostNode);

    void bind(const std::string& ipAddress, std::uint16_t port = 53);
    void start();
    void stop();
    bool isRunning() const;

    void addARecord(const std::string& hostname,
                    const std::string& ipAddress,
                    std::uint32_t ttlSeconds = 300);
    void removeRecord(const std::string& hostname);
    std::optional<DNSZoneRecord> lookup(const std::string& hostname) const;
    const std::unordered_map<std::string, DNSZoneRecord>& zone() const;

    std::size_t poll(std::size_t maxDatagrams = 16);

    void handleDatagram(const ByteBuffer& payload,
                        const MagiSocketAddress& sourceAddress);

private:
    Host* hostNode_ = nullptr;
    bool running_ = false;
    MagiSocketAddress listenAddress_;
    std::optional<MagiSocket> listener_;
    std::unordered_map<std::string, DNSZoneRecord> zone_;
};

} // namespace magi
