#include "layer7/dns_client.hpp"

#include "layer2/host.hpp"
#include "layer7/dns_message.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

namespace magi {

namespace {

constexpr std::uint16_t kDefaultDnsPort = 53;
constexpr std::size_t kDnsRecvBufferSize = 1024;
constexpr int kDnsRetries = 4;

std::string normalizeHostname(const std::string& hostname) {
    std::string normalized = hostname;
    std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    while (!normalized.empty() && normalized.back() == '.') {
        normalized.pop_back();
    }
    return normalized;
}

std::uint64_t currentTickSeconds() {
    using namespace std::chrono;
    return static_cast<std::uint64_t>(
        duration_cast<seconds>(steady_clock::now().time_since_epoch()).count());
}

std::uint16_t nextQueryId() {
    static std::atomic<std::uint16_t> counter{0};
    std::uint16_t value = ++counter;
    if (value == 0) {
        value = ++counter;
    }
    return value;
}

const char* rcodeName(DNSResponseCode code) {
    switch (code) {
        case DNSResponseCode::NoError:       return "NOERROR";
        case DNSResponseCode::FormatError:   return "FORMERR";
        case DNSResponseCode::ServerFailure: return "SERVFAIL";
        case DNSResponseCode::NameError:     return "NXDOMAIN";
    }
    return "UNKNOWN";
}

} // namespace

DNSClient::DNSClient(Host* hostNode) : hostNode_(hostNode) {
    if (hostNode_ == nullptr) {
        throw std::invalid_argument("DNSClient requires a non-null host");
    }
}

void DNSClient::setDnsServer(std::string ipAddress, std::uint16_t port) {
    dnsServer_.ipAddress = std::move(ipAddress);
    dnsServer_.port = (port == 0) ? kDefaultDnsPort : port;
}

const MagiSocketAddress& DNSClient::dnsServer() const {
    return dnsServer_;
}

void DNSClient::cache(const std::string& hostname,
                      const std::string& ipAddress,
                      std::uint32_t ttlSeconds) {
    std::string key = normalizeHostname(hostname);
    DNSCacheEntry entry;
    entry.hostname = key;
    entry.ipAddress = ipAddress;
    entry.ttlSeconds = ttlSeconds;
    entry.expiresAtTick = currentTickSeconds() + ttlSeconds;
    cache_[key] = std::move(entry);
}

void DNSClient::clearCache() {
    cache_.clear();
}

std::optional<std::string> DNSClient::resolve(const std::string& hostname) {
    std::string key = normalizeHostname(hostname);
    if (key.empty()) {
        return std::nullopt;
    }

    std::uint64_t now = currentTickSeconds();
    auto cached = cache_.find(key);
    if (cached != cache_.end()) {
        if (cached->second.expiresAtTick > now) {
            std::cout << "[" << hostNode_->name() << ":DNS] cache hit "
                      << key << " -> " << cached->second.ipAddress
                      << " (ttl_left="
                      << (cached->second.expiresAtTick - now) << "s)\n";
            return cached->second.ipAddress;
        }
        std::cout << "[" << hostNode_->name() << ":DNS] cache expired for "
                  << key << ", refreshing\n";
        cache_.erase(cached);
    }

    if (dnsServer_.ipAddress.empty()) {
        std::cout << "[" << hostNode_->name()
                  << ":DNS] resolve gagal: DNS server belum dikonfigurasi\n";
        return std::nullopt;
    }

    std::uint16_t queryId = nextQueryId();
    DNSMessage query = DNSMessage::query(queryId, key);
    ByteBuffer payload = query.toBytes();

    MagiSocket socket(hostNode_, MagiSocket::AF_INET, MagiSocket::SOCK_DGRAM);

    try {
        std::cout << "[" << hostNode_->name() << ":DNS] query id=" << queryId
                  << " name=" << key
                  << " -> " << dnsServer_.ipAddress << ":" << dnsServer_.port
                  << "\n";
        socket.sendTo(payload, dnsServer_.ipAddress, dnsServer_.port);
    } catch (const MagiSocketException& ex) {
        std::cout << "[" << hostNode_->name()
                  << ":DNS] sendTo gagal: " << ex.what() << "\n";
        return std::nullopt;
    }

    ByteBuffer responseBytes;
    MagiSocketAddress responder;
    for (int attempt = 0; attempt < kDnsRetries && responseBytes.empty(); ++attempt) {
        hostNode_->runServiceTick();
        auto result = socket.recvFrom(kDnsRecvBufferSize);
        responseBytes = std::move(result.first);
        responder = std::move(result.second);
    }

    socket.close();

    if (responseBytes.empty()) {
        std::cout << "[" << hostNode_->name()
                  << ":DNS] tidak ada respons untuk " << key << "\n";
        return std::nullopt;
    }

    DNSMessage response;
    try {
        response = DNSMessage::fromBytes(responseBytes);
    } catch (const std::exception& ex) {
        std::cout << "[" << hostNode_->name()
                  << ":DNS] gagal mem-parse respons: " << ex.what() << "\n";
        return std::nullopt;
    }

    if (response.header.id != queryId) {
        std::cout << "[" << hostNode_->name()
                  << ":DNS] respons ID tidak cocok (got=" << response.header.id
                  << " expected=" << queryId << ")\n";
        return std::nullopt;
    }

    if (response.header.responseCode != DNSResponseCode::NoError) {
        std::cout << "[" << hostNode_->name() << ":DNS] respons "
                  << rcodeName(response.header.responseCode)
                  << " untuk " << key << "\n";
        return std::nullopt;
    }

    for (const auto& answer : response.answers) {
        if (answer.type == DNSRecordType::A && !answer.ipv4Address.empty()) {
            std::cout << "[" << hostNode_->name() << ":DNS] resolve "
                      << key << " -> " << answer.ipv4Address
                      << " ttl=" << answer.ttlSeconds << "s\n";
            cache(key, answer.ipv4Address, answer.ttlSeconds);
            return answer.ipv4Address;
        }
    }

    std::cout << "[" << hostNode_->name()
              << ":DNS] respons tidak memuat A-record untuk " << key << "\n";
    return std::nullopt;
}

} // namespace magi
