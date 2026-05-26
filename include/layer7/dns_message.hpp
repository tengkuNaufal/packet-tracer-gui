#pragma once

#include "core/packet.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace magi {

enum class DNSRecordType : std::uint16_t {
    A = 1
};

enum class DNSRecordClass : std::uint16_t {
    IN = 1
};

enum class DNSResponseCode : std::uint8_t {
    NoError = 0,
    FormatError = 1,
    ServerFailure = 2,
    NameError = 3
};

struct DNSHeader {
    std::uint16_t id = 0;
    bool queryResponse = false;
    std::uint8_t opcode = 0;
    bool authoritativeAnswer = false;
    bool truncated = false;
    bool recursionDesired = true;
    bool recursionAvailable = false;
    DNSResponseCode responseCode = DNSResponseCode::NoError;
    std::uint16_t questionCount = 0;
    std::uint16_t answerCount = 0;
    std::uint16_t authorityCount = 0;
    std::uint16_t additionalCount = 0;
};

struct DNSQuestion {
    std::string name;
    DNSRecordType type = DNSRecordType::A;
    DNSRecordClass recordClass = DNSRecordClass::IN;
};

struct DNSResourceRecord {
    std::string name;
    DNSRecordType type = DNSRecordType::A;
    DNSRecordClass recordClass = DNSRecordClass::IN;
    std::uint32_t ttlSeconds = 0;
    std::string ipv4Address;
};

class DNSMessage {
public:
    DNSHeader header;
    std::vector<DNSQuestion> questions;
    std::vector<DNSResourceRecord> answers;

    static DNSMessage query(std::uint16_t id, const std::string& hostname);
    static DNSMessage responseFor(const DNSMessage& queryMessage,
                                  const std::string& hostname,
                                  const std::string& ipAddress,
                                  std::uint32_t ttlSeconds);
    static DNSMessage nxdomainFor(const DNSMessage& queryMessage);

    ByteBuffer toBytes() const;
    static DNSMessage fromBytes(const ByteBuffer& bytes);

    static ByteBuffer encodeName(const std::string& hostname);
    static std::string decodeName(const ByteBuffer& bytes, std::size_t& offset);
};

} // namespace magi
