// Jalankan dengan: make test
#include "core/packet.hpp"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace magi;

// DummyPacket
// Format byte yang dihasilkan toBytes():
//   [1B type_id][2B value Big-Endian][NB payload]
class DummyPacket : public Packet {
public:
    uint8_t    typeId  = 0x01;
    uint16_t   value   = 0x0000;
    ByteBuffer payload = {};

    DummyPacket() = default;
    DummyPacket(uint8_t tid, uint16_t val, ByteBuffer data)
        : typeId(tid), value(val), payload(std::move(data)) {}

    ByteBuffer toBytes() const override {
        ByteBuffer buf;
        buf.reserve(3 + payload.size());
        buf.push_back(typeId);
        pushUint16Be(buf, value);              
        buf.insert(buf.end(), payload.begin(), payload.end());
        return buf;
    }

    void fromBytes(const ByteBuffer& raw) override {
        if (raw.size() < 3) {
            throw std::invalid_argument(
                "DummyPacket::fromBytes — butuh minimal 3 byte, "
                "diterima " + std::to_string(raw.size()) + ".");
        }
        typeId  = raw[0];
        value   = readUint16Be(raw, 1);              
        payload.assign(raw.begin() + 3, raw.end());
    }

    std::string type() const override { return "Dummy"; }
};

// Helpers
static void printHex(const std::string& label, const ByteBuffer& data) {
    std::cout << label << " (" << data.size() << " bytes):\n  ";
    for (size_t i = 0; i < data.size(); ++i) {
        std::cout << std::uppercase << std::hex
                  << std::setfill('0') << std::setw(2)
                  << static_cast<unsigned>(data[i]);
        if (i + 1 < data.size()) std::cout << ' ';
        if ((i + 1) % 16 == 0 && i + 1 < data.size()) std::cout << "\n  ";
    }
    std::cout << std::dec << '\n';
}

static void check(bool cond, const std::string& msg) {
    if (!cond) { std::cerr << "[FAIL] " << msg << '\n'; std::exit(1); }
    std::cout << "[PASS] " << msg << '\n';
}

// Test 1: toBytes() menghasilkan layout yang benar
static void testToBytes() {
    std::cout << "\n=== Test 1: toBytes() — layout dan Big-Endian ===\n";

    const std::string msg = "Hello NERV!";
    ByteBuffer payload_data(msg.begin(), msg.end());

    DummyPacket pkt(0xAB, 0x0800, payload_data);
    ByteBuffer raw = pkt.toBytes();
    printHex("DummyPacket raw bytes", raw);

    check(raw.size() == 3 + payload_data.size(),
          "Ukuran output: 3B header + payload");

    check(raw[0] == 0xAB,
          "Byte 0 = typeId 0xAB");

    check(raw[1] == 0x08 && raw[2] == 0x00,
          "Byte 1-2 = value 0x0800 Big-Endian {0x08, 0x00}");

    ByteBuffer payload_slice(raw.begin() + 3, raw.end());
    check(payload_slice == payload_data,
          "Byte 3+ = payload identik");
}

// Test 2: fromBytes() → field terisi benar (round-trip)
static void testFromBytes() {
    std::cout << "\n=== Test 2: fromBytes() — round-trip serialize/deserialize ===\n";

    const std::string msg = "Magi System";
    ByteBuffer payload_data(msg.begin(), msg.end());

    DummyPacket original(0x42, 0xBEEF, payload_data);
    ByteBuffer raw = original.toBytes();

    DummyPacket decoded;
    decoded.fromBytes(raw);

    check(decoded.typeId == 0x42,    "typeId identik: 0x42");
    check(decoded.value  == 0xBEEF,  "value identik: 0xBEEF");
    check(decoded.payload == payload_data, "payload identik");
    check(decoded.type() == "Dummy", "type() = \"Dummy\"");

    std::string decoded_msg(decoded.payload.begin(), decoded.payload.end());
    std::cout << "  Payload terdekode: \"" << decoded_msg << "\"\n";
}

// Test 3: Big-Endian helper pushUint32Be via subclass
static void testUint32BigEndian() {
    std::cout << "\n=== Test 3: pushUint32Be — Big-Endian 4 byte ===\n";

    struct Pkt32 : public Packet {
        uint32_t val = 0;
        ByteBuffer toBytes() const override {
            ByteBuffer buf;
            pushUint32Be(buf, val);
            return buf;
        }
        void fromBytes(const ByteBuffer& raw) override {
            val = readUint32Be(raw, 0);
        }
        std::string type() const override { return "Pkt32"; }
    };

    Pkt32 p;
    p.val = 0xC0A80101;

    ByteBuffer raw = p.toBytes();
    printHex("uint32 0xC0A80101 (192.168.1.1)", raw);

    check(raw.size() == 4, "Ukuran output: 4 byte");
    check(raw[0] == 0xC0, "Byte 0 = 0xC0");
    check(raw[1] == 0xA8, "Byte 1 = 0xA8");
    check(raw[2] == 0x01, "Byte 2 = 0x01");
    check(raw[3] == 0x01, "Byte 3 = 0x01");

    Pkt32 decoded;
    decoded.fromBytes(raw);
    check(decoded.val == 0xC0A80101, "readUint32Be round-trip: 0xC0A80101");
}

// Test 4: Error handling — buffer terlalu pendek
static void testErrorHandling() {
    std::cout << "\n=== Test 4: Error handling — buffer terlalu pendek ===\n";

    try {
        DummyPacket p;
        p.fromBytes({0xAB, 0x08});
        check(false, "Harus melempar exception");
    } catch (const std::invalid_argument& e) {
        check(true, std::string("Exception tertangkap: ") + e.what());
    }

    try {
        DummyPacket p;
        p.fromBytes({0xAB, 0x08}); 
        check(false, "Harus melempar exception untuk readUint16Be");
    } catch (const std::invalid_argument& e) {
        check(true, "Exception readUint16Be pada buffer pendek tertangkap");
    }
}

// Test 5: Polymorphism via Packet* base pointer
static void testPolymorphism() {
    std::cout << "\n=== Test 5: Polymorphism via Packet* base pointer ===\n";

    std::unique_ptr<Packet> pkt = std::make_unique<DummyPacket>(
        0x01, 0x1234, ByteBuffer{0xDE, 0xAD, 0xBE, 0xEF}
    );

    ByteBuffer raw = pkt->toBytes();
    check(raw.size() == 3 + 4, "Polymorphic toBytes() ukuran benar");
    check(pkt->type() == "Dummy", "type() = \"Dummy\" via Packet*");

    std::unique_ptr<Packet> decoded = std::make_unique<DummyPacket>();
    decoded->fromBytes(raw);

    auto* dp = dynamic_cast<DummyPacket*>(decoded.get());
    check(dp != nullptr,        "dynamic_cast ke DummyPacket berhasil");
    check(dp->value == 0x1234,  "value = 0x1234 via polymorphic round-trip");
    check(dp->payload == ByteBuffer({0xDE, 0xAD, 0xBE, 0xEF}),
          "payload identik via polymorphic round-trip");

    std::cout << "\n[MAGI SYSTEM] Pattern Blue TIDAK terdeteksi. Fondasi aman.\n";
}


int main() {
    std::cout << "╔══════════════════════════════════════════╗\n";
    std::cout << "║  MAGI SYSTEM — Milestone 0 Unit Test     ║\n";
    std::cout << "║  Packet Base Class                       ║\n";
    std::cout << "╚══════════════════════════════════════════╝\n";

    testToBytes();
    testFromBytes();
    testUint32BigEndian();
    testErrorHandling();
    testPolymorphism();

    std::cout << "\n========================================\n";
    std::cout << "Semua test LULUS. Evangelion siap diluncurkan.\n";
    std::cout << "========================================\n";
    return 0;
}