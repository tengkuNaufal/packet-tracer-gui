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
        std::string upper = mac;
        std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c){ return std::toupper(c); });
        std::istringstream ss(upper);
        std::string token;
        while (std::getline(ss, token, ':')) {
            buf.push_back(static_cast<uint8_t>(std::stoul(token, nullptr, 16)));
        }
    };
 
    auto pushIp = [&](const std::string& ip) {
        std::istringstream ss(ip);
        std::string token;
        while (std::getline(ss, token, '.')) {
            buf.push_back(static_cast<uint8_t>(std::stoi(token)));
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
    if (raw.size() < 28) {
        throw std::invalid_argument("ARPPacket::fromBytes — butuh 28 byte, diterima " + std::to_string(raw.size()) + " byte.");
    }
 
    size_t cur = 0;
 
    cur += 4; 
    cur += 2; 
 
    uint16_t op = readUint16Be(raw, cur); cur += 2;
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
        std::string ip = std::to_string(raw[cur])     + "." +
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