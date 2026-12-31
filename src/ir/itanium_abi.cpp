// MIT License, see LICENSE
// Copyright (c) 2026 Rysana, Inc.

#include "ir/builder.h"
#include "ir/lower.h"

namespace Ftl::IR {

// Adapters between the compiler's own convention and the platform C++ ABI.
//
// Inside a module a class travels as a pointer to a private copy and a class
// result through a leading hidden pointer. An adapter is ordinary IR that
// expands those pointers into the words and floating-point elements the
// platform assigns to registers, so the register allocator needs to know only
// the operands with a fixed place described by NativeAbi. Classification is
// separate from adapter construction. A target adds its own `classify`.
namespace {

struct AbiPiece {
    Ty mem;
    u32 offset;
};
// How one value crosses the boundary.
struct Passing {
    enum Kind : u8 { Ignore, Scalar, Indirect, Pieces } kind = Scalar;
    bool fp = false;
    u32 align = 8;
    SmallVec<AbiPiece, 4> pieces;
    const Type* type = nullptr;
};

Ty scalar_mem(const Type* t) {
    if (t->kind == TypeKind::Ref) return Ty::I64;
    if (t->is_float()) return t->size == 4 ? Ty::F32 : Ty::F64;
    return t->size == 1 ? Ty::I8 : t->size == 2 ? Ty::I16 : t->size == 4 ? Ty::I32 : Ty::I64;
}

// AAPCS64 homogeneous floating-point aggregate: up to four equal elements.
bool homogeneous(const Type* t, u32 at, Ty& elem, SmallVec<AbiPiece, 4>& out) {
    if (t->is_float()) {
        Ty m = scalar_mem(t);
        if (elem == Ty::None) elem = m;
        if (elem != m) return false;
        for (const AbiPiece& p : out)
            if (p.offset == at) return true;
        out.push_back({m, at});
        return out.size() <= 4;
    }
    if (t->kind == TypeKind::Array) {
        if (t->count <= 0 || t->count > 4) return false;
        for (i64 k = 0; k < t->count; ++k)
            if (!homogeneous(t->base, at + u32(k) * t->base->size, elem, out)) return false;
        return true;
    }
    if (!t->is_struct() || !t->sd || t->sd->polymorphic || !t->sd->vbases.empty()) return false;
    for (const BaseSpec& b : t->sd->bases)
        if (!b.ty->empty_class() && !homogeneous(b.ty, at + b.offset, elem, out)) return false;
    for (const Field& f : t->sd->fields) {
        if (f.bit_width || !f.ty) return false;
        if (f.ty->is_struct() && f.ty->empty_class()) continue;
        if (!homogeneous(f.ty, at + f.offset, elem, out)) return false;
    }
    return true;
}

// SIMD values have registers of their own, alone or inside a class. That is
// not implemented, and treating them as bytes would pick the wrong ones.
bool holds_vector(const Type* t) {
    while (t->kind == TypeKind::Array) t = t->base;
    if (!t->is_struct() || !t->sd) return false;
    auto internal = [](u32 name, StringView prefix) { return interner().name(name).starts_with(prefix); };
    StringView n = interner().name(t->sd->name);
    if (n == "__ftl_i128" || n == "__ftl_u128") return false;
    if (n.starts_with("__ftl_") || (!t->sd->fields.empty() && internal(t->sd->fields[0].name, "__ftl_v"))) return true;
    return any_of(t->sd->bases, [](const BaseSpec& b) { return holds_vector(b.ty); })
        || any_of(t->sd->fields, [](const Field& f) { return f.ty && holds_vector(f.ty); });
}

Passing classify(const Program& prog, Type* t, SrcLoc loc) {
    Passing p;
    if (t->kind == TypeKind::Ref && t->copy_in) t = t->base;
    t = Types::unqual(t);
    p.type = t;
    if (t->kind == TypeKind::Ref || t->is_scalar()) {
        if (t->mem_of && !t->nullp)
            fatal(loc, "--abi=itanium does not support pointers to members across the boundary");
        p.fp = t->kind != TypeKind::Ref && t->is_float();
        p.align = t->kind == TypeKind::Ref ? 8 : max(1u, t->size);
        if (t->size > 8) fatal(loc, "--abi=itanium does not support '{}' across the boundary", Types::display(t));
        return p;
    }
    if (!t->is_struct() || !t->sd || t->is_owning())
        fatal(loc, "--abi=itanium cannot pass '{}' by value: the bundled library's layout is private. Use -stdlib=libc++",
              Types::display(t));
    StringView n = interner().name(t->sd->name);
    bool wide = n == "__ftl_i128" || n == "__ftl_u128";
    bool vector = holds_vector(t);
    if (vector && t->sd->fields.size() == 1 && interner().name(t->sd->fields[0].name).starts_with("__ftl_v"))
        fatal(loc, "--abi=itanium does not support SIMD type '{}' across the boundary", Types::display(t));
    if (n.starts_with("__ftl_") && !wide)
        fatal(loc, "--abi=itanium does not support '{}' across the boundary", Types::display(t));
    if (!wide && prog.native->by_address(t)) {
        p.kind = Passing::Indirect;
        return p;
    }
    // Four 16-byte vectors are the most that registers can hold.
    if (vector && t->size <= 64)
        fatal(loc, "--abi=itanium does not support '{}', which holds a SIMD vector, across the boundary", Types::display(t));
    if (t->empty_class() || !t->size) {
        p.kind = Passing::Ignore;
        return p;
    }
    Ty elem = Ty::None;
    if (homogeneous(t, 0, elem, p.pieces) && !p.pieces.empty()
        && p.pieces.size() * ty_size(elem) == t->size) {
        std::ranges::sort(p.pieces, {}, &AbiPiece::offset);
        p.kind = Passing::Pieces, p.fp = true, p.align = ty_size(elem);
        return p;
    }
    p.pieces.clear();
    if (t->size > 16) {
        p.kind = Passing::Indirect;
        return p;
    }
    p.kind = Passing::Pieces;
    p.align = max(8u, t->align);
    for (u32 at = 0; at < t->size; at += 8) p.pieces.push_back({Ty::I64, at});
    return p;
}

// Assigns values to registers in source order. Apple packs stack arguments at
// their natural alignment, so the overflow is composed in memory and passed as
// whole words.
struct Slots {
    u32 gp = 0, fp = 0, stack = 0;
    struct Place {
        bool stacked = false;
        u32 offset = 0;
    };
    Place take(bool is_fp, u32 count, u32 size, u32 align) {
        u32& n = is_fp ? fp : gp;
        if (n + count <= 8) return n += count, Place{};
        n = 8;
        stack = (stack + align - 1) & ~(align - 1);
        Place p{true, stack};
        stack += size;
        return p;
    }
    u32 words() const { return (stack + 7) / 8; }
};

struct Adapter {
    const Program& prog;
    Module& mod;

    Function* fresh(const String& name) {
        auto* f = arena().make<Function>();
        f->name = name;
        return f;
    }
    static Inst* alloca_of(Function& f, IRBuilder& b, u32 size, u32 align) {
        (void)b;
        Inst* i = f.new_inst(Op::Alloca, ptr_ty);
        i->imm = max(size, 1u);
        i->set_align(max(align, 8u));
        f.blocks[0]->insert_at(0, i);
        return i;
    }
    static void copy(IRBuilder& b, Inst* dst, Inst* src, u32 size) {
        if (size) b.make(Op::MemCopy, Ty::None, {dst, src})->imm = size;
    }
    // Both sides may leave the bits above a narrow value unspecified.
    static Inst* extend(IRBuilder& b, Inst* v, const Type* t) {
        if (t->kind == TypeKind::Ref || !t->is_integer() || t->size >= 4) return v;
        if (t->kind == TypeKind::Bool) return b.make(Op::And, Ty::I32, {v, b.constant(Ty::I32, 1)});
        bool u = t->is_unsigned();
        return b.make(t->size == 1 ? (u ? Op::ZExt8 : Op::SExt8) : (u ? Op::ZExt16 : Op::SExt16), Ty::I32, {v});
    }
    static Ty value_of(Ty m) { return m == Ty::I8 || m == Ty::I16 ? Ty::I32 : m; }

    struct Signature {
        Passing result;
        bool sret = false, returns = false;
        Vec<Passing> args;
    };
    // `ty` starts with the hidden result pointer when the result is a class.
    Signature signature(const Type* ty, bool hidden, usize last, SrcLoc loc) {
        Signature s;
        if (ty->base->kind != TypeKind::Void) {
            s.result = classify(prog, ty->base, loc);
            s.returns = s.result.kind != Passing::Ignore;
            s.sret = s.result.kind == Passing::Indirect;
        }
        for (usize i = hidden; i < last; ++i) s.args.push_back(classify(prog, ty->params[i], loc));
        return s;
    }

    // Fills `f`, which has the internal convention, with a call to `raw`. A
    // null `raw` calls the address in the last parameter of `f`.
    // `variadic` words follow the fixed arguments on the stack. The last
    // parameter of `f` points to them.
    void import(Function* f, const Type* ty, const String* symbol, SrcLoc loc, i64 variadic = 0) {
        bool indirect = !symbol;
        bool out = ty->base->is_aggregate();
        Signature s = signature(ty, out, ty->params.size() - indirect, loc);
        f->undefined = false;
        f->always_inline = true;
        IRBuilder b(*f, f->new_block());
        Vec<Inst*> in;
        for (usize k = 0; k < f->params.size(); ++k) {
            Inst* a = b.make(Op::Arg, f->params[k]);
            a->imm = i64(k);
            in.push_back(a);
        }
        Slots slots;
        Vec<Slots::Place> places;
        for (const Passing& p : s.args) {
            u32 n = p.kind == Passing::Pieces ? u32(p.pieces.size()) : 1;
            u32 size = p.kind == Passing::Pieces ? (p.fp ? n * p.align : 8 * n) : p.kind == Passing::Scalar ? p.align : 8;
            places.push_back(p.kind == Passing::Ignore ? Slots::Place{}
                             : slots.take(p.fp, n, size, p.kind == Passing::Indirect ? 8 : p.align));
        }
        u32 fixed = slots.words();
        slots.stack = 8 * (fixed + u32(variadic));
        Inst* image = slots.stack ? alloca_of(*f, b, slots.words() * 8, 16) : nullptr;
        for (u32 w = 0; w < u32(variadic); ++w)
            b.store(Ty::I64, b.offset(image, 8 * (fixed + w)), b.load(Ty::I64, Ty::I64, b.offset(in.back(), 8 * w)));
        Vec<Inst*> gp, fp;
        for (usize k = 0; k < s.args.size(); ++k) {
            const Passing& p = s.args[k];
            Inst* v = in[k + out];
            if (p.kind == Passing::Ignore) continue;
            if (p.kind != Passing::Pieces) {
                if (p.kind == Passing::Scalar) v = extend(b, v, p.type);
                if (places[k].stacked) b.store(p.kind == Passing::Scalar ? scalar_mem(p.type) : Ty::I64, b.offset(image, places[k].offset), v);
                else (p.fp ? fp : gp).push_back(v);
                continue;
            }
            const Type* t = p.type;
            if (!p.fp && t->size % 8) {
                // Do not read past the end of the object.
                Inst* whole = alloca_of(*f, b, 8 * u32(p.pieces.size()), 8);
                copy(b, whole, v, t->size);
                v = whole;
            }
            for (const AbiPiece& q : p.pieces) {
                Inst* w = b.load(q.mem, q.mem, b.offset(v, q.offset));
                if (places[k].stacked) b.store(q.mem, b.offset(image, places[k].offset + q.offset), w);
                else (p.fp ? fp : gp).push_back(w);
            }
        }
        auto* abi = arena().make<NativeAbi>();
        Function* raw = fresh(symbol ? "__ftl_native." + *symbol : String("__ftl_native.call"));
        raw->undefined = true;
        raw->native = abi;
        abi->indirect = indirect;
        if (symbol) {
            mod.host_imports[raw] = {"env", *symbol};
            raw->weak_import = !prog.weak_imports.empty() && prog.weak_imports.contains(interner().intern(*symbol));
        }
        Vec<Inst*> ops = gp;
        ops.insert(ops.end(), fp.begin(), fp.end());
        if (image) {
            for (usize k = gp.size(); k < 8; ++k) ops.push_back(b.constant(Ty::I64, 0));
            for (u32 w = 0; w < slots.words(); ++w) ops.push_back(b.load(Ty::I64, Ty::I64, b.offset(image, 8 * w)));
        }
        Inst *target = nullptr, *landing = nullptr;
        if (s.sret) abi->sret = true, ops.push_back(in[0]);
        bool pieces = s.returns && s.result.kind == Passing::Pieces;
        if (pieces) {
            landing = !s.result.fp && s.result.type->size % 8 ? alloca_of(*f, b, 8 * u32(s.result.pieces.size()), 8) : in[0];
            abi->ret_count = u8(s.result.pieces.size()), abi->ret_mem = s.result.pieces[0].mem;
            ops.push_back(landing);
        }
        if (indirect) target = in.back(), ops.push_back(target);
        bool scalar = s.returns && s.result.kind == Passing::Scalar;
        raw->ret_ty = scalar ? value_of(scalar_mem(s.result.type)) : Ty::None;
        for (Inst* o : ops) raw->params.push_back(o->ty);
        Inst* c = f->new_inst(Op::Call, raw->ret_ty);
        c->callee = raw;
        for (Inst* o : ops) c->ops.push_back(o);
        b.put(c);
        if (landing && landing != in[0]) copy(b, in[0], landing, s.result.type->size);
        if (scalar) {
            c = extend(b, c, s.result.type);
            b.make(Op::Ret, Ty::None, {c});
        } else {
            b.make(Op::Ret, Ty::None);
        }
    }

    // A function with the platform convention that calls `f`. Constructors and
    // destructors of the Apple ABI return their object.
    Function* entry(Function* f, const Type* ty, bool returns_this, const String& name, SrcLoc loc, bool variadic) {
        bool out = ty->base->is_aggregate();
        Signature s = signature(ty, out, ty->params.size(), loc);
        Function* w = fresh(name);
        auto* abi = arena().make<NativeAbi>();
        w->native = abi;
        abi->entry = true;
        w->user_body = f->user_body;
        IRBuilder b(*w, w->new_block());
        Slots slots;
        Vec<Slots::Place> places;
        Vec<Vec<Inst*>> regs(s.args.size());
        auto param = [&](Ty ty) {
            w->params.push_back(ty);
            return i64(w->params.size() - 1);
        };
        // Integer registers first, then vector registers, then stack words.
        struct Use { usize arg; Ty ty; };
        Vec<Use> gp, fp;
        for (usize k = 0; k < s.args.size(); ++k) {
            const Passing& p = s.args[k];
            u32 n = p.kind == Passing::Pieces ? u32(p.pieces.size()) : 1;
            u32 size = p.kind == Passing::Pieces ? (p.fp ? n * p.align : 8 * n) : p.kind == Passing::Scalar ? p.align : 8;
            places.push_back(p.kind == Passing::Ignore ? Slots::Place{}
                             : slots.take(p.fp, n, size, p.kind == Passing::Indirect ? 8 : p.align));
            if (p.kind == Passing::Ignore || places[k].stacked) continue;
            // Only the low half of a W register is defined on entry.
            if (p.kind == Passing::Pieces) for (const AbiPiece& q : p.pieces) (p.fp ? fp : gp).push_back({k, q.mem});
            else (p.fp ? fp : gp).push_back({k, p.fp ? scalar_mem(p.type) : Ty::I64});
        }
        Vec<Inst*> args;
        auto arg = [&](Ty ty) {
            Inst* a = b.make(Op::Arg, ty);
            a->imm = param(ty);
            return a;
        };
        for (const Use& u : gp) regs[u.arg].push_back(arg(u.ty));
        for (const Use& u : fp) regs[u.arg].push_back(arg(u.ty));
        Vec<Inst*> words;
        if (slots.stack) {
            for (usize k = gp.size(); k < 8; ++k) param(Ty::I64);
            for (u32 k = 0; k < slots.words(); ++k) words.push_back(arg(Ty::I64));
        }
        // Keep the synthetic x8 result pointer last for param_arg().
        Inst* varargs = variadic ? arg(Ty::I64) : nullptr;
        Inst* result = nullptr;
        if (s.sret) abi->sret = true, result = arg(Ty::I64);
        Inst* image = words.empty() ? nullptr : alloca_of(*w, b, u32(words.size()) * 8, 16);
        for (usize k = 0; k < words.size(); ++k) b.store(Ty::I64, b.offset(image, i64(8 * k)), words[k]);
        bool pieces = s.returns && s.result.kind == Passing::Pieces;
        if (out && !result) result = alloca_of(*w, b, pieces ? max(ty->base->size, 8 * u32(s.result.fp ? 1 : s.result.pieces.size())) : 8, max(8u, ty->base->align));
        if (out) args.push_back(result);
        for (usize k = 0; k < s.args.size(); ++k) {
            const Passing& p = s.args[k];
            Slots::Place at = places[k];
            if (p.kind == Passing::Ignore) {
                args.push_back(alloca_of(*w, b, 8, 8));
                continue;
            }
            if (p.kind == Passing::Pieces) {
                // An object of 9 to 15 bytes arrives as two whole words.
                Inst* obj = alloca_of(*w, b, max(p.type->size, p.fp ? 1u : 8 * u32(p.pieces.size())), max(8u, p.type->align));
                for (usize q = 0; q < p.pieces.size(); ++q) {
                    Ty m = p.pieces[q].mem;
                    b.store(m, b.offset(obj, p.pieces[q].offset),
                            at.stacked ? b.load(m, m, b.offset(image, at.offset + p.pieces[q].offset)) : regs[k][q]);
                }
                args.push_back(obj);
                continue;
            }
            Ty want = f->params[args.size()];
            Inst* v;
            if (at.stacked) {
                Ty m = p.kind == Passing::Scalar ? scalar_mem(p.type) : Ty::I64;
                v = b.load(value_of(m), m, b.offset(image, at.offset), p.kind == Passing::Scalar && !p.type->is_unsigned());
            } else {
                v = regs[k][0];
                if (want == Ty::I32) v = b.make(Op::Trunc, Ty::I32, {v});
            }
            args.push_back(p.kind == Passing::Scalar ? extend(b, v, p.type) : v);
        }
        // Darwin arm64 passes the unnamed arguments on the caller's stack.
        // Pass that address to the private body as its final va_list.
        if (variadic) {
            if (slots.stack || slots.gp >= 8)
                fatal(loc, "--abi=itanium needs a free integer register and no fixed stack arguments for a variadic definition");
            args.push_back(varargs);
        }
        Inst* c = w->new_inst(Op::Call, f->ret_ty);
        c->callee = f;
        for (Inst* a : args) c->ops.push_back(a);
        b.put(c);
        if (returns_this) {
            w->ret_ty = Ty::I64;
            b.make(Op::Ret, Ty::None, {args[0]});
        } else if (pieces) {
            abi->ret_count = u8(s.result.pieces.size()), abi->ret_mem = s.result.pieces[0].mem;
            Vec<Inst*> loaded;
            for (const AbiPiece& q : s.result.pieces) loaded.push_back(b.load(q.mem, q.mem, b.offset(result, q.offset)));
            Inst* r = w->new_inst(Op::Ret, Ty::None);
            for (Inst* v : loaded) r->ops.push_back(v);
            b.put(r);
        } else if (s.returns && !s.sret) {
            w->ret_ty = f->ret_ty;
            b.make(Op::Ret, Ty::None, {extend(b, c, s.result.type)});
        } else {
            b.make(Op::Ret, Ty::None);
        }
        if (!variadic) return w;
        Function* thunk = fresh("__ftl_varargs." + name);
        thunk->undefined = true;
        NativeThunk route;
        route.kind = NativeThunk::EnterVariadic;
        route.reg = u8(slots.gp);
        mod.native_thunks[thunk] = {route, w};
        mod.funcs.push_back(w);
        return thunk;
    }
};

}

void lower_itanium(const Program& prog, Module& mod, const Vec<Func*>& undefined, const Vec<VariadicCall>& variadic,
                   Function* (*irf_of)(const Func*)) {
    Adapter a{prog, mod};
    mod.apple_itanium = true;
    // The parser moved the program into lowering. Consult the live import
    // bindings here, including when a trampoline takes a native address.
    auto symbol_of = [&](Func* f) {
        if (auto it = prog.host_names.find(f); it != prog.host_names.end() && it->second[1])
            return String(interner().name(it->second[1] - 1));
        return prog.native->name(f);
    };
    auto returns_this = [&](const Func* f) { return target_os_macos && (f->is_ctor || f->method == prog.native->dtor_name); };
    UnorderedMap<const Func*, Function*> entries, raws;
    // The address of a function is that of its platform entry.
    auto entry = [&](Func* f) {
        while (f->link) f = f->link;
        Function*& e = entries[f];
        if (e) return e;
        Function* irf = irf_of(f);
        if (!f->body) {
            e = a.fresh("__ftl_native." + irf->name);
            e->undefined = true;
            String symbol = symbol_of(f);
            mod.host_imports[e] = {"env", symbol};
            e->weak_import = !prog.weak_imports.empty() && prog.weak_imports.contains(interner().intern(symbol));
            return e;
        }
        e = a.entry(irf, f->ty, returns_this(f), "__ftl_entry." + irf->name, f->loc, f->va != nullptr);
        if (!f->va) mod.funcs.push_back(e);
        return e;
    };
    for (Func* f : undefined) {
        Function* irf = irf_of(f);
        bool pointer = f->dispatcher;
        if (f->va || f->ty->variadic || (pointer && f->fp_id + 1u != f->ty->params.size()))
            fatal(f->loc, "--abi=itanium does not support this variadic call to '{}'", irf->name);
        String symbol = pointer ? String() : symbol_of(f);
        a.import(irf, f->ty, pointer ? nullptr : &symbol, f->loc);
        mod.funcs.push_back(irf);
    }
    for (const VariadicCall& v : variadic) {
        String symbol = symbol_of(v.fn);
        a.import(v.adapter, v.fn->ty, &symbol, v.fn->loc, v.slots);
        mod.funcs.push_back(v.adapter);
    }
    for (const auto& x : prog.native->exports) mod.host_exports.push_back({entry(x.fn), x.symbol});
    for (const auto& [fn, in, at] : prog.native_pointers)
        mod.globals[in->id].relocs.push_back({at, -1, -1, 0, entry(fn)});
    if (prog.native->initializer) mod.initializer = entry(prog.native->initializer);
    UnorderedMap<i32, Function*> code;
    for (auto [f, slot] : prog.weak_addrs) {
        Global& g = mod.globals[slot->id];
        while (f->link) f = f->link;
        if (!f->lower_node) continue;
        Function* e = entry(f);
        g.zero = false;
        g.relocs.clear();
        std::ranges::fill(g.data, 0);
        g.relocs.push_back({0, -1, -1, 0, e});
        code.emplace(slot->id, e);
    }
    for (Global& g : mod.globals)
        for (Global::Reloc& r : g.relocs)
            if (auto it = code.find(r.global_index); it != code.end()) r.callback = it->second, r.global_index = -1;
}

}
