#pragma once

#include "core/packet.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>

namespace magi {

class Host;

inline constexpr int MAGI_AF_INET = 2;
inline constexpr int MAGI_SOCK_STREAM = 1;
inline constexpr int MAGI_SOCK_DGRAM = 2;

struct MagiSocketAddress {
    std::string ipAddress;
    std::uint16_t port = 0;
};

enum class MagiSocketError {
    None,
    AddressInUse,
    NotConnected,
    ConnectionReset,
    InvalidArgument,
    UnsupportedOperation
};

class MagiSocketException : public std::runtime_error {
public:
    MagiSocketException(MagiSocketError errorCode, const std::string& message)
        : std::runtime_error(message), errorCode_(errorCode) {}

    MagiSocketError errorCode() const { return errorCode_; }

private:
    MagiSocketError errorCode_ = MagiSocketError::None;
};

class MagiSocket {
public:
    static constexpr int AF_INET = MAGI_AF_INET;
    static constexpr int SOCK_STREAM = MAGI_SOCK_STREAM;
    static constexpr int SOCK_DGRAM = MAGI_SOCK_DGRAM;

    MagiSocket(Host* hostNode, int family, int socketType);

    int family() const;
    int socketType() const;
    bool isBound() const;
    bool isListening() const;
    bool isConnected() const;
    const MagiSocketAddress& localAddress() const;
    const MagiSocketAddress& remoteAddress() const;

    void bind(const std::string& ipAddress, std::uint16_t port);
    void listen(int backlog);
    std::pair<MagiSocket, MagiSocketAddress> accept();
    void connect(const std::string& ipAddress, std::uint16_t port);

    std::size_t send(const ByteBuffer& bytes);
    ByteBuffer recv(std::size_t bufferSize);

    std::size_t sendTo(const ByteBuffer& bytes,
                       const std::string& ipAddress,
                       std::uint16_t port);
    std::pair<ByteBuffer, MagiSocketAddress> recvFrom(std::size_t bufferSize);

    void close();

private:
    Host* hostNode_ = nullptr;
    int family_ = AF_INET;
    int socketType_ = SOCK_STREAM;
    bool bound_ = false;
    bool listening_ = false;
    bool connected_ = false;
    int backlog_ = 0;
    MagiSocketAddress localAddress_;
    MagiSocketAddress remoteAddress_;
};

} // namespace magi
