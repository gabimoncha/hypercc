// MIT License, see LICENSE
// Objective-C classes, blocks and reference counting.
#pragma once

#include "front/parser_impl.h"

namespace Ftl {
namespace {

// `[x]`, `[=]`, `[&x, y]` and `[]` open a lambda. Anything else is a message.
bool Parser::lambda_ahead() const {
    usize k = 1;
    if (peek(k).kind == Tok::RBrack || peek(k).kind == Tok::Assign) return true;
    if (peek(k).kind == Tok::Amp) return true;
    if (peek(k).kind == Tok::Star && peek(k + 1).kind == Tok::Ident && peek(k + 1).sym == S_this) return true;
    if (peek(k).kind != Tok::Ident) return false;
    Tok after = peek(k + 1).kind;
    return after == Tok::RBrack || after == Tok::Comma || after == Tok::Assign || after == Tok::Ellipsis;
}

// ---- Instance variables

const ObjCIvar* Parser::objc_find_ivar(const ObjCClass* c, u32 name, const ObjCClass** owner) const {
    for (int n = 0; c && n < 256; c = c->super, ++n)
        for (const ObjCIvar& v : c->ivars)
            if (v.name == name) return *owner = c, &v;
    return nullptr;
}

// Offsets start where the visible superclass ends. The runtime slides them
// when the real superclass is larger.
void Parser::objc_layout(ObjCClass* c) {
    if (c->laid) return;
    u32 at = 0, bits = 0;
    if (c->super) objc_layout(c->super), at = c->super->instance_size;
    c->instance_start = at;
    bool first = true;
    for (ObjCIvar& v : c->ivars) {
        complete_lazy(v.ty);
        if (!v.ty->size && !(v.ty->kind == TypeKind::Struct && v.ty->sd && v.ty->sd->complete))
            fatal(v.loc, "instance variable '{}' has incomplete type '{}'", String(interner().name(v.name)), Types::display(v.ty));
        if (v.bitfield) {
            u32 unit = v.ty->size * 8, pos = at * 8 - (bits ? 8 - bits : 0);
            if (!v.bit_width || pos / unit != (pos + v.bit_width - 1) / unit) pos = (pos + unit - 1) / unit * unit;
            v.offset = pos / unit * v.ty->size, v.bit_offset = u8(pos % unit);
            pos += v.bit_width;
            at = (pos + 7) / 8, bits = pos % 8;
        } else {
            at = (at + v.ty->align - 1) & ~(v.ty->align - 1), bits = 0;
            v.offset = at, at += v.ty->size;
        }
        if (exchange(first, false)) c->instance_start = v.offset;
    }
    c->instance_size = at, c->laid = true;
}

Var* Parser::objc_ivar_offset(const ObjCClass* c, const ObjCIvar& v) {
    return objc_extern("OBJC_IVAR_$_" + String(interner().name(c->name)) + "." + String(interner().name(v.name)));
}

Expr* Parser::objc_ivar(Expr* obj, const ObjCClass* c, const ObjCIvar& v, SrcLoc loc) {
    Expr* off = deref(cast(addr_of(var_ref(objc_ivar_offset(c, v), loc)), ptr(int_type), true), loc);
    Expr* at = binary(ExprKind::Add, cast(cast(obj, ptr(void_type), true), long_type, true), cast(off, long_type), loc);
    if (!v.bitfield) return objc_load(deref(cast(at, ptr(v.ty), true), loc), loc);
    StructDef* sd = arena().make<StructDef>();
    sd->name = interner().intern("__objc_bits"), sd->complete = true;
    Type* st = arena().make<Type>();
    st->kind = TypeKind::Struct, st->sd = sd, st->size = v.ty->size, st->align = v.ty->align;
    Field f(v.name, v.ty, 0);
    f.bit_width = v.bit_width, f.bit_offset = v.bit_offset;
    sd->fields.push_back(f);
    return member(deref(cast(at, ptr(st), true), loc), sd->fields.back(), 0);
}

Expr* Parser::objc_self(SrcLoc loc) {
    static const u32 self = interner().intern("self");
    const Entry* e = lookup(self);
    if (!objc_method_ || !e || e->kind != EntryKind::Var) fatal(loc, "'self' is only available in a method");
    return var_value(static_cast<Var*>(e->p), loc);
}

// An instance variable or a class property named without a receiver.
Expr* Parser::objc_ident() {
    if (in_runtime() || peek(1).kind == Tok::ColonColon) return nullptr;
    u32 sym = peek().sym;
    SrcLoc loc = peek().loc();
    const Entry* e = lookup(sym);
    if (peek(1).kind == Tok::Dot && e && e->kind == EntryKind::Type) {
        const ObjCType* o = objc_info(static_cast<Type*>(e->p));
        if (!o || o->kind != ObjCType::Object) return nullptr;
        next();
        Expr* c = objc_class_ref(o->cls, loc);
        objc_class_values_[c] = o->cls->ty;
        return objc_postfix(c, loc);
    }
    static const u32 super = interner().intern("super");
    if (sym == super && !e && objc_method_ && peek(1).kind == Tok::Dot) {
        next(), next();
        return objc_dot(nullptr, loc);
    }
    if (!objc_method_ || objc_method_->is_class || (e && e->depth)) return nullptr;
    const ObjCClass* owner = nullptr;
    const ObjCIvar* v = objc_find_ivar(objc_impl_, sym, &owner);
    if (!v) return nullptr;
    next();
    return objc_ivar(objc_self(loc), owner, *v, loc);
}

// ---- Properties and subscripts

ObjCProperty* Parser::objc_find_property(const ObjCType& what, u32 name, bool cls) {
    auto in = [&](auto& self, ObjCClass* c, int left) -> ObjCProperty* {
        if (!c || !left) return nullptr;
        for (ObjCProperty* p : c->properties)
            if (p->name == name && p->is_class == cls) return p;
        for (ObjCClass* q : c->protocols)
            if (ObjCProperty* p = self(self, q, left - 1)) return p;
        return nullptr;
    };
    for (ObjCClass* q : what.protocols)
        if (ObjCProperty* p = in(in, q, 64)) return p;
    for (ObjCClass* c = what.cls; c; c = c->super)
        if (ObjCProperty* p = in(in, c, 64)) return p;
    return nullptr;
}

ObjCMethod* Parser::objc_method_for(const ObjCType& what, bool cls, u32 sel, SrcLoc loc) {
    ObjCMethod* m = what.kind == ObjCType::Object || !what.protocols.empty() ? objc_find(what, sel, cls, nullptr, nullptr) : nullptr;
    return m || what.kind == ObjCType::Object ? m : objc_find_any(sel, cls, loc);
}

// Resolves who receives a message. `self` in a class method names the class.
void Parser::objc_receiver(Expr*& recv, ObjCType& what, Type*& self, bool& cls, SrcLoc loc) {
    static const u32 sym_self = interner().intern("self");
    const ObjCType* r = objc_pointer(recv->ty);
    if (!r && recv->kind == ExprKind::Int && !recv->ival && (recv->ty->nullp || recv->ty->is_ptr()))
        recv = cast(recv, objc_id(), true), r = objc_pointer(recv->ty);
    if (!r) fatal(loc, "'{}' cannot receive an Objective-C message", Types::display(recv->ty));
    what = *r, self = objc_qualified(Types::unqual(recv->ty), ObjCNone);
    if (r->kind == ObjCType::Param) {
        self = r->bound ? r->bound : objc_id();
        what = *objc_pointer(self);
    }
    if (what.kind != ObjCType::Class) return;
    cls = true;
    // An instance of an unknown class is an id.
    self = objc_id();
    const Type* c = objc_class_value(recv);
    if (!c && recv->kind == ExprKind::Var && recv->var->name == sym_self && objc_method_ && objc_method_->is_class) c = objc_impl_->ty;
    if (c) what.kind = ObjCType::Object, what.cls = objc_info(c)->cls, self = ptr(const_cast<Type*>(c));
}

// `recv.name`, with the dot already consumed. A null receiver is super.
Expr* Parser::objc_dot(Expr* recv, SrcLoc loc) {
    ObjCRef r;
    r.recv = recv, r.from = temps_.size();
    if (recv) objc_receiver(r.recv, r.what, r.self, r.cls, loc);
    else {
        r.super = true, r.cls = objc_method_->is_class;
        r.what.kind = ObjCType::Object, r.what.cls = objc_impl_->super, r.self = ptr(objc_impl_->ty);
        if (!r.what.cls) fatal(loc, "'{}' has no superclass", String(interner().name(objc_impl_->name)));
    }
    u32 name = objc_word(0);
    if (name == objc_no_word) fatal(peek().loc(), "expected a property name");
    next();
    if (const ObjCProperty* p = objc_find_property(r.what, name, r.cls)) {
        r.getter = p->getter;
        // A category or class extension can add a setter to a readonly property.
        if (!p->readonly || objc_method_for(r.what, r.cls, p->setter, loc)) r.setter = p->setter;
        Vec<Type*> params, args;
        objc_find(r.what, p->getter, r.cls, &params, &args);
        r.ty = objc_qualified(Types::unqual(objc_subst(p->ty, params, args, r.self)), ObjCNone);
    } else {
        String s(interner().name(name));
        r.getter = name;
        if (s[0] >= 'a' && s[0] <= 'z') s[0] = char(s[0] - 32);
        r.setter = interner().intern("set" + s + ":");
        ObjCMethod* get = objc_method_for(r.what, r.cls, r.getter, loc);
        ObjCMethod* set = r.what.kind == ObjCType::Object || !r.what.protocols.empty() ? objc_method_for(r.what, r.cls, r.setter, loc) : nullptr;
        if (!set) r.setter = 0;
        if (!get || !get->params.empty()) {
            if (!set || !is(Tok::Assign))
                fatal(loc, "no property '{}' on '{}'", String(interner().name(name)),
                      r.what.cls ? String(interner().name(r.what.cls->name)) : Types::display(r.self));
            Expr* e = un(ExprKind::Cast, void_type, int_lit(0, int_type, loc));
            r.to = r.from;
            objc_refs_[e] = r;
            return e;
        }
    }
    return objc_ref_load(r, loc);
}

Expr* Parser::objc_postfix(Expr* e, SrcLoc loc) {
    if (accept(Tok::Dot)) return objc_dot(e, loc);
    const ObjCType* o = objc_pointer(e->ty);
    if (accept(Tok::Arrow)) {
        u32 name = expect(Tok::Ident).sym;
        const ObjCClass* owner = nullptr;
        const ObjCIvar* v = o->kind == ObjCType::Object ? objc_find_ivar(o->cls, name, &owner) : nullptr;
        if (!v) fatal(loc, "'{}' has no instance variable '{}'", Types::display(e->ty), String(interner().name(name)));
        return objc_ivar(e, owner, *v, loc);
    }
    expect(Tok::LBrack);
    Override gt(no_gt_, false);
    Expr* key = rvalue(decay(expression()));
    expect(Tok::RBrack);
    bool keyed = objc_pointer(key->ty) != nullptr;
    if (!keyed && !key->ty->is_integer() && !key->ty->is_enum)
        fatal(loc, "an object cannot be indexed by '{}'", Types::display(key->ty));
    ObjCRef r;
    r.recv = e, r.key = key, r.from = temps_.size();
    objc_receiver(r.recv, r.what, r.self, r.cls, loc);
    r.getter = interner().intern(keyed ? "objectForKeyedSubscript:" : "objectAtIndexedSubscript:");
    r.setter = interner().intern(keyed ? "setObject:forKeyedSubscript:" : "setObject:atIndexedSubscript:");
    return objc_ref_load(r, loc);
}

// ---- Implementations

// Method signatures, @synthesize and @dynamic apply to the whole
// implementation, whatever their order in the file.
void Parser::objc_scan_implementation(UnorderedSet<u64>& defined, UnorderedSet<u32>& dynamic, Vec<Pair<u32, u32>>& named) {
    usize save = pos_;
    for (usize k = pos_; toks_[k].kind != Tok::Eof;) {
        const Token& t = toks_[k];
        if (t.kind == Tok::At) {
            pos_ = k;
            u32 word = objc_word(1);
            StringView w = word == objc_no_word ? StringView() : interner().name(word);
            if (w == "end") break;
            k += 2;
            if (w != "synthesize" && w != "dynamic") continue;
            for (; toks_[k].kind == Tok::Ident || toks_[k].kind == Tok::Comma; ++k) {
                if (toks_[k].kind == Tok::Comma) continue;
                u32 name = toks_[k].sym;
                if (w == "dynamic") dynamic.insert(name);
                else if (toks_[k + 1].kind == Tok::Assign && toks_[k + 2].kind == Tok::Ident) named.push_back({name, toks_[k + 2].sym}), k += 2;
                else named.push_back({name, name});
            }
            continue;
        }
        Tok before = toks_[k - 1].kind;
        if ((t.kind == Tok::Minus || t.kind == Tok::Plus)
            && (before == Tok::Semi || before == Tok::RBrace || before == Tok::LazyBody || k == save
                || (k > 1 && before == Tok::Ident && toks_[k - 2].kind != Tok::Semi) || before == Tok::RParen)) {
            pos_ = k;
            ObjCMethod* m = nullptr;
            if (softly([&] { return m = objc_method_decl(peek().kind == Tok::Plus), true; }, true) && m) {
                defined.insert(ObjCClass::key(m->sel, m->is_class));
                if (!objc_impl_->methods.contains(ObjCClass::key(m->sel, m->is_class))) {
                    ObjCType what;
                    what.kind = ObjCType::Object, what.cls = objc_impl_;
                    if (ObjCMethod* up = objc_find(what, m->sel, m->is_class, nullptr, nullptr); up && up->is_class == m->is_class) m->ret = m->ret == objc_id() ? up->ret : m->ret;
                    objc_add_method(objc_impl_, m);
                }
            }
            k = max(k + 1, pos_);
            continue;
        }
        k = opens(t.kind) ? closer(k) + 1 : k + 1;
    }
    pos_ = save;
}

void Parser::objc_implementation() {
    SrcLoc loc = peek().loc();
    if (objc_impl_) fatal(loc, "missing '@end' before '@implementation'");
    next(), next();
    u32 name = expect(Tok::Ident).sym;
    ObjCClass* c = objc_class_named(name, false);
    if (!c || !c->defined) fatal(loc, "'{}' has no interface", String(interner().name(name)));
    objc_impl_ = c;
    objc_code_ = {};
    objc_code_.loc = loc;
    if (accept(Tok::LParen)) {
        objc_code_.category = expect(Tok::Ident).sym;
        expect(Tok::RParen);
    } else {
        if (accept(Tok::Colon)) expect(Tok::Ident);
        if (is(Tok::Lt)) skip_angles();
        if (c->implemented) fatal(loc, "'{}' is already implemented", String(interner().name(name)));
        if (is(Tok::LBrace)) objc_ivar_block(c, true);
    }
    UnorderedSet<u64> defined;
    UnorderedSet<u32> dynamic;
    Vec<Pair<u32, u32>> named;
    objc_scan_implementation(defined, dynamic, named);
    if (objc_code_.category) {
        if (!named.empty()) fatal(loc, "@synthesize is not allowed in a category");
        return;
    }
    c->implemented = true;
    // Decide which accessors to write and add the storage they need.
    Vec<ObjCIvar> made;
    auto storage = [&](u32 name) -> const u32* {
        for (const auto& [n, ivar] : named)
            if (n == name) return &ivar;
        return nullptr;
    };
    auto plan = [&](ObjCProperty* p) {
        const u32* asked = storage(p->name);
        if (p->is_class || dynamic.contains(p->name)) return;
        bool get = !defined.contains(ObjCClass::key(p->getter, false)), set = !p->readonly && !defined.contains(ObjCClass::key(p->setter, false));
        if (!asked) {
            if (!get && !set) return;
            // A superclass implements its own properties, but not those of a category.
            for (ObjCClass* s = c->super; s; s = s->super)
                if (any_of(s->properties, [&](ObjCProperty* q) { return q->name == p->name && !q->is_class && !q->category; })) return;
        }
        u32 ivar = asked ? *asked : interner().intern("_" + String(interner().name(p->name)));
        p->ivar = ivar, p->make_getter = get, p->make_setter = set;
        const ObjCClass* owner = nullptr;
        if (const ObjCIvar* v = objc_find_ivar(c, ivar, &owner)) {
            if (type_key(objc_qualified(v->ty, ObjCNone)) != type_key(objc_qualified(p->ty, ObjCNone)) && !objc_convertible(v->ty, p->ty))
                fatal(p->loc, "property '{}' and its instance variable have different types", String(interner().name(p->name)));
            return;
        }
        if (any_of(made, [&](const ObjCIvar& v) { return v.name == ivar; })) return;
        if (p->own == ObjCProperty::Weak && !lex_options.objc_arc) fatal(p->loc, "a synthesized weak property requires -fobjc-arc");
        ObjCIvar v;
        v.name = ivar, v.own = p->own, v.hidden = true, v.loc = p->loc;
        v.ty = !objc_pointer(p->ty) ? p->ty : objc_qualified(p->ty, p->own == ObjCProperty::Weak ? ObjCWeak
            : p->own == ObjCProperty::Assign ? ObjCUnretained : objc_pointer(p->ty)->kind == ObjCType::Class ? ObjCStrong : ObjCNone);
        made.push_back(v);
    };
    Vec<ObjCProperty*> all = c->properties;
    for (const auto& [n, ivar] : named)
        if (none_of(all, [&](ObjCProperty* p) { return p->name == n && !p->is_class; })) {
            ObjCType what;
            what.kind = ObjCType::Object, what.cls = c;
            ObjCProperty* p = objc_find_property(what, n, false);
            if (!p) fatal(loc, "@synthesize names no property '{}'", String(interner().name(n)));
            p = arena().make<ObjCProperty>(*p);
            objc_code_.adopted.push_back(p), all.push_back(p);
        }
    // Small storage comes first. Named storage leads within its size.
    for (const auto& [n, ivar] : named)
        for (ObjCProperty* p : all)
            if (p->name == n) plan(p);
    for (ObjCProperty* p : all) {
        p->dynamic = dynamic.contains(p->name);
        if (!p->category && !storage(p->name)) plan(p);
    }
    std::ranges::stable_sort(made, [](const ObjCIvar& a, const ObjCIvar& b) { return a.ty->size < b.ty->size; });
    c->ivars.insert(c->ivars.end(), made.begin(), made.end());
    for (ObjCIvar& v : c->ivars)
        if (v.ty->elem()->kind == TypeKind::Struct) objc_check_fields(v.ty->elem(), v.loc.line ? v.loc : loc, false);
    objc_code_.properties = std::move(all);
    objc_layout(c);
}

void Parser::objc_synthesize(bool) {
    next(), next();
    while (!accept(Tok::Semi)) {
        if (is(Tok::Eof)) fatal(peek().loc(), "expected ';'");
        next();
    }
}

Func* Parser::objc_method_func(const ObjCMethod* m, Vec<Var*>& params) {
    Type* self = m->is_class ? Types::unqual(objc_named_type("Class")) : ptr(objc_impl_->ty);
    ThinVec<Type*> ps{self, Types::unqual(objc_named_type("SEL"))};
    params.push_back(new_var(interner().intern("self"), ps[0]));
    params.push_back(new_var(interner().intern("_cmd"), ps[1]));
    for (usize i = 0; i < m->params.size(); ++i) {
        Type* t = objc_param_type(objc_subst(m->params[i], {}, {}, ptr(objc_impl_->ty)));
        if (t->kind == TypeKind::Struct) t = objc_by_value(t);
        ps.push_back(t);
        params.push_back(new_var(m->names[i], t));
    }
    Type* ret = objc_subst(m->ret, {}, {}, ptr(objc_impl_->ty));
    Type* ft = func(ret, std::move(ps), m->variadic);
    Func* f = arena().make<Func>();
    String shown = String(m->is_class ? "+[" : "-[") + String(interner().name(objc_impl_->name));
    if (objc_code_.category) shown += "(" + String(interner().name(objc_code_.category)) + ")";
    f->name = interner().intern(shown + " " + String(interner().name(m->sel)) + "]");
    f->attrs |= FnAttr::Internal;
    f->loc = f->def_loc = m->loc;
    f->hidden = ret->is_aggregate() ? 1 : 0;
    if (f->hidden) add_sret_param(ft, params, ft);
    f->ty = ft;
    if (cxx()) f->constexpr_kind = 1;
    prog_.funcs.push_back(f);
    if (m->retained) objc_retaining_.insert(f);
    objc_internal_.insert(f);
    return f;
}

void Parser::objc_method_body() {
    ObjCMethod* m = objc_method_decl(is(Tok::Plus));
    accept(Tok::Semi);
    u64 key = ObjCClass::key(m->sel, m->is_class);
    if (any_of(objc_code_.bodies, [&](const auto& d) { return ObjCClass::key(d.first->sel, d.first->is_class) == key; }))
        fatal(m->loc, "duplicate method '{}'", String(interner().name(m->sel)));
    if (auto it = objc_impl_->methods.find(key); it != objc_impl_->methods.end()) {
        const ObjCMethod* d = it->second;
        if (native_key(objc_method_sig(d)) != native_key(objc_method_sig(m)))
            fatal(m->loc, "'{}' does not match its declaration", String(interner().name(m->sel)));
        if (lex_options.objc_arc && ((m->consumed_params && m->consumed_params != d->consumed_params)
                                     || (m->explicit_consumes_self && !d->consumes_self)
                                     || (m->explicit_family && ((m->explicit_family == 2) != d->init_family
                                                                || (m->explicit_family == 1 && d->retained && !d->explicit_ret_own)))))
            fatal(m->loc, "'{}' does not match its declaration", String(interner().name(m->sel)));
        m->retained = d->retained, m->consumes_self = d->consumes_self, m->init_family = d->init_family;
        m->returns_inner_pointer |= d->returns_inner_pointer, m->consumed_params = d->consumed_params;
    } else objc_add_method(objc_impl_, m); // Its type was declared inside the implementation.
    if (!is(Tok::LBrace) && !is(Tok::LazyBody)) fatal(peek().loc(), "expected a method body");
    objc_code_.bodies.push_back({m, pos_});
    if (is(Tok::LazyBody)) next();
    else skip_braces();
}

void Parser::objc_compile_method(ObjCMethod* m) {
    Vec<Var*> params;
    Func* f = objc_method_func(m, params);
    if (m->variadic) f->ty = visible_func_type(f);
    Override method(objc_method_, m);
    if (is(Tok::LazyBody)) {
        usize after = pos_ + 1;
        pos_ = materialize_lazy(pos_);
        function_body(f, params);
        pos_ = after;
    } else function_body(f, params);
    StringView sel = interner().name(m->sel);
    // ARC sends dealloc to the superclass after the body, on every path.
    if (lex_options.objc_arc && sel == "dealloc" && !m->is_class && !objc_code_.category && objc_impl_->super)
        f = objc_make(m, "", [&] {
            Vec<Expr*> args{var_ref(fn_->params[0], m->loc), var_ref(fn_->params[1], m->loc)};
            ObjCType what;
            what.kind = ObjCType::Object, what.cls = objc_impl_->super;
            objc_calling_dealloc_ = true;
            Expr* up = objc_send(nullptr, what, ptr(objc_impl_->ty), false, true, m->sel, {}, m->loc);
            objc_calling_dealloc_ = false;
            return block_of({expr_stmt(call(f, std::move(args), m->loc), m->loc), expr_stmt(up, m->loc)}, m->loc);
        });
    objc_code_.methods.push_back({m, f});
}

// Compiles a body that has no source text.
Func* Parser::objc_make(ObjCMethod* m, StringView tag, const Function<Stmt*()>& body) {
    Vec<Var*> params;
    Func* f = objc_method_func(m, params);
    if (!tag.empty()) f->name = interner().intern(String(interner().name(f->name)) + String(tag));
    Override method(objc_method_, m);
    Override outer_fn(fn_, fn_);
    Override slot(ret_slot_, nullptr);
    Override mark(stmt_temp_mark_, temps_.size());
    Func* label = enter_body(f, params);
    declare_params(f, params);
    Override at(fn_depth_, depth());
    Override boundary(exc_boundary_, live_.size());
    f->body = block_of({body()}, m->loc);
    pop_scope();
    label_fn_ = label;
    return f;
}

void Parser::objc_accessors(ObjCProperty* p) {
    SrcLoc loc = p->loc.line ? p->loc : objc_code_.loc;
    const ObjCClass* owner = nullptr;
    const ObjCIvar* iv = objc_find_ivar(objc_impl_, p->ivar, &owner);
    if (!iv) fatal(loc, "internal: no storage for property '{}'", String(interner().name(p->name)));
    ObjCIvar plain = *iv;
    plain.ty = objc_qualified(plain.ty, objc_pointer(plain.ty) ? u8(ObjCUnretained) : u8(ObjCNone));
    bool object = objc_pointer(p->ty) != nullptr && p->own != ObjCProperty::Assign;
    bool weak = p->own == ObjCProperty::Weak && object;
    Type* vp = ptr(void_type);
    auto offset = [&] {
        return cast(deref(cast(addr_of(var_ref(objc_ivar_offset(owner, plain), loc)), ptr(int_type), true), loc), long_type);
    };
    auto slot = [&] { return objc_ivar(objc_self(loc), owner, plain, loc); };
    auto param = [&](usize k) { return var_ref(fn_->params[fn_->hidden + k], loc); };
    bool block = p->ty->elem()->kind == TypeKind::Struct;
    bool shared = block && !p->nonatomic;
    if (shared && cxx() && !trivially_copyable(p->ty))
        fatal(loc, "an atomic property of the C++ class '{}' is not supported yet: make it nonatomic", Types::display(p->ty));
    auto copy_struct = [&](Expr* to, Expr* from) {
        return objc_rt("objc_copyStruct", void_type, {cast(to, vp, true), cast(from, vp, true), int_lit(p->ty->size, long_type, loc),
                       int_lit(1, bool_type, loc), int_lit(0, bool_type, loc)}, loc);
    };
    if (p->make_getter) {
        ObjCMethod* m = arena().make<ObjCMethod>();
        m->sel = p->getter, m->ret = p->ty, m->loc = loc;
        if (auto it = objc_impl_->methods.find(ObjCClass::key(p->getter, false)); it != objc_impl_->methods.end()) m->retained = it->second->retained;
        Func* f = objc_make(m, "", [&]() -> Stmt* {
            if (shared) {
                Var* t = new_temp(p->ty, loc);
                Stmt* copy = expr_stmt(copy_struct(addr_of(var_ref(t, loc)), addr_of(slot())), loc);
                return block_of({copy, finish_return(var_ref(t, loc), {loc, pos_, false, nullptr})}, loc);
            }
            if (!object) {
                if (objc_pointer(p->ty)) return return_of(cast(slot(), Types::unqual(p->ty), true), loc);
                return finish_return(slot(), {loc, pos_, false, nullptr});
            }
            Type* rt = Types::unqual(p->ty);
            Expr* e;
            if (weak) e = objc_rt("objc_loadWeak", rt, {addr_of(slot())}, loc);
            else if (!p->nonatomic) e = objc_rt("objc_getProperty", rt, {param(0), param(1), offset(), int_lit(1, bool_type, loc)}, loc);
            else e = slot();
            if (m->retained && lex_options.objc_arc) e = objc_rt("objc_retain", rt, {e}, loc);
            return return_of(cast(e, rt, true), loc);
        });
        objc_code_.methods.push_back({m, f});
    }
    if (p->make_setter) {
        ObjCMethod* m = arena().make<ObjCMethod>();
        m->sel = p->setter, m->ret = void_type, m->loc = loc;
        m->params.push_back(p->ty), m->names.push_back(interner().intern("value"));
        Func* f = objc_make(m, "", [&]() -> Stmt* {
            if (shared) return expr_stmt(copy_struct(addr_of(slot()), addr_of(param(2))), loc);
            if (!object) {
                Expr* l = slot();
                if (p->ty->is_class() && cxx()) return expr_stmt(assign(l, param(2), true), loc);
                return expr_stmt(assign(l, cast(param(2), l->ty, true)), loc);
            }
            if (weak) return expr_stmt(cast(objc_rt("objc_storeWeak", vp, {addr_of(slot()), param(2)}, loc), void_type), loc);
            String name = String("objc_setProperty_") + (p->nonatomic ? "nonatomic" : "atomic") + (p->own == ObjCProperty::Copy || objc_pointer(p->ty)->kind == ObjCType::Block ? "_copy" : "");
            return expr_stmt(objc_rt(name, void_type, {param(0), param(1), param(2), offset()}, loc), loc);
        });
        objc_code_.methods.push_back({m, f});
    }
}

// .cxx_construct and .cxx_destruct run for each class around -init and -dealloc.
void Parser::objc_lifecycle() {
    ObjCClass* c = objc_impl_;
    SrcLoc loc = objc_code_.loc;
    auto raw = [&](ObjCIvar v) {
        if (objc_pointer(v.ty)) v.ty = objc_qualified(v.ty, ObjCUnretained);
        return objc_ivar(objc_self(loc), c, v, loc);
    };
    auto builds = [&](const ObjCIvar& v) { return cxx() && v.ty->elem()->is_class() && needs_construction(v.ty->elem()); };
    auto dies = [&](const ObjCIvar& v) { return cxx() && !objc_pointer(v.ty) && elem_needs_dtor(v.ty->elem()); };
    bool construct_any = any_of(c->ivars, builds), destroy_any_cxx = any_of(c->ivars, dies);
    bool destroy_objects = any_of(c->ivars, [&](const ObjCIvar& v) { return objc_retainable(v.ty); });
    if (any_of(c->ivars, [&](const ObjCIvar& v) { return v.ty->kind == TypeKind::Array && (builds(v) || dies(v) || objc_retainable(v.ty->elem())); }))
        fatal(loc, "an instance variable array with nontrivial elements is not supported yet");
    c->constructs = construct_any, c->destructs = destroy_any_cxx || destroy_objects;
    if (construct_any) {
        ObjCMethod* m = arena().make<ObjCMethod>();
        m->sel = interner().intern(".cxx_construct"), m->ret = objc_id(), m->loc = loc;
        Func* f = objc_make(m, "", [&]() -> Stmt* {
            Stmt* b = mk_stmt(StmtKind::Block, loc);
            for (const ObjCIvar& v : c->ivars)
                if (builds(v)) {
                    Vec<Expr*> none;
                    Expr* e = construct(v.ty, raw(v), none, loc);
                    if (e) b->list().push_back(expr_stmt(cast(e, void_type), loc));
                }
            b->list().push_back(return_of(cast(objc_self(loc), objc_id(), true), loc));
            return b;
        });
        objc_code_.methods.push_back({m, f});
    }
    if (c->destructs) {
        ObjCMethod* m = arena().make<ObjCMethod>();
        m->sel = interner().intern(".cxx_destruct"), m->ret = void_type, m->loc = loc;
        Func* f = objc_make(m, "", [&]() -> Stmt* {
            Stmt* b = mk_stmt(StmtKind::Block, loc);
            for (usize k = c->ivars.size(); k-- > 0;) {
                const ObjCIvar& v = c->ivars[k];
                Expr* e = nullptr;
                if (dies(v)) e = destroy_any(raw(v));
                else if (!objc_retainable(v.ty)) continue;
                else if (objc_type_own(v.ty) == ObjCWeak) e = objc_rt("objc_destroyWeak", void_type, {addr_of(raw(v))}, loc);
                else e = objc_rt("objc_storeStrong", void_type, {addr_of(raw(v)), cast(int_lit(0, long_type, loc), ptr(void_type), true)}, loc);
                if (e) b->list().push_back(expr_stmt(cast(e, void_type), loc));
            }
            return b;
        });
        objc_code_.methods.push_back({m, f});
    }
}

void Parser::objc_end_implementation() {
    const usize end = pos_;
    objc_code_.ended = true;
    // Every body sees the whole implementation, as if it stood here.
    Override pass(first_pass_end_, 0);
    for (auto& [f, params, at] : objc_code_.functions) {
        pos_ = at;
        function_body(f, params);
    }
    for (usize i = 0; i < objc_code_.bodies.size(); ++i) {
        pos_ = objc_code_.bodies[i].second;
        objc_compile_method(objc_code_.bodies[i].first);
    }
    pos_ = end;
    if (!objc_code_.category) {
        for (ObjCProperty* p : objc_code_.properties)
            if (p->make_getter || p->make_setter) objc_accessors(p);
        objc_lifecycle();
        objc_class_metadata();
    } else objc_category_metadata();
    objc_impl_ = nullptr;
}

Expr* Parser::objc_result(Expr* call, const ObjCMethod* m, Expr*, SrcLoc loc) { return m->retained ? objc_own(call, loc) : objc_claim(call, loc); }
Expr* Parser::objc_consume(Expr* e, bool, SrcLoc) { return e; }

}
}
