// MIT License, see LICENSE
// Objective-C ownership: retains, releases, weak references and values that
// read through one message and write through another.
#pragma once

#include "front/parser_impl.h"

namespace Ftl {
namespace {

// ---- Ownership of a type and of a storage location

u8 Parser::objc_type_own(const Type* t) {
    const ObjCType* o = objc_pointer(t);
    return o ? o->own : u8(ObjCNone);
}

// `id __weak` names the same class as `id`, so only the pointee marks it.
Type* Parser::objc_qualified(Type* t, u8 own) {
    const ObjCType* o = objc_pointer(t);
    if (!o || !lex_options.objc_arc || o->own == own) return t;
    Type*& made = objc_owned_types_[u64(reinterpret_cast<usize>(t->base->sd)) << 3 | own];
    if (!made) {
        ObjCType info = *o;
        const StructDef* plain = objc_plain_.contains(t->base->sd) ? objc_plain_.at(t->base->sd)->sd : t->base->sd;
        Type* base = objc_plain_.contains(t->base->sd) ? objc_plain_.at(t->base->sd) : Types::unqual(t->base);
        info.own = own;
        made = own ? objc_opaque(String(interner().name(plain->name)), std::move(info)) : base;
        if (own) objc_plain_[made->sd] = base;
    }
    return ptr(made);
}

// Marks the pointer type that a parsed qualifier applies to. __strong is the
// default of a variable, so keep it explicit behind pointers and references.
Type* Parser::objc_applied(Type* t) {
    if (!objc_pointer(t)) return t;
    u8 own = exchange(objc_pending_, 0);
    bool implied = own == ObjCStrong && !is(Tok::Star) && !is(Tok::Amp) && !is(Tok::AmpAmp)
        && objc_pointer(t)->kind != ObjCType::Class;
    return objc_qualified(t, implied ? u8(ObjCNone) : own);
}

bool Parser::objc_retainable(const Type* t) {
    // A reference borrows a slot. Only the object stored there can be retained.
    if (!t || t->kind == TypeKind::Ref) return false;
    const ObjCType* o = lex_options.objc_arc ? objc_pointer(t) : nullptr;
    // A class object is only kept where the source or a property asks for it.
    return o && o->own != ObjCUnretained && (o->own || o->kind != ObjCType::Class);
}

bool Parser::objc_strong_field(Type* t) {
    if (t->kind != TypeKind::Ptr || !objc_retainable(t)) return false;
    u8 own = objc_type_own(t);
    return own == ObjCNone || own == ObjCStrong;
}

// Ordinary object variables omit the strong marker. References keep it for
// the ABI, but must still bind directly to the variable's storage.
bool Parser::objc_same_slot(Type* a, Type* b) {
    return objc_strong_field(a) && objc_strong_field(b)
        && same_type(objc_qualified(Types::unqual(a), ObjCNone), objc_qualified(Types::unqual(b), ObjCNone));
}

Expr* Parser::objc_bind_slot(Type* rt, Expr* init, bool local) {
    if (!lex_options.objc_arc || rt->copy_in || !objc_pointer(rt->base) || in_pattern_) return nullptr;
    const ObjCRef* r = objc_ref(init);
    Expr* slot = r && r->place ? r->place : init;
    if (!slot->is_lvalue() && !designates_lvalue(slot)) {
        // A prvalue really does need its own slot. The callee may replace
        // its contents, so cleanup must release whatever remains there.
        if (!rt->rref || !objc_strong_field(rt->base) || !fn_ || unevaluated()
            || (!objc_pointer(slot->ty) && !null_ptr_const(slot))) return nullptr;
        SrcLoc loc = init->loc;
        Type* t = Types::unqual(rt->base);
        Var* tmp = new_temp(t, loc);
        Expr* set = assign(var_ref(tmp, loc), objc_retained(objc_converted(init, t), loc));
        if (local) objc_live(tmp, ObjCStrong, depth());
        else {
            objc_cleanups_[tmp] = ObjCStrong;
            set = objc_arm_temp(tmp, set);
            temps_.push_back(tmp);
        }
        return comma(set, addr_of(var_ref(tmp, loc)));
    }
    if (!objc_pointer(slot->ty)) return nullptr;
    if (!((rt->pcv | rt->base->cv) & Type::cv_const) && obj_const(slot)) {
        if (sfinae_fails()) return init;
        fatal(init->loc, "cannot bind a mutable object reference to a const slot");
    }
    if (!same_type(slot->ty, rt->base) && !objc_same_slot(slot->ty, rt->base)) {
        if ((rt->pcv | rt->base->cv) & Type::cv_const) return nullptr;
        if (sfinae_fails()) return init;
        fatal(init->loc, "cannot bind a mutable object reference to a slot with different ownership or object type");
    }
    if (r && r->place) slot = objc_address(init, init->loc);
    return cast(ref_bind_addr(slot, rt), ptr(Types::pointee(rt)), true);
}

// Flat C records of strong pointers keep the ordinary arm64 aggregate ABI.
// C++ classes instead use their generated special members.
bool Parser::objc_record(const Type* t) {
    if (!lex_options.objc_arc || cxx() || !t->is_struct() || !t->sd || t->sd->is_union || t->sd->is_closure
        || t->sd->fields.empty() || t->atomic || t->sd->has_volatile) return false;
    for (const Field& f : t->sd->fields)
        if (f.anon_of || f.packed_align || !objc_strong_field(f.ty)) return false;
    return true;
}

Expr* Parser::objc_record_drop(Expr* object, SrcLoc loc) {
    Expr* seq = nullptr;
    for (const Field& f : object->ty->sd->fields)
        seq = comma(seq, objc_drop(member(object, f), HeldStrong, loc));
    return seq;
}

// Take all references before any release can run user code. Evaluating
// both operands once also handles assignment through an aliased pointer.
Expr* Parser::objc_record_copy(Expr* dst, Expr* src, bool init, SrcLoc loc) {
    Type* t = Types::unqual(dst->ty);
    bool list = src->kind == ExprKind::InitList;
    if (list) {
        // Take each initializer before evaluating a later one that might
        // overwrite its last owner.
        for (usize i = 0; i < src->args().size(); ++i) {
            Expr*& value = src->args()[i];
            if (value->kind == ExprKind::InitList && value->args().empty()) continue;
            value = objc_retained(objc_converted(value, t->sd->fields[i].ty), loc);
        }
        if (init) return bin(ExprKind::Assign, t, dst, src);
    }
    Var* value = new_temp(t, loc);
    Expr* seq = list ? bin(ExprKind::Assign, t, var_ref(value, loc), src) : assign(var_ref(value, loc), src);
    if (!list) {
        for (const Field& f : t->sd->fields) {
            Expr* m = member(var_ref(value, loc), f);
            seq = comma(seq, assign(m, objc_retained(m, loc)));
        }
    }
    if (init) return comma(seq, assign(dst, var_ref(value, loc)));
    seq = comma(seq, pin_address(dst, t, loc));
    Var* old = new_temp(t, loc);
    seq = comma(seq, assign(var_ref(old, loc), dst));
    seq = comma(seq, assign(dst, var_ref(value, loc)));
    seq = comma(seq, objc_record_drop(var_ref(old, loc), loc));
    return comma(seq, var_ref(value, loc));
}

// Evaluation order can differ from parse order. Only a completed value
// owns a cleanup, even when a loop reuses its storage after an exception.
Expr* Parser::objc_arm_temp(Var* v, Expr* init) {
    if (!objc_protected_temps() || unevaluated()) return init;
    SrcLoc loc = v->loc;
    Var* flag = new_temp(int_type, loc);
    objc_temp_flags_[v] = flag;
    objc_prologue_->push_back(expr_stmt(assign(var_ref(flag, loc), int_lit(0, int_type, loc)), loc));
    return comma(init, assign(var_ref(flag, loc), int_lit(1, int_type, loc)));
}

Expr* Parser::objc_record_temp(Var* v, Expr* init) {
    if (unevaluated() || objc_forwarding_) return init;
    objc_cleanups_[v] = objc_record_cleanup;
    temps_.push_back(v);
    return objc_arm_temp(v, init);
}

// Two related objects meet as their common class, or as id. `split` ends the
// temporaries of a conditional's first arm, which run only when it is chosen.
void Parser::objc_unify(Expr*& a, Expr*& b, usize* split) {
    const ObjCType *x = objc_pointer(a->ty), *y = objc_pointer(b->ty);
    if (!x || !y || in_pattern_ || a->ty->kind != TypeKind::Ptr || b->ty->kind != TypeKind::Ptr) return;
    Type *s = objc_qualified(Types::unqual(a->ty), ObjCNone), *t = objc_qualified(Types::unqual(b->ty), ObjCNone);
    if (same_type(a->ty, b->ty)) return;
    Type* to = s->base == t->base ? s : objc_id();
    if (to != s && x->kind == ObjCType::Object && y->kind == ObjCType::Object)
        to = objc_derives(x->cls, y->cls) ? t : objc_derives(y->cls, x->cls) ? s : to;
    // A block that meets another object becomes one.
    if (x->kind != y->kind) {
        if (!split) a = objc_block_object(rvalue(a), a->loc);
        else {
            // The copy can replace a temporary of the first arm or add one. Set
            // the second arm aside, so the first one ends where its own do.
            const usize was = *split;
            Vec<Var*> rest(temps_.begin() + was, temps_.end());
            Vec<ExcCall> calls(exc_calls_);
            temps_.resize(was);
            a = objc_block_object(rvalue(a), a->loc);
            *split = temps_.size();
            temps_.insert(temps_.end(), rest.begin(), rest.end());
            for (usize k = 0; k < calls.size() && k < exc_calls_.size(); ++k)
                if (calls[k].fn == fn_) {
                    if (calls[k].temps > was) exc_calls_[k].temps = calls[k].temps - was + *split;
                    if (calls[k].outer > was) exc_calls_[k].outer = calls[k].outer - was + *split;
                }
        }
        b = objc_block_object(rvalue(b), b->loc);
    }
    a = cast(rvalue(a), to, true), b = cast(rvalue(b), to, true);
}

// A parameter such as `NSError **` borrows its slot.
Type* Parser::objc_param_type(Type* t) {
    if (!lex_options.objc_arc || !t || t->kind != TypeKind::Ptr || t->mem_of || objc_pointer(t)) return t;
    const ObjCType* o = objc_pointer(t->base);
    return o && !o->own && o->kind != ObjCType::Class
        ? ptr(Types::qual(objc_qualified(t->base, ObjCAutoreleasing), t->pcv)) : t;
}

u8 Parser::objc_lvalue_own(const Expr* l) {
    if (!objc_retainable(l->ty)) return ObjCNone;
    if (u8 own = objc_type_own(l->ty)) return own;
    if (l->kind == ExprKind::Var) {
        const Var* v = l->var;
        if (v->global || v->cap_ref || objc_cleanups_.contains(v)) return ObjCStrong;
        return ObjCAutoreleasing;
    }
    if (l->kind == ExprKind::Member) {
        const StructDef* sd = Types::unqual(l->a->ty)->sd;
        StringView n = sd ? interner().name(sd->name) : StringView();
        if (n.starts_with("__objc_byref.")) return ObjCStrong;
        if (n.starts_with("__objc_block.")) fatal(l->loc, "a captured variable is not assignable: declare it with __block");
        if (objc_record(l->a->ty)) return ObjCStrong;
        if (sd && any_of(sd->fields, [&](const Field& f) { return f.arc_strong && f.offset == l->ival; })) return ObjCStrong;
        fatal(l->loc, "an object in a struct or C++ class field is not supported with -fobjc-arc yet: mark it __unsafe_unretained");
    }
    return ObjCStrong;
}

// ---- Runtime calls

Expr* Parser::objc_rt(StringView name, Type* ret, InitList<Expr*> args, SrcLoc loc) {
    Vec<Type*> types;
    Vec<Expr*> values;
    for (Expr* a : args) {
        Type* t = a->ty->is_ptr() || a->ty->kind == TypeKind::Array ? ptr(void_type) : Types::unqual(a->ty);
        types.push_back(t), values.push_back(cast(a, t, true));
    }
    Expr* e = call(native_import(name, ret->is_ptr() ? ptr(void_type) : ret, types), std::move(values), loc);
    return ret->is_ptr() ? cast(e, ret, true) : e;
}

// Constant strings, nil and global blocks ignore reference counts.
bool Parser::objc_immortal(const Expr* e) {
    while (e->kind == ExprKind::Cast && e->a) e = e->a;
    if (e->kind == ExprKind::Int) return true;
    if (e->kind != ExprKind::AddrOf || e->a->kind != ExprKind::Var) return false;
    auto it = prog_.host_vars.find(e->a->var);
    // Global blocks are the only objects in this section.
    return it != prog_.host_vars.end() && (it->second.section == HostSection::CFString || it->second.section == HostSection::Const);
}

// Holds a reference that the current full expression owns.
Expr* Parser::objc_own(Expr* e, SrcLoc loc) {
    if (!lex_options.objc_arc || !fn_ || unevaluated() || !objc_retainable(e->ty)) return e;
    Var* t = new_temp(objc_qualified(Types::unqual(e->ty), ObjCNone), loc);
    objc_cleanups_[t] = ObjCStrong;
    Expr* r = comma(objc_arm_temp(t, assign(var_ref(t, loc), e)), un(ExprKind::Cast, t->ty, var_ref(t, loc)));
    temps_.push_back(t);
    objc_owned_[r] = {e, t};
    return r;
}

void Parser::objc_drop_temps(usize from, usize to) {
    to = min(to, temps_.size());
    if (from >= to) return;
    for (ExcCall& c : exc_calls_)
        if (c.fn == fn_ && c.temps > from) c.temps -= min(c.temps, to) - from;
    temps_.erase(temps_.begin() + from, temps_.begin() + to);
}

// Moves the reference out of the full expression.
Expr* Parser::objc_take(Expr* e) {
    Expr* x = e;
    while (x->kind == ExprKind::Cast && x->a && x->ty->is_ptr() && x->a->ty->is_ptr()) x = x->a;
    auto it = objc_owned_.find(x);
    if (it == objc_owned_.end()) return nullptr;
    auto [value, tmp] = it->second;
    for (usize i = temps_.size(); i-- > 0;)
        if (temps_[i] == tmp && !tmp->dtor_flag()) {
            objc_drop_temps(i, i + 1);
            objc_owned_.erase(it);
            return cast(value, e->ty, true);
        }
    return nullptr;
}

Expr* Parser::objc_retained(Expr* e, SrcLoc loc) {
    if (Expr* v = objc_take(e)) return v;
    if (objc_immortal(e)) return e;
    const ObjCType* o = objc_pointer(e->ty);
    return objc_rt(o && o->kind == ObjCType::Block ? "objc_retainBlock" : "objc_retain", e->ty, {e}, loc);
}

Expr* Parser::objc_autoreleased(Expr* e, SrcLoc loc) {
    if (Expr* v = objc_take(e)) return objc_rt("objc_autorelease", e->ty, {v}, loc);
    if (objc_immortal(e)) return e;
    const ObjCType* o = objc_pointer(e->ty);
    // Blocks may live on the stack. Copy before scheduling the release.
    if (o && o->kind == ObjCType::Block)
        return objc_rt("objc_autorelease", e->ty, {objc_rt("objc_retainBlock", e->ty, {e}, loc)}, loc);
    return objc_rt("objc_retainAutorelease", e->ty, {e}, loc);
}

Expr* Parser::objc_converted(Expr* e, Type* to) {
    if (e->kind == ExprKind::InitList)
        e = e->args().empty() ? int_lit(0, long_type, e->loc) : e->args()[0];
    e = rvalue(decay(e));
    if (const ObjCType* o = objc_pointer(to); o && o->kind != ObjCType::Block) e = objc_block_object(e, e->loc);
    check_qual_drop(e, to);
    check_implicit_conv(e, to);
    return convert_arg(e, to);
}

Expr* Parser::objc_store(Expr* l, Expr* r, SrcLoc loc) {
    u8 own = objc_lvalue_own(l);
    Type* t = objc_qualified(Types::unqual(l->ty), ObjCNone);
    r = objc_converted(r, t);
    if (l->kind == ExprKind::Var) l->var->written = true;
    if (own == ObjCWeak) {
        // The value can move a __block variable to the heap. Find its place after that.
        Var* value = new_temp(t, loc);
        Expr* set = assign(var_ref(value, loc), r);
        return comma(set, cast(objc_rt("objc_storeWeak", t, {addr_of(l), var_ref(value, loc)}, loc), t, true));
    }
    if (own != ObjCStrong) return assign(l, own == ObjCAutoreleasing ? objc_autoreleased(r, loc) : r);
    // Keep the new object before letting go of the old one: they may be equal.
    Var *fresh = new_temp(t, loc), *old = new_temp(t, loc);
    Expr* seq = assign(var_ref(fresh, loc), objc_retained(r, loc));
    auto place = [&] { return l; };
    if (l->kind != ExprKind::Var) {
        Var* at = new_temp(ptr(t), loc);
        // Computing the address can throw after we acquired the new +1.
        if (objc_protected_temps() && !unevaluated() && !is_pure(l)) {
            seq = objc_arm_temp(fresh, seq);
            objc_cleanups_[fresh] = ObjCStrong;
            temps_.push_back(fresh);
        }
        seq = comma(seq, assign(var_ref(at, loc), cast(addr_of(l), ptr(t), true)));
        l = nullptr;
        seq = comma(seq, assign(var_ref(old, loc), deref(var_ref(at, loc), loc)));
        seq = comma(seq, assign(deref(var_ref(at, loc), loc), var_ref(fresh, loc)));
        if (auto it = objc_temp_flags_.find(fresh); it != objc_temp_flags_.end())
            seq = comma(seq, assign(var_ref(it->second, loc), int_lit(0, int_type, loc)));
    } else {
        seq = comma(seq, assign(var_ref(old, loc), var_ref(place()->var, loc)));
        seq = comma(seq, assign(var_ref(l->var, loc), var_ref(fresh, loc)));
    }
    seq = comma(seq, objc_rt("objc_release", void_type, {var_ref(old, loc)}, loc));
    return comma(seq, un(ExprKind::Cast, t, var_ref(fresh, loc)));
}

bool Parser::objc_exchange_target(const Func* f) {
    return library_instance(f) && interner().name(f->inst_of->name) == "exchange" && !f->cls
        && f->ty->params.size() == 2 && f->ty->params[0]->kind == TypeKind::Ref
        && objc_retainable(f->ty->params[0]->base);
}

// The bundled template performs raw pointer moves. Bind both arguments
// before moving the old +1 out. A reference aliasing the slot then sees nil.
Expr* Parser::objc_exchange(Expr* place, Expr* value, SrcLoc loc) {
    if (!place->is_lvalue() || objc_ref(place) || objc_lvalue_own(place) != ObjCStrong)
        fatal(loc, "std::exchange requires a strong object variable");
    check_read_only(place);
    Type* t = Types::unqual(place->ty);
    Expr* seq = pin_address(place, t, loc);
    Var* old = new_temp(t, loc);
    if (objc_strong_field(value->ty) && (value->is_lvalue() || value->xvalue) && !objc_ref(value)) {
        bool move = value->xvalue && !obj_const(value);
        value->xvalue = false;
        seq = comma(seq, pin_address(value, Types::unqual(value->ty), loc));
        seq = comma(seq, assign(var_ref(old, loc), place));
        seq = comma(seq, assign(place, scalar_zero(t, loc)));
        seq = comma(seq, objc_copy_field(place, value, true, move, loc));
    } else {
        Var* fresh = new_temp(t, loc);
        seq = comma(seq, assign(var_ref(fresh, loc), objc_retained(objc_converted(value, t), loc)));
        seq = comma(seq, assign(var_ref(old, loc), place));
        seq = comma(seq, assign(place, var_ref(fresh, loc)));
    }
    return objc_own(comma(seq, var_ref(old, loc)), loc);
}

// A moved field transfers its +1. Clear the source before reading the old
// destination so self-move assignment keeps the reference alive.
Expr* Parser::objc_copy_field(Expr* dst, Expr* src, bool construct, bool move, SrcLoc loc) {
    if (!move) {
        if (!construct) return objc_store(dst, src, loc);
        return assign(dst, objc_retained(objc_converted(src, dst->ty), loc));
    }
    Type* t = Types::unqual(dst->ty);
    Var* value = new_temp(t, loc);
    Expr* seq = comma(assign(var_ref(value, loc), src), assign(src, scalar_zero(t, loc)));
    if (construct) return comma(seq, assign(dst, var_ref(value, loc)));
    Var* old = new_temp(t, loc);
    seq = comma(seq, assign(var_ref(old, loc), dst));
    seq = comma(seq, assign(dst, var_ref(value, loc)));
    return comma(seq, objc_drop(var_ref(old, loc), HeldStrong, loc));
}

// Ends the lifetime of a local, a temporary or an open scope.
Expr* Parser::objc_destroy(Var* v) {
    auto it = objc_cleanups_.find(v);
    if (it == objc_cleanups_.end()) return nullptr;
    SrcLoc loc = v->loc;
    Expr* e = nullptr;
    switch (it->second) {
        case objc_record_cleanup: e = objc_record_drop(var_ref(v, loc), loc); break;
        case objc_compound:
            e = comma(objc_record_drop(var_ref(v, loc), loc),
                      bin(ExprKind::Assign, v->ty, var_ref(v, loc), mk(ExprKind::InitList, v->ty, loc)));
            break;
        case objc_catch: e = objc_rt("objc_end_catch", void_type, {}, loc); break;
        case objc_cxx_catch: e = objc_rt("__cxa_end_catch", void_type, {}, loc); break;
        case ObjCWeak: e = objc_rt("objc_destroyWeak", void_type, {addr_of(var_ref(v, loc))}, loc); break;
        case objc_pool: e = objc_rt("objc_autoreleasePoolPop", void_type, {var_ref(v, loc)}, loc); break;
        case objc_lock:
            e = comma(cast(objc_rt("objc_sync_exit", int_type, {var_ref(v, loc)}, loc), void_type),
                      objc_rt("objc_release", void_type, {var_ref(v, loc)}, loc));
            break;
        case objc_literal:
            for (const auto& [field, held] : objc_block_fields_.at(v))
                if (held == HeldStrong || held == HeldWeak || held == HeldClass)
                    e = comma(e, objc_drop(objc_raw_field(var_ref(v, loc), v->ty->sd->fields[field]), held, loc));
            break;
        case objc_shared: {
            const ObjCShared b = objc_byref_info_.at(v);
            e = objc_block_dispose(var_ref(v, loc), 8, loc);
            // Moving the variable to the heap emptied this copy.
            if (b.held == HeldStrong || b.held == HeldWeak || b.held == HeldClass)
                e = comma(e, objc_drop(objc_raw_field(deref(var_ref(v, loc), loc), b.type->sd->fields[b.field]), b.held, loc));
            break;
        }
        default: e = objc_rt("objc_release", void_type, {var_ref(v, loc)}, loc);
    }
    if (auto flag = objc_temp_flags_.find(v); flag != objc_temp_flags_.end()) {
        Expr* clear = assign(var_ref(flag->second, loc), int_lit(0, int_type, loc));
        return if_flag(flag->second, comma(clear, e), loc);
    }
    return v->dtor_flag() ? if_flag(v->dtor_flag(), e, loc) : e;
}

void Parser::objc_live(Var* v, u8 kind, u32 at) {
    objc_cleanups_[v] = kind;
    live_.push_back({v, at, false, true});
}

// ---- Locals, parameters and results

bool Parser::objc_local(const LocalDeclarator& ld) {
    Type* ty = ld.ty;
    if (!lex_options.objc_arc || in_runtime() || in_pattern_ || !fn_) return false;
    if (ty->kind == TypeKind::Array && objc_retainable(ty->elem()))
        fatal(ld.loc, "a local array of objects is not supported with -fobjc-arc yet: mark the elements __unsafe_unretained");
    if (ty->kind == TypeKind::Array && ty->elem()->is_struct()) objc_check_fields(ty->elem(), ld.loc, false);
    if (ty->kind == TypeKind::Struct) objc_check_fields(ty, ld.loc);
    if (objc_record(ty)) {
        Var* v = ld.early ? ld.early : add_local(ld.name, ty, ld.loc);
        v->is_const = ld.c_const;
        Stmt* d = mk_stmt(StmtKind::Decl, ld.loc);
        d->var = v;
        Expr* init = ld.init ? check_init(ty, ld.init) : mk(ExprKind::InitList, ty, ld.loc);
        d->expr = objc_record_copy(var_ref(v, ld.loc), init, true, ld.loc);
        ld.group->list().push_back(d);
        objc_live(v, objc_record_cleanup, depth());
        return true;
    }
    if (!objc_retainable(ty)) return false;
    Expr* init = ld.paren ? ld.args.empty() ? nullptr : ld.args[0] : ld.init;
    u8 own = objc_type_own(ty);
    Type* plain = objc_qualified(Types::unqual(ty), ObjCNone);
    if (init) init = objc_converted(init, plain);
    Var* v = ld.early ? ld.early : add_local(ld.name, ty, ld.loc);
    Stmt* d = mk_stmt(StmtKind::Decl, ld.loc);
    d->var = v;
    Expr* nil = cast(int_lit(0, long_type, ld.loc), plain, true);
    // A block in the initializer can capture the variable, which is nil until then.
    if (ld.early && init) ld.group->list().push_back(expr_stmt(assign(var_ref(v, ld.loc), nil), ld.loc));
    if (own == ObjCWeak) {
        d->expr = init ? cast(objc_rt("objc_initWeak", plain, {addr_of(var_ref(v, ld.loc)), init}, ld.loc), void_type)
                       : assign(var_ref(v, ld.loc), nil);
        v->addr_taken = v->written = true;
    } else {
        Expr* value = !init ? nil : own == ObjCAutoreleasing ? objc_autoreleased(init, ld.loc) : objc_retained(init, ld.loc);
        d->expr = assign(var_ref(v, ld.loc), value);
    }
    ld.group->list().push_back(d);
    if (own != ObjCAutoreleasing) objc_live(v, own == ObjCWeak ? ObjCWeak : ObjCStrong, depth());
    return true;
}

// A C++ variable with static storage owns the object it starts with.
Expr* Parser::objc_static_init(Expr* init, Type* ty, SrcLoc loc) {
    if (!cxx() || in_runtime() || !fn_) return init;
    if (ty->kind == TypeKind::Array && objc_retainable(ty->elem())) {
        auto constant = [&](auto& self, const Expr* e) -> bool {
            return e->kind == ExprKind::InitList ? std::ranges::all_of(e->args(), [&](const Expr* x) { return self(self, x); }) : objc_immortal(e);
        };
        if (!constant(constant, init))
            fatal(loc, "a static array that starts with objects other than constants is not supported with -fobjc-arc yet: "
                  "use an Objective-C collection");
    }
    if (!objc_retainable(ty)) return init;
    if (objc_type_own(ty) > ObjCStrong) fatal(loc, "a static __weak or __autoreleasing variable with an initializer is not supported yet");
    init = objc_converted(init, objc_qualified(Types::unqual(ty), ObjCNone));
    return objc_retained(init, loc);
}

// The callee keeps its object arguments. Methods in the init family and
// ns_consumes_self own self; ns_consumed parameters arrive owned.
void Parser::objc_enter(u32 at, Vec<Stmt*>& pre) {
    if (!lex_options.objc_arc || !fn_ || in_runtime() || fn_->runtime) return;
    static const u32 self = interner().intern("self");
    u64 consumed = 0;
    // A block or lambda inside a method has its own parameters.
    const bool method = objc_method_ && objc_internal_.contains(fn_);
    if (method) consumed = objc_method_->consumed_params;
    else if (auto it = objc_consumed_fn_.find(fn_); it != objc_consumed_fn_.end()) consumed = it->second;
    for (usize i = fn_->hidden; i < fn_->params.size(); ++i) {
        Var* p = fn_->params[i];
        if (p->ty->kind == TypeKind::Ref && p->ty->copy_in) {
            objc_check_fields(p->ty->base, fn_->loc);
            if (objc_record(p->ty->base)) objc_live(p, objc_record_cleanup, at + 1);
        }
        bool receiver = method && p->name == self && i == fn_->hidden;
        usize k = method ? (i >= fn_->hidden + 2 ? i - fn_->hidden - 2 : ~usize(0)) : (i - fn_->hidden);
        if (k < 64 && ((consumed >> k) & 1) && objc_pointer(p->ty)) {
            objc_live(p, ObjCStrong, at + 1);
            continue;
        }
        if (!p->name || !objc_retainable(p->ty) || objc_type_own(p->ty) > ObjCStrong) continue;
        if (receiver && !objc_method_->consumes_self) continue;
        if (!receiver)
            pre.push_back(expr_stmt(cast(objc_rt("objc_retain", p->ty, {var_ref(p, p->loc)}, fn_->loc), void_type), fn_->loc));
        objc_live(p, ObjCStrong, at + 1);
    }
}

// The result is kept while the function cleans up, which can drain a pool or
// release the last other reference. `later` asks for an autorelease after that.
Expr* Parser::objc_returned(Expr* e, Type* to, bool& later, SrcLoc loc) {
    if (!lex_options.objc_arc && !in_runtime() && objc_pointer(e->ty)) {
        const Expr* x = e;
        while ((x->kind == ExprKind::Cast && x->a) || x->kind == ExprKind::Comma) x = x->kind == ExprKind::Comma ? x->b : x->a;
        if (x->kind == ExprKind::AddrOf && x->a->kind == ExprKind::Var && x->a->ty->is_struct() && !x->a->var->global
            && interner().name(x->a->ty->sd->name).starts_with("__objc_block."))
            fatal(loc, "returning a block that lives on the stack: copy it");
    }
    if (!lex_options.objc_arc || in_runtime() || !objc_retainable(to) || e->kind == ExprKind::InitList) return e;
    e = objc_converted(e, to);
    later = !objc_retaining_.contains(fn_) && !objc_immortal(e);
    return objc_retained(e, loc);
}

// Keeps the object that a call hands back until the full expression ends.
// Its callee, or a later step, may drop every other reference.
Expr* Parser::objc_claim(Expr* e, SrcLoc loc) {
    if (!lex_options.objc_arc || !fn_ || in_runtime() || unevaluated() || !objc_retainable(e->ty)) return e;
    return objc_own(objc_rt("objc_retainAutoreleasedReturnValue", e->ty, {e}, loc), loc);
}

// Library containers copy and destroy elements as plain pointers.
void Parser::objc_check_template(const TemplateDef* td, const Vec<TArg>& args) {
    if (!lex_options.objc_arc || !td->runtime || in_pattern_
        || none_of(args, [&](const TArg& a) { return a.ty && a.ty->kind == TypeKind::Ptr && objc_retainable(a.ty); })) return;
    // Traits, views and references only name their argument.
    static const StringSet names{"decay", "enable_if", "conditional", "common_type", "integral_constant", "hash", "less", "greater",
        "equal_to", "not_equal_to", "pointer_traits", "iterator_traits", "numeric_limits", "invoke_result", "result_of", "reference_wrapper",
        "tuple_size", "tuple_element", "span", "type_identity", "common_reference", "indirectly_readable_traits"};
    StringView n = interner().name(td->name);
    if (n.starts_with("is_") || n.starts_with("has_") || n.starts_with("remove_") || n.starts_with("add_") || n.starts_with("__") || names.contains(String(n)))
        return;
    fatal(peek().loc(), "an object in the C++ library class '{}' is not supported with -fobjc-arc yet: use an __unsafe_unretained element "
          "or an Objective-C collection", String(n));
}

// Header declarations can name unsupported fields. Diagnose their use here.
void Parser::objc_check_fields(const Type* t, SrcLoc loc, bool allow_record) {
    t = Types::unqual(const_cast<Type*>(t));
    if (!lex_options.objc_arc || t->kind != TypeKind::Struct || !t->sd || objc_types_.contains(t->sd) || in_runtime()) return;
    if (allow_record && objc_record(t)) return;
    for (const Field& f : t->sd->fields) {
        if (!f.arc_strong && objc_retainable(f.ty->elem()))
            fatal(loc, "'{}' holds an object in '{}': struct and C++ class fields are not supported with -fobjc-arc yet",
                  Types::display(const_cast<Type*>(t)), String(interner().name(f.name)));
        if (f.ty->elem() != t && f.ty->elem()->kind == TypeKind::Struct) objc_check_fields(f.ty->elem(), loc, false);
    }
}

Expr* Parser::objc_bridge(Expr* e, Type* to, u8 how, SrcLoc loc) {
    if (!lex_options.objc_arc || how == ObjCBridge) return finish_cast(to, e, loc);
    if (how == ObjCBridgeTransfer) return objc_own(finish_cast(to, e, loc), loc);
    e = rvalue(decay(e));
    if (!objc_pointer(e->ty)) fatal(loc, "__bridge_retained needs an object, not '{}'", Types::display(e->ty));
    return cast(objc_retained(e, loc), to, true);
}

// Passes a strong or weak variable to an autoreleasing out parameter through
// a temporary and stores the result when the call returns.
void Parser::objc_writeback(const ThinVec<Type*>& params, usize hidden, Vec<Expr*>& args, Expr*& pre, Expr*& post, SrcLoc loc) {
    if (!lex_options.objc_arc || in_runtime() || unevaluated()) return;
    for (usize i = 0; i < args.size(); ++i) {
        Type* p = i + hidden < params.size() ? params[i + hidden] : nullptr;
        const ObjCType* o = objc_pointer(p);
        if (!p || (o && o->kind != ObjCType::Block)) args[i] = objc_block_object(args[i], loc);
        if (!p || p->kind != TypeKind::Ptr || !p->base || objc_type_own(p->base) != ObjCAutoreleasing) continue;
        Expr* a = args[i];
        while (a->kind == ExprKind::Cast && a->a && a->a->ty->is_ptr()) a = a->a;
        if (!a->ty->is_ptr() || !objc_pointer(a->ty->base) || objc_type_own(a->ty->base) == ObjCAutoreleasing) continue;
        if (a->kind != ExprKind::AddrOf)
            fatal(loc, "pass the address of a variable to an __autoreleasing out parameter");
        Expr* x = a->a;
        u8 own = objc_lvalue_own(x);
        if (own != ObjCStrong && own != ObjCWeak) continue;
        Var* t = new_temp(objc_qualified(Types::unqual(x->ty), ObjCAutoreleasing), loc);
        Expr* now = own == ObjCWeak ? objc_rt("objc_loadWeak", t->ty, {addr_of(x)}, loc) : cast(x, t->ty, true);
        pre = comma(pre, assign(var_ref(t, loc), now));
        t->addr_taken = t->written = true;
        args[i] = cast(addr_of(var_ref(t, loc)), p, true);
        Expr* copy = arena().make<Expr>(*x);
        post = comma(post, cast(objc_store(copy, cast(var_ref(t, loc), objc_qualified(t->ty, ObjCNone), true), loc), void_type));
    }
}

Expr* Parser::objc_sequence(Expr* pre, Expr* value, Expr* post, SrcLoc loc) {
    if (post) {
        if (value->ty->kind == TypeKind::Void) value = comma(value, post);
        else {
            Var* t = new_temp(Types::unqual(value->ty), loc);
            Expr* set = value->ty->kind == TypeKind::Struct ? bin(ExprKind::Assign, t->ty, var_ref(t, loc), value) : assign(var_ref(t, loc), value);
            value = comma(comma(set, post), un(ExprKind::Cast, value->ty, var_ref(t, loc)));
        }
    }
    return pre ? comma(pre, value) : value;
}

// ---- Values with a separate read and write

const Parser::ObjCRef* Parser::objc_ref(const Expr* e) const {
    auto it = objc_refs_.find(e);
    return it == objc_refs_.end() ? nullptr : &it->second;
}

// A weak variable is read through the runtime, which returns nil once the
// object is gone.
Expr* Parser::objc_load(Expr* l, SrcLoc loc) {
    if (!lex_options.objc_arc || unevaluated() || in_runtime() || !fn_ || objc_type_own(l->ty) != ObjCWeak) return l;
    ObjCRef r;
    r.place = l, r.from = temps_.size();
    Type* t = objc_qualified(Types::unqual(l->ty), ObjCNone);
    Expr* e = objc_own(objc_rt("objc_loadWeakRetained", t, {addr_of(l)}, loc), loc);
    r.to = temps_.size();
    objc_refs_[e] = r;
    return e;
}

Expr* Parser::objc_ref_load(const ObjCRef& r, SrcLoc loc) {
    ObjCRef made = r;
    made.from = temps_.size();
    Vec<Expr*> args;
    if (r.key) args.push_back(r.key);
    Expr* e = objc_send(r.recv, r.what, r.self, r.cls, r.super, r.getter, std::move(args), loc);
    made.to = temps_.size();
    if (!made.ty) made.ty = objc_qualified(Types::unqual(e->ty), ObjCNone);
    if (objc_refs_.contains(e) || e->kind == ExprKind::Var) e = un(ExprKind::Cast, e->ty, e);
    objc_refs_[e] = made;
    return e;
}

Expr* Parser::objc_ref_store(const ObjCRef& r, Expr* value, SrcLoc loc) {
    if (!r.setter) fatal(loc, "assignment to a readonly property");
    ObjCMethod* m = objc_method_for(r.what, r.cls, r.setter, loc);
    if (!m) fatal(loc, "no setter '{}' for this property", String(interner().name(r.setter)));
    Type* t = r.ty;
    if (!t || r.key) {
        Vec<Type*> params, args;
        if (r.what.kind == ObjCType::Object || !r.what.protocols.empty()) objc_find(r.what, r.setter, r.cls, &params, &args);
        if (m->params.empty()) fatal(loc, "'{}' takes no value", String(interner().name(r.setter)));
        t = objc_qualified(Types::unqual(objc_value_type(objc_subst(m->params[0], params, args, r.self))), ObjCNone);
    }
    Var* v = new_temp(t, loc);
    Expr* set;
    if (value->kind == ExprKind::InitList) value = check_init(t, value);
    if (t->is_class() && cxx()) set = copy_into(var_ref(v, loc), value, loc, true), temp_dtor(v);
    else if (t->kind == TypeKind::Struct) set = assign(var_ref(v, loc), value);
    else set = assign(var_ref(v, loc), objc_converted(value, t));
    Vec<Expr*> args{var_ref(v, loc)};
    if (r.key) args.push_back(r.key);
    Expr* send = objc_send(r.recv, r.what, r.self, r.cls, r.super, r.setter, std::move(args), loc);
    return comma(comma(set, cast(send, void_type)), var_ref(v, loc));
}

Expr* Parser::objc_pin(ObjCRef& r, SrcLoc loc) {
    Expr* pre = nullptr;
    auto pin = [&](Expr*& e) {
        if (!e || e->kind == ExprKind::Var || e->kind == ExprKind::Int) return;
        Var* t = new_temp(Types::unqual(e->ty), loc);
        pre = comma(pre, assign(var_ref(t, loc), e));
        const Type* known = objc_class_value(e);
        e = var_ref(t, loc);
        if (known) objc_class_values_[e] = known;
    };
    pin(r.recv), pin(r.key);
    return pre;
}

// Assignment to an object, a property or an element. Null for ordinary values.
Expr* Parser::objc_assignment(Expr* l, SrcLoc loc) {
    if (in_pattern_) return nullptr;
    Tok k = peek().kind;
    if (const ObjCRef* found = objc_ref(l)) {
        ObjCRef r = *found;
        objc_drop_temps(r.from, r.to);
        if (k == Tok::Assign) {
            next();
            Expr* value = is(Tok::LBrace) && cxx() ? initializer() : assignment();
            return r.place ? objc_store(r.place, value, loc) : objc_ref_store(r, value, loc);
        }
        if (r.place) return nullptr;
        static constexpr ExprKind ops[] = {ExprKind::Add, ExprKind::Sub, ExprKind::Mul, ExprKind::Div, ExprKind::Rem,
                                           ExprKind::BitAnd, ExprKind::BitOr, ExprKind::BitXor, ExprKind::Shl, ExprKind::Shr};
        static constexpr Tok toks[] = {Tok::PlusEq, Tok::MinusEq, Tok::StarEq, Tok::SlashEq, Tok::PercentEq,
                                       Tok::AmpEq, Tok::PipeEq, Tok::CaretEq, Tok::ShlEq, Tok::ShrEq};
        usize n = usize(std::ranges::find(toks, k) - toks);
        if (n == std::size(toks)) return nullptr;
        next();
        Expr* pre = objc_pin(r, loc);
        Expr* old = objc_ref_load(r, loc);
        Expr* rhs = assignment();
        return comma(pre, objc_ref_store(r, binary(ops[n], old, rhs, loc), loc));
    }
    if (k != Tok::Assign || !lex_options.objc_arc || !objc_retainable(l->ty) || !l->is_lvalue()) return nullptr;
    static const u32 self = interner().intern("self");
    if (l->kind == ExprKind::Var && l->var->name == self && objc_method_ && !objc_method_->consumes_self)
        fatal(loc, "cannot assign to 'self' outside a method in the init family");
    objc_lvalue_own(l);
    if (l->kind == ExprKind::Member) {
        if (cxx()) check_read_only(l);
        else c_check_read_only(l, "assignment");
    }
    next();
    Expr* value = is(Tok::LBrace) && cxx() ? initializer() : assignment();
    return objc_store(l, value, loc);
}

Expr* Parser::objc_incdec(Expr* e, bool inc, bool post, SrcLoc loc) {
    const ObjCRef* found = objc_ref(e);
    if (!found || found->place) return nullptr;
    ObjCRef r = *found;
    objc_drop_temps(r.from, r.to);
    Expr* pre = objc_pin(r, loc);
    Expr* old = objc_ref_load(r, loc);
    Var* t = new_temp(r.ty ? r.ty : Types::unqual(old->ty), loc);
    pre = comma(pre, assign(var_ref(t, loc), old));
    Expr* next = binary(inc ? ExprKind::Add : ExprKind::Sub, var_ref(t, loc), int_lit(1, int_type, loc), loc);
    Expr* set = objc_ref_store(r, next, loc);
    return post ? comma(comma(pre, cast(set, void_type)), un(ExprKind::Cast, t->ty, var_ref(t, loc))) : comma(pre, set);
}

Expr* Parser::objc_address(Expr* e, SrcLoc loc) {
    const ObjCRef* r = objc_ref(e);
    if (!r) return e;
    if (!r->place) fatal(loc, "cannot take the address of a property");
    Expr* l = r->place;
    objc_drop_temps(r->from, r->to);
    return l;
}

// ---- Statements

// Each protected scope has a raw unwind pointer, its cleanup for propagation
// to the enclosing scope and, at the function boundary, a resume call. Keep
// this separate from the private C++ exception flag and type IDs.
Stmt* Parser::objc_region(Expr* cleanup, SrcLoc loc) {
    Override no_check(no_exc_check_, true);
    Stmt* s = mk_stmt(StmtKind::ObjCTry, loc);
    s->expr = var_ref(new_temp(ptr(void_type), loc), loc);
    s->init = expr_stmt(cleanup, loc);
    Expr* resume = parse_setup.itanium
        ? call(itanium_import("_Unwind_Resume", nullptr, void_type, {ptr(void_type)}), {s->expr}, loc)
        : objc_rt("_Unwind_Resume", void_type, {s->expr}, loc);
    s->init->body = expr_stmt(resume, loc);
    return s;
}

void Parser::objc_finish_cleanup(Stmt* block) {
    if (!objc_prologue_->empty())
        block->list().insert(block->list().begin(), objc_prologue_->begin(), objc_prologue_->end());
    // ELF noexcept frames use a single catch-all at the object boundary.
    if (parse_setup.itanium && (fn_->strict_noexcept || fn_->is_noexcept)) return;
    if (objc_cleanup_fn_ && parse_setup.native_cleanup && fn_->is_noexcept) fn_->strict_noexcept = true;
    if (!objc_cleanup_fn_ || (!objc_needs_cleanup_ && !fn_->strict_noexcept) || fn_->rare.get().objc_unwind) return;
    Override no_check(no_exc_check_, true);
    SrcLoc loc = fn_->loc;
    Stmt* scope = objc_region(nullptr, loc);
    if (fn_->strict_noexcept) {
        // A catch-all forces phase two even with no handler in the caller.
        Expr* begin = objc_rt(lex_options.objc ? "objc_begin_catch" : "__cxa_begin_catch", ptr(void_type), {scope->expr}, loc);
        Expr* stop = objc_rt(lex_options.objc ? "objc_terminate" : "_ZSt9terminatev", void_type, {}, loc);
        scope->init->body = expr_stmt(comma(begin, stop), loc);
    }
    fn_->rare.own().objc_unwind = scope;
}

Stmt* Parser::objc_try(SrcLoc loc, bool cpp) {
    if (try_fn_ == fn_) fatal(loc, "mixing C++ try and @try is not supported in a native object");
    if (!cpp) next();
    next();
    auto clause = [&](usize at, StringView name) {
        if (toks_[at].kind != Tok::At) return false;
        u32 word = objc_word(at + 1 - pos_);
        return word != objc_no_word && interner().name(word) == name;
    };
    if (!is(Tok::LBrace)) fatal(loc, "expected a block after try");
    bool finally = false;
    if (!cpp) {
        usize end = closer(pos_) + 1;
        if (!clause(end, "catch") && !clause(end, "finally")) fatal(loc, "@try needs @catch or @finally");
        while (clause(end, "catch") && toks_[end + 2].kind == Tok::LParen) {
            usize b = closer(end + 2) + 1;
            if (toks_[b].kind != Tok::LBrace) break;
            end = closer(b) + 1;
        }
        finally = clause(end, "finally");
    }
    Override active(objc_try_fn_, fn_);
    Stmt* outer = objc_region(exc_cleanup(), loc);
    Stmt* t = outer;
    Stmt* leave = nullptr;
    if (finally) {
        // The ordinary scope-exit machinery already covers return, break,
        // continue and goto. Fill its shared body after parsing the handlers.
        leave = mk_stmt(StmtKind::ObjCFinally, loc);
        leave->expr = outer->expr;
        push_scope();
        Var* marker = new_temp(int_type, loc);
        objc_exits_[marker] = leave;
        live_.push_back({marker, depth(), false, true});
        outer->body = t = objc_region(nullptr, loc);
    }
    {
        Override boundary(exc_boundary_, live_.size());
        t->body = block();
    }
    // Selector numbers are the one-based type table indices in the LSDA.
    // A catch body is itself a cleanup scope: a throw or rethrow must end
    // the current catch before reaching the next handler.
    auto handler = [&](Stmt* parent, AppleEH::Selector selector, Type* ty, u32 name, bool unwind) {
        Stmt* h = mk_stmt(StmtKind::Block, loc);
        h->expr = int_lit(selector, int_type, loc);
        parent->list().push_back(h);
        Stmt* guard;
        {
            Override no_check(no_exc_check_, true);
            Expr* end = objc_rt(cpp ? "__cxa_end_catch" : "objc_end_catch", void_type, {}, loc);
            guard = objc_region(comma(end, parent->init->expr), loc);
        }
        h->list().push_back(guard);
        Stmt* b = guard->body = mk_stmt(StmtKind::Block, loc);
        push_scope();
        objc_live(new_temp(int_type, loc), cpp ? objc_cxx_catch : objc_catch, depth());
        // Exclude the end-catch marker from per-call cleanup. The guard
        // handles it once, including calls inside an exceptional @finally.
        Override boundary(exc_boundary_, live_.size());
        Expr* obj = cpp ? objc_rt("__cxa_begin_catch", ptr(void_type), {parent->expr}, loc)
                        : objc_rt("objc_begin_catch", ty ? ty : objc_id(), {parent->expr}, loc);
        if (cpp && name) {
            // __cxa_begin_catch adjusts to the requested base. Both
            // reference forms share RTTI, but only one binds a const object.
            Var* v = add_local(name, ty, loc);
            if ((ty->pcv | ty->base->cv) & Type::cv_const) v->cv |= Var::obj_const;
            Stmt* decl = decl_stmt(v, loc);
            decl->expr = bin(ExprKind::Assign, ty, var_node(v, ty, loc), cast(obj, ptr(ty->base), true));
            b->list().push_back(decl);
        } else if (name) {
            Var* v = add_local(name, ty, loc);
            if (lex_options.objc_arc) obj = objc_retained(obj, loc);
            b->list().push_back(expr_stmt(assign(var_ref(v, loc), obj), loc));
            if (lex_options.objc_arc) objc_live(v, ObjCStrong, depth());
        } else b->list().push_back(expr_stmt(obj, loc));
        if (unwind) {
            b->list().push_back(leave->body);
            b->list().push_back(expr_stmt(objc_rt("objc_exception_rethrow", void_type, {}, loc), loc));
        } else {
            Override caught(objc_catch_fn_, cpp ? nullptr : fn_);
            b->list().push_back(cpp ? body_block() : block());
        }
        emit_destroys(depth() - 1, true, b->list());
        pop_scope();
    };
    AppleEH::Selector last = AppleEH::Cleanup;
    if (cpp && !is_ident(S_catch)) fatal(loc, "try needs a catch handler");
    while (cpp ? is_ident(S_catch) : clause(pos_, "catch")) {
        if (!cpp) next();
        next();
        expect(Tok::LParen);
        AppleEH::Selector selector = AppleEH::Any;
        Type* ty = nullptr;
        u32 name = 0;
        if (!accept(Tok::Ellipsis)) {
            DeclSpec ds = decl_spec();
            ty = declarator(ds, &name, nullptr);
            if (cpp) {
                if (ty->kind != TypeKind::Ref || ty->rref
                    || ((ty->pcv | ty->base->cv) & Type::cv_volatile)
                    || Types::unqual(ty->base) != sdk_class("exception"))
                    fatal(loc, "native C++ catch supports std::exception&, const std::exception& or ...");
                selector = AppleEH::StdException;
            } else {
                const ObjCType* o = objc_pointer(ty);
                if (!o || ty->kind != TypeKind::Ptr || !o->protocols.empty()
                    || (o->kind != ObjCType::Id && !(o->kind == ObjCType::Object && interner().name(o->cls->name) == "NSException")))
                    fatal(loc, "@catch supports NSException *, id or ... in a native object");
                if (o->own && o->own != ObjCStrong) fatal(loc, "unsupported ownership qualifier on @catch parameter");
                selector = o->kind == ObjCType::Id ? AppleEH::Id : AppleEH::NSException;
            }
        }
        expect(Tok::RParen);
        if (selector <= last) fatal(loc, "duplicate or unreachable {} handler", cpp ? "catch" : "@catch");
        last = selector;
        handler(t, selector, ty, name, false);
    }
    if (!finally) return t;
    live_.pop_back();
    pop_scope();
    if (!clause(pos_, "finally")) fatal(loc, "expected @finally");
    next(), next();
    {
        Override boundary(exc_boundary_, live_.size());
        // On the exceptional path the runtime has a different active catch.
        // Only a catch nested in the finally can safely use a bare rethrow.
        Override caught(objc_catch_fn_, nullptr);
        leave->body = block();
    }
    // The block can appear on multiple exits. Do not duplicate labels or
    // let a transfer out of a finally leave a pending catch on the stack.
    auto validate = [&](auto& self, Stmt* s, bool brk, bool cont) -> void {
        if (!s) return;
        StmtKind k = s->kind;
        if (k == StmtKind::Return || k == StmtKind::Goto || k == StmtKind::Label
            || (k == StmtKind::Break && brk) || (k == StmtKind::Continue && cont))
            fatal(s->loc, "unsupported control transfer in @finally");
        if (k == StmtKind::For || k == StmtKind::While || k == StmtKind::DoWhile) brk = cont = false;
        if (k == StmtKind::Switch) brk = false;
        self(self, s->body, brk, cont);
        self(self, s->else_stmt(), brk, cont);
        for (Stmt* item : s->clist()) self(self, item, brk, cont);
    };
    validate(validate, leave->body, true, true);
    handler(outer, AppleEH::Any, nullptr, 0, true);
    if (outer->init->expr->kind != ExprKind::Int) {
        Stmt* normal = objc_region(outer->init->expr, loc);
        normal->body = leave->body;
        leave->body = normal;
    }
    return block_of({outer, leave->body}, loc);
}

Stmt* Parser::objc_statement(SrcLoc loc) {
    if (is(Tok::KwFor)) return objc_for_in(loc);
    u32 word = objc_word(1);
    if (word == objc_no_word) return nullptr;
    StringView w = interner().name(word);
    if (w == "autoreleasepool" || w == "synchronized") {
        bool lock = w == "synchronized";
        next(), next();
        push_scope();
        Stmt* b = mk_stmt(StmtKind::Block, loc);
        Var* v = new_temp(lock ? objc_id() : ptr(void_type), loc);
        Expr* set;
        if (lock) {
            expect(Tok::LParen);
            usize mark = temps_.size();
            Expr* e = rvalue(decay(expression()));
            if (!objc_pointer(e->ty)) fatal(loc, "@synchronized needs an object, not '{}'", Types::display(e->ty));
            expect(Tok::RParen);
            set = assign(var_ref(v, loc), cast(objc_rt("objc_retain", objc_id(), {e}, loc), objc_id(), true));
            if (Expr* t = flush_temps(mark)) set = comma(set, t);
            set = comma(set, objc_rt("objc_sync_enter", int_type, {var_ref(v, loc)}, loc));
        } else set = assign(var_ref(v, loc), objc_rt("objc_autoreleasePoolPush", ptr(void_type), {}, loc));
        b->list().push_back(expr_stmt(set, loc));
        objc_live(v, lock ? objc_lock : objc_pool, depth());
        if (lock && objc_try_fn_ != fn_) {
            // Register only after sync_enter. The per-call cleanup captures
            // the lock and releases it before propagating to the caller.
            Override active(objc_try_fn_, fn_);
            Stmt* scope = objc_region(nullptr, loc);
            scope->body = block();
            b->list().push_back(scope);
        } else b->list().push_back(block());
        emit_destroys(depth() - 1, true, b->list());
        pop_scope();
        return b;
    }
    if (w == "throw") {
        if (try_fn_ == fn_) fatal(loc, "mixing C++ try and @throw is not supported in a native object");
        next(), next();
        if (accept(Tok::Semi)) {
            if (objc_catch_fn_ != fn_) fatal(loc, "'@throw;' needs an enclosing @catch");
            return expr_stmt(objc_rt("objc_exception_rethrow", void_type, {}, loc), loc);
        }
        bool standalone = objc_try_fn_ != fn_;
        Override active(objc_try_fn_, fn_);
        usize mark = temps_.size();
        Expr* e = rvalue(decay(expression()));
        expect(Tok::Semi);
        if (!objc_pointer(e->ty)) fatal(loc, "@throw needs an object, not '{}'", Types::display(e->ty));
        if (lex_options.objc_arc) e = objc_autoreleased(e, loc);
        Stmt* raise = expr_stmt(with_temps(mark, objc_rt("objc_exception_throw", void_type, {e}, loc)), loc);
        if (!standalone) return raise;
        Stmt* scope = objc_region(nullptr, loc);
        scope->body = raise;
        return scope;
    }
    if (w == "try") return objc_try(loc);
    if (w == "catch" || w == "finally") fatal(loc, "unexpected @{} without @try", w);
    return nullptr;
}

Stmt* Parser::objc_for_in(SrcLoc loc) {
    if (peek(1).kind != Tok::LParen) return nullptr;
    static const u32 in = interner().intern("in");
    usize at = 0;
    for (usize k = pos_ + 2, end = closer(pos_ + 1); k < end; ++k) {
        Tok t = toks_[k].kind;
        if (t == Tok::Semi || t == Tok::Assign || t == Tok::Colon) return nullptr;
        if (opens(t)) k = closer(k);
        else if (t == Tok::Ident && toks_[k].sym == in && k > pos_ + 2) {
            at = k;
            break;
        }
    }
    if (!at) return nullptr;
    next(), next();
    push_scope();
    u32 d0 = depth();
    Stmt* outer = mk_stmt(StmtKind::Block, loc);
    Var* item = nullptr;
    Expr* target = nullptr;
    if (starts_decl()) {
        DeclSpec ds = decl_spec();
        u32 name = 0;
        Type* t = declarator(ds, &name, nullptr);
        if (ds.is_auto) t = objc_id();
        if (!objc_pointer(t)) fatal(loc, "a fast enumeration variable must be an object, not '{}'", Types::display(t));
        item = add_local(name, objc_qualified(t, ObjCNone), loc);
    } else target = expression();
    if (pos_ != at) fatal(peek().loc(), "expected 'in'");
    next();
    usize mark = temps_.size();
    Expr* e = rvalue(decay(expression()));
    const ObjCType* o = objc_pointer(e->ty);
    if (!o) fatal(loc, "cannot enumerate '{}'", Types::display(e->ty));
    ObjCType what = *o;
    if (what.kind == ObjCType::Param || what.kind == ObjCType::Instance) what = *objc_pointer(objc_id());
    Type* ct = objc_qualified(Types::unqual(e->ty), ObjCNone);
    expect(Tok::RParen);
    Var* coll = new_temp(ct, loc);
    outer->list().push_back(expr_stmt(assign(var_ref(coll, loc), lex_options.objc_arc ? objc_retained(e, loc) : e), loc));
    if (Expr* t = flush_temps(mark)) outer->list().push_back(expr_stmt(t, loc));
    if (lex_options.objc_arc) objc_live(coll, ObjCStrong, depth());
    Type* st = Types::unqual(objc_named_type("NSFastEnumerationState"));
    constexpr i64 batch = 16;
    Var *state = new_temp(st, loc), *buf = new_temp(array(objc_id(), batch), loc);
    Var *n = new_temp(ulong_type, loc), *i = new_temp(ulong_type, loc), *seen = new_temp(ulong_type, loc);
    auto field = [&](StringView name) {
        u32 off = 0;
        const Field* f = find_field(st, interner().intern(name), &off);
        if (!f) fatal(loc, "NSFastEnumerationState has no '{}'", String(name));
        return member(var_ref(state, loc), *f, off);
    };
    // Sending needs zeroed state. The callee owns every field afterwards.
    for (u32 off = 0; off < st->size; off += 8)
        outer->list().push_back(expr_stmt(assign(index(cast(addr_of(var_ref(state, loc)), ptr(long_type), true),
                                                       int_lit(off / 8, long_type, loc), loc), int_lit(0, long_type, loc)), loc));
    static const u32 sel = interner().intern("countByEnumeratingWithState:objects:count:");
    auto fetch = [&] {
        ObjCType any = *objc_pointer(objc_id());
        Vec<Expr*> args{addr_of(var_ref(state, loc)), cast(addr_of(var_ref(buf, loc)), ptr(objc_qualified(objc_id(), ObjCUnretained)), true),
                        int_lit(batch, ulong_type, loc)};
        Expr* r = objc_send(var_ref(coll, loc), objc_method_for(what, false, sel, loc) ? what : any, ct, false, false, sel, std::move(args), loc);
        return comma(assign(var_ref(n, loc), r), assign(var_ref(i, loc), int_lit(0, ulong_type, loc)));
    };
    auto mutations = [&] { return deref(field("mutationsPtr"), loc); };
    outer->list().push_back(expr_stmt(fetch(), loc));
    Stmt* first = mk_stmt(StmtKind::If, loc);
    first->expr = condition(var_ref(n, loc));
    first->body = expr_stmt(assign(var_ref(seen, loc), mutations()), loc);
    outer->list().push_back(first);
    Stmt* s = mk_stmt(StmtKind::For, loc);
    Expr* more = binary(ExprKind::Ne, comma(fetch(), var_ref(n, loc)), int_lit(0, ulong_type, loc), loc);
    s->expr = condition(binary(ExprKind::LogOr, binary(ExprKind::Lt, var_ref(i, loc), var_ref(n, loc), loc),
                               binary(ExprKind::LogAnd, binary(ExprKind::Ne, var_ref(n, loc), int_lit(0, ulong_type, loc), loc), more, loc), loc));
    s->step = finish_incdec(var_ref(i, loc), true, false, loc);
    Stmt* body = mk_stmt(StmtKind::Block, loc);
    Stmt* check = mk_stmt(StmtKind::If, loc);
    check->expr = condition(binary(ExprKind::Ne, mutations(), var_ref(seen, loc), loc));
    check->body = expr_stmt(objc_rt("objc_enumerationMutation", void_type, {var_ref(coll, loc)}, loc), loc);
    body->list().push_back(check);
    Expr* value = index(field("itemsPtr"), var_ref(i, loc), loc);
    if (item) body->list().push_back(expr_stmt(assign(var_ref(item, loc), cast(value, item->ty, true)), loc));
    else {
        Expr* v = cast(value, objc_qualified(Types::unqual(target->ty), ObjCNone), true);
        Expr* set = lex_options.objc_arc && target->is_lvalue() ? objc_store(target, v, loc) : assign(target, v);
        body->list().push_back(expr_stmt(set, loc));
    }
    break_depth_.push_back(d0), cont_depth_.push_back(d0);
    body->list().push_back(cond_body());
    break_depth_.pop_back(), cont_depth_.pop_back();
    s->body = body;
    outer->list().push_back(s);
    emit_destroys(depth() - 1, true, outer->list());
    pop_scope();
    return outer;
}

}
}
