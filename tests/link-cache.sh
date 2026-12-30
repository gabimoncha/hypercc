#!/usr/bin/env bash
# Linux x86-64. Ninja owns the wrappers, hypercc caches the final command.
set -euo pipefail
cc=$(realpath "${1:-build/hypercc}")
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
unset FTLC_NOCACHE
export FTLC_CACHE=link FTLC_CACHE_VERIFY=1
cat >shared.h <<'CPP'
#pragma once
namespace mode { enum Kind { Base = 10 }; }
CPP
cat >first.cpp <<'CPP'
#include "shared.h"
int first() { return mode::Base; }
CPP
cat >main.cpp <<'CPP'
int first();
#include "shared.h"
int second();
int main(int argc, char**) { return first() + second() != mode::Base * 2 + argc; }
CPP
cat >early.cpp <<'CPP'
namespace mode {}
int before() { return mode::Base; }
#include "shared.h"
int main() { return mode::Base != 10; }
CPP
for level in 0 3; do
    export FTLC_CACHE_DIR="$tmp/cache-$level"
    build=("$cc" -std=c++23 -j4 -O"$level")
    link=("${build[@]}" first.o main.o second.o -o app)
    edit() {
        printf 'int marker();\n#include "shared.h"\nint second() { return mode::Base + %d; }\n' "$1" >second.cpp
        "${build[@]}" -c second.cpp -o second.o
    }
    "${build[@]}" -c first.cpp -o first.o
    "${build[@]}" -c main.cpp -o main.o
    edit 1
    test ! -e "$FTLC_CACHE_DIR"
    "${link[@]}" 2>log
    ./app
    mv app original
    "${link[@]}"
    cmp original app
    "$cc" --cache=stats >stats
    grep -Eq '^hits +1 of 2 lookups' stats
    edit 2
    "${link[@]}" 2>log
    grep -Eq 'function code cache: [1-9][0-9]* reused \(verified\)' log
    ./app extra
    if ./app; then exit 1; fi
    mv app cached
    "${link[@]}" --cache=off
    cmp cached app
    edit 3
    FTLC_CACHE_VERIFY=0 "${link[@]}"
    ./app extra extra
    mv app reused
    "${link[@]}" --cache=off
    cmp reused app
    # Neither a previous nor a later unit can make this include visible early.
    if "${build[@]}" first.cpp early.cpp second.cpp -o invalid 2>log; then exit 1; fi
    grep -q "undeclared identifier 'Base'" log
    # A wrapper from before a header change must never yield a stale hit.
    echo '// changed' >>shared.h
    if "${link[@]}" 2>log; then exit 1; fi
    grep -q 'changed after' log
done
