#include "stl.h"
#include <cstdio>
using namespace app;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "failed: %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
#ifdef BE_RUNNER
int run() {
#else
int main() {
#endif
    const std::string longer = "a string that does not fit inline";
    CHECK(join({"x", longer, "y"}, ", ") == "x, " + longer + ", y" && join({}, "z").empty());
    std::vector<int> v = squares(5);
    CHECK((v == std::vector<int>{0, 1, 4, 9, 16}));
    std::string log = "log";
    extend(v, log);
    CHECK((v == std::vector<int>{-1, 0, 1, 4, 9, 16, 0, 10, 40, 90, 160}) && log == "log extended 5");
    v.reserve(100);
    for (int i = 0; i < 50; ++i) v.push_back(i);
    std::vector<int> w = take(v, "abc");
    CHECK(w.size() == 63 && w.front() == 0 && w.back() == 'a' && v.size() == 61);
    {
        Store s("title " + longer);
        s.add({"one", {1, 2, 3}});
        s.add({longer, {4.5}});
        for (int i = 0; i < 20; ++i) s.add({std::to_string(i), std::vector<double>(i, 0.5)});
        CHECK(s.find(longer) && s.find(longer)->id == 2 && s.find(longer)->samples.at(0) == 4.5 && !s.find("none"));
        CHECK(s.names().size() == 22 && s.names()[21] == "19" && s.records()[0].samples.size() == 3);
        std::shared_ptr<std::string> t = s.title();
        CHECK(*t == "title " + longer && t.use_count() == 2);
        double extra = 10;
        CHECK(each(s.records(), [&](const Record& r) { return r.samples.empty() ? extra : r.samples[0]; }) == 1 + 4.5 + 10 + 19 * .5);
    }
    CHECK(adder(5)(6) == 11);
    std::unique_ptr<Record> r = build(longer, {1, 2});
    CHECK(r->name == longer + "!" && r->samples[1] == 2 && r->id == int(longer.size()) + 1);
    return 0;
}
