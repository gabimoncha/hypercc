// MIT License, see LICENSE
// Copyright (c) 2026 Rysana, Inc.

#pragma once
#include "front/ast.h"
#include "front/lexer.h"
#include "ir/passes.h"

namespace Ftl {

Program parse(LexResult& lx, usize user_start, bool cxx);

struct ParseSetup {
    const Vec<u8>* main_lines = nullptr;
    const Vec<u8>* foreign_lines = nullptr;
    const Vec<Pair<u32, u32>>* line_reads = nullptr;
    const Vec<Pair<u32, u32>>* foreign_reads = nullptr;
    const Vec<Vec<u32>>* unit_reads = nullptr;
    const Vec<Vec<u32>>* exact_reads = nullptr;
    const Vec<Vec<u32>>* read_after = nullptr;
    const Vec<u8>* unit_langs = nullptr;
    const Vec<String>* macho_exports = nullptr;
    const Vec<String>* android_imports = nullptr;
    usize c_lib_begin = 0, c_lib_end = 0;
    int fortify_level = 0;
    bool main_optional = false;
    bool export_all_c = false;
    bool hidden_visibility = false;
    bool hide_inlines = false;
    bool macho_object = false;
    bool macho_closed = false;
    bool macho_exceptions = false;
    bool android_cxx = false;
    bool android_c_runtime = false;
    bool itanium = false;
    bool apple_itanium = false;
    bool native_exceptions = false;
    bool native_cleanup = false;
    bool sysv_variadic_entries = false;
    bool sdk_library = false;
};
extern ParseSetup parse_setup;
inline bool native_elf_object() { return target_android || parse_setup.itanium; }
inline bool native_apple_abi() {
    return parse_setup.apple_itanium || (parse_setup.macho_object && parse_setup.export_all_c);
}
const char* itanium_class_error(const StructDef* sd);
// Function pointers are code addresses that the loader relocates, not IDs.
inline bool native_function_addresses() { return (native_elf_object() && !parse_setup.android_cxx) || lex_options.objc || native_apple_abi(); }

// C library functions the optimizer knows. They have no state, so a private
// copy behaves like the platform's.
inline bool inlined_c_function(StringView n) {
    static constexpr StringView names[] = {"memcpy", "memmove", "memset", "strlen", "memchr"};
    for (StringView x : names) if (n == x) return true;
    return n.starts_with("__builtin_");
}

void report_unused_functions(const Program& prog, const UnorderedSet<const Func*>& reached);
void report_inline_notes(const Program& prog, Vec<IR::InlineNote> notes);

void set_target_vector_bytes(int bytes);
extern int target_vector_bytes;
extern u64 target_isa_bits;
inline constexpr u64 isa_lowered = u64{1} << 63;
extern u64 (*target_attr_isa)(StringView spec);

}
