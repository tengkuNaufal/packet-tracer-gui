#include "layer7/dhcp_message.hpp"

#include <array>
#include <cstddef>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace magi {

namespace {

constexpr std::size_t kBootpFixedHeaderBytes = 236;
constexpr std::uint32_t kDhcpMagicCookie = 0x63825363u;

constexpr std::uint8_t kOptionSubnetMask = 1;
constexpr std::uint8_t kOptionRouter = 3;
constexpr std::uint8_t kOptionDnsServer = 6;
constexpr std::uint8_t kOptionRequestedIp = 50;
constexpr std::uint8_t kOptionLeaseTime = 51;
constexpr std::uint8_t kOptionMessageType = 53;
constexpr std::uint8_t kOptionServerIdentifier = 54;
constexpr std::uint8_t kOptionParameterRequestList = 55;
constexpr std::uint8_t kOptionPad = 0;
constexpr std::uint8_t kOptionEnd = 255;

void pushU16(ByteBuffer& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<std::uint8_t>(value & 0xFF));
}

void pushU32(ByteBuffer& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<std::uint8_t>(value & 0xFF));
}

std::uint32_t readU32(const ByteBuffer& bytes, std::size_t offset) {
    if (offset + 4 > bytes.size()) {
        throw std::runtime_error("DHCP message truncated while reading uint32");
    }
    return (static_cast<std::uint32_t>(bytes[offset]) << 24) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 16) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 8) |
           static_cast<std::uint32_t>(bytes[offset + 3]);
}

std::array<std::uint8_t, 4> parseIpv4(const std::string& ipAddress) {
    std::array<std::uint8_t, 4> result{};
    std::istringstream stream(ipAddress);
    std::string token;

    for (int i = 0; i < 4; ++i) {
        if (!std::getline(stream, token, '.')) {
            throw std::runtime_error("Invalid DHCP IPv4 address: " + ipAddress);
        }

        std::size_t consumed = 0;
        int octet = std::stoi(token, &consumed);
        if (consumed != token.size() || octet < 0 || octet > 255) {
            throw std::runtime_error("Invalid DHCP IPv4 octet: " + token);
        }
        result[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(octet);
    }

    if (std::getline(stream, token, '.')) {
        throw std::runtime_error("Invalid DHCP IPv4 address: " + ipAddress);
    }

    return result;
}

void pushIpv4(ByteBuffer& out, const std::string& ipAddress) {
    auto octets = parseIpv4(ipAddress);
    out.insert(out.end(), octets.begin(), octets.end());
}

std::string readIpv4(const ByteBuffer& bytes, std::size_t offset) {
    if (offset + 4 > bytes.size()) {
        throw std::runtime_error("DHCP message truncated while reading IPv4 address");
    }
    return std::to_string(bytes[offset]) + "." +
           std::to_string(bytes[offset + 1]) + "." +
           std::to_string(bytes[offset + 2]) + "." +
           std::to_string(bytes[offset + 3]);
}

std::array<std::uint8_t, 16> parseHardwareAddress(const std::string& macAddress,
                                                  std::uint8_t hlen) {
    if (hlen > 16) {
        throw std::runtime_error("DHCP hardware address length exceeds chaddr field");
    }

    std::array<std::uint8_t, 16> result{};
    if (macAddress.empty()) {
        return result;
    }

    std::istringstream stream(macAddress);
    std::string token;
    int count = 0;
    while (std::getline(stream, token, ':')) {
        if (count >= hlen) {
            throw std::runtime_error("DHCP MAC address is longer than hlen");
        }
        if (token.size() != 2) {
            throw std::runtime_error("Invalid DHCP MAC address: " + macAddress);
        }

        std::size_t consumed = 0;
        int value = std::stoi(token, &consumed, 16);
        if (consumed != token.size() || value < 0 || value > 255) {
            throw std::runtime_error("Invalid DHCP MAC address: " + macAddress);
        }

        result[static_cast<std::size_t>(count)] = static_cast<std::uint8_t>(value);
        ++count;
    }

    if (count != hlen) {
        throw std::runtime_error("DHCP MAC address length does not match hlen");
    }

    return result;
}

std::string formatHardwareAddress(const ByteBuffer& bytes, std::size_t offset,
                                  std::uint8_t hlen) {
    if (hlen > 16 || offset + hlen > bytes.size()) {
        throw std::runtime_error("DHCP chaddr field is truncated");
    }

    std::ostringstream out;
    out << std::hex;
    for (std::uint8_t i = 0; i < hlen; ++i) {
        if (i > 0) {
            out << ':';
        }
        int byte = bytes[offset + i];
        const char* digits = "0123456789abcdef";
        out << digits[(byte >> 4) & 0x0F] << digits[byte & 0x0F];
    }
    return out.str();
}

void appendOption(ByteBuffer& out, std::uint8_t code, const ByteBuffer& value) {
    if (value.size() > 255) {
        throw std::runtime_error("DHCP option is too large");
    }
    out.push_back(code);
    out.push_back(static_cast<std::uint8_t>(value.size()));
    out.insert(out.end(), value.begin(), value.end());
}

void appendIpv4Option(ByteBuffer& out, std::uint8_t code, const std::string& ipAddress) {
    ByteBuffer value;
    pushIpv4(value, ipAddress);
    appendOption(out, code, value);
}

void appendU32Option(ByteBuffer& out, std::uint8_t code, std::uint32_t value) {
    ByteBuffer optionValue;
    pushU32(optionValue, value);
    appendOption(out, code, optionValue);
}

void parseOption(DHCPOptions& options, std::uint8_t code, const ByteBuffer& value) {
    options.rawOptions[code] = value;

    switch (code) {
        case kOptionMessageType:
            if (value.size() != 1) {
                throw std::runtime_error("DHCP message type option must be 1 byte");
            }
            options.messageType = static_cast<DHCPMessageType>(value[0]);
            break;

        case kOptionServerIdentifier:
            if (value.size() != 4) {
                throw std::runtime_error("DHCP server identifier option must be 4 bytes");
            }
            options.serverIdentifier = readIpv4(value, 0);
            break;

        case kOptionRequestedIp:
            if (value.size() != 4) {
                throw std::runtime_error("DHCP requested IP option must be 4 bytes");
            }
            options.requestedIpAddress = readIpv4(value, 0);
            break;

        case kOptionSubnetMask:
            if (value.size() != 4) {
                throw std::runtime_error("DHCP subnet mask option must be 4 bytes");
            }
            options.subnetMask = readIpv4(value, 0);
            break;

        case kOptionRouter:
            if (value.size() < 4) {
                throw std::runtime_error("DHCP router option must contain at least one IPv4 address");
            }
            options.router = readIpv4(value, 0);
            break;

        case kOptionDnsServer:
            if (value.size() < 4) {
                throw std::runtime_error("DHCP DNS option must contain at least one IPv4 address");
            }
            options.dnsServer = readIpv4(value, 0);
            break;

        case kOptionLeaseTime:
            if (value.size() != 4) {
                throw std::runtime_error("DHCP lease time option must be 4 bytes");
            }
            options.leaseTimeSeconds = readU32(value, 0);
            break;

        default:
            break;
    }
}

} // namespace

DHCPMessage DHCPMessage::discover(std::uint32_t transactionId,
                                  const std::string& clientMacAddress) {
    DHCPMessage message;
    message.op = 1;
    message.htype = 1;
    message.hlen = 6;
    message.xid = transactionId;
    message.clientIpAddress = "0.0.0.0";
    message.yourIpAddress = "0.0.0.0";
    message.serverIpAddress = "0.0.0.0";
    message.gatewayIpAddress = "0.0.0.0";
    message.clientHardwareAddress = clientMacAddress;
    message.options.messageType = DHCPMessageType::Discover;
    message.options.rawOptions[kOptionParameterRequestList] = ByteBuffer{
        kOptionSubnetMask,
        kOptionRouter,
        kOptionDnsServer,
        kOptionLeaseTime
    };
    return message;
}

DHCPMessage DHCPMessage::request(std::uint32_t transactionId,
                                 const std::string& clientMacAddress,
                                 const std::string& requestedIpAddress,
                                 const std::string& serverIdentifier) {
    DHCPMessage message = discover(transactionId, clientMacAddress);
    message.options.messageType = DHCPMessageType::Request;
    message.options.requestedIpAddress = requestedIpAddress;
    message.options.serverIdentifier = serverIdentifier;
    return message;
}

DHCPMessage DHCPMessage::offerFor(const DHCPMessage& discoverMessage,
                                  const std::string& offeredIpAddress,
                                  const std::string& serverIdentifier) {
    DHCPMessage message;
    message.op = 2;
    message.htype = discoverMessage.htype;
    message.hlen = discoverMessage.hlen;
    message.xid = discoverMessage.xid;
    message.clientIpAddress = "0.0.0.0";
    message.yourIpAddress = offeredIpAddress;
    message.serverIpAddress = serverIdentifier;
    message.gatewayIpAddress = "0.0.0.0";
    message.clientHardwareAddress = discoverMessage.clientHardwareAddress;
    message.options.messageType = DHCPMessageType::Offer;
    message.options.serverIdentifier = serverIdentifier;
    return message;
}

DHCPMessage DHCPMessage::ackFor(const DHCPMessage& requestMessage,
                                const std::string& leasedIpAddress,
                                const std::string& serverIdentifier) {
    DHCPMessage message;
    message.op = 2;
    message.htype = requestMessage.htype;
    message.hlen = requestMessage.hlen;
    message.xid = requestMessage.xid;
    message.clientIpAddress = "0.0.0.0";
    message.yourIpAddress = leasedIpAddress;
    message.serverIpAddress = serverIdentifier;
    message.gatewayIpAddress = "0.0.0.0";
    message.clientHardwareAddress = requestMessage.clientHardwareAddress;
    message.options.messageType = DHCPMessageType::Ack;
    message.options.serverIdentifier = serverIdentifier;
    return message;
}

ByteBuffer DHCPMessage::toBytes() const {
    if (hlen == 0 || hlen > 16) {
        throw std::runtime_error("DHCP hlen must be in range 1..16");
    }

    ByteBuffer out;
    out.reserve(kBootpFixedHeaderBytes + 64);

    out.push_back(op);
    out.push_back(htype);
    out.push_back(hlen);
    out.push_back(0); // hops
    pushU32(out, xid);
    pushU16(out, 0); // secs
    pushU16(out, 0x8000); // broadcast flag, useful during DORA before IP assignment
    pushIpv4(out, clientIpAddress);
    pushIpv4(out, yourIpAddress);
    pushIpv4(out, serverIpAddress);
    pushIpv4(out, gatewayIpAddress);

    auto chaddr = parseHardwareAddress(clientHardwareAddress, hlen);
    out.insert(out.end(), chaddr.begin(), chaddr.end());

    out.resize(44 + 64 + 128, 0);
    pushU32(out, kDhcpMagicCookie);

    if (options.messageType.has_value()) {
        appendOption(out, kOptionMessageType,
                     ByteBuffer{static_cast<std::uint8_t>(*options.messageType)});
    }
    if (options.requestedIpAddress.has_value()) {
        appendIpv4Option(out, kOptionRequestedIp, *options.requestedIpAddress);
    }
    if (options.serverIdentifier.has_value()) {
        appendIpv4Option(out, kOptionServerIdentifier, *options.serverIdentifier);
    }
    if (options.subnetMask.has_value()) {
        appendIpv4Option(out, kOptionSubnetMask, *options.subnetMask);
    }
    if (options.router.has_value()) {
        appendIpv4Option(out, kOptionRouter, *options.router);
    }
    if (options.dnsServer.has_value()) {
        appendIpv4Option(out, kOptionDnsServer, *options.dnsServer);
    }
    if (options.leaseTimeSeconds.has_value()) {
        appendU32Option(out, kOptionLeaseTime, *options.leaseTimeSeconds);
    }

    for (const auto& item : options.rawOptions) {
        std::uint8_t code = item.first;
        if (code == kOptionPad || code == kOptionEnd ||
            code == kOptionMessageType ||
            code == kOptionRequestedIp ||
            code == kOptionServerIdentifier ||
            code == kOptionSubnetMask ||
            code == kOptionRouter ||
            code == kOptionDnsServer ||
            code == kOptionLeaseTime) {
            continue;
        }
        appendOption(out, code, item.second);
    }

    out.push_back(kOptionEnd);
    return out;
}

DHCPMessage DHCPMessage::fromBytes(const ByteBuffer& bytes) {
    if (bytes.size() < kBootpFixedHeaderBytes + 4) {
        throw std::runtime_error("DHCP message is shorter than BOOTP header + magic cookie");
    }

    DHCPMessage message;
    message.op = bytes[0];
    message.htype = bytes[1];
    message.hlen = bytes[2];
    if (message.hlen == 0 || message.hlen > 16) {
        throw std::runtime_error("DHCP hlen must be in range 1..16");
    }

    message.xid = readU32(bytes, 4);
    message.clientIpAddress = readIpv4(bytes, 12);
    message.yourIpAddress = readIpv4(bytes, 16);
    message.serverIpAddress = readIpv4(bytes, 20);
    message.gatewayIpAddress = readIpv4(bytes, 24);
    message.clientHardwareAddress = formatHardwareAddress(bytes, 28, message.hlen);

    std::uint32_t cookie = readU32(bytes, kBootpFixedHeaderBytes);
    if (cookie != kDhcpMagicCookie) {
        throw std::runtime_error("Invalid DHCP magic cookie");
    }

    std::size_t offset = kBootpFixedHeaderBytes + 4;
    while (offset < bytes.size()) {
        std::uint8_t code = bytes[offset++];
        if (code == kOptionPad) {
            continue;
        }
        if (code == kOptionEnd) {
            break;
        }
        if (offset >= bytes.size()) {
            throw std::runtime_error("DHCP option length byte missing");
        }

        std::uint8_t length = bytes[offset++];
        if (offset + length > bytes.size()) {
            throw std::runtime_error("DHCP option overruns packet");
        }

        ByteBuffer value(bytes.begin() + static_cast<std::ptrdiff_t>(offset),
                         bytes.begin() + static_cast<std::ptrdiff_t>(offset + length));
        parseOption(message.options, code, std::move(value));
        offset += length;
    }

    return message;
}

} // namespace magi
