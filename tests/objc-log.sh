#!/bin/bash
# Check Apple's string log argument buffer without writing to the system log.
set -euo pipefail
cc=${1:?pass the Apple arm64 compiler}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sdk=$(xcrun --sdk macosx --show-sdk-path)
cat > "$tmp/log.mm" <<'EOF'
#import <os/log.h>
#include <cxxabi.h>
#include <stdlib.h>
#include <string.h>
static int evaluations;
static const char* text() {
    ++evaluations;
    return "probe";
}
#define PROBE(fmt) do { \
    unsigned char buf[__builtin_os_log_format_buffer_size(fmt, text())]; \
    if (sizeof(buf) != 12 || __builtin_os_log_format(buf, fmt, text()) != buf) return 1; \
    const char* s; memcpy(&s, buf + 4, sizeof(s)); \
    if (strcmp(s, "probe")) return 2; \
    printf("%d %d %d %d\n", buf[0], buf[1], buf[2], buf[3]); \
} while (0)
extern "C" void sendLog(os_log_t logger, const char* value) {
    os_log_with_type(logger, OS_LOG_TYPE_INFO, "%{public}s", value);
}
int main() {
    PROBE("%s");
    PROBE("%{public}s");
    PROBE("%{private}s");
    char* name = abi::__cxa_demangle("_Z3fooi", nullptr, nullptr, nullptr);
    if (!name || strcmp(name, "foo(int)")) return 3;
    free(name);
    return evaluations != 3;
}
EOF
for level in -O0 -O3; do
    flags=(-isysroot "$sdk" -std=c++20 -fobjc-arc "$level" -include stdio.h)
    xcrun --sdk macosx clang++ "${flags[@]}" "$tmp/log.mm" -framework Foundation -o "$tmp/ref"
    "$tmp/ref" > "$tmp/expected"
    "$cc" --emit-macho=arm64-macos "${flags[@]}" "$tmp/log.mm" -o "$tmp/log.o"
    xcrun otool -s __TEXT __oslogstring "$tmp/log.o" | grep __oslogstring >/dev/null
    xcrun --sdk macosx clang++ "$tmp/log.o" -framework Foundation -o "$tmp/test"
    "$tmp/test" > "$tmp/actual"
    cmp "$tmp/expected" "$tmp/actual"
    echo "Apple log buffer passed $level"
done
