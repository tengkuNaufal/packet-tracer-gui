#include "layer4/tcp.hpp"
#include "layer3/ipv4.hpp"
#include <stdexcept>

namespace magi {

TCPSegment::TCPSegment(std::uint16_t srcPort, std::uint16_t dstPort, std::uint32_t seqNum, std::uint32_t ackNum, std::uint8_t flagsVal, ByteBuffer data)
    : sourcePort(srcPort), destinationPort(dstPort), sequenceNumber(seqNum), acknowledgementNumber(ackNum), flags(flagsVal), payload(std::move(data)) {}

std::size_t TCPSegment::headerLengthBytes() const {
    return static_cast<std::size_t>(dataOffset) * 4;
}

std::size_t TCPSegment::segmentLengthBytes() const {
    return headerLengthBytes() + payload.size();
}

std::uint32_t TCPSegment::sequenceSpaceLength() const {
    std::uint32_t len = static_cast<std::uint32_t>(payload.size());
    if (hasFlag(kTCPFlagSYN)) ++len;
    if (hasFlag(kTCPFlagFIN)) ++len;
    return len;
}

void TCPSegment::setFlag(std::uint8_t flag)   { flags |= flag; }
void TCPSegment::clearFlag(std::uint8_t flag) { flags &= static_cast<std::uint8_t>(~flag); }
bool TCPSegment::hasFlag(std::uint8_t flag) const { return (flags & flag) != 0; }

ByteBuffer TCPSegment::toBytes() const {
    ByteBuffer buf;
    buf.reserve(headerLengthBytes() + payload.size());

    pushUint16Be(buf, sourcePort);

    pushUint16Be(buf, destinationPort);

    pushUint32Be(buf, sequenceNumber);

    pushUint32Be(buf, acknowledgementNumber);

    buf.push_back(static_cast<std::uint8_t>((dataOffset & 0x0F) << 4));

    buf.push_back(flags);

    pushUint16Be(buf, windowSize);

    pushUint16Be(buf, checksum);

    pushUint16Be(buf, urgentPointer);

    buf.insert(buf.end(), payload.begin(), payload.end());

    return buf;
}

void TCPSegment::fromBytes(const ByteBuffer& raw) {
    if (raw.size() < kTCPMinHeaderBytes) {
        throw std::invalid_argument(
            "TCPSegment::fromBytes - needs at least " +
            std::to_string(kTCPMinHeaderBytes) + " bytes, received " +
            std::to_string(raw.size()) + " bytes.");
    }

    sourcePort            = readUint16Be(raw, 0);
    destinationPort       = readUint16Be(raw, 2);
    sequenceNumber        = readUint32Be(raw, 4);
    acknowledgementNumber = readUint32Be(raw, 8);

    dataOffset = (raw[12] >> 4) & 0x0F;

    flags         = raw[13];
    windowSize    = readUint16Be(raw, 14);
    checksum      = readUint16Be(raw, 16);
    urgentPointer = readUint16Be(raw, 18);

    std::size_t hdrLen = headerLengthBytes();
    if (raw.size() < hdrLen) {
        throw std::invalid_argument(
            "TCPSegment::fromBytes - frame is shorter than dataOffset.");
    }
    payload.assign(raw.begin() + hdrLen, raw.end());
}

std::string TCPSegment::type() const { return "TCP"; }

ByteBuffer TCPSegment::pseudoHeader(const std::string& sourceIp, const std::string& destinationIp, std::uint16_t tcpLength) {
    ByteBuffer ph;
    ph.reserve(12);

    std::uint32_t src = IPv4Packet::ipToUint32(sourceIp);
    ph.push_back(static_cast<std::uint8_t>((src >> 24) & 0xFF));
    ph.push_back(static_cast<std::uint8_t>((src >> 16) & 0xFF));
    ph.push_back(static_cast<std::uint8_t>((src >>  8) & 0xFF));
    ph.push_back(static_cast<std::uint8_t>( src        & 0xFF));

    std::uint32_t dst = IPv4Packet::ipToUint32(destinationIp);
    ph.push_back(static_cast<std::uint8_t>((dst >> 24) & 0xFF));
    ph.push_back(static_cast<std::uint8_t>((dst >> 16) & 0xFF));
    ph.push_back(static_cast<std::uint8_t>((dst >>  8) & 0xFF));
    ph.push_back(static_cast<std::uint8_t>( dst        & 0xFF));

    ph.push_back(0x00);

    ph.push_back(kTCPProtocolNumber);

    ph.push_back(static_cast<std::uint8_t>((tcpLength >> 8) & 0xFF));
    ph.push_back(static_cast<std::uint8_t>( tcpLength        & 0xFF));

    return ph;
}

std::uint16_t TCPSegment::onesComplementChecksum(const ByteBuffer& bytes) {
    std::uint32_t sum = 0;
    std::size_t   len = bytes.size();

    for (std::size_t i = 0; i + 1 < len; i += 2) {
        std::uint16_t word = (static_cast<std::uint16_t>(bytes[i]) << 8) |
                              static_cast<std::uint16_t>(bytes[i + 1]);
        sum += word;
    }
    if (len % 2 != 0) {
        sum += static_cast<std::uint16_t>(bytes[len - 1]) << 8;
    }
    while (sum >> 16) {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return static_cast<std::uint16_t>(~sum);
}

std::uint16_t TCPSegment::computeChecksum(const TCPSegment&  segment, const std::string& sourceIp, const std::string& destinationIp) {
    TCPSegment copy = segment;
    copy.checksum = 0;
    ByteBuffer segBytes = copy.toBytes();

    std::uint16_t tcpLen = static_cast<std::uint16_t>(segBytes.size());

    ByteBuffer ph = pseudoHeader(sourceIp, destinationIp, tcpLen);

    ByteBuffer combined;
    combined.reserve(ph.size() + segBytes.size());
    combined.insert(combined.end(), ph.begin(), ph.end());
    combined.insert(combined.end(), segBytes.begin(), segBytes.end());

    return onesComplementChecksum(combined);
}

bool TCPSegment::validateChecksum(const TCPSegment&  segment, const std::string& sourceIp, const std::string& destinationIp) {
    return computeChecksum(segment, sourceIp, destinationIp) == segment.checksum;
}

void TCPSegment::recomputeChecksum(const std::string& sourceIp, const std::string& destinationIp) {
    checksum = computeChecksum(*this, sourceIp, destinationIp);
}

bool TCPSegment::hasValidChecksum(const std::string& sourceIp, const std::string& destinationIp) const {
    return validateChecksum(*this, sourceIp, destinationIp);
}

} // namespace magi
