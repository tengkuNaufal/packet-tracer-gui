#pragma once

#include "core/packet.hpp"
#include "layer4/receive_buffer.hpp"
#include "layer4/tcp.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <string>
#include <vector>

namespace magi {

enum class TCPState {
    Closed, Listen, SynSent, SynReceived, Established,
    FinWait1, FinWait2, CloseWait, Closing, LastAck, TimeWait
};

struct TCPEndpoint {
    std::string ipAddress;
    std::uint16_t port = 0;
};

struct TCPFourTuple {
    TCPEndpoint local;
    TCPEndpoint remote;
};

using TCPSegmentSender = std::function<void(const TCPSegment&,
                                            const TCPEndpoint&,
                                            const TCPEndpoint&)>;
using TCPLogger = std::function<void(const std::string&)>;

class TCPSocket {
public:
    TCPSocket() = default;
    explicit TCPSocket(TCPEndpoint localEndpoint);

    TCPState state() const;
    const TCPEndpoint& localEndpoint() const;
    const TCPEndpoint& remoteEndpoint() const;
    std::uint32_t sequenceNumber() const;
    std::uint32_t acknowledgementNumber() const;
    std::uint32_t expectedAck() const;
    const ReceiveBuffer& receiveBuffer() const;

    void setLocalEndpoint(TCPEndpoint endpoint);
    void setRemoteEndpoint(TCPEndpoint endpoint);
    void setSegmentSender(TCPSegmentSender sender);
    void setLogger(TCPLogger logger);

    void bind(std::string localIp, std::uint16_t localPort);
    void listen();
    void connect(std::string remoteIp, std::uint16_t remotePort);
    bool send(ByteBuffer payload);
    bool sendOutOfOrder(ByteBuffer firstPayload, ByteBuffer secondPayload);
    void close();

    void handleIncomingSegment(const TCPSegment& segment);
    ByteBuffer read(std::size_t maxBytes);

    bool isEstablished() const;
    bool matches(const TCPFourTuple& tuple) const;
    void printStatus(std::ostream& out) const;

    static const char* stateName(TCPState state);
    static std::uint32_t generateInitialSequenceNumber();

private:
    TCPState state_ = TCPState::Closed;
    TCPEndpoint localEndpoint_;
    TCPEndpoint remoteEndpoint_;
    std::uint32_t sequenceNumber_ = 0;
    std::uint32_t acknowledgementNumber_ = 0;
    std::uint32_t expectedAck_ = 0;
    ReceiveBuffer receiveBuffer_;
    std::vector<ByteBuffer> pendingApplicationData_;
    ByteBuffer applicationReceiveBuffer_;
    TCPSegmentSender sender_;
    TCPLogger logger_;

    void transitionTo(TCPState nextState);
    void emitSegment(std::uint8_t flags, const ByteBuffer& payload = {});
    void emitSegmentAt(std::uint32_t sequenceNumber,
                       std::uint8_t flags,
                       const ByteBuffer& payload);
    bool canSendApplicationData() const;
    void flushPendingApplicationData();
    void appendReceivedData(ByteBuffer data);
    void log(const std::string& message) const;
};

} // namespace magi
