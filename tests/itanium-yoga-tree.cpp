// Clang driver: the public C API plus the direct C++ calls Fabric makes on yoga::Node.
#include <yoga/Yoga.h>
#include <yoga/node/Node.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
using namespace facebook::yoga;

static unsigned rng = 5;
static unsigned next(unsigned n) { return (rng = rng * 1103515245u + 12345u) / 65536u % n; }
static int clones, measured, dirtied;
static YGNodeRef clone(YGNodeConstRef old, YGNodeConstRef, size_t) {
    ++clones;
    return YGNodeClone(old);
}
static YGSize measure(YGNodeConstRef, float w, YGMeasureMode m, float, YGMeasureMode) {
    ++measured;
    return {m == YGMeasureModeUndefined ? 37 : w < 37 ? w : 37, 11};
}
static float baseline(YGNodeConstRef, float, float h) { return h * 0.75f; }
static void style(YGNodeRef n, bool wide) {
    YGNodeStyleSetFlexDirection(n, YGFlexDirection(next(4)));
    YGNodeStyleSetFlexWrap(n, YGWrap(next(2)));
    YGNodeStyleSetAlignItems(n, YGAlign(next(6)));
    YGNodeStyleSetFlexGrow(n, float(next(3)));
    YGNodeStyleSetFlexShrink(n, float(next(2)));
    if (next(2)) YGNodeStyleSetWidth(n, 10.5f + float(next(200)));
    if (next(2)) YGNodeStyleSetHeight(n, 7.25f + float(next(90)));
    if (next(3) == 0) YGNodeStyleSetFlexBasis(n, float(next(50)) + 0.3f);
    if (next(4) == 0) YGNodeStyleSetPositionType(n, YGPositionTypeAbsolute);
    if (wide) {  // more than four pooled values: SmallValueBuffer::Overflow, a vector<bool> inside
        for (int e = 0; e < 6; ++e) {
            YGNodeStyleSetMargin(n, YGEdge(e), 1.37f * float(e) + float(next(4)) * 0.31f);
            YGNodeStyleSetPaddingPercent(n, YGEdge(e), 0.77f * float(e + 1));
            YGNodeStyleSetPosition(n, YGEdge(e), 0.41f * float(e) + 5000.7f);
        }
        YGNodeStyleSetMaxWidthPercent(n, 91.7f), YGNodeStyleSetMinHeight(n, 3.33f), YGNodeStyleSetAspectRatio(n, 1.77f);
    }
}
static unsigned long hash(const Node& n) {
    unsigned long h = 1469598103934665603ul;
    auto mix = [&](unsigned long v) { h = (h ^ v) * 1099511628211ul; };
    auto value = [&](float f) { unsigned u; std::memcpy(&u, &f, 4), mix(u); };
    YGNodeConstRef r = &n;
    value(YGNodeLayoutGetLeft(r)), value(YGNodeLayoutGetTop(r)), value(YGNodeLayoutGetWidth(r)), value(YGNodeLayoutGetHeight(r));
    for (int e = 0; e < 4; ++e) value(YGNodeLayoutGetMargin(r, YGEdge(e))), value(YGNodeLayoutGetPadding(r, YGEdge(e)));
    mix(n.getChildCount()), mix(n.isDirty()), mix(n.getLineIndex());
    for (Node* c : n.getChildren()) mix(hash(*c));  // Clang iterates the vector inline
    return h;
}
struct Tree {
    std::vector<std::unique_ptr<Node>> nodes;
    Config config{nullptr};
    Node* root;
    Node* add(bool wide) {
        nodes.push_back(std::make_unique<Node>(&config));
        style(nodes.back().get(), wide);
        return nodes.back().get();
    }
};
int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    unsigned long all = 0;
    for (int round = 0; round < 60; ++round) {
        Tree t;
        t.config.setPointScaleFactor(2), t.config.setCloneNodeCallback(clone);
        if (round % 3 == 0) t.config.setUseWebDefaults(true);
        t.root = t.add(round % 2);
        std::vector<Node*> open{t.root};
        for (int i = 0; i < 40; ++i) {
            Node* parent = open[next(unsigned(open.size()))];
            Node* child = t.add(next(2));
            parent->insertChild(child, next(unsigned(parent->getChildCount()) + 1));  // direct C++ call
            child->setOwner(parent);
            open.push_back(child);
        }
        for (Node* n : open)
            if (!n->getChildCount() && next(2)) n->setMeasureFunc(measure), n->setBaselineFunc(baseline);
        t.root->setDirtiedFunc([](YGNodeConstRef) { ++dirtied; });
        YGNodeCalculateLayout(t.root, 320, 480, round % 2 ? YGDirectionRTL : YGDirectionLTR);
        all = all * 31 + hash(*t.root);
        // What YogaLayoutableShadowNode does with children: replace, copy, reorder, dirty, clone.
        for (Node* n : open)
            if (n->getChildCount() > 1) {
                std::vector<Node*> order = n->getChildren();
                std::swap(order.front(), order.back());
                n->setChildren(order);
                Node* fresh = t.add(true);
                fresh->setOwner(n), order[0]->setOwner(nullptr);
                n->replaceChild(fresh, size_t(0));
                n->markDirtyAndPropagate();
            }
        Node copy = *t.root;  // Clang's inline copy constructor of a hypercc-built object
        copy.setOwner(nullptr);
        YGNodeCalculateLayout(&copy, 200, YGUndefined, YGDirectionLTR);
        all = all * 31 + hash(copy);
        Node moved(std::move(copy));  // and hypercc's move constructor
        all = all * 31 + moved.getChildCount() + copy.getChildCount();
        if (moved.getChildCount()) moved.removeChild(size_t(0));
        if (moved.getChildCount()) moved.removeChild(moved.getChild(0));
        moved.clearChildren();
        all = all * 31 + moved.getChildCount();
    }
    std::printf("layout hash %016lx clones %d measured %d dirtied %d\n", all, clones > 0, measured, dirtied);
    return !clones || !measured || !dirtied;
}
