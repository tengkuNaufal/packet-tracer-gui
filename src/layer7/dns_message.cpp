#include "layer7/dns_message.hpp"

#include <cstdint>
#include <cstddef>
#include <sstream>
#include <stdexcept>
#include <string>

namespace magi {

namespace {

void pushU16(ByteBuffer& buffer, std::uint16_t value) {
    buffer.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    buffer.push_back(static_cast<std::uint8_t>(value & 0xFF));
}

void pushU32(ByteBuffer& buffer, std::uint32_t value) {
    buffer.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFF));
    buffer.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFF));
    buffer.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    buffer.push_back(static_cast<std::uint8_t>(value & 0xFF));
}

std::uint16_t readU16(const ByteBuffer& buffer, std::size_t offset) {
    if (offset + 2 > buffer.size()) {
        throw std::runtime_error("DNS message truncated while reading uint16");
    }
    return (static_cast<std::uint16_t>(buffer[offset]) << 8) |
           static_cast<std::uint16_t>(buffer[offset + 1]);
}

std::uint32_t readU32(const ByteBuffer& buffer, std::size_t offset) {
    if (offset + 4 > buffer.size()) {
        throw std::runtime_error("DNS message truncated while reading uint32");
    }
    return (static_cast<std::uint32_t>(buffer[offset]) << 24) |
           (static_cast<std::uint32_t>(buffer[offset + 1]) << 16) |
           (static_cast<std::uint32_t>(buffer[offset + 2]) << 8) |
           static_cast<std::uint32_t>(buffer[offset + 3]);
}

ByteBuffer encodeIpv4(const std::string& ip) {
    ByteBuffer out;
    out.reserve(4);

    std::size_t pos = 0;
    for (int i = 0; i < 4; ++i) {
        std::size_t dot = ip.find('.', pos);
        std::string token = (dot == std::string::npos)
            ? ip.substr(pos)
            : ip.substr(pos, dot - pos);
        if (token.empty()) {
            throw std::runtime_error("Invalid IPv4 address for DNS A record: " + ip);
        }

        std::size_t consumed = 0;
        int octet = std::stoi(token, &consumed);
        if (consumed != token.size() || octet < 0 || octet > 255) {
            throw std::runtime_error("Invalid IPv4 octet in DNS A record: " + token);
        }
        out.push_back(static_cast<std::uint8_t>(octet));

        if (dot == std::string::npos) {
            if (i != 3) {
                throw std::runtime_error("Invalid IPv4 address for DNS A record: " + ip);
            }
            break;
        }
        pos = dot + 1;
    }

    if (out.size() != 4) {
        throw std::runtime_error("Invalid IPv4 address for DNS A record: " + ip);
    }
    return out;
}

std::string decodeIpv4(const ByteBuffer& buffer, std::size_t offset) {
    if (offset + 4 > buffer.size()) {
        throw std::runtime_error("DNS A record RDATA truncated");
    }
    std::ostringstream out;
    out << static_cast<int>(buffer[offset]) << '.'
        << static_cast<int>(buffer[offset + 1]) << '.'
        << static_cast<int>(buffer[offset + 2]) << '.'
        << static_cast<int>(buffer[offset + 3]);
    return out.str();
}

std::string readName(const ByteBuffer& buffer, std::size_t& offset) {
    std::string out;
    std::size_t cursor = offset;
    bool jumped = false;
    std::size_t afterPointer = offset;
    int safety = 0;

    while (true) {
        if (cursor >= buffer.size()) {
            throw std::runtime_error("DNS name overruns buffer");
        }

        std::uint8_t lengthByte = buffer[cursor];
        if (lengthByte == 0) {
            ++cursor;
            if (!jumped) {
                afterPointer = cursor;
            }
            break;
        }

        if ((lengthByte & 0xC0) == 0xC0) {
            if (cursor + 1 >= buffer.size()) {
                throw std::runtime_error("DNS compression pointer truncated");
            }
            std::uint16_t pointer =
                static_cast<std::uint16_t>(((lengthByte & 0x3F) << 8) | buffer[cursor + 1]);
            if (!jumped) {
                afterPointer = cursor + 2;
                jumped = true;
            }
            cursor = pointer;
            if (++safety > 128) {
                throw std::runtime_error("DNS compression pointer loop detected");
            }
            continue;
        }

        if ((lengthByte & 0xC0) != 0) {
            throw std::runtime_error("DNS label uses reserved length bits");
        }

        ++cursor;
        if (cursor + lengthByte > buffer.size()) {
            throw std::runtime_error("DNS label overruns buffer");
        }
        if (!out.empty()) {
            out += '.';
        }
        out.append(reinterpret_cast<const char*>(buffer.data() + cursor), lengthByte);
        cursor += lengthByte;
    }

    offset = afterPointer;
    return out;
}

} // namespace

ByteBuffer DNSMessage::encodeName(const std::string& hostname) {
    ByteBuffer out;
    if (hostname.empty()) {
        out.push_back(0);
        return out;
    }

    std::size_t pos = 0;
    while (pos < hostname.size()) {
        std::size_t dot = hostname.find('.', pos);
        if (dot == std::string::npos) {
            dot = hostname.size();
        }
        std::size_t labelLen = dot - pos;
        if (labelLen == 0) {
            throw std::runtime_error("DNS label cannot be empty in: " + hostname);
        }
        if (labelLen > 63) {
            throw std::runtime_error("DNS label exceeds 63 octets in: " + hostname);
        }
        out.push_back(static_cast<std::uint8_t>(labelLen));
        for (std::size_t i = 0; i < labelLen; ++i) {
            out.push_back(static_cast<std::uint8_t>(hostname[pos + i]));
        }
        if (dot == hostname.size()) {
            break;
        }
        pos = dot + 1;
    }
    out.push_back(0);
    return out;
}

std::string DNSMessage::decodeName(const ByteBuffer& bytes, std::size_t& offset) {
    return readName(bytes, offset);
}

DNSMessage DNSMessage::query(std::uint16_t id, const std::string& hostname) {
    DNSMessage message;
    message.header.id = id;
    message.header.queryResponse = false;
    message.header.opcode = 0;
    message.header.recursionDesired = true;
    message.header.questionCount = 1;

    DNSQuestion question;
    question.name = hostname;
    question.type = DNSRecordType::A;
    question.recordClass = DNSRecordClass::IN;
    message.questions.push_back(std::move(question));
    return message;
}

DNSMessage DNSMessage::responseFor(const DNSMessage& queryMessage,
                                   const std::string& hostname,
                                   const std::string& ipAddress,
                                   std::uint32_t ttlSeconds) {
    DNSMessage message;
    message.header = queryMessage.header;
    message.header.queryResponse = true;
    message.header.authoritativeAnswer = true;
    message.header.recursionAvailable = true;
    message.header.responseCode = DNSResponseCode::NoError;
    message.header.questionCount = static_cast<std::uint16_t>(queryMessage.questions.size());
    message.header.answerCount = 1;
    message.header.authorityCount = 0;
    message.header.additionalCount = 0;
    message.questions = queryMessage.questions;

    DNSResourceRecord answer;
    answer.name = hostname;
    answer.type = DNSRecordType::A;
    answer.recordClass = DNSRecordClass::IN;
    answer.ttlSeconds = ttlSeconds;
    answer.ipv4Address = ipAddress;
    message.answers.push_back(std::move(answer));
    return message;
}

DNSMessage DNSMessage::nxdomainFor(const DNSMessage& queryMessage) {
    DNSMessage message;
    message.header = queryMessage.header;
    message.header.queryResponse = true;
    message.header.authoritativeAnswer = true;
    message.header.recursionAvailable = true;
    message.header.responseCode = DNSResponseCode::NameError;
    message.header.questionCount = static_cast<std::uint16_t>(queryMessage.questions.size());
    message.header.answerCount = 0;
    message.header.authorityCount = 0;
    message.header.additionalCount = 0;
    message.questions = queryMessage.questions;
    return message;
}

ByteBuffer DNSMessage::toBytes() const {
    ByteBuffer out;
    out.reserve(64);

    pushU16(out, header.id);

    std::uint16_t flags = 0;
    if (header.queryResponse) flags |= 0x8000;
    flags |= static_cast<std::uint16_t>((header.opcode & 0x0F)) << 11;
    if (header.authoritativeAnswer) flags |= 0x0400;
    if (header.truncated) flags |= 0x0200;
    if (header.recursionDesired) flags |= 0x0100;
    if (header.recursionAvailable) flags |= 0x0080;
    flags |= static_cast<std::uint16_t>(header.responseCode) & 0x0F;
    pushU16(out, flags);

    pushU16(out, header.questionCount);
    pushU16(out, header.answerCount);
    pushU16(out, header.authorityCount);
    pushU16(out, header.additionalCount);

    for (const auto& question : questions) {
        ByteBuffer name = encodeName(question.name);
        out.insert(out.end(), name.begin(), name.end());
        pushU16(out, static_cast<std::uint16_t>(question.type));
        pushU16(out, static_cast<std::uint16_t>(question.recordClass));
    }

    for (const auto& answer : answers) {
        ByteBuffer name = encodeName(answer.name);
        out.insert(out.end(), name.begin(), name.end());
        pushU16(out, static_cast<std::uint16_t>(answer.type));
        pushU16(out, static_cast<std::uint16_t>(answer.recordClass));
        pushU32(out, answer.ttlSeconds);

        if (answer.type == DNSRecordType::A) {
            ByteBuffer rdata = encodeIpv4(answer.ipv4Address);
            pushU16(out, static_cast<std::uint16_t>(rdata.size()));
            out.insert(out.end(), rdata.begin(), rdata.end());
        } else {
            pushU16(out, 0);
        }
    }

    return out;
}

DNSMessage DNSMessage::fromBytes(const ByteBuffer& bytes) {
    if (bytes.size() < 12) {
        throw std::runtime_error("DNS message smaller than 12-byte header");
    }

    DNSMessage message;
    message.header.id = readU16(bytes, 0);

    std::uint16_t flags = readU16(bytes, 2);
    message.header.queryResponse = (flags & 0x8000) != 0;
    message.header.opcode = static_cast<std::uint8_t>((flags >> 11) & 0x0F);
    message.header.authoritativeAnswer = (flags & 0x0400) != 0;
    message.header.truncated = (flags & 0x0200) != 0;
    message.header.recursionDesired = (flags & 0x0100) != 0;
    message.header.recursionAvailable = (flags & 0x0080) != 0;
    message.header.responseCode = static_cast<DNSResponseCode>(flags & 0x0F);

    message.header.questionCount = readU16(bytes, 4);
    message.header.answerCount = readU16(bytes, 6);
    message.header.authorityCount = readU16(bytes, 8);
    message.header.additionalCount = readU16(bytes, 10);

    std::size_t offset = 12;

    for (std::uint16_t i = 0; i < message.header.questionCount; ++i) {
        DNSQuestion question;
        question.name = readName(bytes, offset);
        question.type = static_cast<DNSRecordType>(readU16(bytes, offset));
        offset += 2;
        question.recordClass = static_cast<DNSRecordClass>(readU16(bytes, offset));
        offset += 2;
        message.questions.push_back(std::move(question));
    }

    for (std::uint16_t i = 0; i < message.header.answerCount; ++i) {
        DNSResourceRecord answer;
        answer.name = readName(bytes, offset);
        answer.type = static_cast<DNSRecordType>(readU16(bytes, offset));
        offset += 2;
        answer.recordClass = static_cast<DNSRecordClass>(readU16(bytes, offset));
        offset += 2;
        answer.ttlSeconds = readU32(bytes, offset);
        offset += 4;
        std::uint16_t rdLength = readU16(bytes, offset);
        offset += 2;
        if (offset + rdLength > bytes.size()) {
            throw std::runtime_error("DNS RDATA overruns buffer");
        }
        if (answer.type == DNSRecordType::A && rdLength == 4) {
            answer.ipv4Address = decodeIpv4(bytes, offset);
        }
        offset += rdLength;
        message.answers.push_back(std::move(answer));
    }

    return message;
}

} // namespace magi
