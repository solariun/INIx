#include "Check.h"
#include <arpa/inet.h>
#include <cstdlib>
#include <netinet/in.h>
#include <stdexcept>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include "inix/Editor.h"
using namespace inix;

static int port = 0;
static std::string send(const std::string& method, const std::string& path, const std::string& body = "", const std::string& headers = "", const std::string& host = "localhost") {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {};
    a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr*)&a, sizeof a) != 0) { close(fd); return ""; }
    const std::string r = method + " " + path + " HTTP/1.1\r\nHost: " + host + ":" + std::to_string(port) + "\r\n" + headers + "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    (void)!write(fd, r.data(), r.size());
    std::string out; char b[4096];
    for (ssize_t n; (n = read(fd, b, sizeof b)) > 0;) out.append(b, (size_t)n);
    close(fd);
    return out;
}
static int code(const std::string& r) { return r.size() > 12 ? std::atoi(r.c_str() + 9) : 0; }
static Json bodyOf(const std::string& r) { Json j; Json::parse(r.substr(r.find("\r\n\r\n") + 4), j); return j; }

int main() {
    char dir[] = "/tmp/inix-test-XXXXXX";
    if (!mkdtemp(dir)) return 1;
    Schema s;
    s.integer("a.n", 5).label("Number").range(1, 9);
    s.secret("a.key").label("Key");
    s.text("a.safe", "x").label("Safe").tag("local");
    s.text("a.fixed", "f").readOnly();
    s.path("a.dir", "").label("Folder").tag("local");
    Config c(s, std::string(dir) + "/a.ini");
    std::vector<Problem> p;
    CHECK(c.load(p));
    Editor e(c, "/api");
    bool far = false;
    e.lock([&](const Param& q, const Request& r) { return q.hasTag("local") && (far || !r.local()) ? std::string("Only on the server.") : std::string(); });
    HttpServer h([&](const Request& r) {
        if (e.owns(r)) return e.answer(r);
        if (r.path == "/throw") throw std::runtime_error("oops");
        if (r.path == "/parts") { std::vector<Part> v; Json j = Json::array(); if (!r.parts(v)) return Response::error(400, "no"); for (size_t i = 0; i < v.size(); ++i) j.push(v[i].name + "|" + v[i].file + "|" + v[i].data); return Response::json(j); }
        return Response::error(404, "no");
    });
    std::string err;
    CHECK(h.listen("127.0.0.1", 0, err));
    port = h.port();
    std::thread t([&]() { h.run(); });

    std::string r = send("GET", "/api");
    CHECK(code(r) == 200 && bodyOf(r).get("values").get("a.n").asString() == "5" && !bodyOf(r).get("values").has("a.key") && bodyOf(r).get("locked").has("a.fixed"));
    CHECK(code(send("PUT", "/api", "{\"changes\":{\"a.n\":{\"from\":\"5\",\"to\":\"7\"}}}")) == 200 && c.integer("a.n") == 7);
    CHECK(code(send("PUT", "/api", "{\"changes\":{\"a.n\":{\"from\":\"5\",\"to\":\"8\"}}}")) == 409 && c.integer("a.n") == 7);
    r = send("PUT", "/api", "{\"changes\":{\"a.n\":{\"to\":10}}}");
    CHECK(code(r) == 422 && bodyOf(r).get("problems").at(0).get("key").asString() == "a.n");
    CHECK(code(send("PUT", "/api", "{\"dry_run\":true,\"changes\":{\"a.n\":{\"to\":8}}}")) == 200 && c.integer("a.n") == 7);
    CHECK(code(send("PUT", "/api", "{\"changes\":{\"a.fixed\":{\"to\":\"g\"}}}")) == 403);
    CHECK(code(send("PUT", "/api", "{\"changes\":{\"a.safe\":{\"to\":\"y\"}}}")) == 200);
    CHECK(code(send("PUT", "/api", "{\"changes\":{\"a.safe\":{\"to\":\"z\"}}}", "X-Forwarded-For: 1.2.3.4\r\n")) == 403);
    far = true;
    CHECK(code(send("PUT", "/api", "{\"changes\":{\"a.safe\":{\"to\":\"z\"}}}")) == 403 && c.get("a.safe") == "y");
    CHECK(code(send("PUT", "/api", "{\"changes\":{\"a.key\":{\"to\":\"hush\"}}}")) == 200);
    r = send("GET", "/api/text");
    CHECK(r.find("hush") == std::string::npos && r.find("********") != std::string::npos && send("GET", "/api").find("hush") == std::string::npos);
    std::string text = bodyOf(r).get("text").asString();
    Json q = Json::object();
    text.replace(text.find("n = 7"), 5, "n = 3");
    CHECK(code(send("PUT", "/api/text", q.set("text", text).dump())) == 200 && c.integer("a.n") == 3 && c.get("a.key") == "hush");
    text.replace(text.find("safe = y"), 8, "safe = q");
    CHECK(code(send("PUT", "/api/text", q.set("text", text).dump())) == 422 && c.get("a.safe") == "y");   // no way round the lock
    r = send("GET", "/api/history");
    CHECK(bodyOf(r).size() >= 3 && code(send("GET", "/api/history/" + bodyOf(r).at(0).get("id").asString())) == 200);
    CHECK(send("GET", "/api/history/" + bodyOf(r).at(0).get("id").asString()).find("hush") == std::string::npos);
    CHECK(code(send("GET", "/api/history/..%2f..%2fetc")) == 404 && code(send("PUT", "/api", "nonsense")) == 400);

    // Folders are listed only when the program allows it, for a path this visitor may change.
    CHECK(code(send("GET", "/api/browse?key=a.dir&path=")) == 403);
    e.browse(true);
    far = false;
    CHECK(code(send("GET", "/api/browse?key=a.dir&path=/")) == 200 && bodyOf(send("GET", "/api/browse?key=a.dir&path=/nowhere/at/all")).get("path").asString() == "/");
    CHECK(code(send("GET", "/api/browse?key=a.n&path=/")) == 403 && code(send("GET", "/api/browse?key=a.dir&path=/", "", "X-Forwarded-For: 1.2.3.4\r\n")) == 403);

    // The web's usual tricks against servers on a private network.
    CHECK(code(send("GET", "/api", "", "", "evil.example.com")) == 403);
    CHECK(code(send("GET", "/api", "", "", "printer.local")) == 200 && code(send("GET", "/api", "", "", "192.168.1.5")) == 200);
    CHECK(code(send("PUT", "/api", "{\"changes\":{}}", "Origin: http://evil.example.com\r\n")) == 403);
    CHECK(code(send("PUT", "/api", "{\"changes\":{}}", "Origin: http://localhost:" + std::to_string(port) + "\r\n")) == 200);
    CHECK(code(send("PUT", "/api", std::string(2 << 20, 'x'))) == 413);
    CHECK(code(send("GET", "/throw")) == 500 && code(send("GET", "/x")) == 404 && code(send("GET", "nonsense")) == 400);
    const std::string mp = "--B\r\nContent-Disposition: form-data; name=\"f\"; filename=\"a \\\"b\\\".png\"\r\nContent-Type: image/png\r\n\r\nbin\r\n--Bx\r\n--B\r\nContent-Disposition: form-data; name=\"v\"\r\n\r\n\r\n--B--\r\n";
    r = send("POST", "/parts", mp, "Content-Type: multipart/form-data; boundary=B\r\n");
    CHECK(code(r) == 400);   // "--Bx" is not a clean boundary line: refuse rather than guess
    const std::string mp2 = "--B\r\nContent-Disposition: form-data; name=\"f\"; filename=\"a.png\"\r\n\r\nb\r\nin\r\n--B\r\nContent-Disposition: form-data; name=\"v\"\r\n\r\n\r\n--B--\r\n";
    r = send("POST", "/parts", mp2, "Content-Type: multipart/form-data; boundary=B\r\n");
    CHECK(code(r) == 200 && bodyOf(r).at(0).asString() == "f|a.png|b\r\nin" && bodyOf(r).at(1).asString() == "v||");
    CHECK(code(send("POST", "/parts", "--B\r\n\r\n", "Content-Type: multipart/form-data; boundary=B\r\n")) == 400);
    h.stop();
    t.join();
    if (std::system(("rm -rf " + std::string(dir)).c_str())) return 1;
    return finish("editor");
}
