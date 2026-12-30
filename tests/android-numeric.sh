#!/usr/bin/env bash
# Pass an x64 or a64 Android driver on Linux, or an arm64 macOS driver on macOS.
set -euo pipefail
cc=${1:-build/hypercc-x64-android}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cat >"$tmp/value.cpp" <<'CPP'
#include <stdexcept>
struct Value {
    int tag;
    double payload;
    double read() const;
};
double Value::read() const {
    if (tag != 7) throw std::runtime_error("invalid numeric field");
    return payload;
}
extern "C" __attribute__((noinline)) int accumulate(int count, unsigned* out) noexcept {
    unsigned h = 0;
    for (int i = 0; i < count; ++i) {
        Value x{7, i + 0.5};
        h = h * 13 + static_cast<unsigned>(2 * x.read());
    }
    *out = h;
    return 0;
}
extern "C" __attribute__((noinline)) int checked(int tag) noexcept {
    try {
        return static_cast<int>(Value{tag, 37.5}.read());
    } catch (const std::runtime_error&) {
        return -1;
    }
}
CPP
cat >"$tmp/peer.c" <<'C'
extern int accumulate(int, unsigned*);
extern int checked(int);
int main(void) {
    unsigned digest = 0, expected = 0;
    for (int i = 0; i < 1000; ++i) expected = expected * 13 + 2 * i + 1;
    return checked(6) != -1 || accumulate(1000, &digest) || digest != expected || checked(7) != 37;
}
C
run=()
if [[ $(uname -s) != Darwin ]]; then
    case $("$cc" -dumpmachine) in
        x86_64-linux-android) target=x86_64 ;;
        aarch64-linux-android) target=aarch64; run=("${QEMU_AARCH64:-qemu-aarch64}") ;;
        *) echo "Expected an Android compiler" >&2; exit 1 ;;
    esac
fi
for level in 0 3; do
    flags=(-O"$level" -j4 -std=c++23 --facts="$tmp/facts.json")
    if [[ $(uname -s) == Darwin ]]; then
        FTLC_VERIFY_IR=1 "$cc" "${flags[@]}" "$tmp/value.cpp" "$tmp/peer.c" -o "$tmp/check"
    else
        bin=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin
        FTLC_VERIFY_IR=1 "$cc" "${flags[@]}" --android-cxx --android-object \
            --export=accumulate --export=checked "$tmp/value.cpp" -o "$tmp/value.o"
        "$bin/$target-linux-android29-clang" -static -Wl,--threads=4 "$tmp/peer.c" "$tmp/value.o" -o "$tmp/check"
    fi
    "${run[@]}" "$tmp/check"
done
python3 - "$tmp/facts.json" <<'PY'
import json, sys
with open(sys.argv[1]) as file:
    loop = next(f for f in json.load(file)["functions"] if f["name"] == "accumulate")
# A macOS executable may keep the terminal noexcept failure path.
if any(call["callee"] != "__ftl_uncaught" or "never returns" not in call["why"] for call in loop["calls"]):
    raise SystemExit(f"unexpected call in optimized numeric loop: {loop['calls']}")
PY
