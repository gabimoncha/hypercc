#include "passing.h"
#ifndef CALLER
CopyOnly::CopyOnly(int n) : v(n) {}
CopyOnly::CopyOnly(const CopyOnly& o) : v(o.v) {}
MoveOnly::MoveOnly(int n) : v(n) {}
MoveOnly::MoveOnly(MoveOnly&& o) : v(o.v) {}
Derives::Derives(int n) : MoveOnly(n), w(n * 2) {}
NoCopy::NoCopy(int n) : v(n) {}
NoneLeft::NoneLeft(int n) : v(n) {}
Plain::Plain(int n) : v(n) {}
Plain& Plain::operator=(const Plain& o) { v = o.v; return *this; }
Later::Later(int n) : v(n) {}
Later::Later(const Later&) = default;
LateDtor::LateDtor(int n) : v(n) {}
LateDtor::~LateDtor() = default;
MoveSolo::MoveSolo(int n) : v(n) {}
MoveSolo::MoveSolo(MoveSolo&& o) : v(o.v) {}
Mixed::Mixed(int x) : a(x), n(x) {}
Deleted::Deleted(int x) : a(x) {}
Virtual::Virtual(int n) : v(n) {}
int Virtual::get() const { return v; }
Assigns::Assigns(int n) : v(n) {}
int take(int a, CopyOnly x, int b) { return a * 100 + x.v * 10 + b; }
int take(int a, MoveOnly x, int b) { return a * 100 + x.v * 10 + b; }
int take(int a, Holds x, int b) { return a * 100 + x.a.v * 10 + int(x.b) + b; }
int take(int a, Derives x, int b) { return a * 100 + x.v * 10 + x.w + b; }
int take(int a, Array x, int b) { return a * 100 + x.a[0].v * 10 + x.a[1].v + b; }
int take(int a, NoCopy x, int b) { return a * 100 + x.v * 10 + b; }
int take(int a, NoneLeft x, int b) { return a * 100 + x.v * 10 + b; }
int take(int a, HoldsNoCopy x, int b) { return a * 100 + x.n.v * 10 + x.b + b; }
int take(int a, Plain x, int b) { return a * 100 + x.v * 10 + b; }
int take(int a, Later x, int b) { return a * 100 + x.v * 10 + b; }
int take(int a, LateDtor x, int b) { return a * 100 + x.v * 10 + b; }
int take(int a, MoveSolo x, int b) { return a * 100 + x.v * 10 + b; }
int take(int a, Mixed x, int b) { return a * 100 + x.a.v * 10 + b; }
int take(int a, Deleted x, int b) { return a * 100 + x.a.v * 10 + b; }
int take(int a, Virtual x, int b) { return a * 100 + x.get() * 10 + b; }
int take(int a, Assigns x, int b) { return a * 100 + x.v * 10 + b; }
MoveOnly give(MoveOnly*, int n) { return MoveOnly(n); }
MoveSolo give(MoveSolo*, int n) { return MoveSolo(n); }
CopyOnly give(CopyOnly*, int n) { return CopyOnly(n); }
NoCopy give(NoCopy*, int n) { return NoCopy(n); }
Plain give(Plain*, int n) { return Plain(n); }
#else
int calls() {
    if (take(1, CopyOnly(2), 3) != 123) return 1;
    if (take(1, MoveOnly(2), 3) != 123) return 2;
    if (take(1, Holds{CopyOnly(2), 4}, 3) != 127) return 3;
    if (take(1, Derives(2), 3) != 127) return 4;
    if (take(1, Array{{CopyOnly(2), CopyOnly(5)}}, 3) != 128) return 5;
    if (take(1, NoCopy(2), 3) != 123) return 6;
    if (take(1, NoneLeft(2), 3) != 123) return 7;
    if (take(1, HoldsNoCopy{NoCopy(2), 6}, 3) != 129) return 8;
    if (take(1, Plain(2), 3) != 123) return 9;
    if (take(1, Later(2), 3) != 123) return 10;
    if (take(1, LateDtor(2), 3) != 123) return 11;
    if (take(1, MoveSolo(2), 3) != 123) return 20;
    if (take(1, Mixed(2), 3) != 123) return 21;
    if (take(1, Deleted(2), 3) != 123) return 22;
    if (take(1, Virtual(2), 3) != 123) return 23;
    if (take(1, Assigns(2), 3) != 123) return 24;
    if (give((MoveOnly*)nullptr, 5).v != 5 || give((MoveSolo*)nullptr, 6).v != 6) return 13;
    if (give((CopyOnly*)nullptr, 7).v != 7 || give((NoCopy*)nullptr, 8).v != 8 || give((Plain*)nullptr, 9).v != 9) return 12;
    return 0;
}
#endif
