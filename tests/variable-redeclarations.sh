#!/bin/bash
# Namespace-scope redeclarations and out-of-class definitions of static member variable templates.
set -euo pipefail
cc=${1:?pass the compiler executable}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export FTLC_NOCACHE=1 FTLC_VERIFY_IR=1

cat > "$tmp/pointers.h" <<'EOF'
#pragma once
typedef int fn(int);
extern fn* const plain_v;
extern int (*const direct_v)(int);
extern int* const object_v;
extern int* const list_v[];
extern const char* const text_v;
extern int& ref_v;
struct Pair { int a; int get() const { return a; } };
extern int Pair::*const field_v;
extern int (Pair::*const method_v)() const;
namespace detail { extern fn* const nested_v; }
int read();
EOF
cat > "$tmp/pointers.cpp" <<'EOF'
#include "pointers.h"
int storage = 5;
int twice(int x) { return x * 2; }
template<bool> constexpr fn* access_v = nullptr;
template<> constexpr fn* access_v<true> = twice;
constexpr fn* const plain_v = access_v<true>;
constexpr int (*const direct_v)(int) = twice;
constexpr int* object_v = &storage;
constexpr int* list_v[] = {&storage, nullptr};
constexpr const char* text_v = "ok";
constexpr int& ref_v = storage;
constexpr int Pair::*field_v = &Pair::a;
constexpr int (Pair::*method_v)() const = &Pair::get;
namespace detail { constexpr fn* const nested_v = access_v<false>; }
EOF
cat > "$tmp/reader.cpp" <<'EOF'
#include "pointers.h"
int read() {
    Pair p{7};
    ref_v += 1;
    return plain_v(2) == 4 && direct_v(3) == 6 && *object_v == 6 && list_v[0] == object_v && !list_v[1]
        && text_v[1] == 'k' && p.*field_v == 7 && (p.*method_v)() == 7 && !detail::nested_v;
}
EOF
cat > "$tmp/main.cpp" <<'EOF'
#include "pointers.h"
int main() { return !read() || plain_v(1) != 2; }
EOF

cat > "$tmp/member.h" <<'EOF'
#ifndef MEMBER_H
#define MEMBER_H
#include <atomic>
struct Manager {
    struct Arg {
        void** debug;
        template<class T, class Tag> constexpr Arg(T*, Tag*) : debug{&Manager::debug<T, Tag>} {}
    };
    template<class T, class Tag> static T& create() {
        static T value{};
        debug<T, Tag> = &value;
        return value;
    }
    template<class T, class Tag> static void* debug;
    template<class T> static std::atomic<int> count;
    template<class T> static const int in_class = sizeof(T);
    template<class T> static constexpr int size = sizeof(T);
    template<class T = int> static T zero;
};
template<class T, class Tag> void* Manager::debug;
template<class T> std::atomic<int> Manager::count;
template<class T> const int Manager::in_class;
template<class T> constexpr int Manager::size;
template<class U> U Manager::zero;
template<class T> struct Box { template<class U> static U* slot; };
template<class T> template<class U> U* Box<T>::slot;
#endif
EOF
cat > "$tmp/member-a.cpp" <<'EOF'
#include "member.h"
void** other() { return &Manager::debug<int, char>; }
EOF
cat > "$tmp/member-b.cpp" <<'EOF'
#include "member.h"
void** other();
int main() {
    if (Manager::debug<int, char> || Manager::debug<int, int> || Manager::zero<> || Box<int>::slot<char>) return 1;
    Manager::Arg arg(static_cast<int*>(nullptr), static_cast<char*>(nullptr));
    int& value = Manager::create<int, char>();
    if (*arg.debug != &value || arg.debug != other() || Manager::debug<int, int>) return 2;
    Manager::count<int> = 3;
    if (Manager::count<int> != 3 || Manager::count<char> != 0) return 3;
    static_assert(Manager::size<char> == 1);
    if (Manager::in_class<long> != sizeof(long)) return 4;
    int local = 0;
    Box<int>::slot<int> = &local;
    return Box<long>::slot<int> != nullptr || Box<int>::slot<int> != &local ? 5 : 0;
}
EOF

# Every use comes before the definition. Values stored during startup must survive it.
cat > "$tmp/deferred.cpp" <<'EOF'
#include <atomic>
#include <cstdio>
struct Loud {
    int value = 3;
    Loud() {}
    ~Loud() { std::puts("destroyed"); }
};
struct S {
    template<class T> static void* debug;
    template<class T> static std::atomic<int> count;
    template<class T> static std::atomic<int> four;
    template<class T> static Loud loud;
    template<class T> static thread_local int local;
};
template<class T> struct Box { template<class U> static U value; };
int storage;
int early = (S::debug<int> = &storage, S::count<int> = 9, S::four<int> += 1, Box<int>::value<int> = 6, 1);
int read() { return S::loud<int>.value + S::local<int>; }
bool stored() {
    return S::debug<int> == &storage && !S::debug<char> && S::count<int> == 9 && S::four<int> == 5
        && Box<int>::value<int> == 6 && !Box<char>::value<int>;
}
template<class T> void* S::debug;
template<class T> std::atomic<int> S::count;
template<class T> std::atomic<int> S::four{4};
template<class T> Loud S::loud;
template<class T> thread_local int S::local;
template<class T> template<class U> U Box<T>::value;
int main() { return !early || !stored() || read() != 3; }
EOF

# Each thread owns its copy, whether the use or the definition comes first.
cat > "$tmp/threads.cpp" <<'EOF'
#include <thread>
struct S {
    template<class T> static thread_local int before;
    template<class T> static thread_local int after;
};
int& before() { return S::before<int>; }
template<class T> thread_local int S::before;
template<class T> thread_local int S::after;
int main() {
    before() = 1, S::after<int> = 2;
    int seen = -1;
    std::thread([&] { seen = before()++ + S::after<int>++; }).join();
    return seen != 0 || before() != 1 || S::after<int> != 2;
}
EOF

for level in 0 3; do
    for order in "pointers reader main" "main reader pointers"; do
        read -r a b c <<< "$order"
        "$cc" -std=c++20 "-O$level" "$tmp/$a.cpp" "$tmp/$b.cpp" "$tmp/$c.cpp" -o "$tmp/test"
        "$tmp/test"
    done
    for order in "a b" "b a"; do
        "$cc" -std=c++20 "-O$level" "$tmp/member-${order% *}.cpp" "$tmp/member-${order#* }.cpp" -o "$tmp/test"
        "$tmp/test"
    done
    "$cc" -std=c++20 "-O$level" "$tmp/deferred.cpp" -o "$tmp/test"
    out=$("$tmp/test")
    [[ $out == destroyed ]]
    "$cc" -std=c++20 "-O$level" "$tmp/threads.cpp" -o "$tmp/test"
    "$tmp/test"
done

accept() {
    printf '%s\n' "$1" > "$tmp/case.cpp"
    "$cc" -std=c++20 -fsyntax-only "$tmp/case.cpp" > "$tmp/log" 2>&1 || { echo "rejected: $1" >&2; cat "$tmp/log" >&2; exit 1; }
}
reject() {
    printf '%s\n' "$2" > "$tmp/case.cpp"
    if "$cc" -std=c++20 -fsyntax-only "$tmp/case.cpp" > "$tmp/log" 2>&1; then echo "accepted: $2" >&2; exit 1; fi
    grep -qF -- "$1" "$tmp/log" || { echo "wrong error for: $2" >&2; cat "$tmp/log" >&2; exit 1; }
}

accept 'using P = int* const; extern P p; int* const p = nullptr;'
accept 'extern int* const* const p; constexpr int* const* p = nullptr;'
accept 'extern const int* p; const int* p = nullptr;'
accept 'extern const int a[2]; constexpr int a[2] = {};'
accept 'using A = const int[2]; extern A a; constexpr int a[2] = {};'
accept 'extern int x; constinit int x = 1;'
conflict='conflicting types for'
reject "$conflict" 'typedef void F(int); extern F* p; constexpr F* const p = nullptr;'
reject "$conflict" 'typedef void F(int); typedef void G(long); extern F* const p; constexpr G* const p = nullptr;'
reject "$conflict" 'extern void (*p)(int); constexpr void (*p)(int) = nullptr;'
reject "$conflict" 'extern void (*const p)(int); void (*p)(int) = nullptr;'
reject "$conflict" 'extern int* const p; constinit int* p = nullptr;'
reject "$conflict" 'extern int* const p; int* p = nullptr;'
reject "$conflict" 'extern int* p; int* const p = nullptr;'
reject "$conflict" 'extern const int* p; const int* const p = nullptr;'
reject "$conflict" 'extern const int* const p; constexpr int* p = nullptr;'
reject "$conflict" 'extern int* const* p; constexpr int** p = nullptr;'
reject "$conflict" 'struct S { int m; }; extern int S::*const p; int S::*p = nullptr;'
reject "$conflict" 'extern int *a, *const b; int *const a = nullptr;'
reject "$conflict" 'extern int x; constexpr int x = 1;'
reject "$conflict" 'extern int a[2]; const int a[2] = {};'
reject "$conflict" 'extern int* a[]; int* const a[2] = {};'
reject "$conflict" 'extern int& r; int v; constexpr const int& r = v;'
reject "'int* const', declared before as 'int*'" 'extern int* p; constexpr int* p = nullptr;'
reject 'redefinition of' 'extern int* const p; constexpr int* p = nullptr; constexpr int* p = nullptr;'

s='struct S { template<class T> static int n; };'
accept "$s template<class U> int S::n; template<> int S::n<char> = 4; int f() { return S::n<char>; }"
accept 'struct S { template<class T> static typename T::type n; }; template<class T> typename T::type S::n;'
accept 'struct S { template<class T> static constexpr int n = 1; }; template<class T> constexpr int S::n; template<class T> constexpr int S::n;'
accept 'namespace a { struct O { struct S { template<class T> static int n; }; }; } template<class T> int a::O::S::n; int f() { return a::O::S::n<int>; }'
reject 'redefinition of' "$s template<class T> int S::n; template<class T> int S::n;"
reject 'redefinition of' "$s template<class T> int S::n = 1; template<class T> int S::n;"
reject 'redefinition of' "$s template<class T> int S::n; template<class T> int S::n = 1;"
reject 'redefinition of' 'struct S { template<class T> inline static int n = 3; }; template<class T> int S::n;'
reject 'redefinition of' 'struct S { template<class T> static const int n = 3; }; template<class T> const int S::n = 3;'
reject 'with a different type' "$s template<class T> long S::n;"
reject 'with a different type' "$s template<class T> long S::n = 1;"
reject 'with a different type' 'struct S { template<class T> static T* n; }; template<class T> const T* S::n;'
reject 'with a different type' 'struct S { template<class T, class U> static T* n; }; template<class T, class U> U* S::n;'
reject 'with a different type' 'template<class T> struct B {}; struct S { template<class T> static B<int>* n; }; template<class T> B<long>* S::n;'
reject 'with a different type' 'struct S { template<class T> static constexpr int n = 3; }; template<class T> int S::n;'
reject 'template parameters of' "$s template<class T, class U> int S::n;"
reject 'template parameters of' "$s template<int N> int S::n;"
reject 'template parameters of' 'struct S { template<class T> requires (sizeof(T) > 1) static int n; }; template<class T> int S::n;'
reject 'const type' 'struct S { template<class T> static const int n; }; template<class T> const int S::n;'
reject 'const type' 'struct S { template<class T> static const T n; }; template<class T> const T S::n; int f() { return S::n<int>; }'
reject 'deleted default constructor' 'struct N { N() = delete; }; struct S { template<class T> static N n; }; template<class T> N S::n;'
reject 'reference must be initialized' 'struct S { template<class T> static T& n; }; template<class T> T& S::n;'
reject 'needs an initializer' "$s template<class T> auto S::n;"
reject 'outside its class' "$s template<class T> static int S::n;"
reject 'must be thread_local' "$s template<class T> thread_local int S::n;"
reject 'cannot parse template declaration' "$s template<class T> int S::missing;"
reject 'cannot parse template declaration' 'struct S { static int n; }; template<class T> int S::n;'
reject 'used but never defined' "$s int main() { return S::n<int>; }"

# Two files of one command may repeat a definition but not change it.
cat > "$tmp/one.cpp" <<EOF
$s
template<class T> int S::n;
int* one() { return &S::n<int>; }
EOF
cat > "$tmp/two.cpp" <<EOF
$s
template<class T> int S::n;
int* one();
int main() { return one() != &S::n<int>; }
EOF
"$cc" -std=c++20 "$tmp/one.cpp" "$tmp/two.cpp" -o "$tmp/test"
"$tmp/test"
sed 's/ S::n;/ S::n = 2;/' "$tmp/two.cpp" > "$tmp/three.cpp"
if "$cc" -std=c++20 "$tmp/one.cpp" "$tmp/three.cpp" -o "$tmp/test" > "$tmp/log" 2>&1; then
    echo 'accepted two different definitions' >&2
    exit 1
fi
grep -q 'redefinition of' "$tmp/log"
echo 'Variable redeclaration checks passed'
