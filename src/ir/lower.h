// MIT License, see LICENSE
// Copyright (c) 2026 Rysana, Inc.

#pragma once
#include "front/ast.h"
#include "ir/ir.h"

namespace Ftl::IR {

inline void (*undefined_vars_hook)() = nullptr;
struct UndefinedUse {
    Func* fn;
    Func* user;
    Function* irf;
};

// A call to a variadic function of another file, by number of stack slots.
struct VariadicCall {
    Func* fn;
    i64 slots;
    Function* adapter;
};
void lower_itanium(const Program& prog, Module& mod, const Vec<Func*>& undefined, const Vec<VariadicCall>& variadic,
                   Function* (*irf_of)(const Func*));

struct LowerOptions {
    bool freestanding_cxx = false;
    bool lifetime_marks = false;
    bool strict_aliasing = false;
    bool debug = false;
    bool debug_vars = false;
    bool call_scan = false;
    bool nonnull = false;
    bool link = false;
    const Vec<String>* units = nullptr;
    UnorderedSet<const Func*>* reached = nullptr;
    Vec<UndefinedUse>* undefined = nullptr;
};

[[noreturn]] void report_undefined(Program& prog, const Vec<UndefinedUse>& undefined, const Vec<String>* units);

[[nodiscard]] int sysv_words(Type* t, char* w);

[[nodiscard]] Module lower(Program& prog, const LowerOptions& opts);

}
