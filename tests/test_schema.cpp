#include "Check.h"
#include "inix/Schema.h"
using namespace inix;

static bool ok(const Param& p, const std::string& in, const std::string& want) { std::string o, e; const bool r = p.check(in, o, e); if (r && o != want) std::printf("  got <%s>\n", o.c_str()); return r && o == want; }
static bool no(const Param& p, const std::string& in, const std::string& part = "") { std::string o, e; return !p.check(in, o, e) && e.find(part) != std::string::npos; }

int main() {
    Schema s;
    Param& port = s.integer("n.port", 80).range(1, 65535);
    CHECK(ok(port, " 08 ", "8") && ok(port, "1e3", "1000") && no(port, "0", "from 1 to 65535") && no(port, "1.5", "whole") && no(port, "80x") && no(port, "") && no(port, "nan") && no(port, "0x10") && no(port, "inf"));
    CHECK(ok(s.real("n.r", 1).range(-1, 1), "-0.25", "-0.25") && no(*s.find("n.r"), "1.01"));
    CHECK(ok(s.toggle("n.t", true), "YES", "on") && ok(*s.find("n.t"), "0", "off") && no(*s.find("n.t"), "maybe"));
    Param& c = s.choice("n.c", "a").option("a", "First").option("Big");
    CHECK(ok(c, "big", "Big") && no(c, "c", "a, Big"));
    Param& re = s.text("n.re", "abc").regex("[a-z]+", "small letters");
    CHECK(ok(re, "xyz", "xyz") && no(re, "xyz1", "small letters") && no(re, "1xyz") && no(re, std::string(3000, 'a')));
    Param& evil = s.text("n.evil", "").regex("(a+)+b", "x");
    CHECK(no(evil, "aaaaaaaaaaaaaaaaaaaaaa!"));
    CHECK(no(s.text("n.one", ""), "a\nb", "one line") && ok(s.text("n.multi", "").widget("multiline"), "a\nb", "a\nb"));
    CHECK(no(s.text("n.len", "abc").length(3, 5), "ab", "at least 3") && no(*s.find("n.len"), "abcdef", "at most 5") && ok(*s.find("n.len"), "\xC3\xA9\xC3\xA9\xC3\xA9", "\xC3\xA9\xC3\xA9\xC3\xA9"));
    CHECK(no(s.text("n.f", "x").forbid("root"), "root", "must not be"));
    CHECK(no(s.integer("n.st", 10).range(10, 100).strictStep(5), "12", "steps of 5") && ok(*s.find("n.st"), "15", "15"));
    CHECK(no(s.text("n.fn", "ok").check([](const std::string& v) { return v == "bad" ? std::string("is bad") : std::string(); }), "bad", "is bad"));
    const Param& host = s.add("n.h", Host, "localhost");
    CHECK(ok(host, "Example.ORG", "example.org") && ok(host, "10.0.0.1", "10.0.0.1") && ok(host, "::1", "::1") && ok(host, "fe80::1:2", "fe80::1:2") && no(host, "10.0.0.256") && no(host, "a..b") && no(host, "-a") && no(host, "a b") && no(host, "1::2::3") && no(host, "1:2"));
    const Param& url = s.add("n.u", Url, "");
    CHECK(ok(url, "https://a.org:80/x?y", "https://a.org:80/x?y") && no(url, "a.org") && no(url, "http://") && no(url, "http://a b"));
    CHECK(ok(s.add("n.e", Email, ""), "a.b@c.org", "a.b@c.org") && no(*s.find("n.e"), "a@b") && no(*s.find("n.e"), "@b.org"));
    CHECK(ok(s.add("n.d", Date, ""), "2028-02-29", "2028-02-29") && no(*s.find("n.d"), "2026-02-29") && no(*s.find("n.d"), "2026-1-1"));
    CHECK(ok(s.add("n.tm", Time, ""), "23:59", "23:59") && no(*s.find("n.tm"), "24:00"));
    CHECK(ok(s.add("n.col", Color, "#000000"), "#AABBCC", "#aabbcc") && no(*s.find("n.col"), "red"));
    double v;
    CHECK(parseDuration("1h30m", v) && v == 5400 && parseDuration("90", v) && v == 90 && parseDuration("250ms", v) && v == 0.25 && !parseDuration("5x", v) && !parseDuration("", v));
    CHECK(parseSize("25MB", v) && v == 25.0 * 1048576 && parseSize("1.5 kb", v) && v == 1536 && !parseSize("MB", v));
    CHECK(no(s.add("n.dur", Duration, "1h").range(60, 7200), "3h", "seconds") && ok(*s.find("n.dur"), "2h", "2h"));
    CHECK(no(s.path("n.p", "/").path(FolderExists), "/no/such/place", "folder that exists") && ok(*s.find("n.p"), "/", "/"));

    Param& l = s.list("n.l", Integer, "1, 2").range(0, 9).items(1, 3).unique();
    CHECK(ok(l, " 3 ,04", "3, 4") && no(l, "1,2,3,4", "at most 3") && no(l, "1,1", "twice") && no(l, "1,99", "entry 2"));
    const std::vector<std::string> parts = splitList("a, \"b, c\", \"say \\\"hi\\\"\", , \"\"");
    CHECK(parts.size() == 4 && parts[1] == "b, c" && parts[2] == "say \"hi\"" && parts[3] == "" && splitList(joinList(parts)) == parts);

    Schema t;
    t.section("a", "A");
    t.toggle("a.tls", false);
    t.text("a.cert", "").label("Certificate").when("a.tls=on").required();
    t.integer("a.lo", 1).label("Low").atMost("a.hi");
    t.integer("a.hi", 9).label("High");
    t.text("a.need", "").label("Need").requiredWhen("a.hi>20");
    t.rule({"a.lo", "a.hi"}, [](const Values& q) { return q.at("a.lo") == "7" && q.at("a.hi") == "7" ? std::string("Not both 7.") : std::string(); });
    t.choice("a.how", "x").option("x", "X", "One way.", "M4 4h16v16z").effect("less", "more");
    CHECK(t.selfCheck().empty());
    Values q = t.defaults();
    CHECK(t.checkTogether(q).empty());
    q["a.tls"] = "on";
    CHECK(t.checkTogether(q).size() == 1 && t.checkTogether(q)[0].key == "a.cert");
    q["a.tls"] = "off"; q["a.lo"] = "10";
    CHECK(t.checkTogether(q).size() == 1 && t.checkTogether(q)[0].message.find("not be more than High") != std::string::npos);
    q["a.lo"] = "7"; q["a.hi"] = "7";
    CHECK(t.checkTogether(q).size() == 1);
    q["a.hi"] = "21";
    CHECK(t.checkTogether(q).size() == 1 && t.checkTogether(q)[0].key == "a.need");

    Schema bad;
    bad.integer("x.a", 500).range(0, 10);
    bad.text("x.b", "").regex("([", "x");
    bad.choice("x.c", "");
    bad.text("x.d", "").when("x.nope=1");
    bad.text("x.a", "");
    bad.choice("x.e", "1").option("1", "", "", "\"><script>");
    CHECK(bad.selfCheck().size() >= 6);

    // What a schema says in JSON is the same schema again.
    Schema again;
    std::string err;
    CHECK(Schema::fromJson(t.json().dump(), again, err));
    CHECK(again.json().dump() == t.json().dump() && t.json().dump().find("\"higher\"") != std::string::npos && t.json().dump().find("\"icon\"") != std::string::npos);
    CHECK(!Schema::fromJson("{\"params\":[{\"key\":\"a.b\",\"requird\":true}]}", again, err) && err.find("requird") != std::string::npos);
    CHECK(!Schema::fromJson("{\"params\":[{\"key\":\"a.b\",\"type\":\"integr\"}]}", again, err));
    CHECK(!Schema::fromJson("[", again, err));
    std::string text;
    CHECK(readFile("examples/weather.schema.json", text) && Schema::fromJson(text, again, err));
    if (!err.empty()) std::printf("  %s\n", err.c_str());
    return finish("schema");
}
