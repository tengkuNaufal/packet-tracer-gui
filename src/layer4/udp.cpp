#include "layer4/udp.hpp"
#include "layer3/ipv4.hpp"
#include "layer4/tcp.hpp"
#include <stdexcept>

namespace magi {

UDPDatagram::UDPDatagram(std::uint16_t srcPort, std::uint16_t dstPort, ByteBuffer data)
    : sourcePort(srcPort), destinationPort(dstPort), payload(std::move(data)) {
    length = static_cast<std::uint16_t>(kUDPHeaderBytes + payload.size());
}

std::size_t UDPDatagram::datagramLengthBytes() const {
    return kUDPHeaderBytes + payload.size();
}

ByteBuffer UDPDatagram::toBytes() const {
    ByteBuffer buf;
    buf.reserve(kUDPHeaderBytes + payload.size());

    pushUint16Be(buf, sourcePort);

    pushUint16Be(buf, destinationPort);

    std::uint16_t len = static_cast<std::uint16_t>(kUDPHeaderBytes + payload.size());
    pushUint16Be(buf, len);

    pushUint16Be(buf, checksum);

    buf.insert(buf.end(), payload.begin(), payload.end());

    return buf;
}

void UDPDatagram::fromBytes(const ByteBuffer& raw) {
    if (raw.size() < kUDPHeaderBytes) {
        throw std::invalid_argument(
            "UDPDatagram::fromBytes - needs at least " +
            std::to_string(kUDPHeaderBytes) + " bytes, received " +
            std::to_string(raw.size()) + " bytes.");
    }

    sourcePort      = readUint16Be(raw, 0);
    destinationPort = readUint16Be(raw, 2);
    length          = readUint16Be(raw, 4);
    checksum        = readUint16Be(raw, 6);

    payload.assign(raw.begin() + kUDPHeaderBytes, raw.end());
}

std::string UDPDatagram::type() const { return "UDP"; }

ByteBuffer UDPDatagram::pseudoHeader(const std::string& sourceIp, const std::string& destinationIp, std::uint16_t udpLength) {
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
    ph.push_back(kUDPProtocolNumber); 

    ph.push_back(static_cast<std::uint8_t>((udpLength >> 8) & 0xFF));
    ph.push_back(static_cast<std::uint8_t>( udpLength       & 0xFF));

    return ph;
}

std::uint16_t UDPDatagram::onesComplementChecksum(const ByteBuffer& bytes) {
    return TCPSegment::onesComplementChecksum(bytes);
}

std::uint16_t UDPDatagram::computeChecksum(const UDPDatagram& datagram, const std::string& sourceIp, const std::string& destinationIp) {
    UDPDatagram copy = datagram;
    copy.checksum = 0;
    ByteBuffer dgBytes = copy.toBytes();

    std::uint16_t udpLen = static_cast<std::uint16_t>(dgBytes.size());

    ByteBuffer ph = pseudoHeader(sourceIp, destinationIp, udpLen);

    ByteBuffer combined;
    combined.reserve(ph.size() + dgBytes.size());
    combined.insert(combined.end(), ph.begin(), ph.end());
    combined.insert(combined.end(), dgBytes.begin(), dgBytes.end());

    return onesComplementChecksum(combined);
}

bool UDPDatagram::validateChecksum(const UDPDatagram& datagram, const std::string& sourceIp, const std::string& destinationIp) {
    if (datagram.checksum == 0) return true;
    return computeChecksum(datagram, sourceIp, destinationIp) == datagram.checksum;
}

void UDPDatagram::recomputeChecksum(const std::string& sourceIp, const std::string& destinationIp) {
    checksum = computeChecksum(*this, sourceIp, destinationIp);
}

bool UDPDatagram::hasValidChecksum(const std::string& sourceIp, const std::string& destinationIp) const {
    return validateChecksum(*this, sourceIp, destinationIp);
}

} // namespace magi
