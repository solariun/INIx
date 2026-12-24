#include "Check.h"
#include <cstdlib>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include "inix/Config.h"
using namespace inix;

int main() {
    char dir[] = "/tmp/inix-test-XXXXXX";
    if (!mkdtemp(dir)) return 1;
    const std::string f = std::string(dir) + "/app.ini";
    Schema s;
    s.title("App").section("net", "Network", "Where it listens.");
    s.integer("net.port", 8080).label("Port").range(1, 65535).env("INIX_TEST_PORT");
    s.integer("net.lo", 1).label("Low").range(0, 100).atMost("net.hi");
    s.integer("net.hi", 9).label("High").range(0, 100);
    s.secret("net.key").label("Key");
    s.text("net.name", "x").label("Name").formerly("net.title");
    s.list("net.tags", Text, "");
    std::vector<Problem> p;
    std::string t;
    {
        Config c(s, f);
        CHECK(c.load(p) && p.empty() && readFile(f, t));
        CHECK(t.find("# App settings.") == 0 && t.find("# Port. [1 to 65535]\nport = 8080") != std::string::npos);
        struct stat st;
        CHECK(stat(f.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);   // it can hold a secret
        int told = 0;
        c.onChange([&](const std::vector<std::string>& k) { told += (int)k.size(); (void)c.all(); });   // reading inside must not deadlock
        CHECK(c.change({{"net.hi", "50"}, {"net.lo", "20"}}, p) && told == 2 && c.integer("net.lo") == 20);
        CHECK(!c.change({{"net.port", "90"}, {"net.hi", "5"}}, p) && p.size() == 1 && c.integer("net.port") == 8080);   // nothing half done
        p.clear();
        CHECK(!c.change({{"net.port", "90"}, {"net.nope", "5"}}, p) && c.integer("net.port") == 8080);
        CHECK(c.change({{"net.key", "s3cret"}}, p = std::vector<Problem>()));
        CHECK(c.text(true).find("s3cret") == std::string::npos && c.text(false).find("s3cret") != std::string::npos);
        CHECK(c.history().size() == 2);
        CHECK(c.historyText(c.history()[1].id, t, true) && t.find("hi = 9") != std::string::npos);
        CHECK(!c.historyText("../app", t, true) && !c.historyText("", t, true));
        // Text edit: masked secret stays, comments stay, bad text changes nothing.
        std::string e = c.text(true);
        e = "# mine\n" + e;
        const size_t at = e.find("name = x");
        e.replace(at, 8, "name = y");
        p.clear();
        CHECK(c.replaceText(e, p) && c.get("net.name") == "y" && c.get("net.key") == "s3cret" && c.text(false).find("# mine\n") == 0);
        e.replace(e.find("port = 8080"), 11, "port = none");
        CHECK(!c.replaceText(e, p) && !p.empty() && p.back().line > 0 && c.get("net.port") == "8080");
        // Someone edits the file by hand while the program runs.
        CHECK(!c.reloadIfChanged(p));
        CHECK(writeFile(f, "[net]\nport = 81\nlo = 99\ntitle = old\nwhat = 1\ntags = a\ntags = b, c\njunk\n"));
        p.clear();
        CHECK(c.reloadIfChanged(p) && c.integer("net.port") == 81 && c.get("net.name") == "old" && c.list("net.tags").size() == 3);
        int errors = 0;
        for (size_t i = 0; i < p.size(); ++i) errors += p[i].level == Problem::Error;
        CHECK(errors == 1 && p.size() == 4);          // lo > hi; old name, unknown key, junk line
        p.clear();
        CHECK(c.change({{"net.port", "82"}}, p));     // an old fault elsewhere does not block this
        CHECK(!c.change({{"net.lo", "98"}}, p));      // but touching it demands it be right
        CHECK(c.change({{"net.lo", "2"}}, p) && readFile(f, t) && t.find("junk") != std::string::npos && t.find("what = 1") != std::string::npos);
        p.clear();
        CHECK(c.change({{"net.name", "new"}}, p) && readFile(f, t) && t.find("title") == std::string::npos && t.find("name = new") != std::string::npos);
    }
    {
        setenv("INIX_TEST_PORT", "7000", 1);
        Config c(s, f);
        CHECK(c.load(p) && c.integer("net.port") == 7000 && c.fromEnv("net.port"));
        p.clear();
        CHECK(!c.change({{"net.port", "1"}}, p) && p[0].message.find("INIX_TEST_PORT") != std::string::npos);
        CHECK(c.change({{"net.hi", "44"}}, p = std::vector<Problem>()) && readFile(f, t) && t.find("7000") == std::string::npos);
        unsetenv("INIX_TEST_PORT");
    }
    {   // many writers, one file, no lost or torn change
        Config c(s, f);
        CHECK(c.load(p));
        std::vector<std::thread> v;
        for (int k = 0; k < 4; ++k) v.push_back(std::thread([&c, k]() {
            for (int i = 0; i < 25; ++i) { std::vector<Problem> q; c.change({{k % 2 ? "net.port" : "net.name", std::to_string(100 + i)}}, q); c.all(); c.text(true); }
        }));
        for (size_t i = 0; i < v.size(); ++i) v[i].join();
        Config d(s, f);
        p.clear();
        CHECK(d.load(p) && d.all() == c.all() && c.history().size() <= 20);
    }
    {
        const std::string link = std::string(dir) + "/link.ini";
        CHECK(symlink(f.c_str(), link.c_str()) == 0);
        Config c(s, link);
        struct stat st;
        CHECK(c.load(p) && c.change({{"net.name", "via"}}, p = std::vector<Problem>()) && lstat(link.c_str(), &st) == 0 && S_ISLNK(st.st_mode));
        CHECK(!Config(s, "/no/such/dir/x.ini").load(p));
    }
    if (std::system(("rm -rf " + std::string(dir)).c_str())) return 1;
    return finish("config");
}
