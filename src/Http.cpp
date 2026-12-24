// SPDX-License-Identifier: MIT
#include "inix/Http.h"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include "Text.h"

namespace inix {

namespace {
const int kMaxConnections = 64;

bool sendAll(int fd, const char* p, size_t n) {
    while (n > 0) {
#ifdef MSG_NOSIGNAL
        const ssize_t k = send(fd, p, n, MSG_NOSIGNAL);
#else
        const ssize_t k = send(fd, p, n, 0);
#endif
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return false;
        p += k;
        n -= (size_t)k;
    }
    return true;
}
const char* reasonOf(int s) {
    switch (s) {
        case 200: return "OK"; case 201: return "Created"; case 202: return "Accepted"; case 204: return "No Content";
        case 304: return "Not Modified"; case 400: return "Bad Request"; case 401: return "Unauthorized"; case 403: return "Forbidden";
        case 404: return "Not Found"; case 405: return "Method Not Allowed"; case 409: return "Conflict"; case 413: return "Content Too Large";
        case 415: return "Unsupported Media Type"; case 422: return "Unprocessable Content"; case 503: return "Service Unavailable";
    }
    return s < 400 ? "OK" : "Error";
}
// "a=b; name=\"x\"" -> the value of name
std::string field(const std::string& s, const std::string& name) {
    size_t i = 0;
    while ((i = s.find(name + "=", i)) != std::string::npos) {
        if (i > 0 && s[i - 1] != ' ' && s[i - 1] != ';') { ++i; continue; }
        i += name.size() + 1;
        if (i < s.size() && s[i] == '"') {
            std::string v;
            for (++i; i < s.size() && s[i] != '"'; ++i) { if (s[i] == '\\' && i + 1 < s.size() && (s[i + 1] == '"' || s[i + 1] == '\\')) ++i; v += s[i]; }
            return v;
        }
        return trim(s.substr(i, s.find(';', i) - i));
    }
    return "";
}
}  // namespace

std::string urlDecode(const std::string& s, bool plus) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && std::isxdigit((unsigned char)s[i + 1]) && std::isxdigit((unsigned char)s[i + 2])) {
            o += (char)std::strtol(s.substr(i + 1, 2).c_str(), NULL, 16);
            i += 2;
        } else o += plus && s[i] == '+' ? ' ' : s[i];
    }
    return o;
}

std::string mimeOf(const std::string& p) {
    static const char* const t[][2] = {
        {".html", "text/html; charset=utf-8"}, {".js", "text/javascript; charset=utf-8"}, {".css", "text/css; charset=utf-8"},
        {".svg", "image/svg+xml"}, {".png", "image/png"}, {".jpg", "image/jpeg"}, {".json", "application/json"},
        {".txt", "text/plain; charset=utf-8"}, {".ini", "text/plain; charset=utf-8"}, {".stl", "model/stl"}, {".glb", "model/gltf-binary"}, {".obj", "model/obj"}};
    for (size_t i = 0; i < sizeof t / sizeof t[0]; ++i) {
        const std::string e = t[i][0];
        if (p.size() > e.size() && lower(p.substr(p.size() - e.size())) == e) return t[i][1];
    }
    return "application/octet-stream";
}

std::string Request::header(const std::string& n) const { const std::map<std::string, std::string>::const_iterator i = headers.find(lower(n)); return i == headers.end() ? "" : i->second; }
std::string Request::param(const std::string& n, const std::string& d) const { const std::map<std::string, std::string>::const_iterator i = query.find(n); return i == query.end() ? d : i->second; }
bool Request::local() const {
    return (peer == "127.0.0.1" || peer == "::1") && !headers.count("x-forwarded-for") && !headers.count("forwarded") && !headers.count("x-real-ip");
}

bool Request::parts(std::vector<Part>& out) const {
    const std::string ct = header("content-type");
    if (!startsWith(lower(ct), "multipart/form-data")) return false;
    const std::string b = field(ct, "boundary");
    if (b.empty() || b.size() > 100) return false;
    const std::string mark = "--" + b;
    size_t a = body.find(mark);
    while (a != std::string::npos) {
        a += mark.size();
        if (body.compare(a, 2, "--") == 0) return true;
        if (body.compare(a, 2, "\r\n") != 0) return false;
        a += 2;
        const size_t h = body.find("\r\n\r\n", a), e = body.find("\r\n" + mark, a);
        if (h == std::string::npos || e == std::string::npos || h > e || out.size() >= 200) return false;
        Part p;
        size_t l = a;
        while (l < h) {
            size_t n = body.find("\r\n", l);
            if (n > h) n = h;
            const std::string line = body.substr(l, n - l), low = lower(line);
            if (startsWith(low, "content-disposition:")) { p.name = field(line, "name"); p.file = field(line, "filename"); }
            if (startsWith(low, "content-type:")) p.type = trim(line.substr(13));
            l = n + 2;
        }
        p.data = h + 4 <= e ? body.substr(h + 4, e - h - 4) : "";
        out.push_back(p);
        a = e + 2;
    }
    return false;
}

Response Response::json(const Json& j, int status) { Response r; r.status = status; r.type = "application/json"; r.body = j.dump(); return r; }
Response Response::error(int status, const std::string& m) { Json j = Json::object(); return json(j.set("error", m), status); }
Response Response::asset(const unsigned char* d, size_t n, const std::string& type) { Response r; r.type = type; r.body.assign((const char*)d, n); return r; }

HttpServer::HttpServer(const Handler& h) : handler_(h), fd_(-1), port_(0), stop_(false), active_(0) {}
HttpServer::~HttpServer() { stop(); if (fd_ >= 0) close(fd_); }

bool HttpServer::listen(const std::string& host, int port, std::string& error) {
    struct addrinfo hints, *res = NULL;
    std::memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;
    if (getaddrinfo(host.empty() ? NULL : host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) { error = "There is no address called " + host + "."; return false; }
    fd_ = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    const int yes = 1;
    bool ok = fd_ >= 0;
    if (ok) {
        fcntl(fd_, F_SETFD, FD_CLOEXEC);
        setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
        ok = bind(fd_, res->ai_addr, res->ai_addrlen) == 0 && ::listen(fd_, 64) == 0;
    }
    if (!ok) error = "Cannot listen on " + host + " port " + std::to_string(port) + ": " + std::strerror(errno) + ".";
    freeaddrinfo(res);
    if (!ok) return false;
    struct sockaddr_storage a;
    socklen_t n = sizeof a;
    getsockname(fd_, (struct sockaddr*)&a, &n);
    port_ = ntohs(a.ss_family == AF_INET6 ? ((struct sockaddr_in6*)&a)->sin6_port : ((struct sockaddr_in*)&a)->sin_port);
    return true;
}

void HttpServer::run() {
    signal(SIGPIPE, SIG_IGN);
    while (!stop_) {
        struct pollfd p = {fd_, POLLIN, 0};
        if (poll(&p, 1, 200) <= 0) continue;
        struct sockaddr_storage a;
        socklen_t n = sizeof a;
        const int c = accept(fd_, (struct sockaddr*)&a, &n);
        if (c < 0) { if (errno == EMFILE || errno == ENFILE) usleep(100000); continue; }
        fcntl(c, F_SETFD, FD_CLOEXEC);
        const int yes = 1;
        setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof yes);
#ifdef SO_NOSIGPIPE
        setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof yes);
#endif
        const struct timeval tv = {20, 0};
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        char name[64] = "";
        getnameinfo((struct sockaddr*)&a, n, name, sizeof name, NULL, 0, NI_NUMERICHOST);
        std::string peer = name;
        if (startsWith(peer, "::ffff:")) peer = peer.substr(7);
        bool room;
        {
            std::lock_guard<std::mutex> lock(m_);
            room = active_ < kMaxConnections;
            if (room) ++active_;
        }
        if (!room) {
            const char busy[] = "HTTP/1.1 503 Service Unavailable\r\nRetry-After: 2\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            sendAll(c, busy, sizeof busy - 1);
            close(c);
            continue;
        }
        try {
            std::thread([this, c, peer]() {
                try { serve(c, peer); } catch (const std::exception&) {}
                shutdown(c, SHUT_WR);
                close(c);
                std::lock_guard<std::mutex> lock(m_);
                --active_;
                idle_.notify_all();
            }).detach();
        } catch (const std::exception&) {
            close(c);
            std::lock_guard<std::mutex> lock(m_);
            --active_;
        }
    }
    std::unique_lock<std::mutex> lock(m_);
    idle_.wait_for(lock, std::chrono::seconds(25), [this]() { return active_ == 0; });
}
void HttpServer::stop() { stop_ = true; }

bool HttpServer::sameSite(const Request& r, std::string& why) const {
    const std::string full = lower(r.header("host"));
    std::string h = full;
    if (!h.empty() && h[0] == '[') h = h.substr(0, h.find(']') + 1);
    else h = h.substr(0, h.find(':'));
    bool ok = !h.empty() && (h[0] == '[' || h.find('.') == std::string::npos || h.find_first_not_of("0123456789.") == std::string::npos);
    static const char* const ends[] = {".localhost", ".local", ".lan", ".home", ".internal", ".home.arpa"};
    for (size_t i = 0; i < 6; ++i) { const std::string e = ends[i]; ok = ok || (h.size() > e.size() && h.compare(h.size() - e.size(), e.size(), e) == 0); }
    if (!ok && hosts_) {
        const std::vector<std::string> more = hosts_();
        for (size_t i = 0; i < more.size(); ++i) ok = ok || lower(trim(more[i])) == h;
    }
    if (!ok) { why = "This server does not answer to the name " + h + ". Add it to the allowed host names."; return false; }
    // A page from another site may not send changes here.
    const std::string o = lower(r.header("origin"));
    if (r.method != "GET" && r.method != "HEAD" && !o.empty()) {
        const size_t s = o.find("://");
        if (s == std::string::npos || o.substr(s + 3) != full) { why = "Changes must come from this server's own page."; return false; }
    }
    return true;
}

void HttpServer::serve(int fd, const std::string& peer) {
    std::string in;
    char buf[65536];
    const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    size_t end;
    while ((end = in.find("\r\n\r\n")) == std::string::npos) {
        const ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n <= 0 || in.size() > 65536 || std::chrono::steady_clock::now() - t0 > std::chrono::seconds(30)) return;
        in.append(buf, (size_t)n);
    }
    Request r;
    Response a;
    r.peer = peer;
    size_t l = in.find("\r\n");
    const std::string first = in.substr(0, l);
    const size_t s1 = first.find(' '), s2 = first.rfind(' ');
    bool ok = s1 != std::string::npos && s2 > s1 && first[s1 + 1] == '/' && startsWith(first.substr(s2 + 1), "HTTP/1.");
    std::string target;
    if (ok) { r.method = first.substr(0, s1); target = first.substr(s1 + 1, s2 - s1 - 1); }
    while (ok && l < end) {
        const size_t b = l + 2, e = std::min(in.find("\r\n", b), end);
        const std::string h = in.substr(b, e - b);
        const size_t c = h.find(':');
        if (c != std::string::npos) r.headers[lower(h.substr(0, c))] = trim(h.substr(c + 1));
        l = e;
    }
    const size_t q = target.find('?');
    r.path = urlDecode(target.substr(0, q), false);
    if (q != std::string::npos) {
        const std::string qs = target.substr(q + 1);
        size_t x = 0;
        while (x <= qs.size()) {
            size_t y = qs.find('&', x);
            if (y == std::string::npos) y = qs.size();
            const std::string kv = qs.substr(x, y - x);
            const size_t eq = kv.find('=');
            if (!kv.empty()) r.query[urlDecode(kv.substr(0, eq), true)] = eq == std::string::npos ? "" : urlDecode(kv.substr(eq + 1), true);
            x = y + 1;
        }
    }
    std::string why;
    const std::string cl = r.header("content-length");
    const size_t limit = limit_ ? limit_(r) : (size_t)1 << 20;
    const size_t want = (size_t)std::strtoull(cl.c_str(), NULL, 10);
    if (!ok || cl.size() > 15 || cl.find_first_not_of("0123456789") != std::string::npos) a = Response::error(400, "This is not a request the server understands.");
    else if (!r.header("transfer-encoding").empty()) a = Response::error(400, "Send the length of the request (Content-Length).");
    else if (!sameSite(r, why)) a = Response::error(403, why);
    else if (want > limit) a = Response::error(413, "That is too large: the limit is " + num((double)(limit >> 20)) + " MB.");
    else {
        if (lower(r.header("expect")) == "100-continue") { const char c[] = "HTTP/1.1 100 Continue\r\n\r\n"; sendAll(fd, c, sizeof c - 1); }
        r.body = in.substr(end + 4);
        std::string().swap(in);
        while (r.body.size() < want) {
            const ssize_t n = recv(fd, buf, std::min(sizeof buf, want - r.body.size()), 0);
            if (n <= 0) return;
            r.body.append(buf, (size_t)n);
        }
        r.body.resize(want);
        try { a = handler_(r); }
        catch (const std::exception& e) { a = Response::error(500, std::string("The server ran into a problem: ") + e.what()); }
    }
    int file = -1;
    struct stat st;
    if (!a.file.empty()) {
        file = open(a.file.c_str(), O_RDONLY | O_CLOEXEC);
        if (file < 0 || fstat(file, &st) != 0 || !S_ISREG(st.st_mode)) { if (file >= 0) close(file); file = -1; a = Response::error(404, "That file is not here any more."); }
    }
    std::string head = "HTTP/1.1 " + std::to_string(a.status) + " " + reasonOf(a.status) + "\r\nContent-Type: " + a.type +
                       "\r\nContent-Length: " + std::to_string(file >= 0 ? (unsigned long long)st.st_size : (unsigned long long)a.body.size()) +
                       "\r\nConnection: close\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: SAMEORIGIN\r\nReferrer-Policy: same-origin\r\n";
    if (!a.headers.count("Cache-Control")) head += "Cache-Control: no-store\r\n";
    for (std::map<std::string, std::string>::const_iterator i = a.headers.begin(); i != a.headers.end(); ++i) {
        std::string v = i->second;
        v.erase(std::remove_if(v.begin(), v.end(), [](char c) { return c == '\r' || c == '\n'; }), v.end());
        head += i->first + ": " + v + "\r\n";
    }
    head += "\r\n";
    bool fine = sendAll(fd, head.data(), head.size());
    if (r.method != "HEAD" && fine) {
        if (file < 0) sendAll(fd, a.body.data(), a.body.size());
        else for (ssize_t n; fine && (n = read(file, buf, sizeof buf)) > 0;) fine = sendAll(fd, buf, (size_t)n);
    }
    if (file >= 0) close(file);
    if (a.status == 413 || a.status == 403) {   // let the sender finish, or it never reads the answer
        shutdown(fd, SHUT_WR);
        size_t drained = 0;
        for (ssize_t n; drained < (64u << 20) && (n = recv(fd, buf, sizeof buf, 0)) > 0;) drained += (size_t)n;
    }
}

}  // namespace inix
