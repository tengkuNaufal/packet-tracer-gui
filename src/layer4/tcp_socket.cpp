#include "layer4/tcp_socket.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <ostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace magi {

namespace {

bool hasFlag(const TCPSegment& segment, std::uint8_t flag) {
    return (segment.flags & flag) != 0;
}

std::uint32_t seqLen(const TCPSegment& segment) {
    std::uint32_t len = static_cast<std::uint32_t>(segment.payload.size());
    if (hasFlag(segment, kTCPFlagSYN)) ++len;
    if (hasFlag(segment, kTCPFlagFIN)) ++len;
    return len;
}

std::string endpointString(const TCPEndpoint& endpoint) {
    std::ostringstream out;
    out << (endpoint.ipAddress.empty() ? "*" : endpoint.ipAddress)
        << ":" << endpoint.port;
    return out.str();
}

bool endpointMatches(const TCPEndpoint& socketEndpoint, const TCPEndpoint& packetEndpoint) {
    bool ipMatches = socketEndpoint.ipAddress.empty() ||
                     packetEndpoint.ipAddress.empty() ||
                     socketEndpoint.ipAddress == packetEndpoint.ipAddress;
    bool portMatches = socketEndpoint.port == 0 ||
                       packetEndpoint.port == 0 ||
                       socketEndpoint.port == packetEndpoint.port;
    return ipMatches && portMatches;
}

std::string flagsString(std::uint8_t flags) {
    std::string result;
    auto append = [&result](const char* name) {
        if (!result.empty()) result += "|";
        result += name;
    };

    if ((flags & kTCPFlagSYN) != 0) append("SYN");
    if ((flags & kTCPFlagACK) != 0) append("ACK");
    if ((flags & kTCPFlagFIN) != 0) append("FIN");
    if ((flags & kTCPFlagPSH) != 0) append("PSH");
    if ((flags & kTCPFlagRST) != 0) append("RST");
    if ((flags & kTCPFlagURG) != 0) append("URG");
    return result.empty() ? "NONE" : result;
}

} // namespace

TCPSocket::TCPSocket(TCPEndpoint localEndpoint) : localEndpoint_(std::move(localEndpoint)) {}

TCPState TCPSocket::state() const { 
    return state_; 
}

const TCPEndpoint& TCPSocket::localEndpoint() const { 
    return localEndpoint_; 
}

const TCPEndpoint& TCPSocket::remoteEndpoint() const { 
    return remoteEndpoint_; 
}

std::uint32_t TCPSocket::sequenceNumber() const { 
    return sequenceNumber_; 
}

std::uint32_t TCPSocket::acknowledgementNumber() const { 
    return acknowledgementNumber_; 
}

std::uint32_t TCPSocket::expectedAck() const { 
    return expectedAck_; 
}

const ReceiveBuffer& TCPSocket::receiveBuffer() const { 
    return receiveBuffer_; 
}

void TCPSocket::setLocalEndpoint(TCPEndpoint endpoint) {
    localEndpoint_ = std::move(endpoint);
}

void TCPSocket::setRemoteEndpoint(TCPEndpoint endpoint) {
    remoteEndpoint_ = std::move(endpoint);
}

void TCPSocket::setSegmentSender(TCPSegmentSender sender) {
    sender_ = std::move(sender);
}

void TCPSocket::setLogger(TCPLogger logger) {
    logger_ = std::move(logger);
}

void TCPSocket::bind(std::string localIp, std::uint16_t localPort) {
    if (localPort == 0) {
        throw std::invalid_argument("TCPSocket::bind need a non-zero port");
    }
    localEndpoint_ = TCPEndpoint{std::move(localIp), localPort};
}

void TCPSocket::listen() {
    if (state_ != TCPState::Closed) return;
    if (localEndpoint_.port == 0) {
        throw std::runtime_error("TCPSocket::listen need bind() first");
    }
    transitionTo(TCPState::Listen);
}

void TCPSocket::connect(std::string remoteIp, std::uint16_t remotePort) {
    if (state_ != TCPState::Closed) return;
    if (localEndpoint_.port == 0 || remotePort == 0) {
        throw std::runtime_error("TCPSocket::connect needs local and remote ports");
    }

    remoteEndpoint_ = TCPEndpoint{std::move(remoteIp), remotePort};
    sequenceNumber_ = generateInitialSequenceNumber();
    acknowledgementNumber_ = 0;
    expectedAck_ = sequenceNumber_ + 1;

    transitionTo(TCPState::SynSent);
    emitSegment(kTCPFlagSYN);
}

bool TCPSocket::send(ByteBuffer payload) {
    if (payload.empty()) return true;

    if (!canSendApplicationData()) {
        if (state_ == TCPState::SynSent || state_ == TCPState::SynReceived) {
            pendingApplicationData_.push_back(std::move(payload));
            log("PSH queued until ESTABLISHED");
        } else {
            log("PSH rejected: socket is not ESTABLISHED");
        }
        return false;
    }

    emitSegment(kTCPFlagACK | kTCPFlagPSH, payload);
    return true;
}

bool TCPSocket::sendOutOfOrder(ByteBuffer firstPayload, ByteBuffer secondPayload) {
    if (firstPayload.empty() || secondPayload.empty()) {
        log("out-of-order PSH rejected: both chunks must be non-empty");
        return false;
    }

    if (!canSendApplicationData()) {
        log("out-of-order PSH rejected: socket is not ESTABLISHED");
        return false;
    }

    std::uint32_t baseSeq = sequenceNumber_;
    std::uint32_t secondSeq = baseSeq + static_cast<std::uint32_t>(firstPayload.size());

    std::ostringstream note;
    note << "TX out-of-order PSH pair base_seq=" << baseSeq
         << " second_seq=" << secondSeq
         << " bytes=" << (firstPayload.size() + secondPayload.size());
    log(note.str());

    emitSegmentAt(secondSeq, kTCPFlagACK | kTCPFlagPSH, secondPayload);
    emitSegmentAt(baseSeq, kTCPFlagACK | kTCPFlagPSH, firstPayload);

    sequenceNumber_ = baseSeq +
        static_cast<std::uint32_t>(firstPayload.size() + secondPayload.size());
    expectedAck_ = sequenceNumber_;
    return true;
}

void TCPSocket::close() {
    if (state_ == TCPState::Established) {
        transitionTo(TCPState::FinWait1);
        emitSegment(kTCPFlagACK | kTCPFlagFIN);
    } else if (state_ == TCPState::CloseWait) {
        transitionTo(TCPState::LastAck);
        emitSegment(kTCPFlagACK | kTCPFlagFIN);
    } else if (state_ == TCPState::Listen || state_ == TCPState::SynSent || state_ == TCPState::SynReceived) {
        transitionTo(TCPState::Closed);
    }
}

void TCPSocket::handleIncomingSegment(const TCPSegment& segment) {
    const bool syn = hasFlag(segment, kTCPFlagSYN);
    const bool ack = hasFlag(segment, kTCPFlagACK);
    const bool fin = hasFlag(segment, kTCPFlagFIN);

    std::ostringstream received;
    received << "RX " << flagsString(segment.flags)
             << " seq=" << segment.sequenceNumber
             << " ack=" << segment.acknowledgementNumber
             << " bytes=" << segment.payload.size();
    log(received.str());

    if (hasFlag(segment, kTCPFlagRST)) {
        transitionTo(TCPState::Closed);
        return;
    }

    switch (state_) {
        case TCPState::Closed:
            return;
        
        case TCPState::Listen:
            if (!syn) return;
            remoteEndpoint_.port = segment.sourcePort;
            sequenceNumber_ = generateInitialSequenceNumber();
            acknowledgementNumber_ = segment.sequenceNumber + 1;
            receiveBuffer_.setNextExpectedSequence(acknowledgementNumber_);
            transitionTo(TCPState::SynReceived);
            emitSegment(kTCPFlagSYN | kTCPFlagACK);
            return;

        case TCPState::SynSent:
            if (syn && ack && segment.acknowledgementNumber == sequenceNumber_) {
                acknowledgementNumber_ = segment.sequenceNumber + 1;
                receiveBuffer_.setNextExpectedSequence(acknowledgementNumber_);
                emitSegment(kTCPFlagACK);
                transitionTo(TCPState::Established);
                flushPendingApplicationData();
            }
            return;

        case TCPState::SynReceived:
            if (ack && segment.acknowledgementNumber == sequenceNumber_) {
                transitionTo(TCPState::Established);
                flushPendingApplicationData();
            }
            return;

        case TCPState::Established:
            if (ack && segment.acknowledgementNumber >= expectedAck_) {
                expectedAck_ = segment.acknowledgementNumber;
            }

            if (!segment.payload.empty()) {
                receiveBuffer_.insert(segment.sequenceNumber, segment.payload);
                appendReceivedData(receiveBuffer_.readContiguous());
                acknowledgementNumber_ = receiveBuffer_.nextExpectedSequence();
                emitSegment(kTCPFlagACK);
            }

            if (fin) {
                acknowledgementNumber_ = segment.sequenceNumber +
                    static_cast<std::uint32_t>(segment.payload.size()) + 1;
                emitSegment(kTCPFlagACK);
                transitionTo(TCPState::CloseWait);
            }
            return;

        case TCPState::FinWait1:
            if (fin) {
                acknowledgementNumber_ = segment.sequenceNumber + seqLen(segment);
                emitSegment(kTCPFlagACK);
                if (ack && segment.acknowledgementNumber >= sequenceNumber_) {
                    transitionTo(TCPState::TimeWait);
                    transitionTo(TCPState::Closed);
                } else {
                    transitionTo(TCPState::Closing);
                }
                return;
            }
            if (ack && segment.acknowledgementNumber >= sequenceNumber_) {
                transitionTo(TCPState::FinWait2);
            }
            return;

        case TCPState::FinWait2:
            if (fin) {
                acknowledgementNumber_ = segment.sequenceNumber + seqLen(segment);
                emitSegment(kTCPFlagACK);
                transitionTo(TCPState::TimeWait);
                transitionTo(TCPState::Closed);
            }
            return;

        case TCPState::CloseWait:
            return;

        case TCPState::Closing:
            if (ack) {
                transitionTo(TCPState::TimeWait);
                transitionTo(TCPState::Closed);
            }
            return;

        case TCPState::LastAck:
            if (ack) transitionTo(TCPState::Closed);
            return;

        case TCPState::TimeWait:
            if (fin) {
                acknowledgementNumber_ = segment.sequenceNumber + seqLen(segment);
                emitSegment(kTCPFlagACK);
            }
            return;
    }
}

ByteBuffer TCPSocket::read(std::size_t maxBytes) {
    std::size_t count = std::min(maxBytes, applicationReceiveBuffer_.size());
    ByteBuffer result(applicationReceiveBuffer_.begin(), applicationReceiveBuffer_.begin() + static_cast<std::ptrdiff_t>(count));
    applicationReceiveBuffer_.erase(applicationReceiveBuffer_.begin(), applicationReceiveBuffer_.begin() + static_cast<std::ptrdiff_t>(count));
    return result;
}

bool TCPSocket::isEstablished() const {
    return state_ == TCPState::Established;
}

bool TCPSocket::matches(const TCPFourTuple& tuple) const {
    if (!endpointMatches(localEndpoint_, tuple.local)) return false;
    if (state_ == TCPState::Listen) return true;
    return endpointMatches(remoteEndpoint_, tuple.remote);
}

void TCPSocket::printStatus(std::ostream& out) const {
    out << endpointString(localEndpoint_)
        << " -> " << endpointString(remoteEndpoint_)
        << " state=" << stateName(state_)
        << " seq=" << sequenceNumber_
        << " ack=" << acknowledgementNumber_
        << '\n';
}

const char* TCPSocket::stateName(TCPState state) {
    switch (state) {
        case TCPState::Closed: return "CLOSED";
        case TCPState::Listen: return "LISTEN";
        case TCPState::SynSent: return "SYN_SENT";
        case TCPState::SynReceived: return "SYN_RCVD";
        case TCPState::Established: return "ESTABLISHED";
        case TCPState::FinWait1: return "FIN_WAIT_1";
        case TCPState::FinWait2: return "FIN_WAIT_2";
        case TCPState::CloseWait: return "CLOSE_WAIT";
        case TCPState::Closing: return "CLOSING";
        case TCPState::LastAck: return "LAST_ACK";
        case TCPState::TimeWait: return "TIME_WAIT";
    }
    return "UNKNOWN";
}

std::uint32_t TCPSocket::generateInitialSequenceNumber() {
    static std::mt19937 rng([] {
        std::random_device rd;
        auto now = static_cast<unsigned>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        return rd() ^ now;
    }());

    static std::uniform_int_distribution<std::uint32_t> dist(1, 0x7FFFFFFFu);
    return dist(rng);
}

void TCPSocket::transitionTo(TCPState nextState) {
    if (state_ == nextState) return;

    std::string prev = stateName(state_);
    state_ = nextState;
    log(prev + " -> " + stateName(state_));
}

void TCPSocket::emitSegment(std::uint8_t flags, const ByteBuffer& payload) {
    TCPSegment segment;
    segment.sourcePort = localEndpoint_.port;
    segment.destinationPort = remoteEndpoint_.port;
    segment.sequenceNumber = sequenceNumber_;
    segment.acknowledgementNumber = acknowledgementNumber_;
    segment.flags = flags;
    segment.windowSize = 65535;
    segment.payload = payload;

    std::ostringstream sent;
    sent << "TX " << flagsString(flags)
         << " seq=" << segment.sequenceNumber
         << " ack=" << segment.acknowledgementNumber
         << " bytes=" << segment.payload.size();
    log(sent.str());

    sequenceNumber_ += seqLen(segment);
    expectedAck_ = sequenceNumber_;

    if (sender_) sender_(segment, localEndpoint_, remoteEndpoint_);
}

void TCPSocket::emitSegmentAt(std::uint32_t sequenceNumber,
                              std::uint8_t flags,
                              const ByteBuffer& payload) {
    TCPSegment segment;
    segment.sourcePort = localEndpoint_.port;
    segment.destinationPort = remoteEndpoint_.port;
    segment.sequenceNumber = sequenceNumber;
    segment.acknowledgementNumber = acknowledgementNumber_;
    segment.flags = flags;
    segment.windowSize = 65535;
    segment.payload = payload;

    std::ostringstream sent;
    sent << "TX " << flagsString(flags)
         << " seq=" << segment.sequenceNumber
         << " ack=" << segment.acknowledgementNumber
         << " bytes=" << segment.payload.size();
    log(sent.str());

    if (sender_) sender_(segment, localEndpoint_, remoteEndpoint_);
}

bool TCPSocket::canSendApplicationData() const {
    return state_ == TCPState::Established;
}

void TCPSocket::flushPendingApplicationData() {
    auto queued = std::move(pendingApplicationData_);
    pendingApplicationData_.clear();

    for (const ByteBuffer& payload : queued) {
        emitSegment(kTCPFlagACK | kTCPFlagPSH, payload);
    }
}

void TCPSocket::appendReceivedData(ByteBuffer data) {
    applicationReceiveBuffer_.insert(applicationReceiveBuffer_.end(),
                                     data.begin(),
                                     data.end());
}

void TCPSocket::log(const std::string& message) const {
    if (logger_) {
        logger_(message);
    } else {
        std::cout << "[TCP " << endpointString(localEndpoint_)
                  << " -> " << endpointString(remoteEndpoint_)
                  << "] " << message << '\n';
    }
}

}
