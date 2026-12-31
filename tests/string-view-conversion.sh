#!/bin/sh
set -eu
cc=${1:-build/hypercc}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/slice.h" <<'EOF'
#include <string>
#include <string_view>
#include <type_traits>
template<class Iter> struct Slice {
    Iter data;
    std::size_t n;
    int* calls;
    template<class T, class C = char,
             std::enable_if_t<std::is_same_v<T, std::basic_string_view<C>> &&
                              std::is_constructible_v<T, Iter const&, std::size_t>, int> = 0>
    constexpr operator T() const noexcept {
        ++*calls;
        return T(data, n);
    }
};
EOF
cat > "$tmp/view.cpp" <<'EOF'
#include "slice.h"
struct Both : Slice<const char*> {
    operator const char*() const { return "pointer"; }
};
int main() {
    int calls = 0;
    Slice<const char*> s{"a\0b!", 3, &calls};
    auto x = std::string{s};
    if (calls != 1 || x.size() != 3 || x[0] != 'a' || x[1] || x[2] != 'b') return 1;
    std::string y(s);
    if (calls != 2 || y != x) return 2;
    Both both{s};
    return std::string{both} != "pointer" || calls != 2;
}
EOF
for opt in -O0 -O3; do
    "$cc" --cache=off -j1 -std=c++20 "$opt" "$tmp/view.cpp" -o "$tmp/view"
    "$tmp/view"
done

reject() {
    if "$cc" --cache=off -j1 -std=c++20 -fsyntax-only "$tmp/bad.cpp" > "$tmp/log" 2>&1; then
        echo "accepted invalid conversion: $1" >&2
        exit 1
    else
        status=$?
    fi
    if [ "$status" -ne 1 ] || ! grep -q "$2" "$tmp/log"; then
        cat "$tmp/log" >&2
        exit 1
    fi
}
cat > "$tmp/bad.cpp" <<'EOF'
#include "slice.h"
void f(Slice<const char*> s) {
    auto direct = std::string{s};
    std::string copy = s;
}
EOF
reject copy 'bad.cpp:4:.*cannot use .* as a string'
cat > "$tmp/bad.cpp" <<'EOF'
#include "slice.h"
void f(Slice<const wchar_t*> s) { auto x = std::string{s}; }
EOF
reject substitution 'cannot use .* as a string'
cat > "$tmp/bad.cpp" <<'EOF'
#include "slice.h"
struct Ambiguous : Slice<char*>, Slice<const char*> {};
void f(Ambiguous s) { auto x = std::string{s}; }
EOF
reject ambiguous 'cannot use .* as a string'
cat > "$tmp/bad.cpp" <<'EOF'
#include "slice.h"
class Private {
    template<class T, std::enable_if_t<std::is_same_v<T, std::string_view>, int> = 0>
    operator T() const { return {}; }
};
void f(Private s) { auto x = std::string{s}; }
EOF
reject private 'private member'
for op in 'explicit operator T() const' 'operator T()' 'operator T() const &&'; do
    cat > "$tmp/bad.cpp" <<EOF
#include "slice.h"
struct Bad {
    template<class T, std::enable_if_t<std::is_same_v<T, std::string_view>, int> = 0>
    $op { return {}; }
};
void f(Bad s) { auto x = std::string{s}; }
EOF
    reject "$op" 'cannot use .* as a string'
done

cat > "$tmp/available.cpp" <<'EOF'
#if __has_builtin(__builtin_available)
#error unsupported availability syntax advertised
#endif
#if !__has_builtin(__builtin_strlen)
#error missing supported builtin
#endif
EOF
"$cc" --cache=off -j1 -fsyntax-only "$tmp/available.cpp"
