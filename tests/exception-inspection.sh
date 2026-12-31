#!/bin/bash
# Standalone exception objects must be inspectable outside their catch blocks.
set -euo pipefail
cc=${1:?pass the compiler executable}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export FTLC_NOCACHE=1 FTLC_VERIFY_IR=1
cat >"$tmp/types.hpp" <<'EOF'
#include <exception>
#include <typeinfo>
struct Left { int l = 3; };
struct Right { int r = 5; };
struct Error : Left, Right {};
std::exception_ptr capture();
EOF
cat >"$tmp/capture.cpp" <<'EOF'
#include "types.hpp"
std::exception_ptr capture() {
    try { throw Error{}; }
    catch (...) { return std::current_exception(); }
}
EOF
cat >"$tmp/main.cpp" <<'EOF'
#include "types.hpp"
#include <stdexcept>
#include <string>
struct Message : std::string { Message() : std::string("msg") {} };
struct Hidden : private Left {};
struct Other : Left {};
struct Ambiguous : Other, Error {};
struct A : virtual Right {};
struct B : virtual Right {};
struct Diamond : A, B {};
int main() {
    std::exception_ptr none;
    if (none.__type() || none.__object(nullptr) || none.__object(&typeid(int))) return 1;
    auto p = capture();
    auto q = p;
    p = nullptr;
    auto e = static_cast<Error*>(q.__object(nullptr));
    if (!e || q.__type() != &typeid(Error) || q.__object(&typeid(Error)) != e) return 2;
    if (q.__object(&typeid(Right)) != static_cast<Right*>(e) || e->r != 5) return 3;
    if (q.__object(&typeid(int)) || std::current_exception()) return 4;
    if (std::make_exception_ptr(Hidden{}).__object(&typeid(Left))) return 5;
    if (std::make_exception_ptr(Ambiguous{}).__object(&typeid(Left))) return 6;
    auto d = std::make_exception_ptr(Diamond{});
    auto obj = static_cast<Diamond*>(d.__object(nullptr));
    if (!obj || d.__object(&typeid(Right)) != static_cast<Right*>(obj)) return 7;
    auto i = std::make_exception_ptr(17);
    if (i.__type() != &typeid(int) || i.__object(&typeid(long))) return 8;
    auto x = static_cast<int*>(i.__object(&typeid(int)));
    if (!x || *x != 17) return 9;
    auto s = std::make_exception_ptr(std::runtime_error("bad"));
    if (!s.__object(&typeid(std::exception))) return 10;
    auto m = std::make_exception_ptr(Message{});
    auto msg = static_cast<std::string*>(m.__object(&typeid(std::string)));
    if (!msg || *msg != "msg") return 13;
    try { std::rethrow_exception(q); } catch (Right& r) {
        if (&r != q.__object(&typeid(Right)) || std::current_exception() != q) return 11;
        return 0;
    }
    return 12;
}
EOF
for level in 0 3; do
    "$cc" -j4 -std=c++20 "-O$level" "$tmp/capture.cpp" "$tmp/main.cpp" -o "$tmp/app"
    "$tmp/app"
done
