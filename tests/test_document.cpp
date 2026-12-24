#include "Check.h"
#include "inix/Document.h"
using namespace inix;

int main() {
    const std::string t = "; top\n\nloose = 1\n[a]\n# about x\nx=1\n  y   =  two words \n\n[b.c]\nz = \"  kept  \"\nnonsense\n[a]\nw = 9\n";
    std::vector<Problem> p;
    Document d = Document::parse(t, &p);
    CHECK(d.text() == t);
    CHECK(p.size() == 1 && p[0].line == 11);
    CHECK(d.get("loose") == "1" && d.get("a.x") == "1" && d.get("a.y") == "two words" && d.get("b.c.z") == "  kept  " && d.get("a.w") == "9");
    d.set("a.x", "5");
    CHECK(d.text().find("# about x\nx= 5\n") != std::string::npos);
    CHECK(d.text().find("  y   =  two words \n") != std::string::npos);   // untouched lines stay byte for byte
    d.set("a.new", "n", "why");
    d.set("fresh.k", "v");
    Document e = Document::parse(d.text());
    CHECK(e.get("a.new") == "n" && e.get("fresh.k") == "v" && e.get("a.w") == "9");
    CHECK(e.remove("a.new") && !e.has("a.new") && !e.remove("a.new"));
    const char* odd[] = {"", " lead", "trail ", "\"quoted\"", "a\nb", "back\\slash", "#hash", "a = b", "\"a, b\", \"c\"", "\ttab", "caf\xC3\xA9", "say \"hi\""};
    for (size_t i = 0; i < sizeof odd / sizeof odd[0]; ++i) { Document q; q.set("s.k", odd[i]); CHECK(Document::parse(q.text()).get("s.k") == odd[i]); }
    Document r = Document::parse("[s]\nk = 1\nk = 2\n");
    CHECK(r.get("s.k") == "2" && r.entries().size() == 2);
    r.set("s.k", "3");
    CHECK(r.text() == "[s]\nk = 3\n");
    CHECK(Document::parse("\xEF\xBB\xBF[s]\r\nk = 1\r\n").get("s.k") == "1");
    CHECK(Document::parse("[s]\nk = \"a, b\", \"c\"\n").get("s.k") == "\"a, b\", \"c\"");   // a list, not one string
    CHECK(Document::parse("").text() == "" && Document::parse("[").text() == "[\n" && Document::parse("=x\n[]\n").text() == "=x\n[]\n");
    return finish("document");
}
