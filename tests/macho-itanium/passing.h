#pragma once
// On Apple platforms the destructor and the copy constructor decide whether a
// class travels by address. Move constructors do not. A wrong choice changes
// registers.
struct CopyOnly { int v; CopyOnly(int n); CopyOnly(const CopyOnly& o); CopyOnly(CopyOnly&&) = default; };
struct MoveOnly { int v; MoveOnly(int n); MoveOnly(const MoveOnly&) = default; MoveOnly(MoveOnly&& o); };
struct Holds { CopyOnly a; long b; };
struct Derives : MoveOnly { int w; Derives(int n); };
struct Array { CopyOnly a[2]; };
struct NoCopy { int v; NoCopy(int n); NoCopy(const NoCopy&) = delete; NoCopy(NoCopy&&) = default; };
struct NoneLeft { int v; NoneLeft(int n); NoneLeft(const NoneLeft&) = delete; NoneLeft(NoneLeft&&) = delete; };
struct HoldsNoCopy { NoCopy n; int b; };
struct Plain { int v; Plain(int n); Plain(const Plain&) = default; Plain& operator=(const Plain&); };
struct Later { int v; Later(int n); Later(const Later&); ~Later() = default; };
struct LateDtor { int v; LateDtor(int n); ~LateDtor(); };
struct MoveSolo { int v; MoveSolo(int n); MoveSolo(MoveSolo&& o); };
struct Mixed { CopyOnly a; NoCopy n; Mixed(int x); };
struct Deleted { CopyOnly a; Deleted(int x); Deleted(const Deleted&) = delete; };
struct Virtual { int v; Virtual(int n); virtual int get() const; };
struct Assigns { int v; Assigns(int n); Assigns& operator=(Assigns&&) = default; Assigns(Assigns&&) = default; };
int take(int a, CopyOnly x, int b);
int take(int a, MoveOnly x, int b);
int take(int a, Holds x, int b);
int take(int a, Derives x, int b);
int take(int a, Array x, int b);
int take(int a, NoCopy x, int b);
int take(int a, NoneLeft x, int b);
int take(int a, HoldsNoCopy x, int b);
int take(int a, Plain x, int b);
int take(int a, Later x, int b);
int take(int a, LateDtor x, int b);
int take(int a, MoveSolo x, int b);
int take(int a, Mixed x, int b);
int take(int a, Deleted x, int b);
int take(int a, Virtual x, int b);
int take(int a, Assigns x, int b);
MoveOnly give(MoveOnly*, int n);
MoveSolo give(MoveSolo*, int n);
CopyOnly give(CopyOnly*, int n);
NoCopy give(NoCopy*, int n);
Plain give(Plain*, int n);
int calls();
