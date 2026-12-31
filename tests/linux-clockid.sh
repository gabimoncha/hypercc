#!/bin/bash
# Linux UAPI clock IDs in the transmit-time socket option.
set -euo pipefail
cc=${1:?pass the compiler executable}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/clock.cpp" <<'EOF'
#include <linux/types.h>
#include <type_traits>
struct tx_time { __kernel_clockid_t clockid; __u32 flags; };
static_assert(std::is_same_v<__kernel_clockid_t, int>);
static_assert(sizeof(tx_time) == 8);
int main() {
    tx_time option{-1, 2};
    return option.clockid >= 0 || option.flags != 2;
}
EOF
for opt in -O0 -O3; do
    "$cc" -j1 --cache=off -std=c++20 "$opt" "$tmp/clock.cpp" -o "$tmp/clock"
    "$tmp/clock"
done
