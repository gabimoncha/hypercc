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
// default of a variable, so it stays visible only behind another pointer.
Type* Parser::objc_applied(Type* t) {
    if (!objc_pointer(t)) return t;
    u8 own = exchange(objc_pending_, 0);
    bool implied = own == ObjCStrong && !is(Tok::Star) && objc_pointer(t)->kind != ObjCType::Class;
    return objc_qualified(t, implied ? u8(ObjCNone) : own);
}

bool Parser::objc_retainable(const Type* t) {
    const ObjCType* o = lex_options.objc_arc ? objc_pointer(t) : nullptr;
    // A class object is only kept where the source or a property asks for it.
    return o && o->own != ObjCUnretained && (o->own || o->kind != ObjCType::Class);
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
    return o && !o->own && o->kind != ObjCType::Class ? ptr(objc_qualified(t->base, ObjCAutoreleasing)) : t;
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
    Expr* r = comma(assign(var_ref(t, loc), e), un(ExprKind::Cast, t->ty, var_ref(t, loc)));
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
        seq = comma(seq, assign(var_ref(at, loc), cast(addr_of(l), ptr(t), true)));
        l = nullptr;
        seq = comma(seq, assign(var_ref(old, loc), deref(var_ref(at, loc), loc)));
        seq = comma(seq, assign(deref(var_ref(at, loc), loc), var_ref(fresh, loc)));
    } else {
        seq = comma(seq, assign(var_ref(old, loc), var_ref(place()->var, loc)));
        seq = comma(seq, assign(var_ref(l->var, loc), var_ref(fresh, loc)));
    }
    seq = comma(seq, objc_rt("objc_release", void_type, {var_ref(old, loc)}, loc));
    return comma(seq, un(ExprKind::Cast, t, var_ref(fresh, loc)));
}

// Ends the lifetime of a local, a temporary or an open scope.
Expr* Parser::objc_destroy(Var* v) {
    auto it = objc_cleanups_.find(v);
    if (it == objc_cleanups_.end()) return nullptr;
    SrcLoc loc = v->loc;
    Expr* e = nullptr;
    switch (it->second) {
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
    if (ty->kind == TypeKind::Struct) objc_check_fields(ty, ld.loc);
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
        if (p->ty->kind == TypeKind::Ref && p->ty->copy_in) objc_check_fields(p->ty->base, fn_->loc);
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

// Fields of C++ classes need generated copies and destructors that do not exist yet.
void Parser::objc_check_fields(const Type* t, SrcLoc loc) {
    t = Types::unqual(const_cast<Type*>(t));
    if (!lex_options.objc_arc || t->kind != TypeKind::Struct || !t->sd || objc_types_.contains(t->sd) || in_runtime()) return;
    for (const Field& f : t->sd->fields) {
        if (objc_retainable(f.ty->elem()))
            fatal(loc, "'{}' holds an object in '{}': struct and C++ class fields are not supported with -fobjc-arc yet",
                  Types::display(const_cast<Type*>(t)), String(interner().name(f.name)));
        if (f.ty->elem() != t && f.ty->elem()->kind == TypeKind::Struct) objc_check_fields(f.ty->elem(), loc);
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

// @autoreleasepool, @synchronized, @throw and fast enumeration.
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
        b->list().push_back(block());
        emit_destroys(depth() - 1, true, b->list());
        pop_scope();
        return b;
    }
    if (w == "throw") {
        next(), next();
        if (is(Tok::Semi)) fatal(loc, "'@throw;' needs @catch, which is not supported yet");
        Expr* e = rvalue(decay(expression()));
        expect(Tok::Semi);
        if (!objc_pointer(e->ty)) fatal(loc, "@throw needs an object, not '{}'", Types::display(e->ty));
        if (lex_options.objc_arc) e = objc_autoreleased(e, loc);
        return expr_stmt(objc_rt("objc_exception_throw", void_type, {e}, loc), loc);
    }
    if (w == "try") fatal(loc, "'@try' is not supported yet: a native object has no unwind tables");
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
