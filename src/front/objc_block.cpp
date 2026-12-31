// MIT License, see LICENSE
// Blocks and __block variables in the layout of the Apple blocks runtime.
#pragma once

#include "front/parser_impl.h"

namespace Ftl {
namespace {

constexpr u32 block_has_helpers = 1u << 25, block_has_cxx = 1u << 26, block_is_global = 1u << 28, block_has_signature = 1u << 30;
// How _Block_object_assign and _Block_object_dispose treat a field.
constexpr i64 block_field_object = 3, block_field_block = 7, block_field_byref = 8;

// What copying and destroying a captured value takes.
u8 Parser::objc_held(Type* t, SrcLoc loc) {
    if (const ObjCType* o = objc_pointer(t)) {
        if (lex_options.objc_arc) return o->own == ObjCWeak ? HeldWeak : objc_retainable(t) ? HeldStrong : HeldPlain;
        return o->kind == ObjCType::Class ? HeldPlain : o->kind == ObjCType::Block ? HeldBlock : HeldObject;
    }
    objc_check_fields(t, loc);
    if (objc_record(t)) return HeldClass;
    if (!cxx() || t->is_scalar() || t->kind == TypeKind::Array) return HeldPlain;
    return trivially_copyable(t) && !elem_needs_dtor(t) ? HeldPlain : HeldClass;
}

Expr* Parser::objc_block_assign(Expr* to, Expr* from, i64 how, SrcLoc loc) {
    return objc_rt("_Block_object_assign", void_type, {addr_of(to), cast(from, ptr(void_type), true), int_lit(how, int_type, loc)}, loc);
}

Expr* Parser::objc_block_dispose(Expr* e, i64 how, SrcLoc loc) {
    return objc_rt("_Block_object_dispose", void_type, {cast(e, ptr(void_type), true), int_lit(how, int_type, loc)}, loc);
}

// Copies one held value into raw storage. `move` empties the source.
Expr* Parser::objc_hold(Expr* to, Expr* from, u8 held, bool move, SrcLoc loc) {
    switch (held) {
        case HeldStrong: {
            if (!move) return assign(to, objc_retained(from, loc));
            const ObjCType* o = objc_pointer(from->ty);
            Expr* nil = cast(int_lit(0, long_type, loc), from->ty, true);
            // The runtime copies a stack block when its variable moves.
            if (o && o->kind == ObjCType::Block)
                return comma(assign(to, objc_rt("objc_retainBlock", from->ty, {from}, loc)),
                             comma(objc_rt("objc_release", void_type, {from}, loc), assign(from, nil)));
            return comma(assign(to, from), assign(from, nil));
        }
        case HeldWeak: return objc_rt(move ? "objc_moveWeak" : "objc_copyWeak", void_type, {addr_of(to), addr_of(from)}, loc);
        case HeldObject: return move ? assign(to, from) : objc_block_assign(to, from, block_field_object, loc);
        case HeldBlock: return move ? assign(to, from) : objc_block_assign(to, from, block_field_block, loc);
        case HeldByref: return objc_block_assign(to, from, block_field_byref, loc);
        case HeldClass:
            if (objc_record(to->ty)) return objc_record_copy(to, from, true, loc);
            return cast(capture_init(to, from, false, loc), void_type);
        default: return assign(to, from);
    }
}

Expr* Parser::objc_drop(Expr* e, u8 held, SrcLoc loc) {
    switch (held) {
        case HeldStrong: return objc_rt("objc_release", void_type, {e}, loc);
        case HeldWeak: return objc_rt("objc_destroyWeak", void_type, {addr_of(e)}, loc);
        case HeldObject: return objc_block_dispose(e, block_field_object, loc);
        case HeldBlock: return objc_block_dispose(e, block_field_block, loc);
        case HeldByref: return objc_block_dispose(e, block_field_byref, loc);
        case HeldClass: return objc_record(e->ty) ? objc_record_drop(e, loc) : destroy_any(e);
        default: return nullptr;
    }
}

// A field without its ownership mark or const, as the helpers see it.
Expr* Parser::objc_raw_field(Expr* object, const Field& f) {
    Expr* e = member(object, f.offset, objc_pointer(f.ty) ? objc_qualified(Types::unqual(f.ty), lex_options.objc_arc ? u8(ObjCUnretained) : u8(ObjCNone)) : Types::unqual(f.ty));
    return e;
}

// void copy(object* to, object* from) or void dispose(object* from).
Func* Parser::objc_field_helper(Type* st, const Vec<Pair<u32, u8>>& fields, bool copy, bool move, SrcLoc loc) {
    Type* p = ptr(st);
    Vec<Type*> types(copy ? 2 : 1, p);
    Func* f = internal_func(interner().intern((copy ? "__objc_copy." : "__objc_dispose.") + std::to_string(objc_serial_++)), void_type, types);
    f->loc = f->def_loc = loc;
    f->is_noexcept = f->strict_noexcept = true;
    InFunc in(*this, f);
    Override slot(ret_slot_, nullptr);
    f->body = mk_stmt(StmtKind::Block, loc);
    auto object = [&](usize k) { return deref(var_ref(f->params[k], loc), loc); };
    for (const auto& [field, held] : fields) {
        const Field& fd = st->sd->fields[field];
        Expr* from = objc_raw_field(object(copy ? 1 : 0), fd);
        if (Expr* e = copy ? objc_hold(objc_raw_field(object(0), fd), from, held, move, loc) : objc_drop(from, held, loc))
            f->body->list().push_back(expr_stmt(e, loc));
    }
    return f;
}

// Block_layout: isa, flags and reserved, invoke, descriptor, captures.
// The hidden first argument of invoke is the address of the block itself.
Expr* Parser::objc_block_literal(SrcLoc loc) {
    expect(Tok::Caret);
    const usize start = pos_;
    LambdaCtx* L = nullptr;
    Type *st = nullptr, *sig = nullptr, *deduced = nullptr;
    Func* f = nullptr;
    for (;;) {
        pos_ = start;
        SavedState s = save();
        Vec<Var*> params;
        Type* ret = is(Tok::LBrace) || is(Tok::LParen) ? deduced ? deduced : auto_ret_ : decl_spec().ty;
        sig = is(Tok::LBrace) ? func(ret, {}, false) : declarator(ret, nullptr, &params);
        // `^NSURL * { }` names a result and leaves out the empty parameter list.
        if (sig->kind != TypeKind::Func && is(Tok::LBrace)) sig = func(sig, {}, false);
        if (sig->kind != TypeKind::Func || !is(Tok::LBrace)) fatal(loc, "a block literal needs a parameter list and a body");
        if (lex_options.objc_arc && objc_consumed_ty_.contains(sig))
            fatal(loc, "'ns_consumed' on block parameters is not supported yet");
        L = arena().make<LambdaCtx>();
        L->block = L->default_val = true;
        st = L->cls = arena().make<Type>();
        st->kind = TypeKind::Struct;
        st->sd = arena().make<StructDef>();
        String suffix = std::to_string(objc_serial_++);
        st->sd->name = interner().intern("__objc_block." + suffix);
        st->sd->is_closure = true;
        st->sd->closure_of = fn_;
        Type* vp = ptr(void_type);
        for (Type* t : {vp, ulong_type, vp, vp}) closure_field(L, 0, t, false, false);
        L->self = new_var(0, cxx() ? pointee_const_ptr(st) : const_ptr(st));
        L->self->cv |= Var::pointee_const;
        params.insert(params.begin(), L->self);
        ThinVec<Type*> types{L->self->ty};
        types.insert(types.end(), sig->params.begin(), sig->params.end());
        f = L->fn = arena().make<Func>();
        f->name = interner().intern("__objc_block_invoke." + suffix);
        f->attrs |= FnAttr::Internal;
        f->loc = f->def_loc = loc;
        Type* ft = func(sig->base, std::move(types), sig->variadic);
        f->hidden = sig->base != auto_ret_ && sig->base->is_aggregate() ? 1 : 0;
        if (f->hidden) add_sret_param(ft, params, ft);
        // Deducing the result changes this type, which others may share.
        f->ty = sig->base == auto_ret_ ? arena().make<Type>(*ft) : ft;
        f->ty->ptr_cache = nullptr;
        prog_.funcs.push_back(f);
        fn_ = f;
        add_va_param(f, params);
        f->params = params;
        f->locals.clear();
        push_scope();
        declare_params(f, params, L->self);
        lambdas_.push_back(L);
        f->body = function_block(depth());
        lambdas_.pop_back();
        pop_scope();
        usize end = pos_;
        restore(s);
        pos_ = end;
        if (f->ty->base == auto_ret_) f->ty->base = void_type;
        if (sig->base != auto_ret_ || !f->ty->base->is_aggregate()) break;
        // A struct result needs a caller-provided slot from the start.
        deduced = f->ty->base;
        f->body = nullptr;
        erase_if(prog_.funcs, [&](const Func* g) { return g == f; });
    }
    sig = func(objc_qualified(f->ty->base, ObjCNone), ThinVec<Type*>(sig->params), sig->variadic);
    close_closure(L);
    if (sig->base->kind != TypeKind::Void && falls_through(f->body)) fatal(loc, "non-void block does not return a value on every path");

    Vec<Pair<u32, u8>> held;
    u32 flags = block_has_signature;
    bool destroys = false;
    for (const auto& c : L->caps) {
        Type* t = st->sd->fields[c.field].ty;
        if (t->kind == TypeKind::Array) fatal(loc, "a block cannot capture the array '{}'", String(interner().name(c.var->name)));
        if (c.var->ty->atomic) fatal(loc, "a block cannot capture the atomic variable '{}'", String(interner().name(c.var->name)));
        u8 h = c.by_ref ? u8(HeldPlain) : objc_byref_info_.contains(c.var) ? u8(HeldByref) : objc_held(t, loc);
        if (h == HeldClass && !lex_options.objc_arc)
            fatal(loc, "capturing an object of class '{}' in a block needs -fobjc-arc", Types::display(t));
        if (h != HeldPlain) held.push_back({c.field, h}), flags |= block_has_helpers;
        if (h == HeldClass) flags |= block_has_cxx;
        destroys |= h == HeldStrong || h == HeldWeak || h == HeldClass;
    }

    // The signature describes the logical arguments, with the block at zero.
    u32 frame = 8;
    String args = "@?0", encoding;
    for (Type* p : sig->params) {
        objc_encode_type(args, p, EncodeClasses, true, 0, loc);
        args += std::to_string(frame);
        Type* v = objc_value_type(p);
        frame += v->kind == TypeKind::Ref ? 8 : max<u32>(4, v->size);
    }
    objc_encode_type(encoding, sig->base, EncodeClasses, true, 0, loc);
    encoding += std::to_string(frame) + args;
    String suffix = std::to_string(objc_serial_++);
    const u32 extra = held.empty() ? 0 : 16;
    Var* desc = objc_global("__block_descriptor." + suffix, HostSection::Const, 32 + extra, 8);
    objc_put(desc, 8, L->off, 8);
    if (extra) {
        objc_code(desc, 16, objc_field_helper(st, held, true, false, loc));
        objc_code(desc, 24, objc_field_helper(st, held, false, false, loc));
    }
    objc_point(desc, 16 + extra, objc_text(encoding, HostSection::CString));
    Type* block = objc_block_pointer(sig);
    if (L->caps.empty()) {
        Var* g = objc_global("__block_literal." + suffix, HostSection::Const, 32, 8);
        objc_point(g, 0, objc_extern("_NSConcreteGlobalBlock"));
        objc_put(g, 8, block_has_signature | block_is_global, 4);
        objc_code(g, 16, f);
        objc_point(g, 24, desc);
        return cast(addr_of(var_ref(g, loc)), block, true);
    }
    if (!fn_) fatal(loc, "a capturing block requires automatic storage");
    Var* tmp = new_temp(st, loc);
    Expr* init = nullptr;
    auto put = [&](u32 field, Expr* value) { init = comma(init, assign(member(var_ref(tmp, loc), st->sd->fields[field]), value)); };
    Type* vp = ptr(void_type);
    put(0, cast(addr_of(var_ref(objc_extern("_NSConcreteStackBlock"), loc)), vp, true));
    put(1, int_lit(flags, ulong_type, loc));
    put(2, cast(var_ref(native_slot(f), loc), vp, true));
    put(3, cast(addr_of(var_ref(desc, loc)), vp, true));
    for (const auto& c : L->caps) {
        const Field& fd = st->sd->fields[c.field];
        u8 h = HeldPlain;
        for (const auto& [field, kind] : held)
            if (field == c.field) h = kind;
        Expr* to = c.by_ref ? member(var_ref(tmp, loc), fd.offset, Types::unqual(fd.ty)) : objc_raw_field(var_ref(tmp, loc), fd);
        // The block on the stack borrows __block storage, and objects without ARC.
        if (c.by_ref) init = comma(init, assign(to, cast(addr_of(c.init), to->ty, true)));
        else if (h == HeldByref || h == HeldObject || h == HeldBlock || h == HeldPlain) {
            if (fd.ty->is_class() || !fd.ty->is_scalar()) init = comma(init, capture_init(to, c.init, false, loc));
            else init = comma(init, assign(to, cast(c.init, to->ty, true)));
        } else init = comma(init, objc_hold(to, h == HeldStrong ? cast(c.init, to->ty, true) : c.init, h, false, loc));
    }
    if (destroys) {
        objc_block_fields_[tmp] = held;
        objc_cleanups_[tmp] = objc_literal;
        init = objc_arm_temp(tmp, init);
        temps_.push_back(tmp);
    }
    return comma(init, cast(addr_of(var_ref(tmp, loc)), block, true));
}

Expr* Parser::objc_block_call(Expr* block, Type* sig, Vec<Expr*> args, SrcLoc loc) {
    if (args.size() < sig->params.size() || (args.size() > sig->params.size() && !sig->variadic))
        fatal(loc, "too {} arguments to a block of type '{}'", args.size() < sig->params.size() ? "few" : "many", Types::display(block->ty));
    if (!fn_) fatal(loc, "a block call is not a constant initializer");
    Expr *pre = nullptr, *post = nullptr;
    objc_writeback(sig->params, 0, args, pre, post, loc);
    // A producer such as getBlock() must run once, even though its result
    // supplies both the invocation address and the hidden first argument.
    Type* vp = ptr(void_type);
    Var* tmp = new_temp(vp, loc);
    Expr* save = assign(var_ref(tmp, loc), cast(block, vp, true));
    Expr* invoke = index(cast(var_ref(tmp, loc), ptr(vp), true), int_lit(2, long_type, loc), loc);
    args.insert(args.begin(), var_ref(tmp, loc));
    ThinVec<Type*> types{vp};
    types.insert(types.end(), sig->params.begin(), sig->params.end());
    Expr* call = native_call(invoke, {}, func(sig->base, std::move(types), sig->variadic), std::move(args), loc);
    return objc_claim(comma(save, objc_sequence(pre, call, post, loc)), loc);
}

// ARC copies a block that becomes an ordinary object, which may outlive it.
Expr* Parser::objc_block_object(Expr* e, SrcLoc loc) {
    const ObjCType* o = lex_options.objc_arc && !in_runtime() && !unevaluated() ? objc_pointer(e->ty) : nullptr;
    return o && o->kind == ObjCType::Block && fn_ && !objc_immortal(e) ? objc_own(objc_retained(e, loc), loc) : e;
}

// ---- __block variables

// Declares { isa, forwarding, flags, size, [keep, destroy], variable }. Every
// use goes through `forwarding`, which the runtime points at the heap copy.
Var* Parser::objc_byref_declare(u32 name, Type* ty, Stmt* group, SrcLoc loc) {
    if (ty->kind == TypeKind::Ref || ty->kind == TypeKind::Func || has_vla(ty)) fatal(loc, "'__block' cannot apply to '{}'", Types::display(ty));
    if (ty->kind == TypeKind::Array && (objc_retainable(ty->elem()) || (cxx() && !trivially_copyable(ty->elem()))))
        fatal(loc, "a '__block' array needs trivial elements");
    complete_lazy(ty);
    Var* v = add_local(name, ty, loc);
    ObjCShared b;
    if (objc_record(ty)) fatal(loc, "a '__block' struct with strong fields is not supported yet");
    b.held = objc_held(ty, loc);
    LambdaCtx* L = arena().make<LambdaCtx>();
    L->block = true;
    b.type = L->cls = arena().make<Type>();
    b.type->kind = TypeKind::Struct;
    b.type->sd = arena().make<StructDef>();
    b.type->sd->name = interner().intern("__objc_byref." + std::to_string(objc_serial_++));
    Type* vp = ptr(void_type);
    const bool helpers = b.held != HeldPlain && b.held != HeldObject && b.held != HeldBlock;
    for (Type* t : {vp, vp, int_type, int_type}) closure_field(L, 0, t, false, false);
    if (helpers) closure_field(L, 0, vp, false, false), closure_field(L, 0, vp, false, false);
    b.field = u32(b.type->sd->fields.size());
    closure_field(L, name, ty, false, false);
    close_closure(L);
    Var* store = new_temp(b.type, loc);
    store->addr_taken = store->written = true;
    b.at = new_temp(ptr(b.type), loc);
    auto put = [&](u32 field, Expr* value) {
        group->list().push_back(expr_stmt(assign(member(var_ref(store, loc), b.type->sd->fields[field]), value), loc));
    };
    auto here = [&] { return cast(addr_of(var_ref(store, loc)), vp, true); };
    put(0, cast(int_lit(0, long_type, loc), vp, true)), put(1, here());
    put(2, int_lit(helpers ? block_has_helpers : 0, int_type, loc)), put(3, int_lit(b.type->size, int_type, loc));
    if (helpers) {
        Vec<Pair<u32, u8>> fields{{b.field, b.held}};
        put(4, cast(var_ref(native_slot(objc_field_helper(b.type, fields, true, true, loc)), loc), vp, true));
        put(5, cast(var_ref(native_slot(objc_field_helper(b.type, fields, false, false, loc)), loc), vp, true));
    }
    group->list().push_back(expr_stmt(assign(var_ref(b.at, loc), addr_of(var_ref(store, loc))), loc));
    objc_byref_info_[b.at] = b;
    objc_byrefs_[v] = b.at;
    // An object starts as nil, so its first value replaces nothing.
    if (objc_pointer(ty)) group->list().push_back(expr_stmt(assign(objc_raw_field(var_ref(store, loc), b.type->sd->fields[b.field]), cast(int_lit(0, long_type, loc), objc_id(), true)), loc));
    return v;
}

Expr* Parser::objc_byref_value(Var* v, SrcLoc loc) {
    Var* at = objc_byrefs_.at(v);
    const ObjCShared b = objc_byref_info_.at(at);
    Expr* header = deref(cast(use_var(at, loc), ptr(b.type), true), loc);
    Expr* there = deref(cast(member(header, 8, ptr(void_type)), ptr(b.type), true), loc);
    return member(there, b.type->sd->fields[b.field].offset, v->ty);
}

void Parser::objc_byref_local(const LocalDeclarator& ld, Var* v) {
    SrcLoc loc = ld.loc;
    Type* ty = ld.ty;
    Var* at = objc_byrefs_.at(v);
    const ObjCShared b = objc_byref_info_.at(at);
    // The variable lives from here, so a block in the initializer can use it.
    auto place = [&] { return objc_byref_value(v, loc); };
    Expr* init = ld.paren ? ld.args.empty() ? nullptr : ld.args[0] : ld.init;
    Stmt* group = ld.group;
    if (cxx() && (ty->is_class() || ty->is_owning())) {
        Vec<Expr*> none;
        Expr* e = !init && !ld.paren ? ty->is_owning() ? capture_init(place(), var_ref(new_temp(ty, loc), loc), false, loc) : construct(ty, place(), none, loc)
            : ld.paren ? construct(ty, place(), ld.args, loc)
            : init->kind == ExprKind::InitList ? list_init(ty, place(), init, loc, InitKind::CopyList)
                                              : copy_into(place(), init, loc, true, InitKind::Copy);
        if (e) group->list().push_back(expr_stmt(cast(e, void_type), loc));
    } else if (init && (ty->kind == TypeKind::Struct || ty->kind == TypeKind::Array)) {
        Var* t = new_temp(ty, loc);
        Stmt* d = mk_stmt(StmtKind::Decl, loc);
        d->var = t;
        Expr* checked = check_init(ty, init);
        d->expr = checked->kind == ExprKind::InitList || checked->kind == ExprKind::Str ? checked : assign(var_ref(t, loc), checked);
        group->list().push_back(d);
        group->list().push_back(expr_stmt(objc_rt("memcpy", ptr(void_type), {addr_of(place()), addr_of(var_ref(t, loc)), int_lit(ty->size, ulong_type, loc)}, loc), loc));
    } else if (init && objc_retainable(ty)) group->list().push_back(expr_stmt(objc_store(place(), init, loc), loc));
    else if (init) group->list().push_back(expr_stmt(assign(place(), check_init(ty, init)), loc));
    objc_live(at, objc_shared, depth());
}

}
}
