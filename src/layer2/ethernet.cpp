#include "layer2/ethernet.hpp"

#include <algorithm>
#include <stdexcept>
#include <iomanip>
#include <sstream>
#include <cctype>

namespace magi {

EthernetFrame::EthernetFrame(std::string dest, std::string src, std::uint16_t etype, ByteBuffer data, int vid)
    : destMac(std::move(dest)), srcMac(std::move(src)), etherType(etype), vlanId(vid), payload(std::move(data)) {}

ByteBuffer EthernetFrame::toBytes() const {
    ByteBuffer frame;
    bool tagged = (vlanId != kNoVlan);
    frame.reserve(14 + (tagged ? 4 : 0) + payload.size());
 
    auto pushMac = [&](const std::string& mac) {
        std::string upper = mac;
        std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c){ return std::toupper(c); });
        std::istringstream ss(upper);
        std::string token;
        while (std::getline(ss, token, ':')) {
            frame.push_back(static_cast<uint8_t>(std::stoul(token, nullptr, 16)));
        }
    };

    pushMac(destMac);
 
    pushMac(srcMac);
 
    if (tagged) {
        pushUint16Be(frame, 0x8100);
        pushUint16Be(frame, static_cast<uint16_t>(vlanId & 0x0FFF));
    }
 
    pushUint16Be(frame, etherType);
 
    frame.insert(frame.end(), payload.begin(), payload.end());
 
    return frame;
}

void EthernetFrame::fromBytes(const ByteBuffer& raw) {
    if (raw.size() < 14) {
        throw std::invalid_argument(
            "EthernetFrame::fromBytes — frame terlalu pendek. "
            "Butuh min 14 byte, diterima " + std::to_string(raw.size()) + " byte.");
    }
 
    size_t cur = 0;
 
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
 
    destMac = readMac();
 
    srcMac = readMac();
 
    uint16_t nextField = readUint16Be(raw, cur);
    cur += 2;
 
    if (nextField == 0x8100) {
        if (raw.size() < cur + 4) {
            throw std::invalid_argument(
                "EthernetFrame::fromBytes — VLAN tag terdeteksi "
                "tapi frame terlalu pendek.");
        }
        vlanId   = readUint16Be(raw, cur) & 0x0FFF;
        cur += 2;
        etherType = readUint16Be(raw, cur);
        cur += 2;
    } else {
        vlanId    = kNoVlan;
        etherType = nextField;
    }

    payload.assign(raw.begin() + cur, raw.end());
}

std::string EthernetFrame::type() const {
    return "Ethernet";
}
 
bool EthernetFrame::isBroadcast() const {
    std::string lower = destMac;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c){ return std::tolower(c); });
    return lower == "ff:ff:ff:ff:ff:ff";
}
 
} // namespace magi