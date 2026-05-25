#include "layer3/ipv4.hpp"

#include <sstream>
#include <stdexcept>

namespace magi {
namespace {

void pushIp(ByteBuffer& buf, const std::string& ip) {
    std::uint32_t value = IPv4Packet::ipToUint32(ip);
    buf.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFF));
    buf.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFF));
    buf.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    buf.push_back(static_cast<std::uint8_t>(value & 0xFF));
}

std::string readIp(const ByteBuffer& buf, std::size_t offset) {
    if (offset + 3 >= buf.size()) {
        throw std::invalid_argument(
            "IPv4Packet — buffer terlalu pendek saat baca IP.");
    }
    return std::to_string(buf[offset])     + "." +
           std::to_string(buf[offset + 1]) + "." +
           std::to_string(buf[offset + 2]) + "." +
           std::to_string(buf[offset + 3]);
}

} // namespace

IPv4Packet::IPv4Packet(std::string  src, std::string  dst, std::uint8_t proto, ByteBuffer   data, std::uint8_t ttlVal)
    : ttl(ttlVal), protocol(proto), sourceIp(std::move(src)), destinationIp(std::move(dst)), payload(std::move(data)) {}

std::size_t IPv4Packet::headerLengthBytes() const {
    return static_cast<std::size_t>(ihl) * 4;
}

bool IPv4Packet::isFragmented() const {
    bool moreFragments = (flags & 0x01) != 0;
    return moreFragments || (fragmentOffset != 0);
}

ByteBuffer IPv4Packet::toBytes() const {
    ByteBuffer header;
    header.reserve(20);

    header.push_back(static_cast<std::uint8_t>(
        (static_cast<std::uint8_t>(version) << 4) | (ihl & 0x0F)));

    header.push_back(tos);

    std::uint16_t total = static_cast<std::uint16_t>(headerLengthBytes() + payload.size());
    pushUint16Be(header, total);

    pushUint16Be(header, identification);

    std::uint16_t flagsFrag = static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(flags & 0x07) << 13) | (fragmentOffset & 0x1FFF));
    pushUint16Be(header, flagsFrag);

    header.push_back(ttl);

    header.push_back(protocol);

    pushUint16Be(header, 0x0000);

    pushIp(header, sourceIp);

    pushIp(header, destinationIp);

    std::uint16_t cs = computeHeaderChecksum(header);
    header[10] = static_cast<std::uint8_t>((cs >> 8) & 0xFF);
    header[11] = static_cast<std::uint8_t>( cs        & 0xFF);

    ByteBuffer result;
    result.reserve(header.size() + payload.size());
    result.insert(result.end(), header.begin(), header.end());
    result.insert(result.end(), payload.begin(), payload.end());
    return result;
}

void IPv4Packet::fromBytes(const ByteBuffer& raw) {
    if (raw.size() < 20) {
        throw std::invalid_argument("IPv4Packet::fromBytes — butuh min 20 byte, diterima " + std::to_string(raw.size()) + " byte.");
    }

    std::uint8_t versionIhl = raw[0];
    version        = (versionIhl >> 4) & 0x0F;
    ihl            = versionIhl & 0x0F;
    if (version != 4) {
        throw std::invalid_argument("IPv4Packet::fromBytes: versi IP bukan IPv4.");
    }
    if (ihl < 5) {
        throw std::invalid_argument("IPv4Packet::fromBytes: IHL kurang dari 5 word.");
    }
    tos            = raw[1];
    totalLength    = readUint16Be(raw, 2);
    identification = readUint16Be(raw, 4);

    std::uint16_t flagsFrag = readUint16Be(raw, 6);
    flags          = static_cast<std::uint8_t>((flagsFrag >> 13) & 0x07);
    fragmentOffset = flagsFrag & 0x1FFF;

    ttl            = raw[8];
    protocol       = raw[9];
    headerChecksum = readUint16Be(raw, 10);
    sourceIp       = readIp(raw, 12);
    destinationIp  = readIp(raw, 16);

    std::size_t hdrLen = headerLengthBytes();
    if (raw.size() < hdrLen) {
        throw std::invalid_argument(
            "IPv4Packet::fromBytes — frame lebih pendek dari IHL.");
    }
    if (totalLength < hdrLen) {
        throw std::invalid_argument(
            "IPv4Packet::fromBytes: totalLength lebih kecil dari header.");
    }
    if (raw.size() < totalLength) {
        throw std::invalid_argument(
            "IPv4Packet::fromBytes: frame lebih pendek dari totalLength.");
    }
    payload.assign(raw.begin() + hdrLen, raw.begin() + totalLength);
}

std::string IPv4Packet::type() const {
    return "IPv4";
}

std::uint16_t IPv4Packet::computeHeaderChecksum(const ByteBuffer& headerBytes) {
    std::uint32_t sum = 0;
    std::size_t   len = headerBytes.size();

    for (std::size_t i = 0; i + 1 < len; i += 2) {
        std::uint16_t word = (static_cast<std::uint16_t>(headerBytes[i]) << 8) |
                              static_cast<std::uint16_t>(headerBytes[i + 1]);
        sum += word;
    }
    if (len % 2 != 0) {
        sum += static_cast<std::uint16_t>(headerBytes[len - 1]) << 8;
    }
    while (sum >> 16) {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return static_cast<std::uint16_t>(~sum);
}

bool IPv4Packet::validateHeaderChecksum(const ByteBuffer& headerBytes) {
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i + 1 < headerBytes.size(); i += 2) {
        sum += (static_cast<std::uint16_t>(headerBytes[i]) << 8) |
                static_cast<std::uint16_t>(headerBytes[i + 1]);
    }
    if (headerBytes.size() % 2 != 0) {
        sum += static_cast<std::uint16_t>(headerBytes.back()) << 8;
    }
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (sum & 0xFFFF) == 0xFFFF;
}

bool IPv4Packet::hasValidChecksum() const {
    ByteBuffer header;
    header.reserve(20);

    header.push_back(static_cast<std::uint8_t>(
        (static_cast<std::uint8_t>(version) << 4) | (ihl & 0x0F)));
    header.push_back(tos);
    pushUint16Be(header, totalLength);
    pushUint16Be(header, identification);
    std::uint16_t flagsFrag = static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(flags & 0x07) << 13) | (fragmentOffset & 0x1FFF));
    pushUint16Be(header, flagsFrag);
    header.push_back(ttl);
    header.push_back(protocol);
    pushUint16Be(header, headerChecksum); 
    pushIp(header, sourceIp);
    pushIp(header, destinationIp);

    return validateHeaderChecksum(header);
}

bool IPv4Packet::decrementTtl() {
    if (ttl == 0) return false;
    --ttl;
    return true;
}

void IPv4Packet::recomputeChecksum() {
    ByteBuffer header;
    header.reserve(20);

    header.push_back(static_cast<std::uint8_t>(
        (static_cast<std::uint8_t>(version) << 4) | (ihl & 0x0F)));
    header.push_back(tos);
    std::uint16_t total = static_cast<std::uint16_t>(headerLengthBytes() + payload.size());
    pushUint16Be(header, total);
    pushUint16Be(header, identification);
    std::uint16_t flagsFrag = static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(flags & 0x07) << 13) | (fragmentOffset & 0x1FFF));
    pushUint16Be(header, flagsFrag);
    header.push_back(ttl);
    header.push_back(protocol);
    pushUint16Be(header, 0x0000); 
    pushIp(header, sourceIp);
    pushIp(header, destinationIp);

    headerChecksum = computeHeaderChecksum(header);
}

std::uint32_t IPv4Packet::ipToUint32(const std::string& ipAddress) {
    std::string clean = stripCidr(ipAddress);
    std::istringstream stream(clean);
    std::string token;
    std::uint32_t result = 0;

    for (int i = 0; i < 4; ++i) {
        if (!std::getline(stream, token, '.')) {
            throw std::invalid_argument(
                "IPv4Packet::ipToUint32 - format tidak valid: '" + ipAddress + "'");
        }

        std::size_t consumed = 0;
        int octet = std::stoi(token, &consumed);
        if (consumed != token.size() || octet < 0 || octet > 255) {
            throw std::invalid_argument(
                "IPv4Packet::ipToUint32 - format tidak valid: '" + ipAddress + "'");
        }

        result = (result << 8) | static_cast<std::uint32_t>(octet);
    }
    if (std::getline(stream, token, '.')) {
        throw std::invalid_argument(
            "IPv4Packet::ipToUint32 - format tidak valid: '" + ipAddress + "'");
    }
    return result;
}

std::string IPv4Packet::uint32ToIp(std::uint32_t ip) {
    return std::to_string((ip >> 24) & 0xFF) + "." +
           std::to_string((ip >> 16) & 0xFF) + "." +
           std::to_string((ip >>  8) & 0xFF) + "." +
           std::to_string( ip        & 0xFF);
}

std::string IPv4Packet::stripCidr(const std::string& ipAddress) {
    auto slash = ipAddress.find('/');
    return slash == std::string::npos ? ipAddress : ipAddress.substr(0, slash);
}

int IPv4Packet::prefixLength(const std::string& cidrAddress) {
    auto slash = cidrAddress.find('/');
    if (slash == std::string::npos) return 32;

    std::string prefix = cidrAddress.substr(slash + 1);
    if (prefix.empty()) {
        throw std::invalid_argument("IPv4Packet::prefixLength - prefix kosong: '" +
                                    cidrAddress + "'");
    }

    std::size_t consumed = 0;
    int prefixLen = std::stoi(prefix, &consumed);
    if (consumed != prefix.size() || prefixLen < 0 || prefixLen > 32) {
        throw std::invalid_argument("IPv4Packet::prefixLength - prefix tidak valid: '" +
                                    cidrAddress + "'");
    }
    return prefixLen;
}

std::uint32_t IPv4Packet::prefixMask(int prefixLen) {
    if (prefixLen <= 0)  return 0x00000000u;
    if (prefixLen >= 32) return 0xFFFFFFFFu;
    return 0xFFFFFFFFu << (32 - prefixLen);
}

bool IPv4Packet::sameSubnet(const std::string& leftCidr, const std::string& rightIp) {
    int prefix          = prefixLength(leftCidr);
    std::uint32_t mask  = prefixMask(prefix);
    std::uint32_t left  = ipToUint32(stripCidr(leftCidr)) & mask;
    std::uint32_t right = ipToUint32(stripCidr(rightIp))  & mask;
    return left == right;
}

} // namespace magi
