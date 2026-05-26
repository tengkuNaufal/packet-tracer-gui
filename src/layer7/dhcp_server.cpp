#include "layer7/dhcp_server.hpp"

#include "layer2/host.hpp"
#include "layer3/ipv4.hpp"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace magi {

namespace {

constexpr std::size_t kDhcpRecvBufferSize = 1500;
constexpr const char* kDhcpBroadcastIp = "255.255.255.255";

std::uint64_t currentTickSeconds() {
    using namespace std::chrono;
    return static_cast<std::uint64_t>(
        duration_cast<seconds>(steady_clock::now().time_since_epoch()).count());
}

std::string normalizeMac(std::string macAddress) {
    std::transform(macAddress.begin(), macAddress.end(), macAddress.begin(),
                   [](unsigned char c) {
                       return static_cast<char>(std::tolower(c));
                   });
    return macAddress;
}

std::string messageTypeName(DHCPMessageType type) {
    switch (type) {
        case DHCPMessageType::Discover: return "DISCOVER";
        case DHCPMessageType::Offer:    return "OFFER";
        case DHCPMessageType::Request:  return "REQUEST";
        case DHCPMessageType::Decline:  return "DECLINE";
        case DHCPMessageType::Ack:      return "ACK";
        case DHCPMessageType::Nak:      return "NAK";
        case DHCPMessageType::Release:  return "RELEASE";
        case DHCPMessageType::Inform:   return "INFORM";
    }
    return "UNKNOWN";
}

bool leaseIsActive(const DHCPLease& lease) {
    return lease.expiresAtTick > currentTickSeconds();
}

bool ipInRange(const DHCPPoolConfig& poolConfig, const std::string& ipAddress) {
    std::uint32_t start = IPv4Packet::ipToUint32(poolConfig.startIpAddress);
    std::uint32_t end = IPv4Packet::ipToUint32(poolConfig.endIpAddress);
    std::uint32_t candidate = IPv4Packet::ipToUint32(ipAddress);
    return start <= candidate && candidate <= end;
}

} // namespace

DHCPServer::DHCPServer(Host* hostNode, DHCPPoolConfig poolConfig)
    : hostNode_(hostNode), poolConfig_(std::move(poolConfig)) {
    if (hostNode_ == nullptr) {
        throw std::invalid_argument("DHCPServer requires a non-null host");
    }
    if (poolConfig_.startIpAddress.empty() || poolConfig_.endIpAddress.empty()) {
        throw std::invalid_argument("DHCP pool start/end address cannot be empty");
    }
    if (IPv4Packet::ipToUint32(poolConfig_.startIpAddress) >
        IPv4Packet::ipToUint32(poolConfig_.endIpAddress)) {
        throw std::invalid_argument("DHCP pool start address must be <= end address");
    }
}

void DHCPServer::start(const std::string& listenIpAddress) {
    if (!listener_.has_value()) {
        listener_.emplace(hostNode_, MagiSocket::AF_INET, MagiSocket::SOCK_DGRAM);
        try {
            listener_->bind(listenIpAddress, kDHCPServerPort);
        } catch (...) {
            listener_.reset();
            throw;
        }
    }

    running_ = true;
    std::cout << "[" << hostNode_->name() << ":DHCP] Server listening on "
              << listenIpAddress << ":" << kDHCPServerPort
              << " pool=" << poolConfig_.startIpAddress
              << "-" << poolConfig_.endIpAddress
              << " lease=" << poolConfig_.leaseTimeSeconds << "s\n";
}

void DHCPServer::stop() {
    if (!running_) {
        return;
    }

    running_ = false;
    std::cout << "[" << hostNode_->name() << ":DHCP] Server stopped\n";
}

bool DHCPServer::isRunning() const {
    return running_;
}

std::size_t DHCPServer::poll(std::size_t maxDatagrams) {
    if (!running_ || !listener_.has_value()) {
        return 0;
    }

    std::size_t handled = 0;
    for (std::size_t i = 0; i < maxDatagrams; ++i) {
        auto received = listener_->recvFrom(kDhcpRecvBufferSize);
        ByteBuffer& payload = received.first;
        const MagiSocketAddress& source = received.second;
        if (payload.empty()) {
            break;
        }

        try {
            DHCPMessage message = DHCPMessage::fromBytes(payload);
            handleMessage(message, source);
            ++handled;
        } catch (const std::exception& ex) {
            std::cout << "[" << hostNode_->name()
                      << ":DHCP] drop invalid DHCP datagram from "
                      << (source.ipAddress.empty() ? "?" : source.ipAddress)
                      << ":" << source.port
                      << " - " << ex.what() << "\n";
        }
    }

    return handled;
}

const DHCPPoolConfig& DHCPServer::poolConfig() const {
    return poolConfig_;
}

std::optional<DHCPLease> DHCPServer::leaseForMac(const std::string& macAddress) const {
    auto found = leasesByMac_.find(normalizeMac(macAddress));
    if (found == leasesByMac_.end() || !leaseIsActive(found->second)) {
        return std::nullopt;
    }
    return found->second;
}

std::optional<DHCPLease> DHCPServer::leaseForIp(const std::string& ipAddress) const {
    for (const auto& item : leasesByMac_) {
        if (item.second.ipAddress == ipAddress && leaseIsActive(item.second)) {
            return item.second;
        }
    }
    return std::nullopt;
}

const std::unordered_map<std::string, DHCPLease>& DHCPServer::allLeases() const {
    return leasesByMac_;
}

void DHCPServer::handleMessage(const DHCPMessage& message,
                               const MagiSocketAddress& sourceAddress) {
    if (!running_ || !listener_.has_value()) {
        return;
    }

    if (!message.options.messageType.has_value()) {
        std::cout << "[" << hostNode_->name()
                  << ":DHCP] drop message without DHCP message type option\n";
        return;
    }

    DHCPMessageType type = *message.options.messageType;
    std::string macAddress = normalizeMac(message.clientHardwareAddress);
    std::cout << "[" << hostNode_->name() << ":DHCP] RX "
              << messageTypeName(type)
              << " xid=" << message.xid
              << " chaddr=" << macAddress
              << " from "
              << (sourceAddress.ipAddress.empty() ? "?" : sourceAddress.ipAddress)
              << ":" << sourceAddress.port << "\n";

    if (type == DHCPMessageType::Discover) {
        auto offered = allocateAddressForMac(macAddress);
        if (!offered.has_value()) {
            std::cout << "[" << hostNode_->name()
                      << ":DHCP] no address available for "
                      << macAddress << "\n";
            return;
        }

        rememberLease(macAddress, *offered);
        DHCPMessage offer = buildOffer(message, *offered);
        listener_->sendTo(offer.toBytes(), kDhcpBroadcastIp, kDHCPClientPort);
        std::cout << "[" << hostNode_->name() << ":DHCP] TX OFFER yiaddr="
                  << *offered << " to " << macAddress << "\n";
        return;
    }

    if (type == DHCPMessageType::Request) {
        if (message.options.serverIdentifier.has_value() &&
            *message.options.serverIdentifier != serverIdentifier()) {
            std::cout << "[" << hostNode_->name()
                      << ":DHCP] ignore REQUEST for server "
                      << *message.options.serverIdentifier << "\n";
            return;
        }

        std::optional<std::string> requested = message.options.requestedIpAddress;
        if (!requested.has_value()) {
            if (auto lease = leaseForMac(macAddress)) {
                requested = lease->ipAddress;
            }
        }
        if (!requested.has_value() || !ipInRange(poolConfig_, *requested)) {
            std::cout << "[" << hostNode_->name()
                      << ":DHCP] invalid REQUEST address from "
                      << macAddress << "\n";
            return;
        }

        auto occupied = leaseForIp(*requested);
        if (occupied.has_value() && occupied->macAddress != macAddress) {
            std::cout << "[" << hostNode_->name()
                      << ":DHCP] requested address "
                      << *requested << " is already leased to "
                      << occupied->macAddress << "\n";
            return;
        }

        rememberLease(macAddress, *requested);
        DHCPMessage ack = buildAck(message, *requested);
        listener_->sendTo(ack.toBytes(), kDhcpBroadcastIp, kDHCPClientPort);
        std::cout << "[" << hostNode_->name() << ":DHCP] TX ACK yiaddr="
                  << *requested << " to " << macAddress << "\n";
        return;
    }

    std::cout << "[" << hostNode_->name()
              << ":DHCP] message type "
              << messageTypeName(type)
              << " is not handled yet\n";
}

std::optional<std::string> DHCPServer::allocateAddressForMac(const std::string& macAddress) {
    if (auto existing = leaseForMac(macAddress)) {
        return existing->ipAddress;
    }

    std::uint32_t start = IPv4Packet::ipToUint32(poolConfig_.startIpAddress);
    std::uint32_t end = IPv4Packet::ipToUint32(poolConfig_.endIpAddress);
    for (std::uint32_t candidate = start; candidate <= end; ++candidate) {
        std::string ipAddress = IPv4Packet::uint32ToIp(candidate);
        auto lease = leaseForIp(ipAddress);
        if (!lease.has_value()) {
            return ipAddress;
        }
        if (candidate == 0xFFFFFFFFu) {
            break;
        }
    }

    return std::nullopt;
}

void DHCPServer::rememberLease(const std::string& macAddress,
                               const std::string& ipAddress) {
    DHCPLease lease;
    lease.macAddress = normalizeMac(macAddress);
    lease.ipAddress = ipAddress;
    lease.leaseTimeSeconds = poolConfig_.leaseTimeSeconds;
    lease.expiresAtTick = currentTickSeconds() + poolConfig_.leaseTimeSeconds;
    leasesByMac_[lease.macAddress] = std::move(lease);
}

DHCPMessage DHCPServer::buildOffer(const DHCPMessage& discoverMessage,
                                   const std::string& offeredIpAddress) const {
    DHCPMessage offer = DHCPMessage::offerFor(discoverMessage,
                                              offeredIpAddress,
                                              serverIdentifier());
    offer.options.subnetMask = poolConfig_.subnetMask;
    offer.options.router = poolConfig_.defaultGateway;
    offer.options.dnsServer = poolConfig_.dnsServer;
    offer.options.leaseTimeSeconds = poolConfig_.leaseTimeSeconds;
    return offer;
}

DHCPMessage DHCPServer::buildAck(const DHCPMessage& requestMessage,
                                 const std::string& leasedIpAddress) const {
    DHCPMessage ack = DHCPMessage::ackFor(requestMessage,
                                          leasedIpAddress,
                                          serverIdentifier());
    ack.options.subnetMask = poolConfig_.subnetMask;
    ack.options.router = poolConfig_.defaultGateway;
    ack.options.dnsServer = poolConfig_.dnsServer;
    ack.options.leaseTimeSeconds = poolConfig_.leaseTimeSeconds;
    return ack;
}

std::string DHCPServer::serverIdentifier() const {
    std::string ip = hostNode_->getIP();
    if (ip.empty()) {
        return "0.0.0.0";
    }
    return ip;
}

} // namespace magi
