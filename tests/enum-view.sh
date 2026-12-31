#!/bin/sh
# A namespace reopened in another TU must not import unseen enumerators.
set -eu
cc=${1:-build/hypercc}
export FTLC_JOBS=4
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
cat >"$dir/private.h" <<'EOF'
#pragma once
namespace engine { enum Mode { None = 2 }; }
EOF
cat >"$dir/first.cpp" <<'EOF'
#include "private.h"
int first() { return engine::None; }
EOF
cat >"$dir/second.cpp" <<'EOF'
namespace support { enum class Tag { Empty = 1 }; const Tag None = Tag::Empty; }
using support::None;
namespace engine {
support::Tag get() { return None; }
}
int first();
int shared();
int main() { return first() != 2 || int(engine::get()) != 1 || shared() != 2; }
EOF
cat >"$dir/third.cpp" <<'EOF'
#include "private.h"
namespace engine { int read() { return None; } }
int shared() { return engine::read(); }
EOF
cat >"$dir/qualified.cpp" <<'EOF'
namespace engine {}
int main() { return engine::None; }
EOF
cat >"$dir/global.h" <<'EOF'
enum State { Unseen = 4 };
EOF
cat >"$dir/global.cpp" <<'EOF'
#include "global.h"
int read_state() { return Unseen; }
EOF
cat >"$dir/missing.cpp" <<'EOF'
int main() { return Unseen; }
EOF
cat >"$dir/defs.h" <<'EOF'
#pragma once
namespace engine {
enum Mode { None = 2 };
enum Kind { K = 7 };
enum class Scoped { S };
}
EOF
cat >"$dir/a.cpp" <<'EOF'
#include "defs.h"
int other() { return int(engine::None) + int(engine::K); }
EOF
cat >"$dir/b.cpp" <<'EOF'
#include <stdio.h>
namespace support {
const int None = 1;
struct Kind { char pad[64]; };
struct Scoped { char pad[32]; };
}
using support::None;
using support::Kind;
using support::Scoped;
namespace engine {
template<class T> int tmpl(T) { return None; }
int size() { return sizeof(Kind); }
template<class T> int scoped(T) { return sizeof(Scoped); }
}
int other();
int main() {
  printf("%d %d %d %d\n", engine::tmpl(1), engine::size(), engine::scoped(1), other());
}
EOF
cat >"$dir/shared.h" <<'EOF'
#pragma once
#include "defs.h"
namespace engine {
template<class T> int shared(T v) { return None + int(Scoped::S) + int(v); }
}
EOF
cat >"$dir/shared-a.cpp" <<'EOF'
#include "shared.h"
int from_a() { return engine::shared(3); }
EOF
cat >"$dir/shared-b.cpp" <<'EOF'
#include "shared.h"
int from_a();
int main() { return from_a() != 5 || engine::shared(4L) != 6; }
EOF
reject() {
  if "$cc" -std=c++23 "$opt" "$dir/$1.cpp" "$dir/$2.cpp" -o "$dir/bad" 2>"$dir/log"; then
    echo "accepted an unseen enumerator in $2.cpp" >&2
    exit 1
  else
    status=$?
    if [ "$status" -ne 1 ]; then cat "$dir/log" >&2; exit 1; fi
  fi
  grep -q "$3" "$dir/log" || { cat "$dir/log" >&2; exit 1; }
}
cat >"$dir/err.h" <<'EOF'
#pragma once
enum class Err : int { Bad = 7 };
EOF
cat >"$dir/throw-a.cpp" <<'EOF'
#include "err.h"
void fail() { throw Err::Bad; }
EOF
cat >"$dir/throw-b.cpp" <<'EOF'
enum class Err : int;
void fail();
int main() {
  try { fail(); } catch (Err e) { return int(e) != 7; } catch (...) { return 2; }
  return 3;
}
EOF
cat >"$dir/kind.h" <<'EOF'
#pragma once
namespace n { enum class Kind : int { Good = 7 }; }
EOF
cat >"$dir/api.h" <<'EOF'
#pragma once
namespace n { enum class Kind : int; int check(Kind); }
EOF
cat >"$dir/param-a.cpp" <<'EOF'
#include "kind.h"
namespace n { int check(Kind k) { return k != Kind::Good; } }
EOF
cat >"$dir/param-b.cpp" <<'EOF'
#include "api.h"
int main() { return n::check(static_cast<n::Kind>(7)); }
EOF
cat >"$dir/headers-a.cpp" <<'EOF'
#include "kind.h"
#include "api.h"
namespace n { int check(Kind k) { return k != Kind::Good; } }
int run() { return n::check(n::Kind::Good); }
EOF
cat >"$dir/headers-b.cpp" <<'EOF'
#include "api.h"
int run();
int main() { return run() || n::check(static_cast<n::Kind>(7)); }
EOF
cat >"$dir/opaque.cpp" <<'EOF'
#include "api.h"
int main() { return n::check(n::Kind::Good); }
EOF
cat >"$dir/import.cpp" <<'EOF'
#include "api.h"
using enum n::Kind;
int main() { return n::check(Good); }
EOF
failed=0
for opt in -O0 -O3; do
  for order in "a b" "b a"; do
    set -- "${order% *}" "${order#* }"
    "$cc" -std=c++23 "$opt" "$dir/$1.cpp" "$dir/$2.cpp" -o "$dir/test"
    result=$("$dir/test")
    if [ "$result" != "1 64 32 9" ]; then
      echo "$opt ($order) expected 1 64 32 9, got $result" >&2
      failed=1
    fi
    "$cc" -std=c++23 "$opt" "$dir/shared-$1.cpp" "$dir/shared-$2.cpp" -o "$dir/test"
    "$dir/test"
    for pair in throw param headers; do
      if ! "$cc" -std=c++23 "$opt" "$dir/$pair-$1.cpp" "$dir/$pair-$2.cpp" -o "$dir/test" ||
         ! "$dir/test"; then
        echo "$opt ($order) lost enum identity in $pair" >&2
        failed=1
      fi
    done
  done
  "$cc" -std=c++23 "$opt" "$dir/first.cpp" "$dir/second.cpp" "$dir/third.cpp" -o "$dir/test"
  "$dir/test"
  reject first qualified None
  reject global missing Unseen
  reject headers-a opaque Good
  reject headers-a import Kind
done
exit "$failed"
