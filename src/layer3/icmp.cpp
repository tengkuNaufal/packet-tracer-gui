#include "layer3/icmp.hpp"
#include "layer3/ipv4.hpp"

#include <stdexcept>

namespace magi {

ICMPMessage::ICMPMessage(ICMPType      msgType, std::uint8_t  msgCode, std::uint16_t id, std::uint16_t seq, ByteBuffer data)
    : messageType(msgType), code(msgCode), identifier(id), sequenceNumber(seq), payload(std::move(data)) {}

ICMPMessage ICMPMessage::echoRequest(std::uint16_t id, std::uint16_t seq, ByteBuffer    data) {
    ICMPMessage msg;
    msg.messageType    = ICMPType::EchoRequest;
    msg.code           = 0;
    msg.identifier     = id;
    msg.sequenceNumber = seq;
    msg.payload        = std::move(data);
    return msg;
}

ICMPMessage ICMPMessage::echoReply(const ICMPMessage& request) {
    ICMPMessage msg;
    msg.messageType    = ICMPType::EchoReply;
    msg.code           = 0;
    msg.identifier     = request.identifier;
    msg.sequenceNumber = request.sequenceNumber;
    msg.payload        = request.payload;
    return msg;
}

ICMPMessage ICMPMessage::timeExceeded(const ByteBuffer& originalIpHeaderAndPayload) {
    ICMPMessage msg;
    msg.messageType    = ICMPType::TimeExceeded;
    msg.code           = kICMPCodeTtlExceeded;
    msg.identifier     = 0; 
    msg.sequenceNumber = 0;
    msg.payload        = originalIpHeaderAndPayload;
    return msg;
}

ICMPMessage ICMPMessage::destinationUnreachable(const ByteBuffer& originalIpHeaderAndPayload, std::uint8_t msgCode) {
    ICMPMessage msg;
    msg.messageType    = ICMPType::DestinationUnreachable;
    msg.code           = msgCode;
    msg.identifier     = 0;
    msg.sequenceNumber = 0;
    msg.payload        = originalIpHeaderAndPayload;
    return msg;
}

ByteBuffer ICMPMessage::toBytes() const {
    ByteBuffer msg;
    msg.reserve(8 + payload.size());

    msg.push_back(static_cast<std::uint8_t>(messageType));

    msg.push_back(code);

    pushUint16Be(msg, 0x0000);

    pushUint16Be(msg, identifier);

    pushUint16Be(msg, sequenceNumber);

    msg.insert(msg.end(), payload.begin(), payload.end());

    std::uint16_t cs = computeChecksum(msg);

    msg[2] = static_cast<std::uint8_t>((cs >> 8) & 0xFF);
    msg[3] = static_cast<std::uint8_t>( cs        & 0xFF);

    return msg;
}

void ICMPMessage::fromBytes(const ByteBuffer& raw) {
    if (raw.size() < 8) { 
        throw std::invalid_argument("ICMPMessage::fromBytes - needs at least 8 bytes, received " + std::to_string(raw.size()) + " bytes.");
    }

    messageType    = static_cast<ICMPType>(raw[0]);
    code           = raw[1];
    checksum       = readUint16Be(raw, 2);
    identifier     = readUint16Be(raw, 4);
    sequenceNumber = readUint16Be(raw, 6);

    payload.assign(raw.begin() + 8, raw.end());
}

std::string ICMPMessage::type() const {
    return "ICMP";
}

bool ICMPMessage::isEchoRequest() const {
    return messageType == ICMPType::EchoRequest;
}

bool ICMPMessage::isEchoReply() const {
    return messageType == ICMPType::EchoReply;
}

bool ICMPMessage::isError() const {
    return messageType == ICMPType::TimeExceeded ||
           messageType == ICMPType::DestinationUnreachable;
}

std::uint16_t ICMPMessage::computeChecksum(const ByteBuffer& messageBytes) {
    return IPv4Packet::computeHeaderChecksum(messageBytes);
}

bool ICMPMessage::hasValidChecksum() const {
    ByteBuffer msg;
    msg.reserve(8 + payload.size());
    msg.push_back(static_cast<std::uint8_t>(messageType));
    msg.push_back(code);
    pushUint16Be(msg, checksum); 
    pushUint16Be(msg, identifier);
    pushUint16Be(msg, sequenceNumber);
    msg.insert(msg.end(), payload.begin(), payload.end());

    return IPv4Packet::validateHeaderChecksum(msg);
}

void ICMPMessage::recomputeChecksum() {
    ByteBuffer msg;
    msg.push_back(static_cast<std::uint8_t>(messageType));
    msg.push_back(code);
    pushUint16Be(msg, 0x0000); 
    pushUint16Be(msg, identifier);
    pushUint16Be(msg, sequenceNumber);
    msg.insert(msg.end(), payload.begin(), payload.end());

    checksum = computeChecksum(msg);
}

} // namespace magi
