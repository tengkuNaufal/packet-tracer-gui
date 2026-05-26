#pragma once

#include "layer3/ipv4.hpp"

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <string>
#include <vector>

namespace magi {

enum class ACLAction { Permit, Deny };

struct ACLRule {
    ACLAction action = ACLAction::Permit;
    std::string sourceCidr = "0.0.0.0/0";
    std::string destinationCidr = "0.0.0.0/0";
    int protocol = -1;      // -1 = any, 1 ICMP, 6 TCP, 17 UDP
    int sourcePort = -1;    // -1 = any
    int destinationPort = -1;
};

struct ACLPacketInfo {
    std::string sourceIp;
    std::string destinationIp;
    int protocol = -1;
    int sourcePort = -1;
    int destinationPort = -1;
};

class AccessControlList {
public:
    void addRule(ACLRule rule);
    bool removeRule(std::size_t index);
    void clear();
    bool permits(const ACLPacketInfo& packet) const;
    const std::vector<ACLRule>& rules() const;
    void print(std::ostream& out) const;

private:
    std::vector<ACLRule> rules_;

    static bool ipMatchesCidr(const std::string& ip, const std::string& cidr);
    static bool ruleMatches(const ACLRule& rule, const ACLPacketInfo& packet);
};

const char* aclActionName(ACLAction action);
std::string aclProtocolName(int protocol);

} // namespace magi