#include "layer7/dns_server.hpp"
#include "layer2/host.hpp"
#include <iostream>
#include <stdexcept>

namespace magi {
namespace {

std::string normalizeHostname(const std::string& hostname) {
    std::string result = hostname;
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c + 32);
        }
    }
    while (!result.empty() && result.back() == '.') {
        result.pop_back();
    }
    return result;
}

} // namespace

DNSServer::DNSServer(Host* hostNode) : hostNode_(hostNode) {
    if (hostNode_ == nullptr) {
        throw std::invalid_argument("DNSServer requires a non-null host");
    }
}

void DNSServer::bind(const std::string& ipAddress, std::uint16_t port) {
    listenAddress_.ipAddress = ipAddress;
    listenAddress_.port = (port == 0) ? 53 : port;
}

void DNSServer::start() {
    if (running_) return;

    if (listenAddress_.port == 0) {
        listenAddress_.port = 53;
    }
    if (listenAddress_.ipAddress.empty()) {
        listenAddress_.ipAddress = hostNode_->getIP();
    }

    if (!listener_.has_value()) {
        listener_.emplace(hostNode_, MagiSocket::AF_INET, MagiSocket::SOCK_DGRAM);
        try {
            listener_->bind(listenAddress_.ipAddress, listenAddress_.port);
        } catch (const MagiSocketException& ex) {
            listener_.reset();
            throw std::runtime_error(
                std::string("[") + hostNode_->name() +
                ":DNS] bind failed: " + ex.what());
        }
    }

    running_ = true;
    std::cout << "[" << hostNode_->name() << ":DNS] Server listening on "
              << listenAddress_.ipAddress << ":" << listenAddress_.port
              << " (" << zone_.size() << " record(s) in zone)\n";
}

void DNSServer::stop() {
    if (!running_) return;
    running_ = false;
    if (listener_.has_value()) {
        try {
            listener_->close();
        } catch (const MagiSocketException&) {
            // best-effort cleanup
        }
        listener_.reset();
    }
    std::cout << "[" << hostNode_->name() << ":DNS] Server stopped\n";
}

std::size_t DNSServer::poll(std::size_t maxDatagrams) {
    if (!running_ || !listener_.has_value()) {
        return 0;
    }

    std::size_t handled = 0;
    for (std::size_t i = 0; i < maxDatagrams; ++i) {
        std::pair<ByteBuffer, MagiSocketAddress> received =
            listener_->recvFrom(1500);
        if (received.first.empty()) {
            break;
        }
        handleDatagram(received.first, received.second);
        ++handled;
    }
    return handled;
}

const std::unordered_map<std::string, DNSZoneRecord>& DNSServer::zone() const {
    return zone_;
}

bool DNSServer::isRunning() const {
    return running_;
}

void DNSServer::addARecord(const std::string& hostname, const std::string& ipAddress, std::uint32_t ttlSeconds) {
    std::string key = normalizeHostname(hostname);
    if (key.empty()) {
        throw std::invalid_argument("DNS zone record hostname cannot be empty");
    }

    DNSZoneRecord record;
    record.hostname   = key;
    record.ipAddress  = ipAddress;
    record.ttlSeconds = ttlSeconds;
    zone_[key] = std::move(record);

    std::cout << "[" << hostNode_->name() << ":DNS] Zone record: "
              << key << " -> " << ipAddress
              << " (ttl=" << ttlSeconds << "s)\n";
}

void DNSServer::removeRecord(const std::string& hostname) {
    std::string key = normalizeHostname(hostname);
    auto it = zone_.find(key);
    if (it != zone_.end()) {
        zone_.erase(it);
        std::cout << "[" << hostNode_->name()
                  << ":DNS] Zone record removed: " << key << "\n";
    }
}

std::optional<DNSZoneRecord> DNSServer::lookup(const std::string& hostname) const {
    std::string key = normalizeHostname(hostname);
    auto it = zone_.find(key);
    if (it == zone_.end()) {
        return std::nullopt;
    }
    return it->second;
}

void DNSServer::handleDatagram(const ByteBuffer& payload, const MagiSocketAddress& sourceAddress) {
    if (!running_) return;

    DNSMessage query;
    try {
        query = DNSMessage::fromBytes(payload);
    } catch (const std::exception& ex) {
        std::cout << "[" << hostNode_->name()
                  << ":DNS] Failed to parse query from "
                  << sourceAddress.ipAddress << ":"
                  << sourceAddress.port << " - " << ex.what() << "\n";
        return;
    }

    if (query.header.queryResponse) return;

    if (query.questions.empty()) {
        std::cout << "[" << hostNode_->name()
                  << ":DNS] Query without question section, ignored\n";
        return;
    }

    const std::string& qname = query.questions.front().name;
    std::string normalized = normalizeHostname(qname);

    std::cout << "[" << hostNode_->name() << ":DNS] Query id="
              << query.header.id << " QNAME=" << normalized
              << " from " << sourceAddress.ipAddress
              << ":" << sourceAddress.port << "\n";

    auto record = lookup(normalized);

    DNSMessage response;
    if (record.has_value()) {
        response = DNSMessage::responseFor(
            query,
            record->hostname,
            record->ipAddress,
            record->ttlSeconds);

        std::cout << "[" << hostNode_->name() << ":DNS] Response NOERROR: "
                  << normalized << " -> " << record->ipAddress
                  << " (ttl=" << record->ttlSeconds << "s)\n";
    } else {
        response = DNSMessage::nxdomainFor(query);

        std::cout << "[" << hostNode_->name() << ":DNS] Response NXDOMAIN: "
                  << normalized << " does not exist in zone\n";
    }

    ByteBuffer responseBytes = response.toBytes();

    try {
        if (listener_.has_value()) {
            listener_->sendTo(responseBytes, sourceAddress.ipAddress, sourceAddress.port);
        } else {
            MagiSocket replySocket(hostNode_, MagiSocket::AF_INET, MagiSocket::SOCK_DGRAM);
            replySocket.sendTo(responseBytes, sourceAddress.ipAddress, sourceAddress.port);
            replySocket.close();
        }
    } catch (const MagiSocketException& ex) {
        std::cout << "[" << hostNode_->name()
                  << ":DNS] Failed to send response: " << ex.what() << "\n";
    }
}

} // namespace magi
