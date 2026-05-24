#include "layer3/rip.hpp"

#include "layer3/ipv4.hpp"

#include <cstddef>
#include <stdexcept>
#include <utility>

namespace magi {

namespace {

constexpr std::size_t kRIPHeaderBytes = 4;
constexpr std::size_t kRIPEntryBytes = 20;
constexpr std::uint16_t kRIPIPv4AddressFamily = 2;

std::uint32_t maskForPrefix(int prefixLen) {
    if (prefixLen < 0 || prefixLen > 32) {
        throw std::invalid_argument("RIP prefix length must be in 0..32");
    }
    return IPv4Packet::prefixMask(prefixLen);
}

int prefixForMask(std::uint32_t mask) {
    int prefix = 0;
    bool sawZero = false;

    for (int bit = 31; bit >= 0; --bit) {
        bool set = ((mask >> bit) & 1U) != 0;
        if (set && sawZero) {
            throw std::runtime_error("RIP subnet mask is not contiguous");
        }
        if (set) {
            ++prefix;
        } else {
            sawZero = true;
        }
    }
    return prefix;
}

std::string normalizeIpOrZero(const std::string& ip) {
    if (ip.empty()) return "0.0.0.0";
    return IPv4Packet::stripCidr(ip);
}

} // namespace

ByteBuffer RIPMessage::toBytes() const {
    if (version != kRIPVersion) {
        throw std::runtime_error("RIPMessage only supports RIPv2");
    }

    ByteBuffer out;
    out.reserve(kRIPHeaderBytes + entries.size() * kRIPEntryBytes);
    out.push_back(static_cast<std::uint8_t>(command));
    out.push_back(version);
    pushUint16Be(out, 0);

    for (const auto& entry : entries) {
        if (entry.metric < 1 || entry.metric > kRIPMaxMetric) {
            throw std::runtime_error("RIP metric must be in 1..16");
        }

        pushUint16Be(out, kRIPIPv4AddressFamily);
        pushUint16Be(out, 0);
        pushUint32Be(out, IPv4Packet::ipToUint32(
                          IPv4Packet::stripCidr(entry.destinationNetwork)));
        pushUint32Be(out, maskForPrefix(entry.prefixLen));
        pushUint32Be(out, IPv4Packet::ipToUint32(normalizeIpOrZero(entry.nextHop)));
        pushUint32Be(out, entry.metric);
    }

    return out;
}

void RIPMessage::fromBytes(const ByteBuffer& rawBytes) {
    if (rawBytes.size() < kRIPHeaderBytes) {
        throw std::runtime_error("RIPMessage::fromBytes: payload too short");
    }
    if ((rawBytes.size() - kRIPHeaderBytes) % kRIPEntryBytes != 0) {
        throw std::runtime_error("RIPMessage::fromBytes: invalid entry length");
    }

    std::uint8_t rawCommand = rawBytes[0];
    if (rawCommand != static_cast<std::uint8_t>(RIPCommand::Request) &&
        rawCommand != static_cast<std::uint8_t>(RIPCommand::Response)) {
        throw std::runtime_error("RIPMessage::fromBytes: unsupported command");
    }

    command = static_cast<RIPCommand>(rawCommand);
    version = rawBytes[1];
    if (version != kRIPVersion) {
        throw std::runtime_error("RIPMessage::fromBytes: unsupported RIP version");
    }

    entries.clear();
    for (std::size_t offset = kRIPHeaderBytes;
         offset < rawBytes.size();
         offset += kRIPEntryBytes) {
        std::uint16_t afi = readUint16Be(rawBytes, offset);
        if (afi != kRIPIPv4AddressFamily) {
            throw std::runtime_error("RIPMessage::fromBytes: only IPv4 AFI supported");
        }

        std::uint32_t network = readUint32Be(rawBytes, offset + 4);
        std::uint32_t mask = readUint32Be(rawBytes, offset + 8);
        std::uint32_t nextHop = readUint32Be(rawBytes, offset + 12);
        std::uint32_t metric = readUint32Be(rawBytes, offset + 16);
        if (metric < 1 || metric > kRIPMaxMetric) {
            throw std::runtime_error("RIPMessage::fromBytes: metric outside 1..16");
        }

        int prefixLen = prefixForMask(mask);
        RIPEntry entry;
        entry.destinationNetwork =
            IPv4Packet::uint32ToIp(network & mask) + "/" + std::to_string(prefixLen);
        entry.prefixLen = prefixLen;
        entry.nextHop = IPv4Packet::uint32ToIp(nextHop);
        entry.metric = metric;
        entries.push_back(std::move(entry));
    }
}

std::string RIPMessage::type() const {
    return "RIP";
}

RIPMessage RIPMessage::response(std::vector<RIPEntry> routes) {
    RIPMessage message;
    message.command = RIPCommand::Response;
    message.version = kRIPVersion;
    message.entries = std::move(routes);
    return message;
}

} // namespace magi
