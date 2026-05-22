#include "layer7/dhcp_client.hpp"

#include "layer2/host.hpp"

#include <atomic>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

namespace magi {

namespace {

constexpr std::size_t kDhcpRecvBufferSize = 1500;
constexpr const char* kDhcpBroadcastIp = "255.255.255.255";

std::uint32_t nextTransactionId() {
    static std::atomic<std::uint32_t> counter{0x4D470000u};
    std::uint32_t value = ++counter;
    if (value == 0) {
        value = ++counter;
    }
    return value;
}

const char* stateName(DHCPClientState state) {
    switch (state) {
        case DHCPClientState::Init:       return "INIT";
        case DHCPClientState::Selecting:  return "SELECTING";
        case DHCPClientState::Requesting: return "REQUESTING";
        case DHCPClientState::Bound:      return "BOUND";
    }
    return "UNKNOWN";
}

int subnetMaskToPrefixLength(const std::string& subnetMask) {
    if (subnetMask.empty()) {
        return 32;
    }

    int prefix = 0;
    bool sawZero = false;
    std::size_t pos = 0;
    for (int octetIndex = 0; octetIndex < 4; ++octetIndex) {
        std::size_t dot = subnetMask.find('.', pos);
        std::string token = (dot == std::string::npos)
            ? subnetMask.substr(pos)
            : subnetMask.substr(pos, dot - pos);
        if (token.empty()) {
            throw std::runtime_error("Invalid DHCP subnet mask: " + subnetMask);
        }

        std::size_t consumed = 0;
        int octet = std::stoi(token, &consumed);
        if (consumed != token.size() || octet < 0 || octet > 255) {
            throw std::runtime_error("Invalid DHCP subnet mask: " + subnetMask);
        }

        for (int bit = 7; bit >= 0; --bit) {
            bool one = ((octet >> bit) & 1) != 0;
            if (one && sawZero) {
                throw std::runtime_error("DHCP subnet mask is not contiguous: " +
                                         subnetMask);
            }
            if (one) {
                ++prefix;
            } else {
                sawZero = true;
            }
        }

        if (dot == std::string::npos) {
            if (octetIndex != 3) {
                throw std::runtime_error("Invalid DHCP subnet mask: " + subnetMask);
            }
            break;
        }
        pos = dot + 1;
    }

    return prefix;
}

DHCPClientLease leaseFromMessage(const DHCPMessage& message) {
    DHCPClientLease lease;
    lease.ipAddress = message.yourIpAddress;
    lease.subnetMask = message.options.subnetMask.value_or("255.255.255.255");
    lease.defaultGateway = message.options.router.value_or("");
    lease.dnsServer = message.options.dnsServer.value_or("");
    lease.leaseTimeSeconds = message.options.leaseTimeSeconds.value_or(0);
    return lease;
}

} // namespace

DHCPClient::DHCPClient(Host* hostNode) : hostNode_(hostNode) {
    if (hostNode_ == nullptr) {
        throw std::invalid_argument("DHCPClient requires a non-null host");
    }
}

DHCPClientState DHCPClient::state() const {
    return state_;
}

const std::optional<DHCPClientLease>& DHCPClient::lease() const {
    return lease_;
}

void DHCPClient::discover() {
    ensureSocket();

    transactionId_ = nextTransactionId();
    lease_.reset();
    selectedServerIdentifier_.clear();

    DHCPMessage discoverMessage = DHCPMessage::discover(transactionId_,
                                                        hostNode_->getMAC());

    std::cout << "[" << hostNode_->name() << ":DHCP] "
              << stateName(state_) << " -> SELECTING, TX DISCOVER"
              << " xid=" << transactionId_
              << " chaddr=" << hostNode_->getMAC() << "\n";
    state_ = DHCPClientState::Selecting;
    socket_->sendTo(discoverMessage.toBytes(), kDhcpBroadcastIp, kDHCPServerPort);
}

std::size_t DHCPClient::poll(std::size_t maxDatagrams) {
    if (!socket_.has_value()) {
        return 0;
    }

    std::size_t handled = 0;
    for (std::size_t i = 0; i < maxDatagrams; ++i) {
        auto received = socket_->recvFrom(kDhcpRecvBufferSize);
        ByteBuffer& payload = received.first;
        if (payload.empty()) {
            break;
        }

        try {
            DHCPMessage message = DHCPMessage::fromBytes(payload);
            if (!message.options.messageType.has_value()) {
                std::cout << "[" << hostNode_->name()
                          << ":DHCP] drop message without type option\n";
                continue;
            }

            if (*message.options.messageType == DHCPMessageType::Offer) {
                handleOffer(message);
            } else if (*message.options.messageType == DHCPMessageType::Ack) {
                handleAck(message);
            } else {
                std::cout << "[" << hostNode_->name()
                          << ":DHCP] ignore message type "
                          << static_cast<int>(*message.options.messageType)
                          << "\n";
            }
            ++handled;
        } catch (const std::exception& ex) {
            std::cout << "[" << hostNode_->name()
                      << ":DHCP] drop invalid DHCP message: "
                      << ex.what() << "\n";
        }
    }

    return handled;
}

void DHCPClient::handleOffer(const DHCPMessage& offerMessage) {
    if (state_ != DHCPClientState::Selecting) {
        std::cout << "[" << hostNode_->name()
                  << ":DHCP] ignore OFFER while state="
                  << stateName(state_) << "\n";
        return;
    }
    if (offerMessage.xid != transactionId_) {
        std::cout << "[" << hostNode_->name()
                  << ":DHCP] ignore OFFER xid mismatch got="
                  << offerMessage.xid << " expected=" << transactionId_ << "\n";
        return;
    }
    if (offerMessage.clientHardwareAddress != hostNode_->getMAC()) {
        std::cout << "[" << hostNode_->name()
                  << ":DHCP] ignore OFFER for chaddr="
                  << offerMessage.clientHardwareAddress << "\n";
        return;
    }
    if (!offerMessage.options.serverIdentifier.has_value()) {
        std::cout << "[" << hostNode_->name()
                  << ":DHCP] ignore OFFER without server identifier\n";
        return;
    }

    lease_ = leaseFromMessage(offerMessage);
    selectedServerIdentifier_ = *offerMessage.options.serverIdentifier;

    DHCPMessage requestMessage = DHCPMessage::request(transactionId_,
                                                       hostNode_->getMAC(),
                                                       lease_->ipAddress,
                                                       selectedServerIdentifier_);

    std::cout << "[" << hostNode_->name() << ":DHCP] SELECTING -> REQUESTING"
              << ", RX OFFER yiaddr=" << lease_->ipAddress
              << " server=" << selectedServerIdentifier_
              << ", TX REQUEST\n";
    state_ = DHCPClientState::Requesting;
    socket_->sendTo(requestMessage.toBytes(), kDhcpBroadcastIp, kDHCPServerPort);
}

void DHCPClient::handleAck(const DHCPMessage& ackMessage) {
    if (state_ != DHCPClientState::Requesting &&
        state_ != DHCPClientState::Selecting) {
        std::cout << "[" << hostNode_->name()
                  << ":DHCP] ignore ACK while state="
                  << stateName(state_) << "\n";
        return;
    }
    if (ackMessage.xid != transactionId_) {
        std::cout << "[" << hostNode_->name()
                  << ":DHCP] ignore ACK xid mismatch got="
                  << ackMessage.xid << " expected=" << transactionId_ << "\n";
        return;
    }
    if (ackMessage.clientHardwareAddress != hostNode_->getMAC()) {
        std::cout << "[" << hostNode_->name()
                  << ":DHCP] ignore ACK for chaddr="
                  << ackMessage.clientHardwareAddress << "\n";
        return;
    }

    lease_ = leaseFromMessage(ackMessage);
    int prefix = subnetMaskToPrefixLength(lease_->subnetMask);
    hostNode_->setIpAddress(lease_->ipAddress + "/" + std::to_string(prefix));
    if (!lease_->defaultGateway.empty()) {
        hostNode_->setDefaultGateway(lease_->defaultGateway);
    }
    if (!lease_->dnsServer.empty()) {
        hostNode_->setDnsServer(lease_->dnsServer, 53);
    }

    std::cout << "[" << hostNode_->name() << ":DHCP] REQUESTING -> BOUND"
              << " ip=" << lease_->ipAddress << "/" << prefix;
    if (!lease_->defaultGateway.empty()) {
        std::cout << " gw=" << lease_->defaultGateway;
    }
    if (!lease_->dnsServer.empty()) {
        std::cout << " dns=" << lease_->dnsServer;
    }
    std::cout << " lease=" << lease_->leaseTimeSeconds << "s\n";
    state_ = DHCPClientState::Bound;
}

void DHCPClient::reset() {
    std::cout << "[" << hostNode_->name() << ":DHCP] "
              << stateName(state_) << " -> INIT\n";
    state_ = DHCPClientState::Init;
    transactionId_ = 0;
    lease_.reset();
    selectedServerIdentifier_.clear();
}

void DHCPClient::ensureSocket() {
    if (socket_.has_value()) {
        return;
    }

    socket_.emplace(hostNode_, MagiSocket::AF_INET, MagiSocket::SOCK_DGRAM);
    socket_->bind("0.0.0.0", kDHCPClientPort);
}

} // namespace magi
