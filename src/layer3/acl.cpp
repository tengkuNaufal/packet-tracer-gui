#include "layer3/acl.hpp"

#include <iostream>
#include <stdexcept>
#include <utility>

namespace magi {

namespace {
std::string normalizeCidr(const std::string& cidr) {
    if (cidr == "any") return "0.0.0.0/0";
    if (cidr.find('/') == std::string::npos) return cidr + "/32";
    return cidr;
}

}

const char* aclActionName(ACLAction action) {
    return action == ACLAction::Permit ? "permit" : "deny";
}

std::string aclProtocolName(int protocol) {
    if (protocol < 0) return "any";
    if (protocol == kIPProtocolICMP) return "icmp";
    if (protocol == kIPProtocolTCP) return "tcp";
    if (protocol == kIPProtocolUDP) return "udp";
    return std::to_string(protocol);
}

void AccessControlList::addRule(ACLRule rule) {
    rule.sourceCidr = normalizeCidr(rule.sourceCidr);
    rule.destinationCidr = normalizeCidr(rule.destinationCidr);

    (void)IPv4Packet::ipToUint32(IPv4Packet::stripCidr(rule.sourceCidr));
    (void)IPv4Packet::prefixLength(rule.sourceCidr);
    (void)IPv4Packet::ipToUint32(IPv4Packet::stripCidr(rule.destinationCidr));
    (void)IPv4Packet::prefixLength(rule.destinationCidr);

    rules_.push_back(std::move(rule));
}

bool AccessControlList::removeRule(std::size_t index) {
    if (index >= rules_.size()) return false;
    rules_.erase(rules_.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

void AccessControlList::clear() {
    rules_.clear();
}

const std::vector<ACLRule>& AccessControlList::rules() const {
    return rules_;
}

bool AccessControlList::ipMatchesCidr(const std::string& ip, const std::string& cidr) {
    std::uint32_t packetIp = IPv4Packet::ipToUint32(IPv4Packet::stripCidr(ip));
    std::uint32_t network = IPv4Packet::ipToUint32(IPv4Packet::stripCidr(cidr));
    std::uint32_t mask = IPv4Packet::prefixMask(IPv4Packet::prefixLength(cidr));
    return (packetIp & mask) == (network & mask);
}

bool AccessControlList::ruleMatches(const ACLRule& rule, const ACLPacketInfo& packet) {
    if (!ipMatchesCidr(packet.sourceIp, rule.sourceCidr)) return false;
    if (!ipMatchesCidr(packet.destinationIp, rule.destinationCidr)) return false;
    if (rule.protocol >= 0 && rule.protocol != packet.protocol) return false;
    if (rule.sourcePort >= 0 && rule.sourcePort != packet.sourcePort) return false;
    if (rule.destinationPort >= 0 && rule.destinationPort != packet.destinationPort) return false;
    return true;
}

bool AccessControlList::permits(const ACLPacketInfo& packet) const {
    for (const auto& rule : rules_) {
        if (ruleMatches(rule, packet)) {
            return rule.action == ACLAction::Permit;
        }
    }
    return true; // default policy: Permit
}

void AccessControlList::print(std::ostream& out) const {
    out << "ACL rules (" << rules_.size() << "):\n";
    for (std::size_t i = 0; i < rules_.size(); ++i) {
        const auto& r = rules_[i];
        out << "  " << (i + 1) << ". "
            << aclActionName(r.action)
            << " src=" << r.sourceCidr
            << " dst=" << r.destinationCidr
            << " proto=" << aclProtocolName(r.protocol)
            << " src_port=" << (r.sourcePort < 0 ? "any" : std::to_string(r.sourcePort))
            << " dst_port=" << (r.destinationPort < 0 ? "any" : std::to_string(r.destinationPort))
            << "\n";
    }
}

} // namespace magi
