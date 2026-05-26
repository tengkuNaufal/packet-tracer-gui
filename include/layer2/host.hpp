#pragma once

#include "core/node.hpp"
#include "layer3/ip_fragment.hpp"
#include "layer4/tcp_socket.hpp"
#include "layer7/dhcp_client.hpp"
#include "layer7/dhcp_server.hpp"
#include "layer7/dns_client.hpp"
#include "layer7/dns_server.hpp"
#include "layer7/http_client.hpp"
#include "layer7/http_message.hpp"
#include "layer7/http_server.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <iosfwd>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace magi {

struct ARPCacheEntry {
    std::string ipAddress;
    std::string macAddress;
};

struct UdpDatagramRecord {
    ByteBuffer payload;
    std::string sourceIp;
    std::uint16_t sourcePort = 0;
};

enum class IcmpObservationType {
    None,
    EchoReply,
    TimeExceeded,
    DestinationUnreachable
};

struct IcmpObservation {
    IcmpObservationType type = IcmpObservationType::None;
    std::string sourceIp;
    std::string destinationIp;
    std::uint8_t ttl = 0;
    std::uint8_t code = 0;
    std::uint16_t sequenceNumber = 0;
    std::size_t payloadBytes = 0;
    std::string message;
};

struct UdpSocketEntry {
    bool listener = false;
    bool ephemeral = false;
    std::deque<UdpDatagramRecord> receiveBuffer;
};

struct TcpSocketEntry {
    TCPFourTuple tuple;
    bool listener = false;
    bool acceptedByApp = false;
    std::unique_ptr<TCPSocket> socket;
};

class Host : public Node {
public:
    Host(std::string name,
         std::string ipAddress = {},
         std::string defaultGateway = {});

    const std::string& ipAddress() const;
    const std::string& defaultGateway() const;

    void setIpAddress(std::string ipAddress);
    void setDefaultGateway(std::string defaultGateway);
    void clearArpCache();

    std::string getIP() const;
    int getPrefixLen() const;
    bool isSameSubnet(const std::string& targetIp) const;
    std::string getMAC() const;
    std::string resolveNextHop(const std::string& targetIp) const;

    bool hasArpEntry(const std::string& ipAddress) const;
    std::string lookupArp(const std::string& ipAddress) const;
    void updateArpCache(const std::string& ipAddress, const std::string& macAddress);
    void printArpCache(std::ostream& out) const;

    void queuePacket(const std::string& targetIp, const ByteBuffer& l3Bytes);
    void flushQueue(const std::string& targetIp);

    void sendArpRequest(const std::string& targetIp);
    void sendLayer3Packet(const std::string& targetIp, const ByteBuffer& l3Bytes);
    void sendIcmpEchoRequest(const std::string& targetIp,
                             std::uint8_t ttl,
                             std::uint16_t sequenceNumber);
    bool udpListen(std::uint16_t port);
    std::uint16_t udpSend(const std::string& destinationIp,
                          std::uint16_t destinationPort,
                          ByteBuffer payload,
                          std::uint16_t sourcePort = 0);
    ByteBuffer udpRead(std::uint16_t port);
    std::optional<UdpDatagramRecord> udpReadFrom(std::uint16_t port);
    bool tcpListen(std::uint16_t port);
    bool tcpListen(const std::string& localIp, std::uint16_t port);
    std::optional<TCPFourTuple> tcpAccept(const std::string& localIp,
                                          std::uint16_t localPort);
    bool tcpConnect(const std::string& destinationIp, std::uint16_t destinationPort);
    bool tcpSend(const std::string& destinationIp,
                 std::uint16_t destinationPort,
                 ByteBuffer payload);
    bool tcpSendOutOfOrder(const std::string& destinationIp,
                           std::uint16_t destinationPort,
                           ByteBuffer firstPayload,
                           ByteBuffer secondPayload);
    ByteBuffer tcpRead(const std::string& destinationIp,
                       std::uint16_t destinationPort,
                       std::size_t maxBytes);
    bool tcpClose(const std::string& destinationIp, std::uint16_t destinationPort);
    void printSockets(std::ostream& out);
    void sendEthernetFrame(const std::string& dstMac,
                           std::uint16_t etherType,
                           const ByteBuffer& payload);

    void clearLastIcmpObservation();
    bool hasLastIcmpObservation() const;
    const IcmpObservation& lastIcmpObservation() const;

    void setDnsServer(const std::string& ipAddress, std::uint16_t port = 53);
    DNSClient* dnsClient();
    void dhcpDiscover();
    std::size_t dhcpClientPoll(std::size_t maxDatagrams = 16);
    DHCPClientState dhcpClientState() const;
    const std::optional<DHCPClientLease>& dhcpLease() const;
    void dhcpServerStart(DHCPPoolConfig poolConfig,
                         const std::string& listenIpAddress = "0.0.0.0");
    void dhcpServerStop();
    bool dhcpServerRunning() const;
    std::size_t dhcpServerPoll(std::size_t maxDatagrams = 16);
    DHCPServer* dhcpServer();
    const DHCPServer* dhcpServer() const;

    void dnsServerStart(const std::string& listenIpAddress = "0.0.0.0",
                        std::uint16_t port = 53);
    void dnsServerStop();
    bool dnsServerRunning() const;
    std::size_t dnsServerPoll(std::size_t maxDatagrams = 16);
    void dnsServerAddRecord(const std::string& hostname,
                            const std::string& ipAddress,
                            std::uint32_t ttlSeconds = 300);
    void dnsServerRemoveRecord(const std::string& hostname);
    DNSServer* dnsServer();
    const DNSServer* dnsServer() const;

    void httpServerStart(HTTPServerConfig config);
    void httpServerStop();
    bool httpServerRunning() const;
    std::size_t httpServerPoll(std::size_t maxAccepts = 16);
    HTTPServer* httpServer();
    const HTTPServer* httpServer() const;

    HTTPClientResult httpGet(const std::string& url);

    void setServiceTickHook(std::function<void()> hook);
    void runServiceTick();

    void handleReceive(Interface* sourceInterface, const ByteBuffer& rawBytes) override;

private:
    std::string ipAddress_;
    std::string defaultGateway_;
    std::unordered_map<std::string, ARPCacheEntry> arpCache_;
    std::unordered_map<std::string, std::vector<ByteBuffer>> arpQueue_;
    std::unordered_map<std::uint16_t, UdpSocketEntry> udpSockets_;
    std::unordered_map<std::string, TcpSocketEntry> tcpSockets_;
    std::uint16_t nextEphemeralPort_ = 49152;
    bool hasLastIcmpObservation_ = false;
    IcmpObservation lastIcmpObservation_;
    std::unique_ptr<DNSClient> dnsClient_;
    IPReassembler reassembler_;
    std::unique_ptr<DHCPClient> dhcpClient_;
    std::unique_ptr<DHCPServer> dhcpServer_;
    std::unique_ptr<DNSServer> dnsServer_;
    std::unique_ptr<HTTPServer> httpServer_;
    std::function<void()> serviceTickHook_;

    void handleARP(const ByteBuffer& payload);
    void handleIPv4(const ByteBuffer& payload);
    void handleICMP(const class IPv4Packet& packet);
    void handleUDP(const class IPv4Packet& packet);
    void handleTCP(const class IPv4Packet& packet);
    void recordIcmpObservation(IcmpObservation observation);
    std::uint16_t allocateEphemeralPort();
    UdpSocketEntry& ensureUdpSocket(std::uint16_t port, bool listener, bool ephemeral);
    std::unique_ptr<TCPSocket> makeTcpSocket(TCPEndpoint localEndpoint);
    TcpSocketEntry* findTcpSocket(const TCPFourTuple& tuple);
    const TcpSocketEntry* findTcpSocket(const TCPFourTuple& tuple) const;
    TcpSocketEntry* findTcpConnection(const std::string& destinationIp,
                                      std::uint16_t destinationPort);
    void cleanupClosedTcpSockets();
    void sendTcpSegment(const TCPSegment& segment,
                        const TCPEndpoint& local,
                        const TCPEndpoint& remote);
    bool isTcpLocalPortInUse(std::uint16_t port) const;
    static bool isValidPort(std::uint16_t port);
    static std::string udpSocketKey(std::uint16_t port);
    static std::string tcpSocketKey(const std::string& localIp,
                                    std::uint16_t localPort,
                                    const std::string& remoteIp,
                                    std::uint16_t remotePort);
};

} // namespace magi
