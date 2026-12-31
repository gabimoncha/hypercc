// MIT License, see LICENSE
// Objective-C declarations, messages and literals for native Mach-O objects.
#pragma once

#include "front/parser_impl.h"

namespace Ftl {
namespace {

constexpr u32 objc_cfstring_ascii = 0x7c8, objc_cfstring_utf16 = 0x7d0;

bool selector_family(StringView sel, StringView family) {
    while (sel.starts_with('_')) sel.remove_prefix(1);
    if (!sel.starts_with(family)) return false;
    return sel.size() == family.size() || !(sel[family.size()] >= 'a' && sel[family.size()] <= 'z');
}

// ---- Types

const ObjCType* Parser::objc_info(const Type* t) {
    if (!t || t->kind != TypeKind::Struct || !t->sd) return nullptr;
    auto it = objc_types_.find(t->sd);
    if (it != objc_types_.end()) return &it->second;
    if (t->sd->name != objc_object_ && t->sd->name != objc_class_) return nullptr;
    ObjCType& o = objc_types_[t->sd];
    o.kind = t->sd->name == objc_object_ ? ObjCType::Id : ObjCType::Class;
    return &o;
}

const ObjCType* Parser::objc_pointer(const Type* t) {
    if (!lex_options.objc || !t) return nullptr;
    if (t->kind == TypeKind::Ref) t = t->base;
    return t->kind == TypeKind::Ptr && !t->mem_of && !t->nullp ? objc_info(t->base) : nullptr;
}

Type* Parser::objc_opaque(const String& name, ObjCType&& info) {
    StructDef* sd = arena().make<StructDef>();
    sd->name = interner().intern(name);
    Type* t = arena().make<Type>();
    t->kind = TypeKind::Struct;
    t->sd = sd;
    objc_types_.emplace(sd, std::move(info));
    return t;
}

Type* Parser::objc_id() {
    if (!objc_id_) {
        const Entry* e = lookup_in(0, interner().intern("id"), false);
        Type* t = e && e->kind == EntryKind::Type ? static_cast<Type*>(e->p) : nullptr;
        if (!t || !objc_pointer(t))
            fatal(peek().loc(), "Objective-C needs 'id': import <Foundation/Foundation.h> or <objc/objc.h>");
        objc_id_ = Types::unqual(t);
    }
    return objc_id_;
}

Type* Parser::objc_named_type(StringView name) {
    const Entry* e = lookup_in(0, interner().intern(name), false);
    if (!e || e->kind != EntryKind::Type)
        fatal(peek().loc(), "Objective-C needs '{}': import <Foundation/Foundation.h> or <objc/objc.h>", String(name));
    return static_cast<Type*>(e->p);
}

ObjCClass* Parser::objc_class_named(u32 sym, bool make) {
    ObjCClass*& c = objc_classes_[sym];
    if (c || !make) return c;
    c = arena().make<ObjCClass>();
    c->name = sym;
    ObjCType info;
    info.kind = ObjCType::Object, info.cls = c;
    c->ty = objc_opaque(String(interner().name(sym)), std::move(info));
    Override global(force_global_, true);
    declare(sym, EntryKind::Type, c->ty, 0, peek().loc());
    return c;
}

ObjCClass* Parser::objc_protocol_named(u32 sym) {
    ObjCClass*& p = objc_protocols_[sym];
    if (!p) {
        p = arena().make<ObjCClass>();
        p->name = sym, p->is_protocol = true;
    }
    return p;
}

Vec<ObjCClass*> Parser::objc_protocol_list() {
    Vec<ObjCClass*> list;
    expect(Tok::Lt);
    do list.push_back(objc_protocol_named(expect(Tok::Ident).sym));
    while (accept(Tok::Comma));
    close_angle();
    return list;
}

// NSArray<NSString *>, id<Protocol> and Foo<Protocol>. `base` is an object
// struct, or the pointer type id or Class.
Type* Parser::objc_specialize(Type* base) {
    bool pointer = base->kind == TypeKind::Ptr;
    const ObjCType* old = objc_info(pointer ? base->base : base);
    ObjCType info = *old;
    const Entry* first = peek(1).kind == Tok::Ident ? lookup(peek(1).sym) : nullptr;
    bool protocols = peek(1).kind == Tok::Ident && !names_type(first)
        ? true : !(old->cls && !old->cls->type_params.empty() && info.args.empty());
    if (protocols && peek(1).kind == Tok::Ident && !objc_protocols_.contains(peek(1).sym) && names_type(first)) protocols = false;
    if (protocols) {
        info.protocols = objc_protocol_list();
    } else {
        next();
        do info.args.push_back(type_name());
        while (accept(Tok::Comma));
        close_angle();
        if (old->cls && old->cls->defined && info.args.size() != old->cls->type_params.size())
            fatal(peek().loc(), "'{}' takes {} type arguments, not {}", String(interner().name(old->cls->name)),
                  old->cls->type_params.size(), info.args.size());
    }
    String key = Types::display(pointer ? base->base : base);
    key += '<';
    for (Type* a : info.args) key += type_key(a), key += ',';
    for (ObjCClass* p : info.protocols) key += '@', key += interner().name(p->name), key += ',';
    key += '>';
    Type*& t = objc_special_[key];
    if (!t) {
        String shown = Types::display(pointer ? base->base : base) + "<";
        usize n = 0;
        for (Type* a : info.args) shown += (n++ ? ", " : "") + Types::display(a);
        for (ObjCClass* p : info.protocols) shown += (n++ ? ", " : "") + String(interner().name(p->name));
        t = objc_opaque(shown + ">", std::move(info));
    }
    return pointer ? ptr(t) : t;
}

Type* Parser::objc_block_pointer(Type* sig) {
    if (lex_options.objc_arc && objc_consumed_ty_.contains(sig))
        fatal(peek().loc(), "'ns_consumed' on block parameters is not supported yet");
    Type*& t = objc_blocks_[type_key(sig)];
    if (!t) {
        ObjCType info;
        info.kind = ObjCType::Block, info.sig = sig;
        String shown = Types::display(sig->base) + " (^)(";
        for (usize i = 0; i < sig->params.size(); ++i) shown += (i ? ", " : "") + Types::display(objc_value_type(sig->params[i]));
        t = objc_opaque(shown + (sig->variadic ? ", ...)" : ")"), std::move(info));
    }
    return ptr(t);
}

// By-value aggregates travel inside the compiler as marked references.
Type* Parser::objc_value_type(Type* t) { return t->kind == TypeKind::Ref && t->copy_in ? t->base : t; }

// Replaces a generic class's type parameters and instancetype.
Type* Parser::objc_subst(Type* t, const Vec<Type*>& params, const Vec<Type*>& args, Type* self) {
    if (!t || t->kind != TypeKind::Ptr) return t;
    const ObjCType* o = objc_pointer(t);
    if (!o) {
        if (!t->base || t->mem_of) return t;
        if (t->base->kind == TypeKind::Func) return t;
        Type* b = objc_subst(t->base, params, args, self);
        if (b == t->base) return t;
        Type* r = ptr(b);
        return t->pcv && cxx() ? ptr(Types::qual(b, t->pcv)) : r;
    }
    switch (o->kind) {
        case ObjCType::Instance: return self ? self : objc_id();
        case ObjCType::Param: {
            for (usize i = 0; i < params.size(); ++i)
                if (Types::unqual(params[i])->base == t->base) return i < args.size() ? args[i] : o->bound ? o->bound : objc_id();
            return o->bound ? o->bound : objc_id();
        }
        case ObjCType::Block: {
            ThinVec<Type*> ps;
            bool same = true;
            for (Type* p : o->sig->params) ps.push_back(objc_subst(p, params, args, self)), same &= ps.back() == p;
            Type* ret = objc_subst(o->sig->base, params, args, self);
            if (same && ret == o->sig->base) return t;
            return objc_block_pointer(func(ret, std::move(ps), o->sig->variadic));
        }
        case ObjCType::Object: {
            if (o->args.empty()) return t;
            ObjCType info = *o;
            bool same = true;
            String key(interner().name(o->cls->name));
            key += '<';
            for (Type*& a : info.args) {
                Type* s = objc_subst(a, params, args, self);
                same &= s == a, a = s;
                key += type_key(a), key += ',';
            }
            if (same) return t;
            for (ObjCClass* p : info.protocols) key += '@', key += interner().name(p->name), key += ',';
            Type*& made = objc_special_[key + ">"];
            if (!made) {
                String shown(interner().name(o->cls->name));
                for (usize i = 0; i < info.args.size(); ++i) shown += (i ? ", " : "<") + Types::display(info.args[i]);
                made = objc_opaque(shown + ">", std::move(info));
            }
            return ptr(made);
        }
        default: return t;
    }
}

bool Parser::objc_derives(const ObjCClass* c, const ObjCClass* base) {
    for (int n = 0; c && n < 256; c = c->super, ++n)
        if (c == base) return true;
    return false;
}

bool Parser::objc_convertible(const Type* from, const Type* to) {
    const ObjCType *f = objc_pointer(from), *t = objc_pointer(to);
    if (!f && !t && from && to && from->kind == TypeKind::Ptr && to->kind == TypeKind::Ptr && !from->mem_of && !to->mem_of
        && objc_pointer(from->base) && objc_pointer(to->base))
        return objc_convertible(from->base, to->base);
    if (!f || !t) return false;
    if (from->base == to->base || f->kind == ObjCType::Id || t->kind == ObjCType::Id) return true;
    if (f->kind == ObjCType::Param || t->kind == ObjCType::Param) return true;
    if (f->kind == ObjCType::Instance || t->kind == ObjCType::Instance) return true;
    if (f->kind == ObjCType::Block && t->kind == ObjCType::Block)
        return f->sig->params.size() == t->sig->params.size() && f->sig->variadic == t->sig->variadic
            && native_key(f->sig) == native_key(t->sig);
    if (f->kind == ObjCType::Block || t->kind == ObjCType::Block) {
        const ObjCType* o = f->kind == ObjCType::Block ? t : f;
        return o->cls && (interner().name(o->cls->name) == "NSObject" || interner().name(o->cls->name) == "NSBlock");
    }
    if (f->kind == ObjCType::Class && t->kind == ObjCType::Class) return true;
    if (f->kind != ObjCType::Object || t->kind != ObjCType::Object) return false;
    return objc_derives(f->cls, t->cls) || objc_derives(t->cls, f->cls);
}

// Ownership and nullability words. Nullability and variance only document an
// interface. Ownership qualifiers matter under ARC.
bool Parser::objc_qualifier() {
    u8 k = objc_word_kind();
    if (!k) return false;
    if (k == ObjCWeak && !lex_options.objc_arc && !diag_line_in_header(peek().loc().line)) fatal(peek().loc(), "'__weak' requires -fobjc-arc");
    if (k <= ObjCAutoreleasing) objc_own_ = objc_pending_ = k;
    else if (k == ObjCByref) objc_byref_next_ = true;
    else if (k <= ObjCBridgeTransfer) objc_bridge_ = k;
    next();
    return true;
}

void Parser::objc_init() {
    if (exchange(objc_ready_, true)) return;
    // Alternative C++ operators keep their word spelling. Before a selector
    // colon they name a parameter, so the preceding expression must stop.
    if (cxx()) {
        static const StringSet ops{"and", "and_eq", "bitand", "bitor", "compl", "not",
                                   "not_eq", "or", "or_eq", "xor", "xor_eq"};
        for (usize i = user_start_; i + 1 < toks_.size(); ++i) {
            Token& t = toks_[i];
            if (!t.spelling || t.kind < Tok::LParen || t.kind > Tok::Hash || toks_[i + 1].kind != Tok::Colon) continue;
            const String& word = lx_.strings[t.spelling - 1];
            if (!ops.contains(word)) continue;
            t.kind = Tok::Ident;
            t.sym = interner().intern(word);
        }
    }
    objc_object_ = interner().intern("objc_object"), objc_class_ = interner().intern("objc_class");
    lx_.may_alias = true;
    static constexpr const char* words[] = {"__weak", "__strong", "__unsafe_unretained", "__autoreleasing", "__block", "__bridge",
                                            "__bridge_retained", "__bridge_transfer"};
    for (usize i = 0; i < std::size(words); ++i) objc_words_[interner().intern(words[i])] = u8(i + 1);
    ObjCType info;
    info.kind = ObjCType::Instance;
    objc_instance_ = ptr(objc_opaque("instancetype", std::move(info)));
    declare(interner().intern("instancetype"), EntryKind::Type, objc_instance_, 0, {});
}

// ---- Declarations

u32 Parser::objc_word(usize k) const {
    const Token& t = peek(k);
    if (t.kind == Tok::Ident) return t.sym;
    const char* text = keyword_text(t.kind);
    return text ? interner().intern(text) : objc_no_word;
}

Type* Parser::objc_method_type(bool* consumed) {
    static const StringSet words{"in", "out", "inout", "bycopy", "byref", "oneway", "nullable", "nonnull",
                                 "null_unspecified", "null_resettable"};
    expect(Tok::LParen);
    const usize from = pos_;
    while (is(Tok::Ident) && words.contains(String(interner().name(peek().sym))) && peek(1).kind != Tok::RParen) next();
    objc_own_ = 0;
    Type* t = type_name();
    if (consumed) *consumed = attrs_in(from, pos_).consumed;
    expect(Tok::RParen);
    if (t->kind == TypeKind::Array) t = ptr(t->base);
    if (t->kind == TypeKind::Func) t = ptr(t);
    return objc_param_type(t);
}

ObjCMethod* Parser::objc_method_decl(bool is_class) {
    ObjCMethod* m = arena().make<ObjCMethod>();
    const usize from = pos_;
    m->loc = next().loc();
    m->is_class = is_class;
    m->ret = is(Tok::LParen) ? objc_method_type() : objc_id();
    String sel;
    // A keyword can be empty, including the second piece in "size::".
    while (is(Tok::Colon) || objc_word(0) != objc_no_word) {
        if (!is(Tok::Colon)) {
            if (peek(1).kind != Tok::Colon && !m->params.empty()) break;
            sel += interner().name(objc_word(0));
            next();
        }
        if (!accept(Tok::Colon)) break;
        sel += ':';
        bool param_consumed = false;
        Type* pty = is(Tok::LParen) ? objc_method_type(&param_consumed) : objc_id();
        const usize name_at = pos_;
        u32 name = objc_word(0);
        if (name == objc_no_word) fatal(peek().loc(), "expected a parameter name in '{}'", sel);
        if (attrs_in(name_at, name_at).consumed) param_consumed = true;
        if (param_consumed && lex_options.objc_arc) {
            if (m->params.size() >= 64)
                fatal(peek().loc(), "'ns_consumed' is not supported past parameter 64");
            if (objc_pointer(pty)) {
                if (u8 own = objc_type_own(pty); own && own != ObjCStrong)
                    fatal(peek().loc(), "'ns_consumed' with a non-strong ownership qualifier is not supported yet");
                m->consumed_params |= u64(1) << m->params.size();
            }
        }
        m->params.push_back(pty);
        next();
        m->names.push_back(name);
    }
    if (sel.empty()) fatal(peek().loc(), "expected a method name");
    while (accept(Tok::Comma)) {
        expect(Tok::Ellipsis);
        m->variadic = true;
    }
    m->sel = interner().intern(sel);
    bool object = objc_pointer(m->ret) != nullptr;
    LexResult::AttrRec a = attrs_in(from, pos_);
    m->explicit_family = a.method_family;
    m->explicit_ret_own = a.retained || a.unretained;
    m->explicit_consumes_self = a.consumes_self;
    if (a.method_family == 1) {
        m->init_family = false, m->retained = false, m->consumes_self = false;
    } else if (a.method_family == 2) {
        if (!is_class) m->init_family = object, m->retained = object, m->consumes_self = object;
    } else if (a.method_family == 3) {
        m->retained = object && objc_pointer(m->ret)->kind != ObjCType::Class;
    } else if (selector_family(sel, "init") && !is_class) {
        m->init_family = object, m->retained = object, m->consumes_self = object;
    } else if (selector_family(sel, "alloc") || selector_family(sel, "new") || selector_family(sel, "copy")
               || selector_family(sel, "mutableCopy")) {
        m->retained = object && objc_pointer(m->ret)->kind != ObjCType::Class;
    }
    if (a.retained || a.unretained) m->retained = object && a.retained;
    if (a.consumes_self && !is_class) m->consumes_self = true;
    if (a.inner_ptr) m->returns_inner_pointer = true;
    return m;
}

void Parser::objc_inherit_method(ObjCClass* c, ObjCMethod* m) {
    ObjCMethod* up = nullptr;
    for (const auto* list : {&c->protocols, &c->adopted})
        for (ObjCClass* p : *list)
            if (!up) up = objc_find_in(p, m->sel, m->is_class);
    if (!up && c->super) {
        ObjCType sup;
        sup.kind = ObjCType::Object, sup.cls = c->super;
        up = objc_find(sup, m->sel, m->is_class, nullptr, nullptr);
    }
    if (!up || up->is_class != m->is_class) return;
    if (!m->explicit_family) {
        m->init_family = up->init_family;
        if (!m->explicit_consumes_self) m->consumes_self = up->consumes_self;
        if (!m->explicit_ret_own) m->retained = up->retained;
    } else if (up->explicit_consumes_self && !m->is_class) {
        m->consumes_self = true;
        m->explicit_consumes_self = true;
    }
    m->returns_inner_pointer |= up->returns_inner_pointer;
    m->consumed_params |= up->consumed_params;
}

void Parser::objc_add_method(ObjCClass* c, ObjCMethod* m) {
    ObjCMethod*& slot = c->methods[ObjCClass::key(m->sel, m->is_class)];
    if (!slot) {
        objc_inherit_method(c, m);
        c->order.push_back(m);
    }
    // A category or class extension can redeclare a method. Keep the first
    // signature so that calls compiled earlier still agree with it.
    else {
        if (native_key(objc_method_sig(slot)) != native_key(objc_method_sig(m)))
            fatal(m->loc, "conflicting types for '{}'", String(interner().name(m->sel)));
        if (!m->explicit_family) {
            m->init_family = slot->init_family;
            if (!m->explicit_consumes_self) m->consumes_self = slot->consumes_self;
            if (!m->explicit_ret_own) m->retained = slot->retained;
        }
        m->returns_inner_pointer |= slot->returns_inner_pointer;
        m->consumed_params |= slot->consumed_params;
    }
    if (!slot || !slot->fn) slot = m;
    Vec<ObjCMethod*>& all = objc_selectors_[ObjCClass::key(m->sel, m->is_class)];
    if (all.empty() || none_of(all, [&](ObjCMethod* o) { return o == m; })) all.push_back(m);
}

Type* Parser::objc_method_sig(const ObjCMethod* m) {
    ThinVec<Type*> ps;
    for (Type* p : m->params) ps.push_back(p);
    return func(m->ret, std::move(ps), m->variadic);
}

ObjCProperty* Parser::objc_property_decl() {
    ObjCProperty* p = arena().make<ObjCProperty>();
    const usize from = pos_;
    p->loc = peek().loc();
    next(), next();
    bool readwrite = false;
    if (accept(Tok::LParen)) {
        while (!accept(Tok::RParen)) {
            if (accept(Tok::Comma)) continue;
            if (objc_word(0) == objc_no_word) fatal(peek().loc(), "expected a property attribute");
            StringView w = interner().name(objc_word(0));
            SrcLoc at = next().loc();
            auto own = [&](ObjCProperty::Own o) { p->own = o, p->own_given = true; };
            if (w == "readonly") p->readonly = true;
            else if (w == "readwrite") readwrite = true;
            else if (w == "nonatomic") p->nonatomic = true;
            else if (w == "class") p->is_class = true;
            else if (w == "strong" || w == "retain") own(ObjCProperty::Strong);
            else if (w == "copy") own(ObjCProperty::Copy);
            else if (w == "weak") own(ObjCProperty::Weak);
            else if (w == "assign" || w == "unsafe_unretained") own(ObjCProperty::Assign);
            else if (w == "getter") expect(Tok::Assign), p->getter = objc_word(0), p->custom_getter = true, next();
            else if (w == "setter") {
                expect(Tok::Assign);
                p->setter = interner().intern(String(interner().name(objc_word(0))) + ":"), p->custom_setter = true;
                next(), expect(Tok::Colon);
            } else if (w != "atomic" && w != "nullable" && w != "nonnull" && w != "null_resettable" && w != "null_unspecified" && w != "direct")
                fatal(at, "unknown property attribute '{}'", String(w));
            if (w == "direct") fatal(at, "direct properties are not supported yet");
            if (!is(Tok::RParen)) expect(Tok::Comma);
        }
    }
    (void)readwrite;
    objc_own_ = 0;
    DeclSpec ds = decl_spec();
    p->ty = declarator(ds, &p->name, nullptr);
    if (exchange(objc_own_, 0) == ObjCWeak && !p->own_given) p->own = ObjCProperty::Weak, p->own_given = true;
    if (!p->name) fatal(p->loc, "expected a property name");
    if (is(Tok::Comma)) fatal(peek().loc(), "declare one property at a time");
    p->returns_inner_pointer = attrs_in(from, pos_).inner_ptr;
    expect(Tok::Semi);
    String n(interner().name(p->name));
    if (!p->getter) p->getter = p->name;
    if (!p->setter) {
        String s = n;
        if (s[0] >= 'a' && s[0] <= 'z') s[0] = char(s[0] - 32);
        p->setter = interner().intern("set" + s + ":");
    }
    // ARC keeps an object by default. Without ARC the default only assigns.
    if (!p->own_given && objc_pointer(p->ty)) p->own = lex_options.objc_arc ? ObjCProperty::Strong : ObjCProperty::Assign;
    return p;
}

void Parser::objc_add_property(ObjCClass* c, ObjCProperty* p) {
    for (ObjCProperty*& o : c->properties)
        if (o->name == p->name && o->is_class == p->is_class) {
            // A class extension commonly turns readonly into readwrite.
            if (type_key(o->ty) != type_key(p->ty) && !objc_convertible(o->ty, p->ty))
                fatal(p->loc, "property '{}' was declared with another type", String(interner().name(p->name)));
            if (p->own_given && o->own_given && o->own != p->own && !o->readonly)
                fatal(p->loc, "property '{}' was declared with other ownership", String(interner().name(p->name)));
            if (!p->own_given) p->own = o->own, p->own_given = o->own_given;
            if (!p->custom_getter) p->getter = o->getter, p->custom_getter = o->custom_getter;
            p->returns_inner_pointer |= o->returns_inner_pointer;
            o = p;
            goto accessors;
        }
    c->properties.push_back(p);
accessors:
    ObjCMethod* get = arena().make<ObjCMethod>();
    get->sel = p->getter, get->ret = p->ty, get->is_class = p->is_class, get->loc = p->loc, get->optional = p->optional;
    get->returns_inner_pointer = p->returns_inner_pointer;
    if (auto it = c->methods.find(ObjCClass::key(get->sel, get->is_class)); it == c->methods.end()) objc_add_method(c, get);
    else if (p->returns_inner_pointer) it->second->returns_inner_pointer = true;
    if (p->readonly) return;
    ObjCMethod* set = arena().make<ObjCMethod>();
    set->sel = p->setter, set->ret = void_type, set->is_class = p->is_class, set->loc = p->loc, set->optional = p->optional;
    set->params.push_back(p->ty->kind == TypeKind::Struct ? objc_by_value(p->ty) : p->ty);
    set->names.push_back(p->name);
    if (!c->methods.contains(ObjCClass::key(set->sel, set->is_class))) objc_add_method(c, set);
}

Type* Parser::objc_by_value(Type* t) {
    Type* r = ref(t);
    r->copy_in = true;
    return r;
}

Vec<Type*> Parser::objc_type_params() {
    Vec<Type*> list;
    expect(Tok::Lt);
    do {
        while (objc_qualifier()) {}
        u32 name = expect(Tok::Ident).sym;
        ObjCType info;
        info.kind = ObjCType::Param;
        if (accept(Tok::Colon)) info.bound = type_name();
        Type* t = ptr(objc_opaque(String(interner().name(name)), std::move(info)));
        objc_param_names_[t->base->sd] = name;
        list.push_back(t);
    } while (accept(Tok::Comma));
    close_angle();
    return list;
}

// Type parameters are visible until the matching @end.
struct Parser::ObjCParams {
    Parser& p;
    Vec<u32> names;
    ObjCParams(Parser& q, const Vec<Type*>& list) : p(q) {
        for (Type* t : list) {
            u32 n = p.objc_param_names_.at(t->base->sd);
            if (n >= p.table_.size()) p.table_.resize(n + 256);
            p.table_[n].push_back(Entry{EntryKind::Type, 0, t, 0});
            p.forget_lookup(n), names.push_back(n);
        }
    }
    ~ObjCParams() {
        for (u32 n : names) p.table_[n].pop_back(), p.forget_lookup(n);
    }
    ObjCParams(const ObjCParams&) = delete;
    ObjCParams& operator=(const ObjCParams&) = delete;
};

void Parser::objc_ivar_block(ObjCClass* c) {
    bool hidden = false;
    expect(Tok::LBrace);
    while (!accept(Tok::RBrace)) {
        if (is(Tok::Eof)) fatal(c->loc, "unterminated instance variable list");
        if (accept(Tok::Semi)) continue;
        if (is(Tok::At)) {
            if (objc_word(1) == objc_no_word) fatal(peek().loc(), "unexpected '@'");
            StringView w = interner().name(objc_word(1));
            if (w != "public" && w != "private" && w != "protected" && w != "package") fatal(peek().loc(), "unexpected '@{}'", String(w));
            hidden = w == "private" || w == "package";
            next(), next();
            continue;
        }
        objc_own_ = 0;
        DeclSpec ds = decl_spec();
        u8 spec_own = objc_own_;
        do {
            objc_own_ = spec_own;
            ObjCIvar v;
            v.loc = peek().loc();
            v.ty = declarator(ds, &v.name, nullptr);
            if (accept(Tok::Colon)) v.bitfield = true, v.bit_width = u8(const_int(conditional()));
            if (!v.name) fatal(v.loc, "unnamed instance variables are not supported yet");
            v.hidden = hidden;
            c->ivars.push_back(v);
        } while (accept(Tok::Comma));
        objc_own_ = 0;
        expect(Tok::Semi);
    }
}

void Parser::objc_members(ObjCClass* c, u32 category) {
    bool optional = false;
    for (;;) {
        if (is(Tok::Eof)) fatal(c->loc, "missing '@end'");
        if (is(Tok::Minus) || is(Tok::Plus)) {
            ObjCMethod* m = objc_method_decl(is(Tok::Plus));
            m->optional = optional;
            expect(Tok::Semi);
            objc_add_method(c, m);
        } else if (is(Tok::At)) {
            if (objc_word(1) == objc_no_word) fatal(peek().loc(), "unexpected '@'");
            StringView w = interner().name(objc_word(1));
            if (w == "end") {
                next(), next();
                return;
            }
            if (w == "optional" || w == "required") next(), next(), optional = w == "optional";
            else if (w == "property") {
                ObjCProperty* p = objc_property_decl();
                p->optional = optional, p->category = category;
                objc_add_property(c, p);
            } else fatal(peek().loc(), "unexpected '@{}' in an interface", String(w));
        } else top_level();
    }
}

void Parser::objc_interface(usize from) {
    SrcLoc loc = peek().loc();
    bool weak_import = attrs_in(from, pos_).weak_import;
    next(), next();
    u32 name = expect(Tok::Ident).sym;
    ObjCClass* c = objc_class_named(name);
    Vec<Type*> params;
    // `@interface Root <Protocol>` lists protocols. Type parameters precede a
    // superclass or a category.
    bool generic = false;
    if (is(Tok::Lt)) {
        usize k = 1;
        for (int d = 1; d > 0 && peek(k).kind != Tok::Eof; ++k)
            d += peek(k).kind == Tok::Lt ? 1 : peek(k).kind == Tok::Gt ? -1 : peek(k).kind == Tok::Shr ? -2 : 0;
        generic = peek(k).kind == Tok::Colon || peek(k).kind == Tok::LParen;
    }
    if (generic) params = objc_type_params();
    if (accept(Tok::LParen)) {
        // A category or class extension adds to the class. Its own generic
        // names alias the class's parameters by position.
        u32 category = is(Tok::Ident) ? next().sym : 0;
        expect(Tok::RParen);
        if (!c->defined) fatal(loc, "category of the undefined class '{}'", String(interner().name(name)));
        if (is(Tok::Lt))
            for (ObjCClass* p : objc_protocol_list()) {
                if (!contains(c->protocols, p)) (category ? c->adopted : c->protocols).push_back(p);
                if (category) c->category_protocols[category].push_back(p);
            }
        if (is(Tok::LBrace)) {
            if (category) fatal(peek().loc(), "a category cannot add instance variables");
            if (c->implemented) fatal(peek().loc(), "instance variables declared after the implementation");
            objc_ivar_block(c);
        }
        if (!generic) params = c->type_params;
        else
            for (usize i = 0; i < params.size() && i < c->type_params.size(); ++i) {
                objc_param_names_[c->type_params[i]->base->sd] = objc_param_names_.at(params[i]->base->sd);
                params[i] = c->type_params[i];
            }
        ObjCParams scope(*this, params);
        objc_members(c, category);
        return;
    }
    if (c->defined) fatal(loc, "duplicate interface of '{}'", String(interner().name(name)));
    if (weak_import) {
        String cls(interner().name(name));
        prog_.weak_imports.insert(interner().intern("OBJC_CLASS_$_" + cls));
        prog_.weak_imports.insert(interner().intern("OBJC_METACLASS_$_" + cls));
    }
    c->loc = loc, c->defined = true, c->type_params = params;
    ObjCParams scope(*this, params);
    if (accept(Tok::Colon)) {
        u32 sup = expect(Tok::Ident).sym;
        c->super = objc_class_named(sup, false);
        if (!c->super || !c->super->defined) fatal(loc, "the superclass '{}' has no interface", String(interner().name(sup)));
        if (is(Tok::Lt) && !c->super->type_params.empty()
            && !(peek(1).kind == Tok::Ident && !names_type(lookup(peek(1).sym)))) {
            next();
            do c->super_args.push_back(type_name());
            while (accept(Tok::Comma));
            close_angle();
        }
    }
    if (is(Tok::Lt)) c->protocols = objc_protocol_list();
    if (is(Tok::LBrace)) objc_ivar_block(c);
    objc_members(c);
}

void Parser::objc_protocol_decl() {
    SrcLoc loc = peek().loc();
    next(), next();
    ObjCClass* p = objc_protocol_named(expect(Tok::Ident).sym);
    if (is(Tok::Semi) || is(Tok::Comma)) {
        while (accept(Tok::Comma)) objc_protocol_named(expect(Tok::Ident).sym);
        expect(Tok::Semi);
        return;
    }
    if (p->defined) fatal(loc, "duplicate definition of protocol '{}'", String(interner().name(p->name)));
    p->loc = loc, p->defined = true;
    if (is(Tok::Lt)) p->protocols = objc_protocol_list();
    objc_members(p);
}

bool Parser::objc_top_level() {
    usize from = pos_;
    // OBJC_EXPORT leaves a linkage specifier in front of an interface.
    if (is(Tok::KwExtern)) {
        usize n = peek(1).kind == Tok::StrLit ? 2 : 1;
        if (peek(n).kind != Tok::At) return false;
        pos_ += n;
    }
    if (!is(Tok::At)) {
        if (objc_impl_ && (is(Tok::Minus) || is(Tok::Plus))) return objc_method_body(), true;
        return false;
    }
    if (depth() != 0) fatal(peek().loc(), "Objective-C declarations belong at file scope");
    u32 word = objc_word(1);
    if (word == objc_no_word) fatal(peek().loc(), "unexpected '@'");
    StringView w = interner().name(word);
    if (w == "class") {
        next(), next();
        do {
            objc_class_named(expect(Tok::Ident).sym);
            if (is(Tok::Lt)) skip_angles();
        } while (accept(Tok::Comma));
        expect(Tok::Semi);
    } else if (w == "interface") objc_interface(from);
    else if (w == "protocol") objc_protocol_decl();
    else if (w == "implementation") objc_implementation();
    else if (w == "end" && objc_impl_) next(), next(), objc_end_implementation();
    else if ((w == "synthesize" || w == "dynamic") && objc_impl_) objc_synthesize(w == "dynamic");
    else if (w == "compatibility_alias") {
        next(), next();
        u32 alias = expect(Tok::Ident).sym;
        declare(alias, EntryKind::Type, objc_class_named(expect(Tok::Ident).sym)->ty, 0, peek().loc());
        expect(Tok::Semi);
    } else if (w == "import") fatal(peek().loc(), "'@import' is not supported: use #import <{}/{}.h>",
                                    String(interner().name(objc_word(2))), String(interner().name(objc_word(2))));
    else fatal(peek().loc(), "unexpected '@{}' at file scope", String(w));
    return true;
}

// ---- Runtime metadata references

Var* Parser::objc_global(const String& name, HostSection section, usize bytes, u32 align) {
    Var* g = new_global(name, bytes == 8 ? ptr(void_type) : array(char_type, i64(bytes)));
    g->align = u16(align);
    g->has_init = g->referenced = g->own_name = true;
    g->data().assign(bytes, 0);
    HostVar& h = prog_.host_vars[g];
    h.section = section;
    return g;
}

void Parser::objc_put(Var* g, u32 at, u64 v, usize bytes) {
    if (g->data().size() < at + bytes) fatal("internal: Objective-C metadata overflow");
    std::memcpy(g->data().data() + at, &v, bytes);
}

void Parser::objc_point(Var* g, u32 at, Var* to, i64 addend) {
    Var::Reloc r{at, -1, to, addend};
    g->relocs().push_back(r);
    to->referenced = to->addr_taken = true;
}

Var* Parser::objc_text(StringView s, HostSection section) {
    Var*& g = objc_texts_[String(1, char('0' + int(section))) + String(s)];
    if (g) return g;
    static constexpr const char* prefix[] = {"OBJC_METH_VAR_NAME_", "OBJC_METH_VAR_TYPE_", "OBJC_CLASS_NAME_", "objc_cstring_"};
    int kind = section == HostSection::MethodName ? 0 : section == HostSection::MethodType ? 1 : section == HostSection::ClassName ? 2 : 3;
    g = objc_global(prefix[kind] + std::to_string(objc_serial_++), section, s.size() + 1, 1);
    if (g->ty->kind != TypeKind::Array) g->ty = array(char_type, i64(s.size() + 1));
    std::memcpy(g->data().data(), s.data(), s.size());
    return g;
}

// A symbol that another image defines, or that this object defines later.
Var* Parser::objc_extern(const String& symbol) {
    Var*& g = objc_externs_[symbol];
    if (!g) {
        g = new_global(symbol, ptr(void_type));
        g->referenced = g->own_name = true;
        prog_.host_vars[g].imported = true;
        prog_.host_vars[g].symbol = interner().intern(symbol);
    }
    return g;
}

Expr* Parser::objc_selector(u32 sel, SrcLoc loc) {
    Var*& g = objc_selrefs_[sel];
    if (!g) {
        g = objc_global("OBJC_SELECTOR_REFERENCES_" + std::to_string(objc_serial_++), HostSection::SelectorRefs, 8, 8);
        objc_point(g, 0, objc_text(interner().name(sel), HostSection::MethodName));
    }
    Expr* e = var_ref(g, loc);
    e->ty = Types::unqual(objc_named_type("SEL"));
    return rvalue(e);
}

Expr* Parser::objc_class_ref(ObjCClass* c, SrcLoc loc) {
    Var*& g = objc_classrefs_[c->name];
    if (!g) {
        g = objc_global("OBJC_CLASSLIST_REFERENCES_" + std::to_string(objc_serial_++), HostSection::ClassRefs, 8, 8);
        objc_point(g, 0, objc_extern("OBJC_CLASS_$_" + String(interner().name(c->name))));
    }
    Expr* e = var_ref(g, loc);
    e->ty = Types::unqual(objc_named_type("Class"));
    return rvalue(e);
}

Expr* Parser::objc_string(SrcLoc loc) {
    String text;
    do {
        accept(Tok::At);
        const Token& t = expect(Tok::StrLit);
        if (t.suffix & ~SufUnevalEscape) fatal(t.loc(), "an Objective-C string takes a plain string literal");
        text += lx_.strings[t.str];
    } while (is(Tok::StrLit) || (is(Tok::At) && peek(1).kind == Tok::StrLit));
    Var*& g = objc_strings_[text];
    if (!g) {
        Vec<u16> wide;
        bool ascii = std::ranges::all_of(text, [](char c) { return u8(c) < 0x80 && c; });
        for (const char *p = text.data(), *end = p + text.size(); !ascii && p < end;) {
            const u8 lead = u8(*p);
            const char* start = p;
            u32 cp = decode_utf8(p, end);
            if ((lead >= 0x80 && p == start + 1) || cp > 0x10ffff || (cp >= 0xd800 && cp < 0xe000))
                fatal(loc, "an Objective-C string must be valid UTF-8");
            if (cp >= 0x10000) wide.push_back(u16(0xd800 + ((cp - 0x10000) >> 10))), wide.push_back(u16(0xdc00 + (cp & 0x3ff)));
            else wide.push_back(u16(cp));
        }
        Var* chars;
        if (ascii) chars = objc_text(text, HostSection::CString);
        else {
            chars = objc_global("objc_ustring_" + std::to_string(objc_serial_++), HostSection::UString, 2 * wide.size() + 2, 2);
            chars->ty = array(ushort_type, i64(wide.size() + 1));
            std::memcpy(chars->data().data(), wide.data(), 2 * wide.size());
        }
        g = objc_global("_unnamed_cfstring_" + std::to_string(objc_serial_++), HostSection::CFString, 32, 8);
        objc_point(g, 0, objc_extern("__CFConstantStringClassReference"));
        objc_put(g, 8, ascii ? objc_cfstring_ascii : objc_cfstring_utf16, 4);
        objc_point(g, 16, chars);
        objc_put(g, 24, ascii ? text.size() : wide.size(), 8);
    }
    ObjCClass* c = objc_class_named(interner().intern("NSString"), false);
    if (!c) fatal(loc, "an Objective-C string needs NSString: import <Foundation/Foundation.h>");
    return cast(un(ExprKind::AddrOf, ptr(g->ty), var_ref(g, loc)), ptr(c->ty), true);
}

// ---- Messages

ObjCMethod* Parser::objc_find_in(ObjCClass* c, u32 sel, bool cls, int depth_left) {
    if (!c || !depth_left) return nullptr;
    if (auto it = c->methods.find(ObjCClass::key(sel, cls)); it != c->methods.end()) return it->second;
    for (const auto* list : {&c->protocols, &c->adopted})
        for (ObjCClass* p : *list)
            if (ObjCMethod* m = objc_find_in(p, sel, cls, depth_left - 1)) return m;
    return nullptr;
}

// Climbs the superclasses and maps each generic argument along the way.
ObjCMethod* Parser::objc_find(const ObjCType& recv, u32 sel, bool cls, Vec<Type*>* params, Vec<Type*>* args) {
    for (ObjCClass* p : recv.protocols)
        if (ObjCMethod* m = objc_find_in(p, sel, cls)) return m;
    Vec<Type*> a = recv.args;
    for (ObjCClass* c = recv.cls; c; c = c->super) {
        if (!c->defined && !c->is_protocol) return nullptr;
        ObjCMethod* m = objc_find_in(c, sel, cls);
        if (!m && cls && !c->super) m = objc_find_in(c, sel, false);
        if (m) {
            if (params) *params = c->type_params;
            if (args) *args = std::move(a);
            return m;
        }
        Vec<Type*> up;
        if (!a.empty())
            for (Type* s : c->super_args) up.push_back(objc_subst(s, c->type_params, a, nullptr));
        a = std::move(up);
    }
    return nullptr;
}

ObjCMethod* Parser::objc_find_any(u32 sel, bool cls, SrcLoc loc) {
    auto it = objc_selectors_.find(ObjCClass::key(sel, cls));
    if (it == objc_selectors_.end()) return nullptr;
    // Clang also takes the first declaration, and warns.
    ObjCMethod* first = it->second[0];
    String key = native_key(objc_method_sig(first));
    bool ambiguous = false;
    for (ObjCMethod* m : it->second) {
        ambiguous |= native_key(objc_method_sig(m)) != key;
        if (lex_options.objc_arc
                && (m->retained != first->retained || m->consumes_self != first->consumes_self
                    || m->consumed_params != first->consumed_params || m->returns_inner_pointer != first->returns_inner_pointer))
            fatal(loc, "'{}' has several declarations with different calling conventions: give the receiver a class type",
                  String(interner().name(sel)));
    }
    if (ambiguous)
        warning(Warn::ObjCMultipleMethodNames, loc, "several methods named '{}' return or take different types: using '{}'. Give the receiver a class type",
                String(interner().name(sel)), Types::display(objc_method_sig(first)));
    return first;
}

Expr* Parser::objc_message(SrcLoc loc) {
    expect(Tok::LBrack);
    Override gt(no_gt_, false);
    Expr* recv = nullptr;
    ObjCType what;
    Type* self = nullptr;
    bool cls = false, super = false;
    static const u32 sym_super = interner().intern("super");
    const Entry* e = is(Tok::Ident) ? lookup(peek().sym) : nullptr;
    Type* named = e && e->kind == EntryKind::Type ? static_cast<Type*>(e->p) : nullptr;
    if (is(Tok::Ident) && peek().sym == sym_super && !e && objc_method_ && peek(1).kind != Tok::Dot) {
        next();
        super = true, cls = objc_method_->is_class;
        what.kind = ObjCType::Object, what.cls = objc_impl_->super;
        if (!what.cls) fatal(loc, "'{}' has no superclass", String(interner().name(objc_impl_->name)));
        self = ptr(objc_impl_->ty);
    } else if (const ObjCType* o = named ? objc_info(named) : nullptr;
               o && o->kind == ObjCType::Object && peek(1).kind != Tok::Dot) {
        next();
        if (is(Tok::Lt)) named = objc_specialize(named), o = objc_info(named);
        cls = true, what = *o, self = ptr(named);
        recv = objc_class_ref(o->cls, loc);
    } else {
        recv = rvalue(decay(expression()));
        objc_receiver(recv, what, self, cls, loc);
    }
    String sel;
    Vec<Expr*> args;
    while (is(Tok::Colon) || objc_word(0) != objc_no_word) {
        if (!is(Tok::Colon)) {
            sel += interner().name(objc_word(0));
            next();
        }
        if (!accept(Tok::Colon)) break;
        sel += ':';
        args.push_back(is(Tok::LBrace) && cxx() ? initializer() : assignment());
        while (accept(Tok::Comma)) args.push_back(assignment());
        if (is(Tok::RBrack)) break;
    }
    if (sel.empty()) fatal(peek().loc(), "expected a selector");
    expect(Tok::RBrack);
    return objc_send(recv, what, self, cls, super, interner().intern(sel), std::move(args), loc);
}

const Type* Parser::objc_class_value(const Expr* e) const {
    auto it = objc_class_values_.find(e);
    return it == objc_class_values_.end() ? nullptr : it->second;
}

Expr* Parser::objc_send(Expr* recv, const ObjCType& what, Type* self, bool cls, bool super, u32 sel, Vec<Expr*> args, SrcLoc loc) {
    Vec<Type*> params, targs;
    StringView name = interner().name(sel);
    ObjCMethod* m = what.kind == ObjCType::Object || !what.protocols.empty() ? objc_find(what, sel, cls, &params, &targs) : nullptr;
    if (!m && what.kind == ObjCType::Block) {
        ObjCClass* c = objc_class_named(interner().intern("NSObject"), false);
        m = c ? objc_find_in(c, sel, false) : nullptr;
    }
    if (!m && what.kind != ObjCType::Object) {
        m = objc_find_any(sel, cls, loc);
        if (!m && cls) m = objc_find_any(sel, false, loc);
    }
    if (!m) {
        if (what.cls && !what.cls->defined && !what.cls->is_protocol)
            fatal(loc, "'{}' is only a forward declaration: import its interface", String(interner().name(what.cls->name)));
        fatal(loc, "no known {} method '{}' for '{}'", cls ? "class" : "instance", String(name),
              what.cls ? String(interner().name(what.cls->name)) : Types::display(recv->ty));
    }
    if (args.size() < m->params.size() || (args.size() > m->params.size() && !m->variadic))
        fatal(loc, "'{}' takes {} arguments, not {}", String(name), m->params.size(), args.size());
    ThinVec<Type*> ps{objc_id(), Types::unqual(objc_named_type("SEL"))};
    for (Type* p : m->params) ps.push_back(objc_subst(p, params, targs, self));
    Type* ret = objc_subst(m->ret, params, targs, self);
    // +alloc, +new and init methods return the receiver's type even when
    // they are declared to return id.
    if (const ObjCType* r = objc_pointer(m->ret); r && r->kind == ObjCType::Id && r->protocols.empty() && what.kind == ObjCType::Object
        && (cls ? selector_family(name, "alloc") || selector_family(name, "new")
                : m->init_family || name == "autorelease" || name == "retain" || name == "self"))
        ret = self;
    // The root class answers +self and +class with the class itself.
    const bool names_class = cls && !super && (name == "self" || name == "class") && m->params.empty();
    if (names_class) ret = Types::unqual(objc_named_type("Class"));
    Type* sig = func(ret, std::move(ps), m->variadic);
    Vec<Expr*> all;
    Var* rtmp = nullptr;
    if (super) {
        Type* st = array(ptr(void_type), 2);
        Var* s = new_temp(st, loc);
        auto slot = [&](i64 k) { return index(var_ref(s, loc), int_lit(k, long_type, loc), loc); };
        Var*& ref = objc_superrefs_[u64{objc_impl_->name} << 1 | cls];
        if (!ref) {
            ref = objc_global("OBJC_CLASSLIST_SUP_REFS_" + std::to_string(objc_serial_++), HostSection::SuperRefs, 8, 8);
            objc_point(ref, 0, objc_extern((cls ? "OBJC_METACLASS_$_" : "OBJC_CLASS_$_") + String(interner().name(objc_impl_->name))));
        }
        Expr* me = objc_self(loc);
        if (lex_options.objc_arc && !cls) {
            if (m->returns_inner_pointer) me = objc_rt("objc_retainAutorelease", objc_id(), {me}, loc);
            if (m->consumes_self) me = objc_rt("objc_retain", objc_id(), {me}, loc);
        }
        if (lex_options.objc_arc && m->consumed_params) {
            rtmp = new_temp(objc_id(), loc);
            me = assign(var_ref(rtmp, loc), cast(me, objc_id(), true));
        }
        recv = comma(comma(assign(slot(0), cast(me, ptr(void_type), true)), assign(slot(1), rvalue(var_ref(ref, loc)))),
                     cast(addr_of(var_ref(s, loc)), objc_id(), true));
    }
    all.push_back(cast(recv, objc_id(), true));
    all.push_back(objc_selector(sel, loc));
    for (usize i = 0; i < args.size(); ++i) all.push_back(args[i]);
    if (lex_options.objc_arc && !objc_calling_dealloc_
        && (name == "retain" || name == "release" || name == "autorelease" || name == "retainCount" || name == "dealloc"))
        fatal(loc, "ARC forbids an explicit '{}' message", String(name));
    if (lex_options.objc_arc && !super && !cls) {
        if (m->returns_inner_pointer && !objc_immortal(all[0])) {
            Expr* r = m->consumes_self ? objc_retained(all[0], loc) : all[0];
            all[0] = objc_rt("objc_retainAutorelease", objc_id(), {r}, loc);
        } else if (m->consumes_self) {
            all[0] = objc_retained(all[0], loc);
        }
    }
    Expr *pre = nullptr, *post = nullptr;
    if (lex_options.objc_arc && m->consumed_params) {
        if (!super) {
            rtmp = new_temp(objc_id(), loc);
            pre = comma(pre, assign(var_ref(rtmp, loc), all[0]));
            all[0] = var_ref(rtmp, loc);
        }
        Expr* nil_release = nullptr;
        for (usize i = 0; i < 64 && i < args.size() && i < m->params.size(); ++i) {
            if (!((m->consumed_params >> i) & 1)) continue;
            Type* pt = sig->params[i + 2];
            if (!objc_pointer(pt)) continue;
            Expr* v = objc_retained(objc_converted(all[i + 2], objc_qualified(Types::unqual(pt), ObjCNone)), loc);
            Var* atmp = new_temp(objc_id(), loc);
            all[i + 2] = cast(assign(var_ref(atmp, loc), cast(v, objc_id(), true)), pt, true);
            Expr* rel = objc_rt("objc_release", void_type, {var_ref(atmp, loc)}, loc);
            nil_release = nil_release ? comma(nil_release, rel) : rel;
        }
        if (nil_release) {
            Expr* on_nil = cond_of({void_type,
                                    bin(ExprKind::Eq, cmp_type(), cast(var_ref(rtmp, loc), long_type, true), int_lit(0, long_type, loc)),
                                    cast(nil_release, void_type), cast(int_lit(0, int_type, loc), void_type)},
                                   loc);
            post = post ? comma(post, on_nil) : on_nil;
        }
    }
    objc_writeback(sig->params, 0, all, pre, post, loc);
    for (Type* p : sig->params)
        if (objc_record(objc_value_type(p))) fatal(loc, "a struct with strong fields as a message argument is not supported yet");
    Expr* r = native_call(nullptr, super ? "objc_msgSendSuper2" : "objc_msgSend", sig, std::move(all), loc);
    if ((name == "class" && what.kind == ObjCType::Object && what.cls) || (names_class && what.cls))
        objc_class_values_[r] = what.cls ? what.cls->ty : nullptr;
    if (pre || post) r = objc_sequence(pre, r, post, loc);
    return objc_result(r, m, recv, loc);
}

// @ in an expression.
Expr* Parser::objc_at_expr(SrcLoc loc) {
    Tok k = peek(1).kind;
    if (k == Tok::StrLit) return objc_string(loc);
    u32 word = objc_word(1);
    StringView w = word != objc_no_word ? interner().name(word) : StringView();
    if (w == "selector") {
        next(), next();
        expect(Tok::LParen);
        String sel;
        while (!is(Tok::RParen)) {
            if (accept(Tok::Colon)) sel += ':';
            else if (accept(Tok::ColonColon)) sel += "::";
            else if (u32 part = objc_word(0); part != objc_no_word) next(), sel += interner().name(part);
            else fatal(peek().loc(), "expected a selector");
        }
        expect(Tok::RParen);
        if (sel.empty()) fatal(loc, "expected a selector");
        return objc_selector(interner().intern(sel), loc);
    }
    if (w == "protocol") {
        next(), next();
        expect(Tok::LParen);
        ObjCClass* p = objc_protocol_named(expect(Tok::Ident).sym);
        expect(Tok::RParen);
        return objc_protocol_expr(p, loc);
    }
    if (w == "encode") {
        next(), next();
        expect(Tok::LParen);
        Type* t = type_name();
        expect(Tok::RParen);
        return str_literal(objc_encode(t, loc), loc);
    }
    if (w == "available") {
        next();
        return objc_available(loc);
    }
    if (k == Tok::LBrack) return objc_array_literal(loc);
    if (k == Tok::LBrace) return objc_dictionary_literal(loc);
    next();
    if (k == Tok::LParen || k == Tok::IntLit || k == Tok::FloatLit || k == Tok::CharLit || k == Tok::KwTrue || k == Tok::KwFalse
        || k == Tok::Minus || k == Tok::Plus || w == "YES" || w == "NO")
        return objc_boxed(loc);
    fatal(loc, "unexpected '@' in an expression");
}

Expr* Parser::objc_class_message(StringView cls, StringView sel, Vec<Expr*> args, SrcLoc loc) {
    ObjCClass* c = objc_class_named(interner().intern(cls), false);
    if (!c || !c->defined) fatal(loc, "this Objective-C literal needs {}: import <Foundation/Foundation.h>", String(cls));
    return objc_send(objc_class_ref(c, loc), *objc_info(c->ty), ptr(c->ty), true, false, interner().intern(sel), std::move(args), loc);
}

Expr* Parser::objc_boxed(SrcLoc loc) {
    Expr* e;
    if (accept(Tok::LParen)) e = expression(), expect(Tok::RParen);
    else if (is(Tok::Minus) || is(Tok::Plus)) {
        bool minus = next().kind == Tok::Minus;
        e = primary();
        if (minus) e = finish_unary(Tok::Minus, e, {loc});
    } else e = primary();
    e = rvalue(decay(e));
    Type* t = Types::unqual(e->ty);
    if (t->kind == TypeKind::Ptr && t->base && Types::unqual(t->base)->kind == TypeKind::Char)
        return objc_class_message("NSString", "stringWithUTF8String:", {e}, loc);
    if (t->kind == TypeKind::Struct && t->sd && lx_.objc_boxable.contains(t->sd->name) && trivially_copyable(t)) {
        Var* v = new_temp(t, loc);
        Expr* type = decay(str_literal(objc_encode(t, loc), loc));
        return comma(assign(var_ref(v, loc), e),
                     objc_class_message("NSValue", "valueWithBytes:objCType:", {cast(addr_of(var_ref(v, loc)), ptr(void_type), true), type}, loc));
    }
    const char* sel = nullptr;
    switch (t->kind) {
        case TypeKind::Bool: sel = "numberWithBool:"; break;
        case TypeKind::Char: sel = t->alt == 0 ? "numberWithChar:" : "numberWithChar:"; break;
        case TypeKind::UChar: sel = "numberWithUnsignedChar:"; break;
        case TypeKind::Short: sel = "numberWithShort:"; break;
        case TypeKind::UShort: sel = "numberWithUnsignedShort:"; break;
        case TypeKind::Int: sel = "numberWithInt:"; break;
        case TypeKind::UInt: sel = "numberWithUnsignedInt:"; break;
        case TypeKind::Long: sel = same_type(t, llong_type) ? "numberWithLongLong:" : "numberWithLong:"; break;
        case TypeKind::ULong: sel = same_type(t, ullong_type) ? "numberWithUnsignedLongLong:" : "numberWithUnsignedLong:"; break;
        case TypeKind::Float: sel = "numberWithFloat:"; break;
        case TypeKind::Double: sel = "numberWithDouble:"; break;
        default: fatal(loc, "'{}' cannot be boxed", Types::display(e->ty));
    }
    return objc_class_message("NSNumber", sel, {e}, loc);
}

Expr* Parser::objc_object_operand(SrcLoc loc) {
    Expr* e = objc_block_object(rvalue(decay(assignment())), loc);
    if (!objc_pointer(e->ty)) fatal(loc, "a collection literal holds objects, not '{}'", Types::display(e->ty));
    return e;
}

Expr* Parser::objc_array_literal(SrcLoc loc) {
    next();
    expect(Tok::LBrack);
    Vec<Expr*> es;
    while (!is(Tok::RBrack)) {
        es.push_back(objc_object_operand(loc));
        if (!is(Tok::RBrack)) expect(Tok::Comma);
    }
    expect(Tok::RBrack);
    Expr* pre = nullptr;
    Expr* objects = objc_object_buffer(es, pre, loc);
    Expr* r = objc_class_message("NSArray", "arrayWithObjects:count:", {objects, int_lit(i64(es.size()), ulong_type, loc)}, loc);
    return pre ? comma(pre, r) : r;
}

Expr* Parser::objc_object_buffer(const Vec<Expr*>& es, Expr*& pre, SrcLoc loc) {
    if (!fn_) fatal(loc, "a collection literal is not a constant initializer");
    Var* t = new_temp(array(objc_id(), i64(max<usize>(es.size(), 1))), loc);
    for (usize i = 0; i < es.size(); ++i) {
        Expr* set = bin(ExprKind::Assign, objc_id(), index(var_ref(t, loc), int_lit(i64(i), long_type, loc), loc), cast(es[i], objc_id(), true));
        pre = pre ? comma(pre, set) : set;
    }
    return cast(addr_of(var_ref(t, loc)), ptr(objc_id()), true);
}

Expr* Parser::objc_dictionary_literal(SrcLoc loc) {
    next();
    expect(Tok::LBrace);
    Vec<Expr*> keys, values;
    while (!is(Tok::RBrace)) {
        keys.push_back(objc_object_operand(loc));
        expect(Tok::Colon);
        values.push_back(objc_object_operand(loc));
        if (!is(Tok::RBrace)) expect(Tok::Comma);
    }
    expect(Tok::RBrace);
    // Keys and values are written alternately but land in two buffers.
    if (!fn_) fatal(loc, "a collection literal is not a constant initializer");
    Type* row = array(objc_id(), i64(max<usize>(keys.size(), 1)));
    Var *k = new_temp(row, loc), *v = new_temp(row, loc);
    Expr* pre = nullptr;
    for (usize i = 0; i < keys.size(); ++i)
        for (auto [to, e] : {Pair<Var*, Expr*>{k, keys[i]}, {v, values[i]}}) {
            Expr* set = bin(ExprKind::Assign, objc_id(), index(var_ref(to, loc), int_lit(i64(i), long_type, loc), loc), cast(e, objc_id(), true));
            pre = pre ? comma(pre, set) : set;
        }
    auto buffer = [&](Var* t) { return cast(addr_of(var_ref(t, loc)), ptr(objc_id()), true); };
    Expr* r = objc_class_message("NSDictionary", "dictionaryWithObjects:forKeys:count:",
                                 {buffer(v), buffer(k), int_lit(i64(keys.size()), ulong_type, loc)}, loc);
    return pre ? comma(pre, r) : r;
}

// @available and __builtin_available. Minimums covered by the deployment
// target fold to true, anything else asks the system at run time.
// Darwin's os_log buffer starts with summary flags and a count, followed
// by a descriptor, payload size and unaligned payload for each argument.
Expr* Parser::objc_log_format(SrcLoc loc, bool size_only) {
    next();
    usize fmt = size_only ? 0 : 1;
    auto args = size_only ? unevaluated_args() : parse_args();
    if (args.size() != fmt + 2 || args[fmt]->kind != ExprKind::Str)
        fatal(loc, "os_log requires a literal format and one C string argument");
    StringView format = lx_.strings[args[fmt]->ival];
    u32 privacy = format == "%s" ? 0 : format == "%{private}s" ? 1 : format == "%{public}s" ? 2 : 3;
    if (privacy == 3) fatal(loc, "unsupported os_log format: expected %s, %{private}s or %{public}s");
    if (size_only) return int_lit(12, uint_type, loc);
    Expr* dest = decay(args[0]);
    Expr* str = decay(args[2]);
    if (!dest->ty->is_ptr() || !str->ty->is_ptr() || str->ty->base->kind != TypeKind::Char)
        fatal(loc, "os_log requires a buffer and a C string");
    Var* buffer = new_temp(ptr(uchar_type), loc);
    Expr* seq = assign(var_ref(buffer, loc), cast(dest, buffer->ty, true));
    auto store = [&](u32 off, Type* ty, Expr* value) {
        Expr* p = addr_of(index(var_ref(buffer, loc), int_lit(off, long_type, loc), loc));
        seq = comma(seq, assign(deref(cast(p, ptr(ty), true), loc), value));
    };
    u32 header = (privacy == 1 ? 3u : 2u) | (1u << 8) | ((0x20u | privacy) << 16) | (8u << 24);
    store(0, uint_type, int_lit(header, uint_type, loc));
    store(4, ulong_type, cast(str, ulong_type, true));
    return comma(seq, cast(var_ref(buffer, loc), ptr(void_type), true));
}

Expr* Parser::objc_available(SrcLoc loc) {
    next();
    expect(Tok::LParen);
    static constexpr StringView mac[] = {"macOS", "macos", "macosx", "macOSApplicationExtension"};
    static constexpr StringView ios[] = {"iOS", "ios", "iOSApplicationExtension"};
    bool on_mac = lex_options.apple_os == 1, known = false;
    u32 want = 0;
    while (!is(Tok::RParen)) {
        if (accept(Tok::Star)) {
        } else {
            StringView os = interner().name(expect(Tok::Ident).sym);
            u32 version = apple_version(lx_, next());
            if (on_mac ? std::ranges::contains(mac, os) : std::ranges::contains(ios, os))
                known = true, want = version;
        }
        if (!is(Tok::RParen)) expect(Tok::Comma);
    }
    expect(Tok::RParen);
    if (!known || want <= lex_options.apple_min) return int_lit(1, int_type, loc);
    // dyld answers with an array of {platform, version} pairs.
    if (!fn_) fatal(loc, "@available is not a constant initializer");
    Var* pair = new_temp(array(uint_type, 2), loc);
    auto put = [&](i64 k, u32 v) { return assign(index(var_ref(pair, loc), int_lit(k, long_type, loc), loc), int_lit(v, uint_type, loc)); };
    // dyld compares base platforms. The simulator still uses platform 7
    // in LC_BUILD_VERSION and the simulator flag in Objective-C image info.
    Expr* pre = comma(put(0, on_mac ? 1 : 2), put(1, want));
    Type* sig = func(bool_type, {uint_type, ptr(void_type)}, false);
    Expr* r = native_call(nullptr, "_availability_version_check", sig, {int_lit(1, uint_type, loc), addr_of(var_ref(pair, loc))}, loc);
    return comma(pre, cast(r, int_type));
}

// ---- Apple arm64 calls

NativeClass Parser::native_class(Type* t, SrcLoc loc) {
    NativeClass c;
    t = Types::unqual(t);
    if (t->kind == TypeKind::Void) return c;
    if (t->kind == TypeKind::Ref && !t->copy_in) return c.kind = NativeClass::Int, c;
    if (t->kind == TypeKind::Ref) t = Types::unqual(t->base);
    if (t->is_float()) return c.kind = NativeClass::Float, c;
    if (t->is_scalar() || t->is_enum) return c.kind = NativeClass::Int, c;
    if (t->kind != TypeKind::Struct || !t->sd || !t->sd->complete || !t->size || t->align > 8 || !trivially_copyable(t) || t->sd->polymorphic
        || is_gnu_vector(t) || t->is_owning())
        fatal(loc, "'{}' cannot cross a native call yet", Types::display(t));
    // A homogeneous aggregate has one to four members of one float type.
    Type* elem = nullptr;
    // Overlapping union alternatives must agree on element type. A slot
    // counts only once even if several members describe the same bytes.
    u32 slots = 0;
    auto walk = [&](auto& self, Type* x, u32 offset) -> bool {
        x = Types::unqual(x);
        if (x->kind == TypeKind::Array) {
            if (x->count < 0 || x->count > 4) return false;
            for (i64 i = 0; i < x->count; ++i)
                if (!self(self, x->base, offset + u32(i) * x->base->size)) return false;
            return true;
        }
        if (x->is_struct()) {
            if (!x->sd) return false;
            for (const BaseSpec& b : x->sd->bases)
                if (!self(self, b.ty, offset + b.offset)) return false;
            for (const Field& f : x->sd->fields)
                if (f.bit_width || !self(self, f.ty, offset + f.offset)) return false;
            return true;
        }
        if (!x->is_float() || x->size > 8 || (elem && elem->size != x->size)) return false;
        if (offset % x->size || offset / x->size >= 4) return false;
        elem = x;
        slots |= 1u << (offset / x->size);
        return true;
    };
    if (walk(walk, t, 0) && elem) {
        u32 n = t->size / elem->size;
        if (n <= 4 && n * elem->size == t->size && slots == (1u << n) - 1)
            return c.kind = NativeClass::Floats, c.n = u8(n), c.elem = elem, c;
    }
    if (t->size > 16) return c.kind = NativeClass::Memory, c;
    return c.kind = NativeClass::Ints, c.n = u8((t->size + 7) / 8), c;
}

// Equal keys pass and return values in the same places.
String Parser::native_key(const Type* sig) {
    String k;
    auto put = [&](Type* t) {
        t = Types::unqual(t);
        if (t->kind == TypeKind::Ref && t->copy_in) t = Types::unqual(t->base);
        if (t->kind == TypeKind::Struct) k += "S" + std::to_string(t->size) + String(interner().name(t->sd->name));
        else if (t->is_ptr() || t->kind == TypeKind::Ref) k += 'p';
        else if (t->is_float()) k += t->size == 4 ? 'f' : 'd';
        else if (t->kind == TypeKind::Void) k += 'v';
        else k += t->is_unsigned() ? 'u' : 'i', k += char('0' + t->size);
    };
    put(sig->base);
    for (Type* p : sig->params) put(p);
    return sig->variadic ? k + "." : k;
}

void Parser::native_arg(NativeCall& c, Expr* e, Type* t, bool vararg, SrcLoc loc) {
    auto add = [&](Type* as, Expr* v) {
        bool fp = as->is_float();
        if (++(fp ? c.fp : c.gp) > 8) {
            c.bytes = (c.bytes + as->size - 1) & ~(as->size - 1);
            const u32 off = c.bytes % 8;
            c.bytes += as->size;
            if (as->size < 8) {
                Expr* bits = fp ? cast(native_bits(v, loc), ulong_type) : cast(cast(v, as->size == 4 ? uint_type : as->size == 2 ? ushort_type : uchar_type), ulong_type);
                if (off) {
                    Expr*& w = c.words.back().bits;
                    w = binary(ExprKind::BitOr, w, binary(ExprKind::Shl, bits, int_lit(8 * off, int_type, loc), loc), loc);
                    return;
                }
                c.words.push_back({c.args.size(), bits, fp});
                as = fp ? double_type : ulong_type, v = nullptr;
            }
            ++c.stack;
        }
        c.types.push_back(as), c.args.push_back(v);
    };
    if (t->kind == TypeKind::Ref && !t->copy_in) return add(ptr(void_type), cast(convert_arg(e, t), ptr(void_type), true));
    NativeClass k = native_class(t, loc);
    Type* v = Types::unqual(objc_value_type(t));
    switch (k.kind) {
        case NativeClass::Void: fatal(loc, "a void value cannot be an argument");
        case NativeClass::Float:
            e = cast(e, v);
            // Darwin passes every variadic argument in an eight-byte stack slot.
            if (vararg) return add(long_type, native_bits(e, loc));
            return add(v, e);
        case NativeClass::Int:
            if (v->is_ptr()) return add(ptr(void_type), cast(cast(e, v), ptr(void_type), true));
            e = cast(e, v);
            if (vararg) return add(long_type, cast(e, long_type, true));
            if (v->size == 8) return add(v->is_unsigned() ? ulong_type : long_type, cast(e, v->is_unsigned() ? ulong_type : long_type, true));
            if (c.gp >= 8) return add(v, e);
            return add(v->is_unsigned() ? uint_type : int_type, cast(e, v->is_unsigned() ? uint_type : int_type, true));
        default: break;
    }
    Var* tmp = new_temp(k.kind == NativeClass::Ints ? array(long_type, k.n) : v, loc);
    Expr* dst = deref(cast(addr_of(var_ref(tmp, loc)), ptr(v), true), loc);
    if (e->kind == ExprKind::InitList) e = check_init(v, e);
    if (vararg && objc_record(v)) fatal(loc, "a struct with strong fields cannot be a variadic argument");
    Expr* set = objc_record(v) ? objc_record_copy(dst, e, true, loc)
        : v->is_class() && cxx() ? copy_into(dst, e, loc, true) : assign(dst, e);
    c.pre = c.pre ? comma(c.pre, set) : set;
    if (k.kind == NativeClass::Memory) return add(ptr(void_type), cast(addr_of(var_ref(tmp, loc)), ptr(void_type), true));
    Type* piece = k.kind == NativeClass::Floats && !vararg ? k.elem : long_type;
    if (k.kind == NativeClass::Floats && vararg) fatal(loc, "a floating aggregate cannot be a variadic argument yet");
    // An aggregate that no longer fits in registers moves to the stack whole.
    int& used = piece->is_float() ? c.fp : c.gp;
    if (used + k.n > 8 && !vararg) {
        for (; used < 8; ++used) c.types.push_back(piece), c.args.push_back(piece->is_float() ? cast(int_lit(0, int_type, loc), piece) : int_lit(0, long_type, loc));
    }
    for (u32 i = 0; i < k.n; ++i)
        add(piece, rvalue(index(cast(addr_of(var_ref(tmp, loc)), ptr(piece), true), int_lit(i, long_type, loc), loc)));
}

Expr* Parser::native_bits(Expr* e, SrcLoc loc) {
    Type* t = Types::unqual(e->ty)->size == 4 ? float_type : double_type;
    Var* v = new_temp(t, loc);
    Expr* set = assign(var_ref(v, loc), cast(e, t));
    return comma(set, rvalue(deref(cast(addr_of(var_ref(v, loc)), ptr(t->size == 4 ? uint_type : long_type), true), loc)));
}

Expr* Parser::native_from_bits(Expr* bits, Type* t, SrcLoc loc) {
    Type* w = t->size == 4 ? uint_type : ulong_type;
    Var* v = new_temp(w, loc);
    Expr* set = assign(var_ref(v, loc), cast(bits, w));
    return comma(set, rvalue(deref(cast(addr_of(var_ref(v, loc)), ptr(t), true), loc)));
}

// Calls a native address or a named import. Every argument is flattened to
// the scalars that occupy its registers.
Expr* Parser::native_call(Expr* target, StringView import, Type* sig, Vec<Expr*> args, SrcLoc loc) {
    if (!fn_) fatal(loc, "a native call is not a constant initializer");
    if (sig->base->kind == TypeKind::Ref && !sig->base->copy_in) {
        Type* at = func(ptr(sig->base->base), ThinVec<Type*>(sig->params), sig->variadic);
        Expr* e = deref(native_call(target, import, at, std::move(args), loc), loc);
        return sig->base->rref ? as_xvalue(e) : e;
    }
    NativeCall c;
    // A register argument already evaluated must survive a later call.
    // Pin anything with side effects before flattening.
    usize impure = 0;
    for (Expr* a : args) impure += has_effects(a);
    usize fixed = sig->params.size();
    for (usize i = 0; i < args.size(); ++i) {
        Expr* a = args[i];
        if (i < fixed) {
            Type* p = sig->params[i];
            // Itanium passes the caller's constructed parameter by address.
            // convert_arg also schedules its destruction at the full expression.
            Type* value = objc_value_type(p);
            if (parse_setup.apple_itanium && value->is_class() && value->sd && value->sd->complete
                && !value->is_owning() && passed_by_address(value)) {
                if (p == value) p = objc_by_value(value);
                native_arg(c, convert_arg(a, p), ptr(void_type), false, loc);
                continue;
            }
            if (p->kind != TypeKind::Ref) {
                if (a->kind == ExprKind::InitList) a = check_init(p, a);
                if (p->is_ptr()) check_qual_drop(a, p);
                check_implicit_conv(a, p);
                a = objc_consume(a, false, loc);
                a = convert_arg(a, p);
            } else if (p->copy_in && a->ty->is_class() && cxx()) {
                if (!same_type(Types::unqual(a->ty), Types::unqual(p->base))) a = convert_arg(a, p), a = a->ty->is_ptr() ? deref(a, loc) : a;
            }
            native_arg(c, a, p, false, loc);
        } else {
            if (i == fixed) {
                while (c.gp < 8) ++c.gp, c.types.push_back(long_type), c.args.push_back(int_lit(0, long_type, loc));
            }
            a = promote_vararg(decay(objc_consume(a, false, loc)));
            native_arg(c, a, a->ty, true, loc);
        }
    }
    (void)impure;
    for (const auto& [arg, bits, fp] : c.words) c.args[arg] = fp ? native_from_bits(bits, double_type, loc) : bits;
    NativeClass r = native_class(sig->base, loc);
    Type* rt = Types::unqual(sig->base);
    bool aggregate = r.kind >= NativeClass::Floats;
    if (!aggregate && !target) {
        Func* f = native_import(import, rt->is_ptr() ? ptr(void_type) : rt, c.types);
        Expr* e = call(f, std::move(c.args), loc);
        if (rt->is_ptr()) e = cast(e, sig->base, true);
        if (e->ty != sig->base && rt->is_ptr()) e->ty = sig->base;
        return c.pre ? comma(c.pre, e) : e;
    }
    // The trampoline takes the address, and for aggregates a result buffer,
    // after the last argument. The callee never looks past its own.
    if (c.stack && aggregate && r.kind != NativeClass::Memory) fatal(loc, "stack arguments with a small aggregate result are not supported yet");
    auto place = [&] { return u8(c.gp < 8 ? c.gp++ : 8 + c.stack++); };
    if (c.stack >= 200) fatal(loc, "too many arguments for this native call");
    NativeThunk th;
    th.reg = place();
    if (!target) target = cast(var_ref(native_slot(native_import(import, void_type, {})), loc), ptr(void_type), true);
    c.types.push_back(ptr(void_type)), c.args.push_back(cast(rvalue(target), ptr(void_type), true));
    Var* buf = nullptr;
    if (aggregate) {
        th.buffer = place();
        buf = new_temp(r.kind == NativeClass::Ints && !objc_record(rt) ? array(long_type, r.n) : rt, loc);
        // A message to nil leaves an indirect result untouched. It must read as zero.
        Expr* clear = nullptr;
        for (u32 off = 0; off < buf->ty->size;) {
            u32 left = buf->ty->size - off;
            Type* w = left >= 8 ? long_type : left >= 4 ? int_type : left >= 2 ? short_type : char_type;
            Expr* z = assign(deref(cast(binary(ExprKind::Add, cast(addr_of(var_ref(buf, loc)), long_type, true), int_lit(off, long_type, loc), loc), ptr(w), true), loc), int_lit(0, w, loc));
            clear = clear ? comma(clear, z) : z;
            off += w->size;
        }
        if (r.kind == NativeClass::Memory) c.pre = c.pre ? comma(c.pre, clear) : clear;
        c.types.push_back(ptr(void_type)), c.args.push_back(cast(addr_of(var_ref(buf, loc)), ptr(void_type), true));
    }
    th.kind = !aggregate ? NativeThunk::Jump : r.kind == NativeClass::Memory ? NativeThunk::JumpIndirect : NativeThunk::CallStore;
    th.n = r.n, th.fp = r.kind == NativeClass::Floats ? u8(r.elem->size) : 0;
    Type* fr = aggregate ? void_type : rt->is_ptr() ? ptr(void_type) : rt;
    Expr* e = call(native_thunk(th, nullptr, fr, c.types), std::move(c.args), loc);
    if (c.pre) e = comma(c.pre, e);
    if (!aggregate) {
        if (rt->is_ptr()) e = cast(e, sig->base, true);
        return e;
    }
    Expr* value = deref(cast(addr_of(var_ref(buf, loc)), ptr(rt), true), loc);
    if (objc_record(rt)) e = objc_record_temp(buf, e);
    return comma(e, value);
}

String Parser::native_shape(const Vec<Type*>& types) {
    String k;
    for (Type* t : types) k += t->is_float() ? t->size == 4 ? 'f' : 'd' : t->is_ptr() ? 'p' : t->size == 8 ? 'l' : 'i';
    return k;
}

Func* Parser::native_import(StringView symbol, Type* ret, const Vec<Type*>& types) {
    String key = String(symbol) + ":" + type_key(ret) + ":" + native_shape(types);
    for (Type* t : types) key += t->is_unsigned() && !t->is_ptr() ? 'u' : 's';
    Func*& f = native_imports_[key];
    if (!f) {
        f = internal_func(interner().intern("__objc_import." + key), ret, types);
        f->is_noexcept = f->strict_noexcept = true;
        prog_.host_names[f][1] = interner().intern(symbol) + 1;
    }
    f->referenced = true;
    return f;
}

Func* Parser::native_thunk(const NativeThunk& th, Func* target, Type* ret, const Vec<Type*>& types) {
    String key = "__objc_thunk." + std::to_string(int(th.kind)) + "." + std::to_string(th.reg) + "." + std::to_string(th.buffer) + "." + std::to_string(th.n) + "."
        + std::to_string(th.fp) + "." + native_shape(types) + "." + type_key(ret);
    if (target) key += "." + std::to_string(objc_serial_++);
    Func*& f = native_imports_[key];
    if (!f) {
        f = internal_func(interner().intern(key), ret, types);
        f->is_noexcept = f->strict_noexcept = true;
        prog_.native_thunks[f] = th;
        prog_.native_thunks[f].target = target;
    }
    f->referenced = true;
    return f;
}

// A pointer-sized cell that the linker fills with a function's address.
Var* Parser::native_slot(Func* f) {
    for (auto& [g, v] : prog_.weak_addrs)
        if (g == f) return v;
    Var* v = new_global("__objc_address." + std::to_string(objc_serial_++), long_type);
    v->has_init = v->referenced = v->own_name = true;
    prog_.weak_addrs.push_back({f, v});
    return v;
}

// The platform entry of a function compiled here: it widens narrow registers,
// gathers aggregates and calls the ordinary definition.
Func* Parser::native_entry(Func* f) {
    while (f->link) f = f->link;
    if (auto it = native_entries_.find(f); it != native_entries_.end()) return it->second;
    SrcLoc loc = f->loc;
    Type* fty = f->ty;
    Vec<Type*> types;
    int gp = 0, fp = 0, stack = 0;
    u32 bytes = 0;
    usize word = 0;
    // Each piece has a parameter, or a byte offset inside a packed stack word.
    struct Place {
        usize param;
        u32 off = 0;
        Type* narrow = nullptr;
    };
    Vec<Place> places;
    auto add = [&](Type* t) {
        if (++(t->is_float() ? fp : gp) > 8) {
            bytes = (bytes + t->size - 1) & ~(t->size - 1);
            const u32 off = bytes % 8;
            bytes += t->size;
            if (t->size < 8) {
                if (!off) word = types.size(), types.push_back(t->is_float() ? double_type : ulong_type), ++stack;
                places.push_back({word, off, t});
                return;
            }
            ++stack;
        }
        places.push_back({types.size()});
        types.push_back(t);
    };
    struct Piece {
        NativeClass k;
        usize first;
    };
    Vec<Piece> pieces;
    for (usize i = f->hidden; i < fty->params.size(); ++i) {
        Type* p = fty->params[i];
        NativeClass k = native_class(p, loc);
        Type* v = Types::unqual(objc_value_type(p));
        if (k.kind == NativeClass::Int || k.kind == NativeClass::Float) {
            pieces.push_back({k, places.size()});
            bool ptr_like = v->is_ptr() || v->kind == TypeKind::Ref;
            add(k.kind == NativeClass::Float ? v : ptr_like ? ptr(void_type) : gp >= 8 ? v : long_type);
            continue;
        }
        if (k.kind == NativeClass::Memory) {
            pieces.push_back({k, places.size()});
            add(ptr(void_type));
            continue;
        }
        Type* piece = k.kind == NativeClass::Floats ? k.elem : long_type;
        int& used = piece->is_float() ? fp : gp;
        if (used + k.n > 8) {
            while (used < 8) add(piece);
        }
        pieces.push_back({k, places.size()});
        for (u32 n = 0; n < k.n; ++n) add(piece);
    }
    NativeClass r = native_class(fty->base, loc);
    bool aggregate = r.kind >= NativeClass::Floats;
    int at = gp;
    int extra = int(aggregate) + int(f->va != nullptr);
    if ((extra && gp + extra > 8) || (stack && f->va))
        fatal(loc, "too many register parameters for a native function");
    if (stack && aggregate && r.kind != NativeClass::Memory) fatal(loc, "stack parameters with a small aggregate result are not supported yet");
    if (aggregate && f->va) fatal(loc, "a variadic native function cannot return an aggregate yet");
    if (aggregate || f->va) types.push_back(ptr(void_type));
    Type* er = aggregate ? void_type : fty->base->is_ptr() || fty->base->kind == TypeKind::Ref ? ptr(void_type) : Types::unqual(fty->base);
    Func* entry = internal_func(interner().intern("__objc_entry." + std::to_string(objc_serial_++) + "." + String(interner().name(f->name))), er, types);
    native_entries_[f] = entry;
    entry->loc = entry->def_loc = loc;
    entry->is_noexcept = entry->strict_noexcept = true;
    {
        InFunc in(*this, entry);
        Override forward(objc_forwarding_, true);
        Override outer_class(cur_class_, nullptr);
        Override no_slot(ret_slot_, nullptr);
        auto param = [&](usize k) {
            const Place& p = places[k];
            Expr* e = var_ref(entry->params[p.param], loc);
            if (!p.narrow) return e;
            if (e->ty->is_float()) e = cast(native_bits(e, loc), ulong_type);
            e = binary(ExprKind::Shr, e, int_lit(8 * p.off, int_type, loc), loc);
            return p.narrow->is_float() ? native_from_bits(e, p.narrow, loc) : cast(e, p.narrow);
        };
        auto last = [&] { return var_ref(entry->params.back(), loc); };
        entry->body = mk_stmt(StmtKind::Block, loc);
        Vec<Expr*> args;
        for (usize i = 0; i < pieces.size(); ++i) {
            const auto& [k, first] = pieces[i];
            Type* p = fty->params[f->hidden + i];
            Type* v = Types::unqual(objc_value_type(p));
            if (v->kind == TypeKind::Ref) args.push_back(deref(cast(param(first), ptr(v->base), true), loc));
            else if (k.kind == NativeClass::Float) args.push_back(param(first));
            else if (k.kind == NativeClass::Int) args.push_back(cast(param(first), p, true));
            else if (k.kind == NativeClass::Memory) args.push_back(deref(cast(param(first), ptr(v), true), loc));
            else {
                Type* piece = k.kind == NativeClass::Floats ? k.elem : long_type;
                Var* t = new_temp(array(piece, k.n), loc);
                for (u32 n = 0; n < k.n; ++n)
                    entry->body->list().push_back(expr_stmt(assign(index(var_ref(t, loc), int_lit(n, long_type, loc), loc), param(first + n)), loc));
                args.push_back(deref(cast(addr_of(var_ref(t, loc)), ptr(v), true), loc));
            }
        }
        Expr* c;
        if (f->va) {
            // Darwin's variadic area is exactly the callee's private one.
            c = mk(ExprKind::Call, fty->base, loc);
            c->fn = f;
            use(f);
            for (usize i = 0; i < args.size(); ++i) c->args().push_back(convert_arg(args[i], fty->params[i]));
            c->args().push_back(cast(last(), ptr(char_type), true));
        } else {
            Override plain(objc_plain_call_, true);
            c = call_func(f, std::move(args), loc);
        }
        if (aggregate) {
            Type* rt = Types::unqual(fty->base);
            Expr* dst = deref(cast(last(), ptr(rt), true), loc);
            entry->body->list().push_back(expr_stmt(cxx() && rt->is_class() ? copy_into(dst, c, loc, true) : assign(dst, c), loc));
        } else if (er->kind == TypeKind::Void) entry->body->list().push_back(expr_stmt(c, loc));
        else entry->body->list().push_back(return_of(fty->base->kind == TypeKind::Ref ? cast(addr_of(c), er, true) : cast(c, er, true), loc));
    }
    entry->referenced = true;
    Func* out = entry;
    if (aggregate || f->va) {
        NativeThunk th;
        th.kind = f->va ? NativeThunk::EnterVariadic : r.kind == NativeClass::Memory ? NativeThunk::EnterIndirect : NativeThunk::EnterStore;
        th.reg = u8(at), th.n = r.n, th.fp = r.kind == NativeClass::Floats ? u8(r.elem->size) : 0;
        types.pop_back();
        out = native_thunk(th, entry, void_type, types);
    }
    return native_entries_[f] = out;
}

// A C function outside this file, or one whose parameters need the platform
// convention, is always reached through its symbol.
bool Parser::objc_native_function(const Func* f) const {
    // The exported entry has already unpacked the platform arguments. Calling
    // its own symbol here would recurse instead of reaching the private body.
    if (auto it = native_entries_.find(f); it != native_entries_.end() && it->second == fn_) return false;
    // Stack arguments are packed, which only the native path does.
    const auto fp = std::ranges::count_if(f->ty->params, [](const Type* p) { return p && p->is_float(); });
    const bool spills = fp > 8 || isize(f->ty->params.size()) - fp > 8;
    return !f->runtime && !f->cls && !f->tmpl_inst && !(f->attrs & FnAttr::Internal) && !f->declared_inline && (!cxx() || f->extern_c)
        && (spills || f->ty->variadic || f->hidden || any_of(f->ty->params, [](const Type* p) { return p->kind == TypeKind::Ref && p->copy_in; }));
}

u32 Parser::objc_symbol(u32 name) {
    if (auto it = objc_var_labels_.find(name); it != objc_var_labels_.end()) return it->second;
    for (const auto& [key, label] : lx_.asm_labels)
        if (key >> 32 == name) {
            StringView n = interner().name(label);
            return n.starts_with('_') ? interner().intern(n.substr(1)) : label;
        }
    return plain_name(name);
}

Expr* Parser::objc_native_call(Func* f, Vec<Expr*> args, SrcLoc loc) {
    Type* sig = visible_func_type(f);
    if (args.size() < sig->params.size() || (args.size() > sig->params.size() && !sig->variadic))
        fatal(loc, "too {} arguments to function '{}'", args.size() < sig->params.size() ? "few" : "many", String(interner().name(f->name)));
    f->referenced = true;
    return native_call(nullptr, interner().name(objc_symbol(f)), sig, std::move(args), loc);
}

// Runs once every declaration is known: binds imports, exports definitions
// and turns address cells into real code addresses.
void Parser::objc_finish() {
    if (objc_impl_) fatal(objc_impl_->loc, "missing '@end'");
    objc_finish_metadata();
    drain_lazy();
    if (prog_.native) {
        // The Itanium pass binds functions and adapts method and block entries.
        // Give the Objective-C writer the same variable linkage as the C++ writer.
        for (const auto& [g, name, link] : prog_.native->variables) {
            if (prog_.host_vars.contains(g)) continue;
            HostVar& h = prog_.host_vars[g];
            h.symbol = interner().intern(name);
            h.imported = link == 1;
            h.exported = !h.imported;
        }
        for (Func* f : prog_.funcs)
            if (!f->body && (f->referenced || f->address_used) && objc_weak_cxx_.contains(f))
                prog_.weak_imports.insert(interner().intern(native_symbol(f)));
        for (auto& [g, h] : prog_.host_vars)
            if (h.imported && prog_.weak_imports.contains(h.symbol)) h.weak = true;
        return;
    }
    UnorderedSet<const Func*> exported;
    auto number = [](const Type* t) {
        return t->is_arith() && !t->bitw && !t->mem_of && t->size <= 8 && !(t->is_float() && t->alt);
    };
    // Both sides read the record behind a reference. Check even the nested
    // fields: a trivially copyable library type can still have a private ABI.
    auto record = [&](auto& self, Type* t) -> bool {
        const StructDef* sd = t->sd;
        if (!t->is_struct() || !sd || !sd->complete || !sd->user_class || sd->tmpl || sd->spec_of || sd->polymorphic
            || !sd->bases.empty() || !sd->unnamed_bits.empty() || is_gnu_vector(t) || !trivially_copyable(t)) return false;
        for (const Field& field : sd->fields) {
            Type* e = field.ty->elem();
            if (field.bit_width || field.no_unique || (!number(e) && !self(self, e))) return false;
        }
        return true;
    };
    // A host-owned singleton need not share its private representation. Only
    // the host may construct it or access its state; we pass the address
    // returned by a static accessor straight back as the implicit this.
    auto receiver = [&](Type* cls) {
        if (record(record, cls)) return true;
        const StructDef* sd = cls->sd;
        if (!sd->user_class || sd->polymorphic || !sd->bases.empty() || !sd->sm.del(SmCopyCtor) || !sd->sm.del(SmCopyAssign)
            || !sd->member_templates.empty() || !sd->dtor_hidden || sd->friends_unknown || objc_layout_uses_.contains(sd)) return false;
        for (const Field& field : sd->fields)
            if (own_access(sd, {field.name, nullptr, nullptr}) != 2) return false;
        bool private_ctor = false;
        for (const Func* m : sd->methods) {
            if (m->body || (m->referenced && m->defaulted)) return false;
            if (m->is_ctor) {
                if (m->access != 2) return false;
                private_ctor = true;
            }
        }
        return private_ctor;
    };
    // Arithmetic arguments (including enums), this and true references
    // share Darwin's register ABI. Never treat a by-value copy as a reference.
    auto direct_cxx = [&](Func* f) {
        const Type* ty = f->ty;
        bool method = f->cls && !f->is_static;
        if (!native_external(f) || (f->attrs & FnAttr::Weak) || (f->ns && unnamed_namespace(f->ns))
            || f->hidden != usize(method) || ty->variadic || ty->params.size() > 8) return false;
        if (method && (!f->const_method || f->is_virtual || f->vol_method || f->ref_qual || !receiver(f->cls))) return false;
        Type* r = ty->base;
        if (r->kind == TypeKind::Ref) {
            if (!f->cls || !f->is_static || r->copy_in || r->rref || r->base != f->cls || !receiver(f->cls)) return false;
        } else if (r->kind != TypeKind::Void && !number(r) && !objc_pointer(r)) return false;
        for (usize i = f->hidden; i < ty->params.size(); ++i) {
            Type* p = ty->params[i];
            if (number(p)) continue;
            if (p->is_ptr()) {
                const ObjCType* o = objc_pointer(p);
                if (o && o->kind == ObjCType::Object && o->cls && o->args.empty() && o->protocols.empty() && !o->own) continue;
            }
            if (f->body || p->kind != TypeKind::Ref || p->rref || p->copy_in || p->pcv != Type::cv_const
                || !record(record, p->base)) return false;
        }
        return true;
    };
    for (usize i = 0; i < prog_.funcs.size(); ++i) {
        Func* f = prog_.funcs[i];
        if (f->runtime || f->cls || f->link || !f->body || f == global_init_ || f->tmpl_inst || prog_.native_thunks.contains(f)) continue;
        StringView n = interner().name(f->name);
        if (n.starts_with("__objc_") || f->dispatcher || f->fp_thunk || !f->loc.line || (f->attrs & FnAttr::Internal)) continue;
        // C99 inline definitions and GNU inline-only bodies are not external.
        bool gnu = gnu89_inline || (f->attrs & FnAttr::GnuInline);
        bool hidden = cxx() ? f->declared_inline || f->constexpr_kind >= 2
                            : gnu_inline_only_.contains(f) || (f->declared_inline && !gnu && !f->c_ext_unit());
        if (hidden || objc_internal_.contains(f)) continue;
        if (f->attrs & FnAttr::Weak) fatal(f->loc, "a weak definition is not supported in an Objective-C object yet");
        bool mangled = cxx() && !f->extern_c && (f->ns || n != "main");
        if (mangled) {
            if (f->ns && unnamed_namespace(f->ns)) continue;
            if (!direct_cxx(f)) fatal(f->loc, "unsupported Objective-C++ export signature for '{}'", String(n));
        }
        Func* e = native_entry(f);
        prog_.host_names[e][2] = (mangled ? interner().intern(native_symbol(f)) : objc_symbol(f)) + 1;
        prog_.roots.push_back(e);
        exported.insert(f);
    }
    drain_lazy();
    for (usize i = 0; i < prog_.weak_addrs.size(); ++i) {
        Func* f = prog_.weak_addrs[i].first;
        while (f->link) f = f->link;
        if (f->body && !objc_raw_entries_.contains(f)) f = native_entry(f);
        // Only the address of an imported function matters here, not its signature.
        else if (objc_native_function(f)) f = native_import(interner().name(objc_symbol(f)), void_type, {});
        prog_.weak_addrs[i].first = f;
    }
    for (auto& p : prog_.native_pointers) p.fn = native_entry(p.fn);
    drain_lazy();
    // A later definition or explicit binding would make the adapter point
    // at a different ABI or entry point than the declaration used above.
    for (const Func* f : objc_block_imports_) {
        u32 plain = plain_name(f->name);
        if (f->body || f->link || f->lazy || f->address_used || (f->attrs & FnAttr::Weak) || objc_weak_cxx_.contains(f)
            || prog_.host_names.contains(f) || any_of(lx_.asm_labels, [&](const auto& a) { return a.first >> 32 == plain; }))
            fatal(f->loc, "a block requires an ordinary external C++ function without a definition in this file");
    }
    for (Func* f : prog_.funcs) {
        if (f->runtime || f->body || f->link || prog_.native_thunks.contains(f)) continue;
        if (!f->referenced && !f->address_used) continue;
        if (f->lazy || prog_.host_names.contains(f) || objc_native_function(f)) continue;
        if (cxx() && !f->extern_c) {
            if (!direct_cxx(f)) continue;
            u32 symbol = interner().intern(native_symbol(f));
            if (objc_weak_cxx_.contains(f)) prog_.weak_imports.insert(symbol);
            f->objc_cxx_import = true;
            prog_.host_names[f][1] = symbol + 1;
        } else if (!f->cls) prog_.host_names[f][1] = objc_symbol(f) + 1;
    }
    for (Var* g : prog_.globals) {
        if (!g || prog_.host_vars.contains(g)) continue;
        if (g->undefined) {
            HostVar& h = prog_.host_vars[g];
            h.imported = true, h.symbol = objc_symbol(g->name);
            continue;
        }
    }
    for (auto [g, mangled] : objc_external_vars_) {
        if (g->undefined || g->alias || prog_.host_vars.contains(g)) continue;
        if (mangled) fatal(g->loc, "'{}' has a C++ namespace: hypercc cannot export Itanium-mangled symbols yet", String(interner().name(g->name)));
        if (g->tls) fatal(g->loc, "thread-local storage is not supported in an Objective-C object yet");
        if (g->weak_undef) fatal(g->loc, "weak variables are not supported in an Objective-C object yet");
        HostVar& h = prog_.host_vars[g];
        h.exported = true, h.symbol = g->name;
    }
    for (auto& [g, h] : prog_.host_vars)
        if (h.imported && prog_.weak_imports.contains(h.symbol)) h.weak = true;
}

bool Parser::unnamed_namespace(u32 ns) const {
    for (; ns; ns = nss_[ns].parent)
        if (!nss_[ns].sym) return true;
    return false;
}

}
}
