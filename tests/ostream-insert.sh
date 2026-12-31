#!/bin/sh
set -eu
cc=${1:-build/hypercc}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/insert.cpp" <<'CPP'
#include <sstream>
#include <string>

template<class C, class Tr>
std::basic_ostream<C, Tr>& insert(std::basic_ostream<C, Tr>& os, const C* s, std::streamsize n) {
#ifdef REFERENCE
    return os << std::basic_string<C, Tr>(s, n);
#else
    return std::__ostream_insert(os, s, n);
#endif
}

struct ShortWrite : std::streambuf {
    std::streamsize xsputn(const char*, std::streamsize n) override { return n - 1; }
};

int main() {
    std::ostringstream os;
    os.fill('.');
    os.width(5);
    if (&insert(os, "a\0b!", 3) != &os || os.width() || os.fill() != '.') return 1;
    os << '|' << std::left;
    os.width(4);
    insert(os, "xy!", 2) << '|';
    os.width(2);
    insert(os, "ignored", 0);
    if (os.str() != std::string("..a\0b|xy..|..", 13)) return 2;
    os.setstate(std::ios::failbit);
    insert(os, "ignored", 7);
    if (os.str().size() != 13 || !os.fail()) return 3;
    std::wostringstream wide;
    wide.fill(L'+');
    wide.width(4);
    insert(wide, L"a\0b!", 3);
    if (wide.str() != std::wstring(L"+a\0b", 4) || wide.width()) return 4;
    ShortWrite buf;
    std::ostream broken(&buf);
    insert(broken, "ab", 2);
    return broken.bad() ? 0 : 5;
}
CPP
for opt in -O0 -O3; do
    if [ -n "${CXX:-}" ]; then
        "$CXX" -std=c++20 "$opt" -DREFERENCE "$tmp/insert.cpp" -o "$tmp/ref"
        "$tmp/ref"
    fi
    "$cc" --cache=off -j1 -std=c++20 "$opt" "$tmp/insert.cpp" -o "$tmp/test"
    "$tmp/test"
done
