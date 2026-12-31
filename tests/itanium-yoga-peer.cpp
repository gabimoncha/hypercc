// NDK Clang exercises both the inline libc++ view and out-of-line Node methods.
#include <yoga/node/Node.h>
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <new>

using namespace facebook::yoga;
static int warnings, calls;
static int logger(YGConfigConstRef, YGNodeConstRef node, YGLogLevel level, const char* fmt, va_list args) {
    assert(node && level == YGLogLevelWarn);
    char line[256];
    int n = std::vsnprintf(line, sizeof line, fmt, args);
    assert(n > 0 && std::strstr(line, "width=-3.250000, height=11.750000"));
    ++warnings;
    return n;
}
static YGSize measure(YGNodeConstRef node, float w, YGMeasureMode wm, float h, YGMeasureMode hm) {
    assert(node && w == 3.25f && h == 11.75f && wm == YGMeasureModeExactly && hm == YGMeasureModeAtMost);
    ++calls;
    return {-w, h};
}
int main() {
    Config cfg{logger};
    alignas(Node) unsigned char storage[sizeof(Node)];
    std::memset(storage, 0xa5, sizeof storage);
    Node* fresh = new (storage) Node(&cfg);
    assert(fresh->getChildCount() == 0 && fresh->getChildren().data() == nullptr);
    fresh->~Node();
    Node root(&cfg), a(&cfg), b(&cfg), c(&cfg);
    b.style().setDisplay(Display::Contents);
    std::vector<Node*> v{&a, &b};
    root.setChildren(v);
    assert(root.getChildren() == v && root.hasContentsChildren());
    root.replaceChild(&b, &c);
    assert(root.getChild(1) == &c && !root.hasContentsChildren() && v[1] == &b);
    root.replaceChild(&b, size_t(0));
    assert(root.getChild(0) == &b && root.hasContentsChildren());
    v.assign(97, &c);
    root.setChildren(v);
    assert(root.getChildCount() == 97 && root.getChildren() == v && !root.hasContentsChildren());
    root.setChildren({});
    assert(root.getChildCount() == 0);
    root.setMeasureFunc(measure);
    root.setMinContentMeasureFunc(measure);
    auto value = root.measure(3.25f, MeasureMode::Exactly, 11.75f, MeasureMode::AtMost);
    assert(value.width == 0 && value.height == 11.75f);
    value = root.measureMinContent(3.25f, MeasureMode::Exactly, 11.75f, MeasureMode::AtMost);
    assert(value.width == 0 && value.height == 11.75f && calls == 2 && warnings == 2);
    root.style().setFlexBasis(StyleSizeLength::percent(25));
    auto basis = root.processFlexBasis();
    assert(basis == StyleSizeLength::percent(25));
    auto resolved = root.resolveProcessedFlexBasis(basis, Direction::LTR, FlexDirection::Row, 200, 320);
    assert(resolved.unwrap() == 50);
    std::puts("PASS both replaceChild overloads, setChildren, flex basis, both measurements and variadic warnings");
}
