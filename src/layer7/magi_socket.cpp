#include "layer7/magi_socket.hpp"

#include "layer2/host.hpp"
#include "layer3/ipv4.hpp"

#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace magi {

namespace {

std::string describeAddress(const MagiSocketAddress& address) {
    std::ostringstream out;
    out << (address.ipAddress.empty() ? "*" : address.ipAddress)
        << ":" << address.port;
    return out.str();
}

void requireFamily(int family) {
    if (family != MAGI_AF_INET) {
        throw MagiSocketException(MagiSocketError::InvalidArgument,
                                  "MagiSocket only supports AF_INET");
    }
}

void requireSocketType(int socketType) {
    if (socketType != MAGI_SOCK_STREAM && socketType != MAGI_SOCK_DGRAM) {
        throw MagiSocketException(MagiSocketError::InvalidArgument,
                                  "MagiSocket socket type must be SOCK_STREAM or SOCK_DGRAM");
    }
}

} // namespace

MagiSocket::MagiSocket(Host* hostNode, int family, int socketType)
    : hostNode_(hostNode), family_(family), socketType_(socketType) {
    if (hostNode_ == nullptr) {
        throw MagiSocketException(MagiSocketError::InvalidArgument,
                                  "MagiSocket requires a non-null host");
    }
    requireFamily(family);
    requireSocketType(socketType);
}

int MagiSocket::family() const { return family_; }
int MagiSocket::socketType() const { return socketType_; }
bool MagiSocket::isBound() const { return bound_; }
bool MagiSocket::isListening() const { return listening_; }
bool MagiSocket::isConnected() const { return connected_; }
const MagiSocketAddress& MagiSocket::localAddress() const { return localAddress_; }
const MagiSocketAddress& MagiSocket::remoteAddress() const { return remoteAddress_; }

void MagiSocket::bind(const std::string& ipAddress, std::uint16_t port) {
    if (bound_) {
        throw MagiSocketException(MagiSocketError::AddressInUse,
                                  "MagiSocket already bound to " +
                                      describeAddress(localAddress_));
    }
    if (port == 0) {
        throw MagiSocketException(MagiSocketError::InvalidArgument,
                                  "MagiSocket bind requires a non-zero port");
    }

    std::string normalizedIp = IPv4Packet::stripCidr(
        ipAddress.empty() ? hostNode_->getIP() : ipAddress);
    if (normalizedIp.empty()) {
        normalizedIp = "0.0.0.0";
    }

    if (socketType_ == MAGI_SOCK_DGRAM) {
        if (!hostNode_->udpListen(port)) {
            throw MagiSocketException(MagiSocketError::AddressInUse,
                                      "UDP port " + std::to_string(port) +
                                          " already in use on host " +
                                          hostNode_->name());
        }
    }

    localAddress_.ipAddress = std::move(normalizedIp);
    localAddress_.port = port;
    bound_ = true;
}

void MagiSocket::listen(int backlog) {
    if (socketType_ != MAGI_SOCK_STREAM) {
        throw MagiSocketException(MagiSocketError::UnsupportedOperation,
                                  "listen() only valid on stream sockets");
    }
    if (!bound_) {
        throw MagiSocketException(MagiSocketError::InvalidArgument,
                                  "listen() called before bind()");
    }
    if (listening_) {
        return;
    }

    backlog_ = std::max(1, backlog);
    if (!hostNode_->tcpListen(localAddress_.ipAddress, localAddress_.port)) {
        throw MagiSocketException(MagiSocketError::AddressInUse,
                                  "TCP port " + std::to_string(localAddress_.port) +
                                      " already listening on host " +
                                      hostNode_->name());
    }
    listening_ = true;
}

std::pair<MagiSocket, MagiSocketAddress> MagiSocket::accept() {
    if (socketType_ != MAGI_SOCK_STREAM) {
        throw MagiSocketException(MagiSocketError::UnsupportedOperation,
                                  "accept() only valid on stream sockets");
    }
    if (!listening_) {
        throw MagiSocketException(MagiSocketError::InvalidArgument,
                                  "accept() called on non-listening socket");
    }

    auto pending = hostNode_->tcpAccept(localAddress_.ipAddress, localAddress_.port);
    if (!pending.has_value()) {
        throw MagiSocketException(MagiSocketError::NotConnected,
                                  "accept() found no pending connection on " +
                                      describeAddress(localAddress_));
    }

    MagiSocket child(hostNode_, family_, socketType_);
    child.localAddress_ = MagiSocketAddress{pending->local.ipAddress, pending->local.port};
    child.remoteAddress_ = MagiSocketAddress{pending->remote.ipAddress, pending->remote.port};
    child.bound_ = true;
    child.connected_ = true;

    MagiSocketAddress peer = child.remoteAddress_;
    return {std::move(child), peer};
}

void MagiSocket::connect(const std::string& ipAddress, std::uint16_t port) {
    if (socketType_ != MAGI_SOCK_STREAM) {
        throw MagiSocketException(MagiSocketError::UnsupportedOperation,
                                  "connect() only valid on stream sockets");
    }
    if (connected_) {
        throw MagiSocketException(MagiSocketError::InvalidArgument,
                                  "connect() called on already-connected socket");
    }
    if (port == 0) {
        throw MagiSocketException(MagiSocketError::InvalidArgument,
                                  "connect() requires a non-zero destination port");
    }

    std::string cleanIp = IPv4Packet::stripCidr(ipAddress);
    if (!hostNode_->tcpConnect(cleanIp, port)) {
        hostNode_->tcpClose(cleanIp, port);
        throw MagiSocketException(MagiSocketError::ConnectionReset,
                                  "tcpConnect to " + cleanIp + ":" +
                                      std::to_string(port) +
                                      " did not reach ESTABLISHED");
    }

    if (localAddress_.ipAddress.empty()) {
        localAddress_.ipAddress = hostNode_->getIP();
    }
    remoteAddress_ = MagiSocketAddress{cleanIp, port};
    connected_ = true;
}

std::size_t MagiSocket::send(const ByteBuffer& bytes) {
    if (socketType_ != MAGI_SOCK_STREAM) {
        throw MagiSocketException(MagiSocketError::UnsupportedOperation,
                                  "send() only valid on stream sockets; use sendTo() for UDP");
    }
    if (!connected_) {
        throw MagiSocketException(MagiSocketError::NotConnected,
                                  "send() called on disconnected socket");
    }
    if (bytes.empty()) {
        return 0;
    }

    if (!hostNode_->tcpSend(remoteAddress_.ipAddress,
                            remoteAddress_.port,
                            bytes)) {
        throw MagiSocketException(MagiSocketError::ConnectionReset,
                                  "tcpSend to " + describeAddress(remoteAddress_) +
                                      " rejected by transport");
    }
    return bytes.size();
}

ByteBuffer MagiSocket::recv(std::size_t bufferSize) {
    if (socketType_ != MAGI_SOCK_STREAM) {
        throw MagiSocketException(MagiSocketError::UnsupportedOperation,
                                  "recv() only valid on stream sockets; use recvFrom() for UDP");
    }
    if (!connected_) {
        throw MagiSocketException(MagiSocketError::NotConnected,
                                  "recv() called on disconnected socket");
    }
    if (bufferSize == 0) {
        return {};
    }

    return hostNode_->tcpRead(remoteAddress_.ipAddress,
                              remoteAddress_.port,
                              bufferSize);
}

std::size_t MagiSocket::sendTo(const ByteBuffer& bytes,
                               const std::string& ipAddress,
                               std::uint16_t port) {
    if (socketType_ != MAGI_SOCK_DGRAM) {
        throw MagiSocketException(MagiSocketError::UnsupportedOperation,
                                  "sendTo() only valid on datagram sockets; use send() for TCP");
    }
    if (port == 0) {
        throw MagiSocketException(MagiSocketError::InvalidArgument,
                                  "sendTo() requires a non-zero destination port");
    }

    std::uint16_t sourcePort = bound_ ? localAddress_.port : 0;
    std::string cleanIp = IPv4Packet::stripCidr(ipAddress);
    std::uint16_t usedSource =
        hostNode_->udpSend(cleanIp, port, bytes, sourcePort);

    if (!bound_) {
        localAddress_.ipAddress = hostNode_->getIP().empty()
            ? "0.0.0.0"
            : hostNode_->getIP();
        localAddress_.port = usedSource;
        bound_ = true;
    }

    return bytes.size();
}

std::pair<ByteBuffer, MagiSocketAddress> MagiSocket::recvFrom(std::size_t bufferSize) {
    if (socketType_ != MAGI_SOCK_DGRAM) {
        throw MagiSocketException(MagiSocketError::UnsupportedOperation,
                                  "recvFrom() only valid on datagram sockets; use recv() for TCP");
    }
    if (!bound_) {
        throw MagiSocketException(MagiSocketError::NotConnected,
                                  "recvFrom() called before bind()");
    }

    auto record = hostNode_->udpReadFrom(localAddress_.port);
    if (!record.has_value()) {
        return {ByteBuffer{}, MagiSocketAddress{}};
    }

    MagiSocketAddress source{record->sourceIp, record->sourcePort};
    ByteBuffer payload = std::move(record->payload);
    if (bufferSize > 0 && payload.size() > bufferSize) {
        payload.resize(bufferSize);
    }
    return {std::move(payload), std::move(source)};
}

void MagiSocket::close() {
    if (socketType_ == MAGI_SOCK_STREAM && connected_) {
        hostNode_->tcpClose(remoteAddress_.ipAddress, remoteAddress_.port);
    }
    connected_ = false;
    listening_ = false;
    bound_ = false;
    remoteAddress_ = MagiSocketAddress{};
}

} // namespace magi
