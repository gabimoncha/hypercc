#!/bin/bash
# Usage: objc-errors.sh HYPERCC. Each program must fail with the given text.
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT; cd "$work"
SDK=$(xcrun --sdk macosx --show-sdk-path)
export hc SDK
echo 'struct S { __weak id obj; };' > held.h
n=0
reject() { # extension, flags, expected text, source
    n=$((n + 1))
    printf '%s\n' '#import <Foundation/Foundation.h>' '@interface T : NSObject { int _i; }' \
        '@property (nonatomic, strong) T *next; @property (readonly) int ro;' \
        '- (int)go:(int)n; + (T *)make; @end' "$4" > $n.$1
    printf '%s' "$2" > $n.flags; printf '%s' "$3" > $n.want
}
A=-fobjc-arc
reject m $A "ARC forbids an explicit 'release' message" 'void f(T *t) { [t release]; }'
reject m $A "ARC forbids an explicit 'dealloc' message" '@implementation T + (T *)make { return nil; } - (int)go:(int)n { return 0; } - (void)dealloc { [super dealloc]; } @end'
reject m "" "requires -fobjc-arc" 'void f(id t) { __weak id w = t; }'
reject m "" "synthesized weak property requires -fobjc-arc" '@interface U : NSObject @property (weak) id w; @end
@implementation U @end'
reject m $A "no known instance method 'nothing'" 'void f(T *t) { [t nothing]; }'
reject m $A "no known class method 'go:'" 'void f(void) { [T go:1]; }'
reject m $A "takes 1 arguments, not" 'void f(T *t) { [t go:1, 2]; }'
reject m $A "no property 'zip'" 'int f(T *t) { return t.zip; }'
reject m $A "readonly property" 'void f(T *t) { t.ro = 3; }'
reject m $A "no instance variable '_q'" 'int f(T *t) { return t->_q; }'
reject m $A "has no interface" '@implementation Q @end'
reject m $A "already implemented" '@implementation T @end
@implementation T @end'
reject m $A "missing '@end'" '@implementation T - (int)go:(int)n { return 1; }'
reject m $A "duplicate method 'go:'" '@implementation T - (int)go:(int)n { return 1; } - (int)go:(int)n { return 2; } @end'
reject m $A "does not match its declaration" '@implementation T - (double)go:(int)n { return 1; } @end'
reject m $A "jump to case label into the scope of the object variable" 'int f(int k) { switch (k) { case 1:; T *t = [T make]; case 2: return 1; } return 0; }'
reject m $A "into the scope of the object variable" 'int f(int k) { if (k) goto in; T *t = [T make]; in: return t != nil; }'
reject m $A "cannot assign to 'self'" '@implementation T - (int)go:(int)n { self = nil; return 1; } @end'
reject m $A "struct or C++ class field is not supported" 'union S { T *t; };'
reject mm $A "struct or C++ class field is not supported" 'struct S { __weak T *t; };'
reject mm $A "struct or C++ class field is not supported" 'struct S { T *t[2]; };'
reject m $A "holds an object in 't'" 'struct S { T *t; }; void f(void) { struct S a[2]; }'
reject m $A "holds an object in 't'" 'struct S { T *t; }; struct U { struct S s; }; void f(void) { struct U u; }'
reject m $A "'__block' struct with strong fields" 'struct S { T *t; }; void f(void) { __block struct S s; }'
reject m $A "as a message argument" 'struct S { T *t; }; @interface U : NSObject - (void)take:(struct S)s; @end
void f(U *u, struct S s) { [u take:s]; }'
reject m $A "local array of objects is not supported" 'void f(T *t) { T *a[2]; a[0] = t; }'
reject mm $A "capturing the object 't' by value" 'int f(__weak T *t) { auto g = [t] { return t == nil; }; return g(); }'
reject mm $A "taking the address of std::exchange" '#include <utility>
void f(void) { auto p = &std::exchange<id, id &>; }'
reject m $A "@try needs @catch or @finally" 'void f(void) { @try { } }'
reject m $A "needs an enclosing @catch" 'void f(void) { @throw; }'
reject m $A "@throw needs an object" 'void f(void) { @throw 123; }'
reject m $A "@catch supports NSException" 'void f(void) { @try { } @catch (int e) { } }'
reject m $A "@catch supports NSException" 'void f(void) { @try { } @catch (T *e) { } }'
reject m $A "duplicate or unreachable @catch" 'void f(void) { @try { } @catch (...) { } @catch (id e) { } }'
reject m $A "unsupported control transfer in @finally" 'void f(void) { @try { } @finally { return; } }'
reject mm $A "mixing C++ try and @try" 'void f() { try { @try { } @finally { } } catch (...) { } }'
reject mm $A "C++ throw inside @try" 'void f() { @try { throw 1; } @catch (...) { } }'
reject mm $A "mixing C++ try and @throw" 'void f() { try { @throw @""; } catch (...) { } }'
reject mm $A "private C++ exception runtime" '#include <exception>
extern "C" void f() { std::rethrow_exception(std::make_exception_ptr(1)); }'
reject mm $A "private C++ exception runtime" 'extern "C" int f() { try { throw 7; } catch(int e) { return e; } }'
reject mm $A "private C++ exception runtime" 'extern "C" int f() { try { [NSException raise:@"A" format:@"B"]; } catch (...) { return 1; } return 0; }'
reject mm $A "Objective-C objects do not support TLS" 'extern "C" int f() { static thread_local int n; return ++n; }'
reject mm $A "'Root::~Root()' is declared but never defined" 'struct Root { virtual ~Root(); };
struct Child : Root { ~Child() override; };
void mark();
Child::~Child() { mark(); }
extern "C" void drop(Child *c) { delete c; }'
reject m $A "pass the address of a variable" 'BOOL f(NSString *s, NSError **__strong e, NSError *__strong *p) { return [s writeToFile:s atomically:YES encoding:4 error:p]; }'
reject m $A "cannot take the address of a property" 'void f(T *t) { T **p = &t.next; }'
reject m $A "only a forward declaration" '@protocol Fwd; Protocol *f(void) { return @protocol(Fwd); }'
reject mm $A "C++ library class 'vector'" '#include <vector>
void f(id x) { std::vector<id> v; v.push_back(x); }'
reject mm $A "C++ library class 'pair'" '#include <utility>
int f(NSString *s) { std::pair<int, NSString *> p{1, s}; return p.first; }'
reject mm $A "C++ library class 'optional'" '#include <optional>
void f(id x) { std::optional<id> o = x; }'
reject mm $A "C++ library class 'shared_ptr'" '#include <memory>
void f(void) { std::shared_ptr<T *> p; }'
reject mm $A "C++ library class 'unordered_map'" '#include <unordered_map>
void f(id x) { std::unordered_map<int, id> m; m[1] = x; }'
reject mm $A "holds an object in 'obj'" '#include "held.h"
static S *f(id x) { return new S{x}; }'
reject m $A "holds an object in 'obj'" '#include "held.h"
void f(struct S *a, struct S *b) { *a = *b; }'
reject m $A "cannot capture the array" 'int f(int n) { int a[2] = {n, 2}; return ^{ return a[0]; }(); }'
reject m $A "is not assignable" 'void f(T *t) { void (^b)(void) = ^{ t = nil; }; b(); }'
reject m $A "too few arguments to a block" 'int f(int (^b)(int)) { return b(); }'
reject m $A "cannot be boxed" 'id f(NSRange r) { return @(r); }'
reject mm $A "static array that starts with objects" 'static id a[] = {[NSObject new]};'
reject mm $A "static array that starts with objects" 'static T *f(int i) { static T *a[2] = {[T make], nil}; return a[i]; }'
reject mm $A "static array that starts with objects" 'static id a[2][2] = {{@"x", @"y"}, {@"z", [NSObject new]}};'
reject m $A "cannot enumerate" 'void f(int n) { for (id x in n) { } }'
reject m "" "undeclared identifier" '@implementation T + (T *)make { return _next; } @end'
reject m $A "cannot assign to 'self'" '@interface U : NSObject - (id)initPlain __attribute__((objc_method_family(none))); @end
@implementation U - (id)initPlain { self = nil; return self; } @end'
reject m $A "cannot assign to 'self'" '@interface U : NSObject - (id)initPlain __attribute__((objc_method_family(none))); @end
@interface V : U - (id)initPlain; @end
@implementation V - (id)initPlain { self = nil; return self; } @end'
reject m $A "taking the address of 'eat' with 'ns_consumed' parameters is not supported yet" 'void eat(__attribute__((ns_consumed)) id x);
void (*f(void))(id) { return eat; }'
reject m $A "'ns_consumed' on function pointer parameters is not supported yet" 'void f(void (*fp)(__attribute__((ns_consumed)) id), id x) { fp(x); }'
reject m $A "'ns_consumed' on block parameters is not supported yet" 'void f(void (^b)(__attribute__((ns_consumed)) id)) { (void)b; }'
reject m $A "'ns_consumed' on block parameters is not supported yet" 'void f(void) { void (^b)(id) = ^(__attribute__((ns_consumed)) id x) { (void)x; }; (void)b; }'
reject mm $A "'ns_consumed' on C++ member function parameters is not supported yet" 'struct S { void f(__attribute__((ns_consumed)) id x); };'
reject m $A "'ns_consumed' with a non-strong ownership qualifier is not supported yet" 'void eat(__attribute__((ns_consumed)) __unsafe_unretained id x);'
reject m $A "conflicting 'ns_consumed' attributes on 'eat'" 'void eat(id x);
void eat(__attribute__((ns_consumed)) id x) { (void)x; }'
reject m $A "conflicting 'ns_consumed' attributes on 'eat'" 'void eat(__attribute__((ns_consumed)) id x);
void eat(id x) { (void)x; }'
reject m $A "'ns_consumes_self' is only supported on Objective-C methods" 'void f(void) __attribute__((ns_consumes_self));'
reject m $A "'objc_returns_inner_pointer' is only supported on Objective-C methods and properties" 'const char *f(void) __attribute__((objc_returns_inner_pointer));'
reject m $A "different calling conventions" '@interface A : NSObject - (void)zap:(id)x; @end
@interface B : NSObject - (void)zap:(__attribute__((ns_consumed)) id)x; @end
void f(id o, id x) { [o zap:x]; }'
reject m $A "does not match its declaration" '@interface U : NSObject - (void)zap:(id)x; @end
@implementation U - (void)zap:(__attribute__((ns_consumed)) id)x { (void)x; } @end'
reject mm $A "'ns_consumed' in a template parameter list is not supported yet" 'template<class X> void eat(__attribute__((ns_consumed)) X x) { (void)x; }
void f(id o) { eat(o); }'
reject m $A "does not match its declaration" '@interface U : NSObject - (id)initPlain __attribute__((objc_method_family(none))); @end
@implementation U - (id)initPlain __attribute__((objc_method_family(init))) { return self; } @end'
check() {
    src=$1.m
    if [[ ! -f $src ]]; then src=$1.mm; fi
    read -r -a flags <<< "$(cat "$1.flags")"
    if "$hc" --cache=off --emit-macho=arm64-macos -isysroot "$SDK" "${flags[@]}" "$src" -o "$1.o" > "$1.log" 2>&1; then
        echo "accepted: $(cat $1.want)"; return 1
    fi
    grep -qF -- "$(cat $1.want)" $1.log || { echo "expected: $(cat $1.want)"; cat $1.log; return 1; }
}
export -f check
seq $n | xargs -P2 -I{} bash -c 'check {}'
echo "$n Objective-C errors reported"
