// MIT License, see LICENSE
// Copyright (c) 2026 Rysana, Inc.

#include "ir/builder.h"
#include "ir/lower.h"

namespace Ftl::IR {

#if defined(HYPERCC_ELF_OBJECT)
// A trivial record in one SysV eightbyte uses a single GP or SSE register.
// Keep the compiler's internal copy pointers out of this classification.
static Ty sysv_record(Type* t, SrcLoc at) {
    if (t->copy_in) t = t->base;
    if (!t->is_aggregate()) return Ty::None;
    char w[2];
    if (!t->is_struct() || !t->sd->complete || t->size > 8 || t->align > 8
        || !trivially_copyable(t) || sysv_words(t, w) != 1
        || (t->size != 1 && t->size != 2 && t->size != 4 && t->size != 8))
        fatal(at, "--abi=itanium requires a fixed scalar or one-register trivial record, got '{}'", Types::display(t));
    if (*w == 's') return t->size == 4 ? Ty::F32 : Ty::F64;
    return t->size == 1 ? Ty::I8 : t->size == 2 ? Ty::I16 : t->size == 4 ? Ty::I32 : Ty::I64;
}

static bool sysv_records(const Type* fn) {
    return target_ndk_sysv && parse_setup.itanium && (fn->base->is_aggregate()
        || any_of(fn->params, [](Type* t) { return t->copy_in || t->is_aggregate(); }));
}

static AndroidAbi android_signature(const Type* fn, SrcLoc at, bool callback = false,
                                    bool private_va = false, bool skip_id = false, bool records = false) {
    auto invalid = [&] {
        if (parse_setup.itanium) fatal(at, "--abi=itanium requires a fixed scalar, pointer or reference signature");
        fatal(at, "Android requires a fixed scalar C signature (numbers or pointers)");
    };
    if ((fn->variadic && !private_va) || fn->noproto) invalid();
    auto width = [&](const Type* t) -> i8 {
        if (parse_setup.itanium && (t->copy_in || t->mem_of || t->bitw)) invalid();
        if (parse_setup.itanium && (t->kind == TypeKind::Ref || t->is_ptr())) {
            const Type* base = t->base;
            while (base->is_ptr() || base->kind == TypeKind::Array) base = base->base;
            if (base->kind == TypeKind::Func) android_signature(base, at, true, false, false, sysv_records(base));
            return 0;
        }
        if (!t->is_scalar() || t->size > 8 || (t->kind == TypeKind::Double && t->alt == 1)) invalid();
        if (t->is_ptr() && t->base->kind == TypeKind::Func)
            android_signature(t->base, at, true, parse_setup.export_all_c);
        if (!t->is_integer() || t->size == 8) return 0;
        if (t->size != 1 && t->size != 2 && t->size != 4) invalid();
        return t->is_unsigned() ? i8(t->size) : -i8(t->size);
    };
    AndroidAbi abi;
    if (fn->base->kind != TypeKind::Void && !(records && sysv_record(fn->base, at) != Ty::None))
        abi.result = width(fn->base);
    // Both ABIs use eight-byte stack slots. Only register arguments have
    // extension metadata for byte and halfword values.
    int gp = 0, fp = 0;
    bool hidden = records && !callback && fn->base->is_aggregate();
    for (Type* t : fn->params) {
        if (hidden) { hidden = false; continue; }
        if (skip_id) {
            skip_id = false;
            continue;
        }
        Ty mem = records ? sysv_record(t, at) : Ty::None;
        bool floating = t->is_float() || mem == Ty::F32 || mem == Ty::F64;
        i8 n = mem == Ty::None ? width(t) : 0;
        bool spill = gp >= target_int_arg_regs && t->kind != TypeKind::Ref && t->size < 4;
        if (floating ? fp++ >= target_fp_arg_regs : spill)
            fatal(at, "{} requires register arguments for native functions and callbacks",
                  parse_setup.itanium ? "--abi=itanium" : "Android");
        if (!floating && gp < target_int_arg_regs) abi.gp[gp++] = n;
    }
    return abi;
}

// Materialize the native entry or import in IR. A callback has one extra
// trailing address argument, consumed by the ordinary ELF dispatcher.
static Function* sysv_adapter(Module& mod, Function* inner, const Func* f, bool entry) {
    const Type* ty = f->ty;
    auto* raw = arena().make<Function>();
    raw->name = "__ftl_sysv." + inner->name;
    raw->android_abi = android_signature(ty, f->loc, false, false, false, true);
    raw->android_abi.variadic = f->sysv_variadic_import;
    raw->in_class = inner->in_class;
    raw->declared_inline = inner->declared_inline;
    auto reg = [](Ty m) { return m == Ty::I8 || m == Ty::I16 ? Ty::I32 : m; };
    Ty result = sysv_record(ty->base, f->loc);
    bool out = result != Ty::None;
    raw->ret_ty = out ? reg(result) : inner->ret_ty;
    for (usize k = out; k < ty->params.size(); ++k) {
        Ty m = sysv_record(ty->params[k], f->loc);
        raw->params.push_back(m == Ty::None ? inner->params[k] : reg(m));
    }
    if (!entry) {
        raw->undefined = true;
        if (inner->dispatch_arg >= 0) raw->dispatch_arg = i8(raw->params.size() - 1);
        inner->dispatch_arg = -1;
        inner->undefined = false;
        inner->always_inline = true;
    }
    Function* caller = entry ? raw : inner;
    Function* callee = entry ? inner : raw;
    mod.funcs.push_back(caller);
    IRBuilder b(*caller, caller->new_block());
    Vec<Inst*> in, args;
    for (Ty p : caller->params) {
        Inst* a = b.make(Op::Arg, p);
        a->imm = i64(in.size());
        in.push_back(a);
    }
    auto slot = [&] {
        Inst* a = b.make(Op::Alloca, ptr_ty);
        a->imm = 8;
        a->set_align(8);
        return a;
    };
    if (entry && out) args.push_back(slot());
    for (usize k = out; k < ty->params.size(); ++k) {
        Inst* a = in[k - (entry && out)];
        Ty m = sysv_record(ty->params[k], f->loc);
        if (m != Ty::None) {
            if (entry) {
                Inst* p = slot();
                b.store(m, p, a);
                a = p;
            } else a = b.load(reg(m), m, a);
        }
        args.push_back(a);
    }
    Inst* call = b.make(Op::Call, callee->ret_ty);
    call->callee = callee;
    for (Inst* a : args) call->ops.push_back(a);
    if (out && !entry) b.store(result, in[0], call);
    if (caller->ret_ty == Ty::None) b.make(Op::Ret, Ty::None);
    else b.make(Op::Ret, Ty::None, {out ? b.load(reg(result), result, args[0]) : call});
    return raw;
}
#endif

static bool narrow_pointer(const Type* t) { return target_ptr_size == 4 && t->kind == TypeKind::Ptr; }

static Function* host_wrapper(Function* f, const Type* ft) {
    Function* w = arena().make<Function>();
    w->name = "__ftl_export." + f->name;
    w->params = f->params, w->ret_ty = f->ret_ty, w->ret_bool = f->ret_bool;
    IRBuilder b(*w, w->new_block());
    Vec<Inst*> args;
    for (usize k = 0; k < f->params.size(); ++k) {
        bool narrow = arch_info.arch == Arch::A64
            && f->params[k] == Ty::I32;
        bool pointer = k < ft->params.size() && narrow_pointer(ft->params[k]);
        Inst* arg = w->new_inst(Op::Arg, narrow ? w->params[k] = Ty::I64 : pointer ? w->params[k] = Ty::I32 : f->params[k]);
        arg->imm = i64(k);
        w->blocks[0]->insert_at(k, arg);
        args.push_back(narrow ? b.make(Op::Trunc, Ty::I32, {arg}) : pointer ? b.make(Op::ZExt, Ty::I64, {arg}) : arg);
    }
    Inst* call = b.make(Op::Call, f->ret_ty);
    call->callee = f;
    for (Inst* arg : args) call->ops.push_back(arg);
    if (narrow_pointer(ft->base)) w->ret_ty = Ty::I32, call = b.make(Op::Trunc, Ty::I32, {call});
    if (f->ret_ty == Ty::None) b.make(Op::Ret, Ty::None);
    else b.make(Op::Ret, Ty::None, {call});
    return w;
}

void lower_host_names(const Program& prog, Module& mod, Function* (*irf_of)(const Func*)) {
    Vec<Pair<Function*, const Func*>> named;
    for (const auto& [f, names] : prog.host_names)
        if (Function* irf = irf_of(f)) named.push_back({irf, f});
    sort(named, [](const auto& a, const auto& b) { return a.first->name < b.first->name; });
    auto text = [](u32 sym) { return String(interner().name(sym - 1)); };
    UnorderedMap<const Func*, Function*> entries;
    for (auto [irf, f] : named) {
        const Array<u32, 3>& names = prog.host_names.at(f);
#if defined(HYPERCC_ELF_OBJECT)
        if (sysv_records(f->ty)) {
            Function* raw = sysv_adapter(mod, irf, f, f->body != nullptr);
            if (f->body) {
                entries[f] = raw;
                mod.host_exports.push_back({raw, text(names[2])});
            } else mod.host_imports[raw] = {"env", text(names[1])};
            continue;
        }
        if (native_elf_object()) {
            bool exported_va = (parse_setup.export_all_c || parse_setup.sysv_variadic_entries) && f->body && f->va;
            irf->android_abi = android_signature(f->ty, f->loc, false, exported_va);
            if (exported_va) mod.packed_targets.insert(irf);
            irf->android_abi.variadic = f->sysv_variadic_import;
        }
#endif
        auto number = [f](const Type* t) {
            bool ref = t->kind == TypeKind::Ref && (parse_setup.itanium || (f->objc_cxx_import && !t->copy_in));
            return (t->is_scalar() || ref) && t->size <= 8;
        };
        bool numbers =
            (f->ty->base->kind == TypeKind::Void || number(f->ty->base)) && std::ranges::all_of(f->ty->params, number);
        if (((f->va || (native_elf_object() && f->ty->variadic))
             && !((parse_setup.export_all_c || parse_setup.sysv_variadic_entries) && f->body && f->va)) || !numbers)
            fatal(f->loc, "'{}' is imported or exported: its parameters and result must be numbers or pointers",
                  irf->name);
        if constexpr (target_os_unix) {
            auto code = [](const Type* t) { return t->kind == TypeKind::Ptr && t->base->kind == TypeKind::Func; };
            if (!native_elf_object() && !lex_options.objc && !parse_setup.export_all_c && any_of(f->ty->params, code))
                fatal(
                    f->loc,
                    "'{}' is named to the host: a function pointer of hypercc's is no address the host can call: "
                    "declare the parameter void* and pass the address the system finds for a function with "
                    "export_name ({})",
                    irf->name, arch_info.arch == Arch::A64 ? "dlsym" : "GetProcAddress");
            for (int left[2] = {8, 8}; const Type* t : f->ty->params)
                if (!target_android && arch_info.arch == Arch::A64 && --left[t->is_float()] < 0 && t->size < 8)
                    fatal(
                        f->loc, "'{}' is named to the host: a parameter passed on the stack must have 8 bytes",
                        irf->name);
        }
        if (!f->body && (names[0] || names[1])) {
            mod.host_imports[irf] = {names[0] ? text(names[0]) : String("env"), names[1] ? text(names[1]) : irf->name};
            irf->weak_import = names[1] && prog.weak_imports.contains(names[1] - 1);
            for (usize k = 0; k < f->ty->params.size(); ++k)
                if (narrow_pointer(f->ty->params[k])) irf->params[k] = Ty::I32;
            if (narrow_pointer(f->ty->base)) irf->ret_ty = Ty::I32;
        }
        if ((f->body || (names[2] && prog.native_thunks.contains(f))) && names[2]) {
            if (native_elf_object() || lex_options.objc) {
                mod.host_exports.push_back({irf, text(names[2])});
                continue;
            }
            Function* w = host_wrapper(irf, f->ty);
            mod.funcs.push_back(w);
            mod.host_exports.push_back({w, text(names[2])});
        }
    }
    for (const auto& [f, name] : prog.itanium_aliases)
        if (Function* irf = irf_of(f)) mod.host_exports.push_back({entries.contains(f) ? entries.at(f) : irf, name});
}

}
