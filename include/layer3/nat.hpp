#pragma once

#include "layer3/ipv4.hpp"

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace magi {

struct NATTranslation {
    std::uint8_t protocol = 0;
    std::string privateIp;
    std::uint16_t privatePort = 0;
    std::string publicIp;
    std::uint16_t publicPort = 0;
    std::string remoteIp;
    std::uint16_t remotePort = 0;
};

class NATTable {
public:
    void markInside(int port);
    void markOutside(int port);
    bool isInside(int port) const;
    bool isOutside(int port) const;

    bool translateOutbound(IPv4Packet& packet,
                           int ingressPort,
                           int outPort,
                           const std::string& publicIp);

    bool translateInbound(IPv4Packet& packet, int ingressPort);

    void clearTranslations();
    std::size_t translationCount() const;

    void print(std::ostream& out) const;

private:
    std::vector<int> insidePorts_;
    std::vector<int> outsidePorts_;
    std::vector<NATTranslation> translations_;
    std::uint16_t nextPatPort_ = 40000;

    std::uint16_t allocatePort();
    NATTranslation* findOutbound(std::uint8_t protocol,
                                 const std::string& privateIp,
                                 std::uint16_t privatePort,
                                 const std::string& remoteIp,
                                 std::uint16_t remotePort);
    NATTranslation* findInbound(std::uint8_t protocol,
                                const std::string& publicIp,
                                std::uint16_t publicPort);
};

} // namespace magi