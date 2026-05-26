#pragma once

#include "layer7/dns_client.hpp"
#include "layer7/http_message.hpp"
#include "layer7/magi_socket.hpp"

#include <string>

namespace magi {

class Host;

struct HTTPClientResult {
    ParsedURL url;
    HTTPResponse response;
    bool success = false;
    std::string errorMessage;
};

class HTTPClient {
public:
    HTTPClient(Host* hostNode, DNSClient* dnsClient);

    HTTPClientResult get(const std::string& url);

private:
    Host* hostNode_ = nullptr;
    DNSClient* dnsClient_ = nullptr;
};

} // namespace magi
