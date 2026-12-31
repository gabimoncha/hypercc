#!/bin/bash
# A helper behind a constant short circuit must not introduce link dependencies.
set -euo pipefail
cc=${1:?pass the compiler executable}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export FTLC_NOCACHE=1 FTLC_VERIFY_IR=1
cat >"$tmp/main.cpp" <<'EOF'
bool unavailable();
bool probe() { return unavailable(); }
constexpr bool fast = true;
bool available() { return fast || probe(); }
int calls;
bool tick(bool x) { ++calls; return x; }
int main(int argc, char**) {
#ifdef LIVE
    return argc && probe();
#else
    if (!available() || (false && probe())) return 1;
    if ((tick(true) && false) && probe()) return 2;
    if (!((tick(false) || true) || probe())) return 3;
    if (calls != 2 || !(argc && tick(true)) || (!argc || tick(false))) return 4;
    return calls != 4;
#endif
}
EOF
for level in 0 3; do
    flags=(-j4 -std=c++20 "-O$level" "$tmp/main.cpp" -o "$tmp/app")
    "$cc" "${flags[@]}"
    "$tmp/app"
    if "$cc" -DLIVE "${flags[@]}" >"$tmp/log" 2>&1; then
        echo "accepted a reachable undefined call" >&2
        exit 1
    fi
    grep -q "unavailable.*declared but never defined" "$tmp/log"
done
