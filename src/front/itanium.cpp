// MIT License, see LICENSE
// Copyright (c) 2026 Rysana, Inc.

#include "front/parser_impl.h"

namespace Ftl {

// The names, vtables and type information of the Itanium C++ ABI. Everything
// here is target independent. Register assignment lives in ir/itanium_abi.cpp
// and relocations in the object writers.
//
// A substitution candidate is identified by its uncompressed encoding. Two
// components are the same entity exactly when those strings are equal, so one
// recursive walk serves both for the emitted text and, with `plain` set, for
// the dictionary keys.
// The standard library read from an SDK lives under this name, apart from the
// bundled one. Both encode as `St`.
static constexpr StringView itanium_std = "__cxxstd";

class ItaniumMangler {
    Parser& p_;
    Vec<String> table_;
    bool plain_ = false;

    struct Part {
        String name;
        const StructDef* args = nullptr;
        bool std = false;
    };

  public:
    // Set when a name depends on something with no linkage or on a construct
    // this mangler cannot spell. Such entities must stay inside the object.
    bool bad = false;
    bool internal = false;

    explicit ItaniumMangler(Parser& p) : p_(p) {}

    static String source_name(StringView n) { return std::to_string(n.size()) + String(n); }

    String type(Type* t) {
        if (!t) return bad = true, String();
        if (t->kind == TypeKind::Ref && t->copy_in) return type(Types::unqual(t->base));
        if (t->cv) {
            String q = String(t->cv & Type::cv_volatile ? "V" : "") + (t->cv & Type::cv_const ? "K" : "");
            Type* u = Types::unqual(t);
            return u == t ? (bad = true, String()) : unit(q + key(u), [&] { return q + type(u); });
        }
        if (const char* b = builtin(t)) return b;
        if (t->is_enum) return named(enum_parts(t));
        if (t->mem_of && !t->nullp) return member_pointer(t);
        switch (t->kind) {
            case TypeKind::Ptr: {
                if (const ObjCType* o = p_.objc_pointer(t); o && o->kind == ObjCType::Block) {
                    String q = "U13block_pointer";
                    return unit(q + key(o->sig), [&] { return q + type(o->sig); });
                }
                return indirect_type(t, "P");
            }
            case TypeKind::Ref: return indirect_type(t, t->rref ? "O" : "R");
            case TypeKind::Array: {
                String n = "A" + (t->count < 0 ? String() : std::to_string(t->count)) + "_";
                return unit(n + key(t->base), [&] { return n + type(t->base); });
            }
            case TypeKind::Func: return function_type(t, 0, 0, 0);
            case TypeKind::Struct:
                if (t->sd->is_closure || t->sd->local_fn || t->sd->local_class) return bad = internal = true, String();
                if (t->sd->std_vector || t->sd->std_string) return bad = true, String();
                if (lex_options.objc)
                    if (const ObjCType* o = p_.objc_info(t); o && (!o->args.empty() || !o->protocols.empty()))
                        return objc_type(*o);
                return named(class_parts(t));
            default: return bad = true, String();
        }
    }

    // `variant` is C1, C2, D0, D1 or D2 and empty for other functions.
    String function(Func* f, StringView variant = {}) {
        String r = "_Z" + entity(f, variant);
        usize first = f->hidden;
        Type* ty = f->ty;
        if (f->inst_of) return bad = true, String();
        bool any = false;
        for (usize i = first; i < ty->params.size(); ++i) r += type(Types::unqual(ty->params[i])), any = true;
        if (ty->variadic) r += "z";
        else if (!any) r += "v";
        return bad ? String() : r;
    }

    String variable(Type* cls, StringView name) { return variable(class_parts(cls), name); }
    String variable(u32 ns, StringView name) { return variable(ns_parts(ns), name); }
    String variable(Vec<Part> parts, StringView name) {
        parts.push_back({source_name(name)});
        String r = "_Z" + nested(parts, "", false);
        return bad ? String() : r;
    }
    String special(StringView what, Type* cls) {
        String r = "_Z" + String(what) + type(cls);
        return bad ? String() : r;
    }
    // The body of a thunk's name after `_ZTh<offset>_`.
    String entity(Func* f, StringView variant) {
        Vec<Part> parts = f->cls ? class_parts(f->cls) : ns_parts(f->ns);
        parts.push_back({variant.empty() ? unqualified(f) : String(variant)});
        String q;
        if (f->cls && !f->is_static) {
            if (f->vol_method) q += "V";
            if (f->const_method) q += "K";
            if (f->ref_qual) q += f->ref_qual == 2 ? "O" : "R";
        }
        return nested(parts, q, false);
    }

  private:
    String objc_type(const ObjCType& o) {
        // Apple encodes the sorted protocol list as one vendor qualifier.
        // A named interface also contributes its unqualified name to the
        // substitution table. Qualified id and Class have no such interface.
        Vec<StringView> protocols;
        for (const ObjCClass* p : o.protocols) protocols.push_back(interner().name(p->name));
        std::ranges::sort(protocols);
        String q;
        if (!protocols.empty()) {
            String names = "objcproto";
            StringView previous;
            for (StringView n : protocols)
                if (n != previous) names += source_name(n), previous = n;
            q = "U" + source_name(names);
        }
        if (!o.cls) {
            if (o.kind != ObjCType::Id && o.kind != ObjCType::Class) return bad = true, String();
            String k = q + source_name(o.kind == ObjCType::Id ? "objc_object" : "objc_class");
            return unit(k, [&] { return k; });
        }
        String name = source_name(interner().name(o.cls->name));
        String k = name;
        if (!o.args.empty()) {
            k += 'I';
            for (Type* arg : o.args) k += key(arg);
            k += 'E';
        }
        auto interface = [&] {
            String s = unit(name, [&] { return name; });
            if (o.args.empty()) return s;
            s += 'I';
            for (Type* arg : o.args) s += type(arg);
            return s + 'E';
        };
        return unit(q + k, [&] { return q + interface(); });
    }

    String indirect_type(Type* t, const String& prefix) {
        Type* b = Types::pointee(t);
        // ARC ownership qualifies the object slot behind the pointer or
        // reference. Direct object arguments carry no ownership in the name.
        String q;
        if (lex_options.objc_arc && b->kind == TypeKind::Ptr)
            if (const ObjCType* o = p_.objc_pointer(b)) {
                if (o->own == Parser::ObjCStrong) q = "U8__strong";
                else if (o->own == Parser::ObjCWeak) q = "U6__weak";
                else if (o->own != Parser::ObjCUnretained && o->kind != ObjCType::Class) q = "U15__autoreleasing";
            }
        // Ownership and cv form a single qualified substitution candidate.
        if (!q.empty() && b->cv) {
            if (b->cv & Type::cv_volatile) q += 'V';
            if (b->cv & Type::cv_const) q += 'K';
            b = Types::unqual(b);
        }
        String k = q + key(b);
        return unit(prefix + k, [&] {
            return prefix + (q.empty() ? type(b) : unit(k, [&] { return q + type(b); }));
        });
    }

    template <class F> String unit(String k, F make) {
        if (plain_) return k;
        for (usize i = 0; i < table_.size(); ++i)
            if (table_[i] == k) return ref(i);
        String r = make();
        table_.push_back(std::move(k));
        return r;
    }
    static String ref(usize k) {
        if (!k) return "S_";
        String r;
        --k;
        do r.insert(r.begin(), "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"[k % 36]), k /= 36; while (k);
        return "S" + r + "_";
    }
    String key(Type* t) {
        Override o(plain_, true);
        return type(t);
    }

    const char* builtin(const Type* t) {
        if (t->chr) return t->chr == 1 ? "Du" : t->chr == 2 ? "Ds" : t->chr == 3 ? "Di" : "w";
        if (t->is_enum || t->mem_of) return t->nullp ? "Dn" : nullptr;
        if (t->bitw) return bad = true, "";
        switch (t->kind) {
            case TypeKind::Void: return "v";
            case TypeKind::Bool: return "b";
            case TypeKind::Char: return t->alt ? "a" : "c";
            case TypeKind::UChar: return "h";
            case TypeKind::Short: return "s";
            case TypeKind::UShort: return "t";
            case TypeKind::Int: return "i";
            case TypeKind::UInt: return "j";
            case TypeKind::Long: return t->alt ? "x" : "l";
            case TypeKind::ULong: return t->alt ? "y" : "m";
            case TypeKind::Float: return t->alt ? (bad = true, "") : "f";
            case TypeKind::Double: return t->alt == 1 ? "e" : t->alt ? (bad = true, "") : "d";
            case TypeKind::Ptr: return t->nullp ? "Dn" : nullptr;
            case TypeKind::Struct: {
                StringView n = interner().name(t->sd->name);
                if (n == "__ftl_i128") return "n";
                if (n == "__ftl_u128") return "o";
                if (n.starts_with("__ftl_")) return bad = true, "";
                return nullptr;
            }
            default: return nullptr;
        }
    }

    String function_type(Type* f, usize first, u8 cv, u8 ref_qual) {
        String q = String(cv & Type::cv_volatile ? "V" : "") + (cv & Type::cv_const ? "K" : "");
        String r = ref_qual == 2 ? "O" : ref_qual ? "R" : "";
        String head = f->nx ? "DoF" : "F";
        auto body = [&] {
            String s = head + type(f->base);
            bool any = false;
            for (usize i = first; i < f->params.size(); ++i) s += type(Types::unqual(f->params[i])), any = true;
            if (f->variadic) s += "z";
            else if (!any) s += "v";
            return s + r + "E";
        };
        String k;
        {
            Override o(plain_, true);
            k = body();
        }
        auto whole = [&] { return unit(k, body); };
        return q.empty() ? whole() : unit(q + k, [&] { return q + whole(); });
    }

    String member_pointer(Type* t) {
        auto body = [&] {
            String c = "M" + type(t->mem_of);
            return c + (t->base->kind == TypeKind::Func && t->kind == TypeKind::Ptr
                            ? function_type(t->base, 1, t->pcv, t->mref)
                            : type(t->base));
        };
        String k;
        {
            Override o(plain_, true);
            k = body();
        }
        return unit(k, body);
    }

    Vec<Part> ns_parts(u32 ns) {
        Vec<Part> r;
        for (; ns; ns = p_.nss_[ns].parent) {
            StringView n = p_.nss_[ns].sym ? interner().name(p_.nss_[ns].sym) : StringView();
            if (n.empty() || n.starts_with("(tu")) internal = true, n = "_GLOBAL__N_1";
            bool std = !p_.nss_[ns].parent && (n == "std" || n == itanium_std);
            r.push_back({std ? String("St") : source_name(n), nullptr, std});
        }
        std::ranges::reverse(r);
        return r;
    }
    Vec<Part> class_parts(Type* t) {
        t = Types::unqual(t);
        if (!t->is_struct()) return bad = true, Vec<Part>{};
        StructDef* sd = t->sd;
        if (sd->is_closure || sd->local_fn || sd->local_class) internal = bad = true;
        Vec<Part> r = sd->outer ? class_parts(sd->outer) : ns_parts(sd->ns);
        // The bundled initializer_list has the standard's layout and name.
        const TemplateDef* td = sd->tmpl ? sd->tmpl : sd->spec_of;
        StringView n = interner().name(td ? td->name : sd->linkage_name ? sd->linkage_name : sd->name);
        if (usize c = n.rfind("::"); c != StringView::npos) n = n.substr(c + 2);
        if (r.empty() && !sd->outer && !sd->user_class && (td ? td->runtime : p_.cxx_lib_pos(sd->def_pos))) r.push_back({"St", nullptr, true});
        if (n.empty() || n.starts_with("__anon") || n.contains('<') || n.contains('@')) bad = internal = true;
        if (td && sd->bindings.empty() && sd->primary_args.empty()) bad = true;
        r.push_back({source_name(n), td ? sd : nullptr});
        return r;
    }
    Vec<Part> enum_parts(Type* t) {
        const Parser::EnumDef* d = p_.enum_def(t);
        if (!d) d = p_.enum_def(Types::unqual(t));
        if (!d || d->anon || d->key.empty()) return bad = internal = true, Vec<Part>{};
        StringView k(d->key);
        k = k.substr(0, k.find('#'));
        usize depth = 0, cut = 0;
        for (usize i = 0; i + 1 < k.size(); ++i) {
            depth += k[i] == '<', depth -= k[i] == '>';
            if (!depth && k[i] == ':' && k[i + 1] == ':') cut = i + 2;
        }
        Vec<Part> r = d->cls ? class_parts(d->cls) : ns_parts(d->ns);
        r.push_back({source_name(k.substr(cut))});
        return r;
    }

    String named(const Vec<Part>& parts) {
        if (bad || parts.empty()) return {};
        return nested(parts, "", true);
    }
    // `is_type` makes the complete name a candidate, which excludes functions.
    String nested(const Vec<Part>& parts, const String& quals, bool is_type) {
        bool in_std = parts[0].std;
        bool wrap = parts.size() > (in_std ? 2u : 1u);
        // Uncompressed text after each step. A template contributes two.
        struct Step {
            String key;
            const StructDef* args;
            usize part;
        };
        Vec<Step> steps;
        String k;
        for (usize i = 0; i < parts.size(); ++i) {
            k += parts[i].name;
            if (parts[i].std) continue;
            steps.push_back({k, nullptr, i});
            if (!parts[i].args) continue;
            {
                Override o(plain_, true);
                k += template_args(parts[i].args);
            }
            steps.push_back({k, parts[i].args, i});
        }
        if (plain_) return wrap ? "N" + quals + k + "E" : k;
        usize from = 0;
        String r = in_std ? "St" : "";
        for (usize i = is_type ? steps.size() : steps.size() - 1; i-- > 0;) {
            auto it = std::ranges::find(table_, steps[i].key);
            if (it == table_.end()) continue;
            r = ref(usize(it - table_.begin()));
            from = i + 1;
            break;
        }
        if (from == steps.size()) return r;
        for (usize i = from; i < steps.size(); ++i) {
            r += steps[i].args ? template_args(steps[i].args) : parts[steps[i].part].name;
            if (is_type || i + 1 < steps.size()) table_.push_back(steps[i].key);
        }
        return wrap ? "N" + quals + r + "E" : r;
    }

    String literal(Type* vty, i64 value) {
        if (!vty) vty = Types::int_type;
        vty = Types::unqual(vty);
        if (vty->nullp) return "LDnE";
        if (!vty->is_integer()) return bad = true, String();
        bool minus = !vty->is_unsigned() && !vty->enum_uns && value < 0;
        return "L" + type(vty) + (minus ? "n" : "") + std::to_string(minus ? 0 - u64(value) : u64(value)) + "E";
    }
    String argument(const TArg& a) {
        if (a.tt()) {
            Vec<Part> parts = ns_parts(a.tt()->ns);
            parts.push_back({source_name(interner().name(a.tt()->name))});
            return named(parts);
        }
        if (a.fn() || a.obj()) return bad = true, String();
        return a.ty ? type(a.ty) : literal(a.vty, a.value);
    }
    String template_args(const StructDef* sd) {
        String r = "I";
        for (const auto& [sym, a] : sd->primary_args.empty() ? sd->bindings : sd->primary_args) {
            if (a.ty && a.ty->kind == TypeKind::TParam && a.ty->pack && a.ty->count == Type::unknown_count) {
                r += "J";
                for (Type* e : a.ty->params) r += e->ntv ? literal(e->base, e->count) : type(e);
                r += "E";
            } else r += argument(a);
        }
        return r + "E";
    }

    String unqualified(Func* f) {
        StringView n = interner().name(f->method ? f->method : f->name);
        usize op = n.find("operator");
        while (op != StringView::npos && op && n[op - 1] != ':') op = n.find("operator", op + 1);
        bool is_op = op != StringView::npos && op + 8 < n.size() && !is_ident_char(n[op + 8]);
        if (is_op) n = n.substr(op);
        else if (usize c = n.rfind("::"); c != StringView::npos) n = n.substr(c + 2);
        if (!is_op) {
            if (n.empty() || n.contains('<')) bad = true;
            return source_name(n);
        }
        StringView o = n.substr(8);
        if (o.starts_with("\"\"")) {
            o = o.substr(2);
            while (o.starts_with(" ")) o = o.substr(1);
            return "li" + source_name(o);
        }
        usize arity = f->ty->params.size() - f->hidden + (f->cls && !f->is_static);
        static constexpr struct { StringView text, one, two; } ops[] = {
            {" new", "nw", "nw"}, {" new[]", "na", "na"}, {" delete", "dl", "dl"}, {" delete[]", "da", "da"},
            {"~", "co", "co"}, {"+", "ps", "pl"}, {"-", "ng", "mi"}, {"*", "de", "ml"}, {"/", "dv", "dv"},
            {"%", "rm", "rm"}, {"&", "ad", "an"}, {"|", "or", "or"}, {"^", "eo", "eo"}, {"=", "aS", "aS"},
            {"+=", "pL", "pL"}, {"-=", "mI", "mI"}, {"*=", "mL", "mL"}, {"/=", "dV", "dV"}, {"%=", "rM", "rM"},
            {"&=", "aN", "aN"}, {"|=", "oR", "oR"}, {"^=", "eO", "eO"}, {"<<", "ls", "ls"}, {">>", "rs", "rs"},
            {"<<=", "lS", "lS"}, {">>=", "rS", "rS"}, {"==", "eq", "eq"}, {"!=", "ne", "ne"}, {"<", "lt", "lt"},
            {">", "gt", "gt"}, {"<=", "le", "le"}, {">=", "ge", "ge"}, {"<=>", "ss", "ss"}, {"!", "nt", "nt"},
            {"&&", "aa", "aa"}, {"||", "oo", "oo"}, {"++", "pp", "pp"}, {"--", "mm", "mm"}, {",", "cm", "cm"},
            {"->*", "pm", "pm"}, {"->", "pt", "pt"}, {"()", "cl", "cl"}, {"[]", "ix", "ix"}, {" co_await", "aw", "aw"}};
        for (const auto& x : ops)
            if (x.text == o) return String(arity == 1 ? x.one : x.two);
        if (f->cls && arity == 1) return "cv" + type(f->ty->base);
        return bad = true, String();
    }
    static bool is_ident_char(char c) { return c == '_' || (c >= '0' && c <= '9') || (c | 32) >= 'a' && (c | 32) <= 'z'; }
};

// A block is an Apple ABI value. Let the host's libc++ construct, copy and
// destroy its own std::function. The bundled wrapper never crosses this call.
Expr* Parser::objc_block_import(Func* f, Expr* block, const Type* sig, SrcLoc loc) {
    Type* wrapper = f->ty->params.front()->base;
    auto action = [](const Type* t) {
        return t->base->kind == TypeKind::Void && t->params.empty() && !t->variadic && !t->nx
            && !t->fn_const && !t->fn_vol && !t->mref;
    };
    if (f->ty->base->kind != TypeKind::Void || f->ty->variadic || !action(sig) || !action(wrapper->base)
        || move_only_wrappers_.contains(wrapper->sd) || !native_external(f) || f->body || f->lazy || f->link)
        fatal(loc, "a block can only initialize std::function<void()> for a direct void host import");
    // The sole argument has no substitution in common with an ordinary
    // free function outside std. Apple's libc++ uses inline namespace __1.
    ItaniumMangler m(*this);
    String name = "_Z" + m.entity(f, {});
    if (m.bad || m.internal || name.starts_with("_ZSt") || name.starts_with("_ZNSt"))
        fatal(loc, "cannot name the Objective-C++ block import '{}'", signature(f));
    name += "NSt3__18functionI" + m.type(wrapper->base) + "EE";
    objc_block_imports_.insert(f);
    Func* target = native_import(name, void_type, {});
    Expr* address = cast(var_ref(native_slot(target), loc), ptr(void_type), true);
    return objc_rt("hypercc_macho_call_block", void_type, {address, block}, loc);
}

static const char* private_library_hint() {
    return parse_setup.sdk_library ? "" : " (standard classes need -stdlib=libc++: the bundled ones have a private layout)";
}

String Parser::native_symbol(Func* f) {
    if (auto it = native_names_.find(f); it != native_names_.end()) return it->second;
    if (auto it = prog_.host_names.find(f); it != prog_.host_names.end() && it->second[1])
        return String(interner().name(it->second[1] - 1));
    StringView plain = interner().name(plain_name(f->name));
    if (usize c = plain.rfind("::"); c != StringView::npos && f->extern_c) plain = plain.substr(c + 2);
    if (!f->cls && !lx_.asm_labels.empty())
        for (u32 sym : {f->name, f->extern_c ? interner().intern(plain) : f->name})
            if (auto it = lx_.asm_labels.find(u64{sym} << 32 | f->loc.line); it != lx_.asm_labels.end()) {
                StringView n = interner().name(it->second);
                return String(target_os_macos && n.starts_with("_") ? n.substr(1) : n);
            }
    if (f->extern_c || (f->runtime && !f->cls && !f->ns)) return String(plain);
    if (interner().name(f->name) == "__ftl_no_virtual_bases")
        fatal(f->used_from ? f->used_from->loc : f->loc, "--abi=itanium does not support classes with virtual bases");
    if (f->dispatch_of()) fatal(f->loc, "--abi=itanium does not support virtual bases (calling '{}')", signature(f));
    ItaniumMangler m(*this);
    String s = m.function(f, f->is_ctor ? "C2" : f->method == S_dtor ? "D2" : "");
    if (s.empty() || m.internal)
        fatal(f->loc, "--abi=itanium cannot name '{}', which this file uses but does not define{}", signature(f),
              private_library_hint());
    return s;
}

// The address of a function, as a variable whose initializer is a relocation.
Var* Parser::code_slot(Func* f) {
    while (f->link) f = f->link;
    for (auto& [wf, wg] : prog_.weak_addrs)
        if (wf == f) return wg;
    use(f);
    f->address_used = true;
    Var* g = new_global("__ftl_code." + String(interner().name(f->name)) + "." + std::to_string(prog_.weak_addrs.size()), long_type);
    g->has_init = true;
    prog_.weak_addrs.push_back({f, g});
    return g;
}

// A definition other files can link against. Inline functions and implicit
// instantiations stay private: every file that uses one emits its own copy.
bool Parser::native_external(Func* f) {
    if (f->runtime || f->dispatcher || f->fp_thunk || (f->attrs & FnAttr::Internal) || f->inst_of || f->tmpl_inst) return false;
    if (f->declared_inline || f->in_class || f->inline_out_of_class || f->constexpr_kind >= 2 || f->implicit) return false;
    if (f->cls) for (Type* c = f->cls; c; c = c->sd->outer) if (c->sd->tmpl || c->sd->local_class) return false;
    return true;
}

void Parser::use_native_definitions() {
    const Vec<String>* only = parse_setup.macho_exports;
    if (!only)
        for (usize i = 0; i < native_defs_.size(); ++i)
            if (Func* f = native_defs_[i]; native_external(f)) use(f);
    do drain_lazy();
    while (finish_vtables());
}

// A member function that is not declared or defaulted in the class body counts
// as provided by the user, even if it is defaulted later.
bool Parser::user_provided(const Func* f) { return !f->defaulted || std::ranges::contains(native_defs_, f); }

bool Parser::native_trivial_dtor(Type* t) {
    t = t->elem();
    if (!t->is_struct()) return true;
    if (t->is_owning() || !t->sd->vbases.empty()) return false;
    if (const Func* d = t->sd->dtor; d && !d->implicit && (d->is_virtual || user_provided(d))) return false;
    return std::ranges::all_of(t->sd->bases, [&](const BaseSpec& b) { return native_trivial_dtor(b.ty); })
        && std::ranges::all_of(t->sd->fields, [&](const Field& f) { return !f.arc_strong && native_trivial_dtor(f.ty); });
}

Parser::CopyState Parser::copy_state(Type* t, bool move) {
    using enum CopyState;
    t = Types::unqual(t->elem());
    if (!t->is_struct()) return t->kind == TypeKind::Ref && t->rref && !move ? Unusable : Trivial;
    if (t->is_owning()) return Provided;
    StructDef* sd = t->sd;
    auto declared = [&](SpecialMember k) {
        return sd->sm.del(sm_bit(k)) || any_of(sd->methods, [&](Func* m) { return !m->implicit && !m->ineligible && special_member_kind(sd, m) == k; });
    };
    SpecialMember kind = move ? SpecialMember::MoveCtor : SpecialMember::CopyCtor;
    if (sd->sm.del(sm_bit(kind))) return Unusable;
    if (!declared(kind)) {
        // A class without a move constructor has none to consider. A declared
        // move operation deletes the implicit copy constructor.
        if (move ? no_implicit_move(sd) : declared(SpecialMember::MoveCtor) || declared(SpecialMember::MoveAssign)) return Unusable;
    }
    for (Func* m : sd->methods)
        if (!m->implicit && !m->ineligible && special_member_kind(sd, m) == kind && user_provided(m)) return Provided;
    CopyState r = sd->polymorphic || !sd->vbases.empty() ? Provided : Trivial;
    auto part = [&](Type* p) {
        CopyState s = copy_state(p, move);
        // Moving a part without a move constructor copies it.
        if (s == Unusable && move) s = copy_state(p, false);
        if (s == Unusable) r = Unusable;
        else if (s == Provided && r == Trivial) r = Provided;
    };
    for (const BaseSpec& b : sd->bases) part(b.ty);
    for (const Field& f : sd->fields) part(f.ty);
    return r;
}

// Whether the copy constructor is non-trivial, deleted or not. One that the user
// did not provide is as trivial as those of the parts.
bool Parser::native_copies(Type* t) {
    t = t->elem();
    if (!t->is_struct()) return false;
    StructDef* sd = t->sd;
    if (t->is_owning() || sd->polymorphic || !sd->vbases.empty()) return true;
    for (Func* m : sd->methods)
        if (!native_deleted_copies_.contains(sd) && !m->implicit && !m->ineligible && special_member_kind(sd, m) == SpecialMember::CopyCtor && user_provided(m)) return true;
    return any_of(sd->bases, [&](const BaseSpec& b) { return native_copies(b.ty); })
        || any_of(sd->fields, [&](const Field& f) { return native_copies(f.ty); });
}

// Clang can pass an ARC-only record in registers and give its destructor
// to the callee. Neither ordinary C++ convention carries that ownership.
static bool native_arc_fields(Type* t) {
    t = t->elem();
    if (!t->is_struct() || !t->sd) return false;
    return any_of(t->sd->bases, [](const BaseSpec& b) { return native_arc_fields(b.ty); })
        || any_of(t->sd->fields, [](const Field& f) { return f.arc_strong || (f.ty && native_arc_fields(f.ty)); });
}

// Section 3.1.1: a class is trivial for calls when its destructor and every
// copy and move constructor that is not deleted are trivial, and one is left.
// Apple platforms keep the rule from before C++11, without move constructors:
// Clang passes a class there by address only for its destructor or copies.
bool Parser::passed_by_address(Type* t) {
    if (lex_options.objc_arc && native_arc_fields(t))
        fatal("--abi=itanium cannot pass a class with strong ARC fields by value");
    if (!native_trivial_dtor(t)) return true;
    if (target_os_macos) return native_copies(t);
    CopyState copy = copy_state(t, false), move = copy_state(t, true);
    return copy == CopyState::Provided || move == CopyState::Provided || (copy == CopyState::Unusable && move == CopyState::Unusable);
}

void Parser::finish_native() {
    prog_.native = std::make_unique<NativeProgram>();
    itanium_merged_vars();
    NativeProgram& n = *prog_.native;
    n.dtor_name = S_dtor;
    n.name = [this](Func* f) { return native_symbol(f); };
    n.by_address = [this](Type* t) { return passed_by_address(t); };
    const Vec<String>* only = parse_setup.macho_exports;
    UnorderedSet<StringView> found;
    UnorderedSet<const Func*> seen;
    auto add = [&](Func* f, StringView variant) {
        String s;
        if (variant.empty()) {
            if (!f->extern_c) {
                ItaniumMangler m(*this);
                s = m.function(f);
                if (m.internal) return;
            } else s = native_symbol(f);
        } else {
            ItaniumMangler m(*this);
            s = m.function(f, variant);
            if (m.internal) return;
        }
        if (only) {
            auto it = std::ranges::find(*only, s);
            if (s.empty() || it == only->end()) return;
            found.insert(*it);
        } else if (s.empty()) {
            fatal(f->loc, "--abi=itanium cannot spell the native name of '{}'{}", signature(f), private_library_hint());
        }
        n.exports.push_back({f, s});
    };
    auto define = [&](Func* f) {
        while (f->link) f = f->link;
        if (!f->body || !seen.insert(f).second || (!only && !native_external(f)) || f->runtime
            || (f->attrs & FnAttr::Internal) || f->dispatcher || f->fp_thunk) return;
        if (f->is_ctor) add(f, "C1"), add(f, "C2");
        else if (f->method == S_dtor) {
            add(f, "D1"), add(f, "D2");
            if (auto it = deleting_dtors_.find(f->cls->sd); it != deleting_dtors_.end() && it->second->body && !only)
                n.exports.push_back({it->second, native_names_.at(it->second)});
        }
        else add(f, "");
    };
    for (Func* f : native_defs_) define(f);
    if (!only)
        for (Func* f : native_thunks_) n.exports.push_back({f, native_names_.at(f)});
    if (only) {
        for (usize i = 0; i < prog_.funcs.size(); ++i) define(prog_.funcs[i]);
        for (const String& s : *only)
            if (!found.contains(s)) fatal("--export={}: no definition has this native name", s);
    }
    // Variables with external linkage, defined here or elsewhere.
    UnorderedSet<const Var*> own(native_var_defs_.begin(), native_var_defs_.end());
    for (Var* g : prog_.globals) {
        if (!g || g->alias) continue;
        bool import = g->undefined;
        if (!import && (only || !own.contains(g)) && !native_strong_.contains(g)) continue;
        StringView name = interner().name(g->name);
        if (auto it = native_var_names_.find(g); it != native_var_names_.end()) name = it->second;
        if (name.starts_with("__ftl_")) continue;
        String s = native_variable(g);
        // Lowering reports an unnamed variable if anything refers to it.
        if (s.empty()) continue;
        n.variables.push_back({g, s, u8(import ? 1 : 2)});
        if (import) g->undefined = false;
    }
    // Both Objective-C++ and plain C++ with native handlers use the
    // sectioned Mach-O writer, including for RTTI and weak data.
    if (lex_options.objc || parse_setup.native_cleanup)
        for (const auto& [g, name, link] : n.variables) {
            if (prog_.host_vars.contains(g)) continue;
            HostVar& h = prog_.host_vars[g];
            h.symbol = interner().intern(name);
            h.imported = link == 1;
            h.exported = !h.imported;
            h.weak = link == 3;
        }
}

String Parser::native_variable(Var* g) {
    if (auto it = native_var_names_.find(g); it != native_var_names_.end()) return it->second;
    if (auto it = native_statics_.find(g); it != native_statics_.end()) {
        ItaniumMangler m(*this);
        String s = m.variable(it->second.first, interner().name(it->second.second));
        return m.internal ? String() : s;
    }
    StringView name = interner().name(g->name);
    if (u32 label = asm_label(g->name, g->loc)) {
        StringView l = interner().name(label);
        return String(target_os_macos && l.starts_with("_") ? l.substr(1) : l);
    }
    if (name.contains('<') || name.contains('(') || name.contains('.')) return {};
    auto ns = native_var_ns_.find(g);
    if (ns == native_var_ns_.end()) return String(name);
    if (usize c = name.rfind("::"); c != StringView::npos) name = name.substr(c + 2);
    ItaniumMangler m(*this);
    String s = m.variable(ns->second, name);
    return m.internal ? String() : s;
}

// Virtual functions.
//
// The order of the slots follows section 2.5 of the Itanium C++ ABI. A class
// starts with the slots of its primary base. Its own virtual functions follow
// in declaration order unless they replace a slot there. A destructor takes
// two slots, complete and deleting.

static bool is_dtor(const Func* f) { return f->method == S_dtor; }

bool Parser::covariant_adjusts(Type* from, Type* to) {
    if (from->kind != to->kind || (from->kind != TypeKind::Ptr && from->kind != TypeKind::Ref)) return false;
    if (!from->base->is_struct() || !to->base->is_struct() || from->base->sd == to->base->sd) return false;
    u32 off = 0;
    return is_base_of(to->base, from->base, &off) && off;
}

const BaseSpec* Parser::primary_base(const StructDef* sd) {
    for (const BaseSpec& b : sd->bases)
        if (!b.is_virtual && b.ty->sd->polymorphic) return &b;
    return nullptr;
}

const Vec<Parser::VirtualSlot>& Parser::virtual_slots(Type* cls) {
    auto [it, fresh] = virtual_slots_.try_emplace(cls->sd);
    if (!fresh) return *it->second;
    it->second = std::make_unique<Vec<VirtualSlot>>();
    Vec<VirtualSlot>& r = *it->second;
    StructDef* sd = cls->sd;
    if (!sd->vbases.empty()) fatal(peek().loc(), "--abi=itanium does not support virtual bases (in '{}')", Types::display(cls));
    if (const BaseSpec* p = primary_base(sd)) r = virtual_slots(p->ty);
    auto append = [&](Func* f) {
        r.push_back({f, false});
        if (is_dtor(f)) r.push_back({f, true});
    };
    for (Func* m : sd->methods) {
        if (!m->is_virtual || m->is_static || m->is_ctor || (is_dtor(m) && m->implicit)) continue;
        bool found = false;
        for (VirtualSlot& s : r) {
            if (is_dtor(m) ? !is_dtor(s.decl) : !overrides(m, s.decl)) continue;
            // A result that needs adjusting keeps the old slot for old callers.
            if (!is_dtor(m) && covariant_adjusts(m->ty->base, s.decl->ty->base)) continue;
            s.decl = m, found = true;
        }
        if (!found) append(m);
    }
    auto virtual_dtor = [](this auto& self, const StructDef* c) -> bool {
        return any_of(c->methods, [](const Func* m) { return is_dtor(m) && m->is_virtual; })
            || any_of(c->bases, [&](const BaseSpec& b) { return self(b.ty->sd); });
    };
    if (none_of(r, [](const VirtualSlot& s) { return is_dtor(s.decl); }) && virtual_dtor(sd))
        if (Func* d = full_dtor(cls)) append(d);
    return r;
}

i64 Parser::virtual_slot(Func* f, bool deleting) {
    const Vec<VirtualSlot>& v = virtual_slots(f->cls);
    for (usize i = 0; i < v.size(); ++i)
        if (v[i].deleting == deleting && (v[i].decl == f || (is_dtor(f) && is_dtor(v[i].decl)))) return i64(i);
    fatal(f->loc, "internal: '{}' has no virtual table slot", signature(f));
}

// Calls through a slot of the object's table. `d` has the parameters of `f`.
void Parser::build_native_dispatcher(Func* f, Func* d, bool deleting) {
    // A class with virtual bases has no native table yet. The call is an error
    // only if something uses it, which library headers do not.
    if (d->body || !f->cls->sd->vbases.empty()) return;
    SrcLoc loc = f->loc;
    if (d->va) fatal(loc, "--abi=itanium does not support variadic virtual functions");
    Override in_d(fn_, d);
    Var* self = d->params[f->hidden - 1];
    bool sret = f->ty->base->is_aggregate();
    ThinVec<Type*> ps(f->ty->params.begin() + (f->hidden - 1), f->ty->params.end());
    Type* fty = func(f->ty->base, std::move(ps), false);
    Type* word = ptr(ptr(void_type));
    Expr* table = un(ExprKind::Deref, word, cast(bin(ExprKind::Add, ptr(char_type), cast(var_node(self, self->ty, loc), ptr(char_type)),
                                                     int_lit(f->cls->sd->cid_offset, long_type, loc)), ptr(word)));
    Expr* target = un(ExprKind::Deref, ptr(void_type),
                      cast(bin(ExprKind::Add, ptr(char_type), cast(table, ptr(char_type)),
                               int_lit(8 * virtual_slot(f, deleting), long_type, loc)), word));
    Func* by = dispatcher_for(fty, false);
    Expr* c = mk(ExprKind::Call, sret ? void_type : f->ty->base, loc);
    c->fn = by;
    use(by);
    for (Var* p : d->params) c->args().push_back(var_node(p, p->ty, loc));
    c->args().push_back(cast(target, long_type));
    bool none = sret || f->ty->base->kind == TypeKind::Void;
    d->body = block_of({none ? expr_stmt(c, loc) : return_of(c, loc)}, loc);
}

// A copy of `f`'s declaration that the vtable or a delete expression can
// refer to separately.
Func* Parser::native_variant(Func* f, StringView suffix) {
    Func* d = arena().make<Func>();
    *d = *f;
    // The original body's landing pad refers to its own locals. The variant
    // calls that body and has a fresh set of parameters and locals.
    if (d->rare.get().objc_unwind) d->rare.own().objc_unwind = nullptr;
    d->name = interner().intern(String(interner().name(f->name)) + String(suffix) + "." + std::to_string(native_variants_++));
    d->inst_of = nullptr, d->lazy = nullptr, d->body = nullptr, d->link = nullptr, d->next_overload = nullptr;
    d->is_virtual = d->referenced = d->queued = d->extern_c = false;
    d->constexpr_kind = 0;
    d->attrs |= FnAttr::Internal;
    d->params.clear(), d->locals.clear();
    for (usize i = 0; i < f->ty->params.size(); ++i) {
        Var* v = new_var(i + 1 == f->hidden ? S_this : 0, f->ty->params[i]);
        d->params.push_back(v), d->locals.push_back(v);
    }
    if (f->ty->base->is_aggregate()) d->params[0]->name = sym_ret_;
    prog_.funcs.push_back(d);
    return d;
}

Func* Parser::deleting_dispatcher(Func* dtor) {
    Func*& d = deleting_dispatchers_[dtor];
    if (d) return d;
    d = native_variant(dtor, ".delete");
    build_native_dispatcher(dtor, d, true);
    return d;
}

// Whether another file owns the definition of `f`.
bool Parser::native_elsewhere(Func* f) {
    return !f->body && !f->lazy && !f->implicit && !f->defaulted && !f->runtime;
}

Func* Parser::deleting_dtor(Type* cls) {
    Func*& d = deleting_dtors_[cls->sd];
    if (d) return d;
    Func* dtor = full_dtor(cls);
    d = native_variant(dtor, ".deleting");
    ItaniumMangler m(*this);
    if (String s = m.function(dtor, "D0"); !s.empty() && !m.internal) native_names_[d] = s;
    if (native_elsewhere(dtor)) return d;
    SrcLoc loc = dtor->loc;
    Override in_d(fn_, d);
    use(dtor);
    Var* self = d->params[dtor->hidden - 1];
    Expr* c = mk(ExprKind::Call, void_type, loc);
    c->fn = dtor;
    c->args().push_back(var_node(self, self->ty, loc));
    Expr* release = class_release(cls, var_node(self, self->ty, loc), nullptr, false, false, loc);
    d->body = block_of({expr_stmt(c, loc), expr_stmt(cast(release, void_type), loc)}, loc);
    return d;
}

// The function a slot refers to: `impl` itself, or a thunk that moves `this`
// to the overrider's class and the result back to the slot's type.
Func* Parser::virtual_thunk(Func* impl, i64 delta, Type* ret) {
    bool convert = covariant_adjusts(impl->ty->base, ret);
    if (!delta && !convert) return impl;
    for (const auto& t : virtual_thunks_)
        if (t.impl == impl && t.delta == delta && (!convert ? !t.ret : t.ret && t.ret->base->sd == ret->base->sd)) return t.fn;
    Func* d = native_variant(impl, ".thunk");
    virtual_thunks_.push_back({impl, delta, convert ? ret : nullptr, d});
    // Callers that know the class refer to a thunk by name, so the file that
    // defines the function provides it.
    if (impl->body && (native_external(impl) || (deleting_dtors_.contains(impl->cls->sd) && impl == deleting_dtors_.at(impl->cls->sd)
                                                 && native_external(full_dtor(impl->cls))))) {
        auto it = native_names_.find(impl);
        String s = it != native_names_.end() ? it->second : ItaniumMangler(*this).function(impl, is_dtor(impl) ? "D1" : "");
        auto offset = [](i64 n) { return "h" + (n < 0 ? "n" + std::to_string(-n) : std::to_string(n)) + "_"; };
        u32 to = 0;
        if (convert) is_base_of(ret->base, impl->ty->base->base, &to);
        if (s.size() > 2) native_names_[d] = "_ZT" + (convert ? "c" + offset(delta) + offset(to) : offset(delta)) + s.substr(2), native_thunks_.push_back(d);
    }
    SrcLoc loc = impl->loc;
    if (convert) {
        d->ty = arena().make<Type>(*impl->ty);
        d->ty->ptr_cache = nullptr, d->ty->unq = d->ty->quals = nullptr;
        d->ty->base = ret;
    }
    Override in_d(fn_, d);
    use(impl);
    bool sret = impl->ty->base->is_aggregate();
    Expr* c = mk(ExprKind::Call, sret ? void_type : impl->ty->base, loc);
    c->fn = impl;
    for (usize i = 0; i < d->params.size(); ++i) {
        Expr* v = var_node(d->params[i], d->params[i]->ty, loc);
        if (i + 1 == impl->hidden && delta)
            v = cast(bin(ExprKind::Add, ptr(char_type), cast(v, ptr(char_type)), int_lit(delta, long_type, loc)), d->params[i]->ty);
        c->args().push_back(v);
    }
    bool none = sret || impl->ty->base->kind == TypeKind::Void;
    d->body = block_of({none ? expr_stmt(c, loc) : return_of(covariant_return(c, ret, loc), loc)}, loc);
    return d;
}

// Subobjects with a table pointer of their own, in table order.
void Parser::table_views(Type* cls, u32 at, bool shared, Vec<Pair<Type*, u32>>& out) {
    if (!shared) out.push_back({cls, at});
    const BaseSpec* p = primary_base(cls->sd);
    for (const BaseSpec& b : cls->sd->bases)
        if (!b.is_virtual && b.ty->sd->polymorphic) table_views(b.ty, at + b.offset, &b == p, out);
}

Var* Parser::vtable_of(Type* cls) {
    cls = Types::unqual(cls);
    Var*& v = vtables_[cls->sd];
    if (!v) {
        v = new_global("__ftl_vtable." + String(interner().name(cls->sd->name)) + "." + std::to_string(vtable_order_.size()), long_type);
        vtable_order_.push_back(cls);
    }
    return v;
}

// The offset of a view's address point in the group.
i64 Parser::address_point(Type* cls, u32 at) {
    Vec<Pair<Type*, u32>> views;
    table_views(cls, 0, false, views);
    i64 word = 0;
    for (auto& [t, o] : views) {
        if (o == at) return 8 * (word + 2);
        word += 2 + i64(virtual_slots(t).size());
    }
    fatal(peek().loc(), "internal: no virtual table view");
}

Expr* Parser::store_vtable(Type* cls, Expr* obj) {
    if (!cls->sd->vbases.empty()) {
        Func*& u = native_import_functions_["virtual bases"];
        if (!u) u = internal_func(interner().intern("__ftl_no_virtual_bases"), void_type, {}), u->is_noexcept = true;
        return call(u, {}, obj->loc);
    }
    Vec<Pair<Type*, u32>> views;
    table_views(cls, 0, false, views);
    if (!cls->sd->has_objects) cls->sd->has_objects = true, object_classes_.push_back(cls->sd);
    Expr* r = nullptr;
    for (auto& [t, at] : views) {
        Expr* p = bin(ExprKind::Add, ptr(char_type), cast(addr_of(var_ref(vtable_of(cls), obj->loc)), ptr(char_type)),
                      int_lit(address_point(cls, at), long_type));
        Expr* s = assign(member(obj, at, ptr(char_type)), p);
        r = r ? comma(r, s) : s;
    }
    return r;
}

// The first non-inline, non-pure virtual function. The file that defines it
// owns the table. Apple decides by the end of the file, not of the class.
Func* Parser::key_function(Type* cls) {
    for (Type* c = cls; c; c = c->sd->outer) if (c->sd->tmpl || c->sd->local_class || c->sd->is_closure) return nullptr;
    for (Func* m : cls->sd->methods)
        if (m->is_virtual && !m->is_pure && !m->in_class && !m->declared_inline && !m->inline_out_of_class && !m->implicit
            && m->constexpr_kind < 2 && !(m->defaulted && !std::ranges::contains(native_defs_, m)))
            return m;
    return nullptr;
}

Var* Parser::native_import(const String& symbol) {
    Var*& g = native_var_imports_[symbol];
    if (!g) {
        g = new_global("__ftl_import." + symbol, long_type);
        g->undefined = true;
        native_var_names_[g] = symbol;
    }
    return g;
}

Func* Parser::native_import_function(const String& symbol, Type* ret, ListRef<Type*> ps) {
    Func*& f = native_import_functions_[symbol];
    if (!f) {
        f = internal_func(interner().intern("__ftl_import." + symbol), ret, ps);
        f->runtime = f->c_runtime = false, f->extern_c = true;
        f->is_noexcept = true;
        native_names_[f] = symbol;
    }
    return f;
}

Var* Parser::typeinfo_of(Type* cls) {
    cls = Types::unqual(cls);
    Var*& v = typeinfos_[cls->sd];
    if (v) return v;
    Func* key = cls->sd->polymorphic ? key_function(cls) : nullptr;
    ItaniumMangler m(*this);
    String symbol = m.special("TI", cls);
    bool local = symbol.empty() || m.internal;
    if (key && native_elsewhere(key) && !local) return v = native_import(symbol);
    Var* g = v = new_global("__ftl_typeinfo." + String(interner().name(cls->sd->name)) + "." + std::to_string(typeinfos_.size()), long_type);
    String text = local ? std::to_string(interner().name(cls->sd->name).size()) + String(interner().name(cls->sd->name))
                        : ItaniumMangler(*this).type(cls);
    Var* name = new_global("__ftl_typename." + std::to_string(typeinfos_.size()), char_type);
    name->data().assign(text.begin(), text.end()), name->data().push_back(0);
    name->has_init = true;
    if (key && !local) {
        native_var_names_[g] = symbol, native_strong_.insert(g);
        native_var_names_[name] = ItaniumMangler(*this).special("TS", cls), native_strong_.insert(name);
        if (auto it = native_visibility_.find(cls->sd); it != native_visibility_.end())
            native_visibility_[g] = native_visibility_[name] = it->second;
    }
    StructDef* sd = cls->sd;
    usize n = sd->bases.size();
    bool simple = n == 1 && !sd->bases[0].is_virtual && sd->bases[0].is_public && !sd->bases[0].offset;
    StringView kind = !n ? "17__class_type_info" : simple ? "20__si_class_type_info" : "21__vmi_class_type_info";
    Vec<u8>& data = g->data();
    data.assign(!n ? 16 : simple ? 24 : 24 + 16 * n, 0);
    g->has_init = true;
    auto refer = [&](u32 at, Var* to, i64 addend) { g->relocs().push_back({at, -1, to, addend}); };
    refer(0, native_import("_ZTVN10__cxxabiv1" + String(kind) + "E"), 16);
    // Apple marks the name of information that several files may define.
    refer(8, name, key || local || !target_os_macos ? 0 : LONG_MIN);
    if (simple) refer(16, typeinfo_of(sd->bases[0].ty), 0);
    else if (n) {
        u32 flags = 0;
        Vec<Type*> all;
        auto walk = [&](auto& self, const StructDef* c) -> void {
            for (const BaseSpec& b : c->bases) {
                if (any_of(all, [&](Type* t) { return t->sd == b.ty->sd; })) flags |= 1;
                all.push_back(b.ty);
                self(self, b.ty->sd);
            }
        };
        walk(walk, sd);
        u32 count = u32(n);
        std::memcpy(data.data() + 16, &flags, 4), std::memcpy(data.data() + 20, &count, 4);
        for (usize i = 0; i < n; ++i) {
            const BaseSpec& b = sd->bases[i];
            i64 of = i64(b.offset) << 8 | (b.is_public ? 2 : 0);
            Var* base = typeinfo_of(b.ty);
            typeinfos_[cls->sd]->relocs().push_back({u32(24 + 16 * i), -1, base, 0});
            std::memcpy(typeinfos_[cls->sd]->data().data() + 32 + 16 * i, &of, 8);
        }
    }
    return g;
}

// Fills in every table that this file constructs or owns.
bool Parser::finish_vtables() {
    for (Type* c : poly_classes_)
        if (Func* k = c->sd->complete && c->sd->vbases.empty() && !c->sd->has_objects ? key_function(c) : nullptr;
            k && std::ranges::contains(native_defs_, k)) {
            Var* v = vtable_of(c);
            (void)v;
        }
    bool changed = false;
    for (; vtables_done_ < vtable_order_.size(); ++vtables_done_) {
        changed = true;
        Type* cls = vtable_order_[vtables_done_];
        Func* key = key_function(cls);
        ItaniumMangler m(*this);
        String symbol = m.special("TV", cls);
        bool local = symbol.empty() || m.internal;
        Var* v = vtable_of(cls);
        if (key && native_elsewhere(key) && !local) {
            v->undefined = true;
            native_var_names_[v] = symbol;
            continue;
        }
        if (key && !local) {
            native_var_names_[v] = symbol, native_strong_.insert(v);
            if (auto it = native_visibility_.find(cls->sd); it != native_visibility_.end()) native_visibility_[v] = it->second;
        }
        Vec<Pair<Type*, u32>> views;
        table_views(cls, 0, false, views);
        Vec<u8> data;
        Vec<Var::Reloc> relocs;
        auto word = [&](i64 n) {
            usize at = data.size();
            data.resize(at + 8);
            std::memcpy(data.data() + at, &n, 8);
        };
        auto refer = [&](Var* to) { relocs.push_back({u32(data.size()), -1, to, 0}), word(0); };
        Var* info = typeinfo_of(cls);
        for (auto& [t, at] : views) {
            word(-i64(at));
            refer(info);
            for (const VirtualSlot& s : virtual_slots(t)) {
                if (is_dtor(s.decl)) {
                    Func* d = s.deleting ? deleting_dtor(cls) : full_dtor(cls);
                    refer(code_slot(virtual_thunk(d, -i64(at), d->ty->base)));
                    continue;
                }
                u32 to = 0;
                Func* impl = subobject_overrider(cls, at, s.decl, &to);
                if (impl->is_pure && !impl->body && !impl->lazy) {
                    refer(code_slot(native_import_function("__cxa_pure_virtual", void_type, {})));
                    continue;
                }
                refer(code_slot(virtual_thunk(impl, i64(to) - i64(at), s.decl->ty->base)));
            }
        }
        v->data() = std::move(data);
        v->relocs() = std::move(relocs);
        v->has_init = true;
    }
    for (usize i = 0; i < native_defs_.size(); ++i) {
        Func* f = native_defs_[i];
        if (!f->cls || !f->is_virtual || !native_external(f) || !f->cls->sd->vbases.empty()) continue;
        if (is_dtor(f) && !deleting_dtors_.contains(f->cls->sd)) deleting_dtor(f->cls), changed = true;
        if (!thunk_checked_.insert(f).second) continue;
        usize before = virtual_thunks_.size();
        Vec<Pair<Type*, u32>> views;
        table_views(f->cls, 0, false, views);
        for (auto& [t, at] : views)
            for (const VirtualSlot& s : virtual_slots(t)) {
                u32 to = 0;
                if (is_dtor(s.decl) != is_dtor(f)) continue;
                if (is_dtor(f)) {
                    Func* d = s.deleting ? deleting_dtor(f->cls) : f;
                    virtual_thunk(d, -i64(at), d->ty->base);
                } else if (subobject_overrider(f->cls, at, s.decl, &to) == f)
                    virtual_thunk(f, i64(to) - i64(at), s.decl->ty->base);
            }
        changed |= virtual_thunks_.size() != before;
    }
    return changed;
}

Expr* Parser::native_dynamic_cast(Expr* p, Type* from, Type* target, SrcLoc loc) {
    if (!target) {
        Expr* table = un(ExprKind::Deref, ptr(char_type), cast(p, ptr(ptr(char_type))));
        Expr* top = un(ExprKind::Deref, long_type, cast(bin(ExprKind::Sub, ptr(char_type), table, int_lit(16, long_type, loc)), ptr(long_type)));
        return bin(ExprKind::Add, ptr(char_type), cast(p, ptr(char_type)), top);
    }
    Func* f = native_import_function("__dynamic_cast", ptr(void_type), {ptr(void_type), ptr(void_type), ptr(void_type), long_type});
    // Without a hint the runtime searches the hierarchy.
    return call(f, {cast(p, ptr(void_type)), cast(addr_of(var_ref(typeinfo_of(from), loc)), ptr(void_type)),
                    cast(addr_of(var_ref(typeinfo_of(target), loc)), ptr(void_type)), int_lit(-1, long_type, loc)}, loc);
}

// Allocation goes through the program's operators, which any file can replace.
Expr* Parser::native_alloc_call(bool is_new, bool array, const Vec<Expr*>& args, SrcLoc loc) {
    String symbol = is_new ? (array ? "_Znam" : "_Znwm") : (array ? "_ZdaPv" : "_ZdlPv");
    Vec<Expr*> pass{cast(rvalue(args[0]), is_new ? ulong_type : ptr(void_type))};
    Vec<Type*> types{pass[0]->ty};
    for (usize i = 1; i < args.size(); ++i) {
        Type* t = Types::unqual(unref(args[i]->ty));
        if (class_named(t, "nothrow_t")) {
            symbol += "RKSt9nothrow_t";
            pass.push_back(cast(addr_of(args[i]->is_lvalue() ? args[i] : materialize(args[i])), ptr(void_type)));
        } else if (t->is_enum && t->size == 8) {
            symbol += "St11align_val_t";
            pass.push_back(cast(rvalue(args[i]), ulong_type));
        } else if (!is_new && t->is_integer() && i == 1) {
            symbol += "m";
            pass.push_back(cast(rvalue(args[i]), ulong_type));
        } else return nullptr;
        types.push_back(pass.back()->ty);
    }
    return call(native_import_function(symbol, is_new ? ptr(void_type) : void_type, types), pass, loc);
}

Expr* Parser::native_rt_call(StringView name, const Vec<Expr*>& args, SrcLoc loc) {
    if (name == "free") return native_alloc_call(false, false, args, loc);
    if (name == "alloc") return native_alloc_call(true, false, args, loc);
    if (name != "aligned_alloc" && name != "__ftl_alloc_aligned") return nullptr;
    Vec<Expr*> pass{cast(args[1], ulong_type), cast(args[0], ulong_type)};
    return call(native_import_function("_ZnwmSt11align_val_t", ptr(void_type), {ulong_type, ulong_type}), pass, loc);
}

// Type information.

Type* Parser::sdk_class(StringView name) {
    static const u32 std = interner().intern(itanium_std);
    u32 sym = interner().intern(name);
    for (u32 ns = 1; ns < nss_.size(); ++ns)
        if ((nss_[ns].sym == std && !nss_[ns].parent) || (nss_[ns].inl && nss_[nss_[ns].parent].sym == std))
            if (const Entry* e = lookup_in(ns, sym, false); e && e->kind == EntryKind::Type)
                if (Type* t = static_cast<Type*>(e->p); t->is_class() && t->sd->complete) return t;
    return nullptr;
}

// Construct a libc++ exception directly in the runtime's allocation. If
// evaluation of the message or the constructor throws, release that storage
// before unwinding the surrounding scope. Once __cxa_throw runs, the runtime
// owns the object and calls the complete destructor after the last handler.
Expr* Parser::native_sdk_throw(Type* t, Expr* e, SrcLoc loc) {
    static constexpr StringView supported[] = {
        "logic_error", "domain_error", "invalid_argument", "length_error", "out_of_range",
        "runtime_error", "range_error", "overflow_error", "underflow_error",
        "bad_alloc", "bad_array_new_length", "bad_variant_access"
    };
    if (!objc_native_cleanup() || !t->sd->vbases.empty() || !t->size || t->align > 16
        || e->kind != ExprKind::Comma || e->b->kind != ExprKind::Var || !e->b->var->prvalue)
        return nullptr;
    StringView name = interner().name(t->sd->name);
    if (!std::ranges::contains(supported, name) || sdk_class(name) != t) return nullptr;
    Func* dtor = full_dtor(t);
    if (!dtor) return nullptr;
    Type* raw = ptr(void_type);
    Var* storage = new_temp(raw, loc);
    Expr* obj = deref(cast(var_ref(storage, loc), ptr(t)), loc);
    Expr* init = elide_into(obj, e);
    if (!init) return nullptr;
    Expr* alloc;
    {
        Override no_check(no_exc_check_, true);
        Func* acquire = native_import_function("__cxa_allocate_exception", raw, {ulong_type});
        Func* release = native_import_function("__cxa_free_exception", void_type, {raw});
        alloc = assign(var_ref(storage, loc), call(acquire, {int_lit(t->size, ulong_type, loc)}, loc));
        Vec<Expr*> calls;
        calls_in(e, calls);
        for (Expr* c : calls) {
            c->b = comma(call(release, {var_ref(storage, loc)}, loc), c->b);
            objc_needs_cleanup_ = true;
        }
    }
    Expr* info = cast(addr_of(var_ref(typeinfo_of(t), loc)), raw);
    Expr* destroy = cast(var_ref(code_slot(dtor), loc), raw);
    Func* raise = native_import_function("__cxa_throw", void_type, {raw, raw, raw});
    raise->is_noexcept = false;
    return comma(comma(alloc, init), call(raise, {var_ref(storage, loc), info, destroy}, loc));
}

Var* Parser::typeinfo_of_any(Type* t) {
    t = Types::unqual(t);
    if (t->is_class()) return typeinfo_of(t);
    ItaniumMangler m(*this);
    String text = m.type(t);
    if (text.empty()) fatal(peek().loc(), "--abi=itanium does not support 'typeid' of '{}'", Types::display(t));
    // The runtime provides the fundamental types and pointers to them.
    StringView base = text;
    if (base.starts_with("PK")) base = base.substr(2);
    else if (base.starts_with("P")) base = base.substr(1);
    bool fundamental = !m.internal && ((base.size() == 1 && StringView("vbcahstijlmxynofde").contains(base[0])) || base == "Dn" || base == "Di" || base == "Ds" || base == "Du");
    if (base == "w") fundamental = true;
    if (fundamental) return native_import("_ZTI" + text);
    Var*& v = other_typeinfos_[text];
    if (v) return v;
    Var* g = v = new_global("__ftl_typeinfo." + std::to_string(other_typeinfos_.size()) + "." + text, long_type);
    Var* name = new_global("__ftl_typename." + std::to_string(other_typeinfos_.size()) + "." + text, char_type);
    name->data().assign(text.begin(), text.end()), name->data().push_back(0);
    name->has_init = g->has_init = true;
    bool pointer = t->kind == TypeKind::Ptr && !t->mem_of;
    StringView kind = pointer ? "19__pointer_type_info" : t->kind == TypeKind::Func ? "20__function_type_info"
        : t->kind == TypeKind::Array ? "17__array_type_info" : t->is_enum ? "16__enum_type_info" : "";
    if (kind.empty()) fatal(peek().loc(), "--abi=itanium does not support 'typeid' of '{}'", Types::display(t));
    g->data().assign(pointer ? 32 : 16, 0);
    g->relocs().push_back({0, -1, native_import("_ZTVN10__cxxabiv1" + String(kind) + "E"), 16});
    g->relocs().push_back({8, -1, name, m.internal || !target_os_macos ? 0 : LONG_MIN});
    if (pointer) {
        Type* to = Types::pointee(t);
        u32 flags = (to->cv & Type::cv_const ? 1 : 0) | (to->cv & Type::cv_volatile ? 2 : 0);
        if (to->is_class() && !to->sd->complete) flags |= 8;
        std::memcpy(g->data().data() + 16, &flags, 4);
        g->relocs().push_back({24, -1, typeinfo_of_any(to), 0});
    }
    return g;
}

// The SDK's comparison categories are classes of one signed byte. The bundled
// ones are integers with another encoding of `unordered`.
Expr* Parser::sdk_ordering(Expr* e, SrcLoc loc) {
    int kind = ordering_kind(e->ty);
    if (kind < 0) return e;
    Type* t = sdk_class(kind == 0 ? "strong_ordering" : kind == 1 ? "weak_ordering" : "partial_ordering");
    if (!t || t->size != 1) return e;
    if (!fn_ || unevaluated()) {
        Var* r = new_var(0, t);
        r->prvalue = true;
        return comma(cast(int_lit(0, int_type, loc), void_type), var_ref(r, loc));
    }
    Var *v = new_temp(int_type, loc), *r = new_temp(t, loc);
    r->prvalue = true;
    Expr* n = var_ref(v, loc);
    if (kind == 2) n = cond_of({int_type, bin(ExprKind::Eq, int_type, var_ref(v, loc), int_lit(2, int_type, loc)), int_lit(-127, int_type, loc), n}, loc);
    Expr* x = comma(comma(assign(var_ref(v, loc), cast(e, int_type)), assign(member(var_ref(r, loc), 0, Types::schar_type), cast(n, Types::schar_type))),
                    var_ref(r, loc));
    return x;
}

// The host process owns exit, so destructors of static objects register with
// the C++ runtime, in the order the objects were built.
Expr* Parser::native_static_dtor(Var* g, SrcLoc loc) {
    if (g->tls) fatal(loc, "--abi=itanium does not support thread-local objects with destructors");
    Func* f = internal_func(interner().intern("__ftl_destroy." + std::to_string(native_variants_++)), void_type, {ptr(void_type)});
    f->attrs |= FnAttr::Internal;
    f->is_noexcept = true;
    {
        Override in_f(fn_, f);
        f->body = block_of({destroy_var(g)}, loc);
    }
    Func* at_exit = native_import_function("__cxa_atexit", int_type, {ptr(void_type), ptr(void_type), ptr(void_type)});
    return cast(call(at_exit, {cast(var_ref(code_slot(f), loc), ptr(void_type)), cast(addr_of(var_ref(g, loc)), ptr(void_type)),
                               cast(addr_of(var_ref(native_import("__dso_handle"), loc)), ptr(void_type))}, loc), void_type);
}

}
