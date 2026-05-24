#pragma once

#include "layer3/ipv4.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>


namespace magi {

constexpr std::uint8_t kIPFlagDF = 0x02; 
constexpr std::uint8_t kIPFlagMF = 0x01; 


class IPFragmenter {
public:
    static std::vector<IPv4Packet> fragment(const IPv4Packet& packet, std::size_t mtu);
};


class IPReassembler {
public:
    std::optional<IPv4Packet> insert(const IPv4Packet& fragment);

    void clear();

private:
    struct FragmentGroup {
        std::map<std::uint16_t, ByteBuffer> fragments;
        std::size_t totalPayloadSize = 0;
        bool lastFragmentSeen = false;
        IPv4Packet headerTemplate;  
    };

    std::map<std::string, FragmentGroup> buffer_;

    static std::string makeKey(const IPv4Packet& frag);
};

} // namespace magi