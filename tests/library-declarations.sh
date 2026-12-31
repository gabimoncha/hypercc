#!/bin/bash
set -euo pipefail
cc=${1:?pass the compiler executable}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/alias.cpp" <<'EOF'
#include <functional>
#include <vector>
template<class... Ts> using F = std::function<Ts...>;
template<class... Ts> using M = std::move_only_function<Ts...>;
template<class... Ts> using V = std::vector<std::function<Ts...>>;
template<class T> using I = T;
template<class... Ts> using A = std::function<I<Ts>...>;
template<class... Ts> using C = std::copyable_function<Ts...>;
template<class... Ts> int call(std::function<Ts...>) { return 1; }
int call(int) { return 2; }
int main() {
    F<int(int)> f = [](int x) { return x * 2; };
    M<int(int)> m = [](int x) { return x + 1; };
    V<int(int)> v;
    v.push_back(f);
    A<int(int)> a = [](int x) { return x * 2; };
    C<int(int) const> c = [](int x) { return x + 1; };
    return v[0](m(2)) != 6 || a(c(2)) != 6 || call(3) != 2 || call(f) != 1;
}
EOF
cat > "$tmp/overload.cpp" <<'EOF'
struct X { int i; };
void f(X* x, int a) { x->i = a; }
X f(int a) { return X{a}; }
X g(int a) { return X{a + 1}; }
void g(X* x, int a) { x->i = a + 1; }
X make(const int* p) { return X{*p}; }
int make(int* p) { return *p + 2; }
int main() {
    X x = f(3), y = g(4);
    if (x.i != 3 || y.i != 5) return 1;
    f(&x, 5);
    g(&y, 7);
    const int c = 7;
    return x.i != 5 || y.i != 8 || make(&c).i != 7 || make(&x.i) != 7;
}
EOF
cat > "$tmp/runtime.cpp" <<'EOF'
int div(double) { return 1; }
int div(int a, int b) { return a / b; }
int main() { return div(7, 2) != 3; }
EOF
cat > "$tmp/template.cpp" <<'EOF'
template<class T> T div(T* p) { return *p; }
int div(int a, int b) { return a / b; }
int main() { int x = 4; return div(7, 2) != 3 || div(&x) != 4; }
EOF
for level in 0 3; do
    for source in alias overload runtime template; do
        "$cc" -std=c++23 "-O$level" "$tmp/$source.cpp" -o "$tmp/test"
        "$tmp/test"
    done
done
for prefix in '' 'template<class T> T f(T*);'; do
    for decl in 'X f(int); void f(int);' 'void f(int); X f(int);' 'X f(int); Y f(int);'; do
        echo "struct X { int i; }; struct Y {}; $prefix $decl" > "$tmp/conflict.cpp"
        if "$cc" -std=c++23 -fsyntax-only "$tmp/conflict.cpp" > "$tmp/log" 2>&1; then exit 1; fi
        grep -q 'differ only in their return type' "$tmp/log"
    done
done
for types in '' 'int(int), int(int)' 'int'; do
    cat > "$tmp/bad.cpp" <<EOF
#include <functional>
template<class... Ts> using F = std::function<Ts...>;
F<$types> bad;
EOF
    if "$cc" -std=c++23 -fsyntax-only "$tmp/bad.cpp" > "$tmp/log" 2>&1; then exit 1; fi
    grep -q 'incomplete type' "$tmp/log"
done
echo 'Library declaration checks passed'
