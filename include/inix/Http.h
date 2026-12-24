// INIx - a small HTTP/1.1 server for local tools: enough for the editor and for programs that
// embed it. One thread per connection, capped; no TLS (put a proxy in front for that).
// SPDX-License-Identifier: MIT
#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <condition_variable>
#include <string>
#include <thread>
#include <vector>

#include "inix/Json.h"

namespace inix {

struct Part { std::string name, file, type, data; };   // one multipart/form-data field

struct Request {
    std::string method, path, body, peer;              // path is decoded; peer is an address
    std::map<std::string, std::string> query, headers; // header names in lower case
    std::string header(const std::string& name) const;
    std::string param(const std::string& name, const std::string& fallback = "") const;
    bool local() const;                                // from this very machine, not through a proxy
    bool parts(std::vector<Part>& out) const;
};

struct Response {
    int status;
    std::string type, body, file;                      // file: sent from disk instead of body
    std::map<std::string, std::string> headers;
    Response() : status(200), type("text/plain; charset=utf-8") {}
    static Response json(const Json& j, int status = 200);
    static Response error(int status, const std::string& message);   // {"error": message}
    static Response asset(const unsigned char* data, size_t size, const std::string& type);
};

class HttpServer {
public:
    typedef std::function<Response(const Request&)> Handler;
    explicit HttpServer(const Handler& h);
    ~HttpServer();
    // host: an address, or "0.0.0.0" for every network. Port 0 picks a free one.
    bool listen(const std::string& host, int port, std::string& error);
    int port() const { return port_; }
    void run();        // until stop(); call from one thread
    void stop();       // safe from any thread
    // The largest body accepted for a request, from its method and path. 1 MB unless set.
    void bodyLimit(const std::function<size_t(const Request&)>& f) { limit_ = f; }
    // Names people reach this server by. Addresses, localhost, single-word names and names under
    // .local .lan .home .internal always work. Anything else is refused, so a web page elsewhere
    // cannot use a visitor's browser to reach this server (DNS rebinding).
    void allowHosts(const std::function<std::vector<std::string>()>& f) { hosts_ = f; }

private:
    void serve(int fd, const std::string& peer);
    bool sameSite(const Request& r, std::string& why) const;
    Handler handler_;
    std::function<size_t(const Request&)> limit_;
    std::function<std::vector<std::string>()> hosts_;
    int fd_, port_;
    std::atomic<bool> stop_;
    std::mutex m_;
    std::condition_variable idle_;
    int active_;
};

std::string urlDecode(const std::string& s, bool plusIsSpace);
std::string mimeOf(const std::string& path);

}  // namespace inix
