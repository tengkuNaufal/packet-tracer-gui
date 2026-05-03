#include "layer2/arp.hpp"

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace magi {

ARPPacket::ARPPacket(ARPOperation op, std::string  sndMac, std::string  sndIp, std::string  tgtMac, std::string  tgtIp)
    : operation(op), senderMac(std::move(sndMac)), senderIp(std::move(sndIp)), targetMac(std::move(tgtMac)), targetIp(std::move(tgtIp)) {}

ByteBuffer ARPPacket::toBytes() const {
    ByteBuffer buf;
    buf.reserve(28);
 
    auto pushMac = [&](const std::string& mac) {
        std::istringstream ss(mac);
        std::string token;
        int count = 0;

        while (std::getline(ss, token, ':')) {
            if (token.size() != 2) {
                throw std::invalid_argument("Invalid MAC address: " + mac);
            }

            std::size_t consumed = 0;
            int value = std::stoi(token, &consumed, 16);
            if (consumed != token.size() || value < 0 || value > 255) {
                throw std::invalid_argument("Invalid MAC address: " + mac);
            }

            buf.push_back(static_cast<std::uint8_t>(value));
            ++count;
        }

        if (count != 6) {
            throw std::invalid_argument("Invalid MAC address: " + mac);
        }
    };

    auto pushIp = [&](const std::string& ip) {
        std::istringstream ss(ip);
        std::string token;
        int count = 0;

        while (std::getline(ss, token, '.')) {
            std::size_t consumed = 0;
            int value = std::stoi(token, &consumed);
            if (consumed != token.size() || value < 0 || value > 255) {
                throw std::invalid_argument("Invalid IPv4 address: " + ip);
            }

            buf.push_back(static_cast<std::uint8_t>(value));
            ++count;
        }

        if (count != 4) {
            throw std::invalid_argument("Invalid IPv4 address: " + ip);
        }
    };

 
    pushUint16Be(buf, kARPHardwareTypeEthernet);        
    pushUint16Be(buf, kARPProtocolTypeIPv4);              
    buf.push_back(6);                                    
    buf.push_back(4);                                     
    pushUint16Be(buf, static_cast<uint16_t>(operation));  
 
    pushMac(senderMac);
    pushIp(senderIp);
 
    pushMac(targetMac);
    pushIp(targetIp);
 
    return buf;
}

void ARPPacket::fromBytes(const ByteBuffer& raw) {
    if (raw.size() != 28) {
        throw std::invalid_argument(
            "ARPPacket::fromBytes needs exactly 28 bytes, got " +
            std::to_string(raw.size()));
    }
 
    size_t cur = 0;
 
    std::uint16_t hardwareType = readUint16Be(raw, cur);
    cur += 2;

    std::uint16_t protocolType = readUint16Be(raw, cur);
    cur += 2;

    std::uint8_t hardwareLength = raw[cur++];
    std::uint8_t protocolLength = raw[cur++];
 
    if (hardwareType != kARPHardwareTypeEthernet ||
        protocolType != kARPProtocolTypeIPv4 ||
        hardwareLength != 6 ||
        protocolLength != 4) {
        throw std::invalid_argument("Unsupported ARP packet format");
    }

    std::uint16_t op = readUint16Be(raw, cur);
    cur += 2;

    if (op != static_cast<std::uint16_t>(ARPOperation::Request) &&
        op != static_cast<std::uint16_t>(ARPOperation::Reply)) {
        throw std::invalid_argument("Unsupported ARP operation: " + std::to_string(op));
    }

    operation = static_cast<ARPOperation>(op);

    auto readMac = [&]() -> std::string {
        std::ostringstream oss;
        for (int i = 0; i < 6; ++i) {
            if (i > 0) oss << ':';
            oss << std::nouppercase << std::hex
                << std::setfill('0') << std::setw(2)
                << static_cast<unsigned>(raw[cur + i]);
        }
        cur += 6;
        return oss.str();
    };

    auto readIp = [&]() -> std::string {
        std::string ip = std::to_string(raw[cur]) + "." +
                         std::to_string(raw[cur + 1]) + "." +
                         std::to_string(raw[cur + 2]) + "." +
                         std::to_string(raw[cur + 3]);
        cur += 4;
        return ip;
    };

 
    senderMac = readMac();
    senderIp  = readIp();
    targetMac = readMac();
    targetIp  = readIp();
}
 

std::string ARPPacket::type() const {
    return "ARP";
}
 
bool ARPPacket::isRequest() const {
    return operation == ARPOperation::Request;
}
 
bool ARPPacket::isReply() const {
    return operation == ARPOperation::Reply;
}

} // namespace magi