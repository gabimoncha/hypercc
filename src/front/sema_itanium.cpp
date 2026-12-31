// MIT License, see LICENSE
// Vtables, type information and allocation shared with a native C++ compiler.
// Objects carry the address point of a real _ZTV symbol instead of a class ID.

#include "front/parser_impl.h"

namespace Ftl {

const char* itanium_class_error(const StructDef* sd) {
    for (; sd->user_class; sd = sd->bases[0].ty->sd) {
        if (!sd->vbases.empty()) return "virtual inheritance";
        if (sd->packed_layout) return "a packed polymorphic class";
        if (sd->bases.empty()) return sd->cid_offset ? "a vtable pointer away from offset zero" : nullptr;
        if (sd->bases.size() > 1) return "multiple inheritance";
        const BaseSpec& b = sd->bases[0];
        if (!b.is_public) return "non-public inheritance";
        // Such a class needs __vmi_class_type_info and an offset for its base.
        if (!b.ty->sd->polymorphic || b.offset) return "a polymorphic class with a non-polymorphic base";
    }
    return "a polymorphic standard library class";
}

// Both compilers read storage that crosses the boundary. Check it by value,
// through elements, bases and callbacks. Behind a pointer field, a user class
// counts as private, since its definition may be hidden from the host.
void Parser::itanium_storage(Type* t, SrcLoc at, bool nested) {
    auto reject = [&](const char* why) { fatal(at, "--abi=itanium does not support {} ('{}')", why, Types::display(t)); };
    constexpr const char* layout = "an incompatible standard library layout";
    bool indirect_type = false;
    for (; t->kind == TypeKind::Ref || t->kind == TypeKind::Array || (t->is_ptr() && !t->mem_of); t = t->base) {
        nested &= t->kind == TypeKind::Array;
        indirect_type |= t->kind != TypeKind::Array;
    }
    if (t->kind == TypeKind::Func) return itanium_signature(t, 0, at);
    if (t->mem_of && !t->nullp && nested) reject("a pointer to member");
    // Android has a 128-bit long double. The frontend uses other formats.
    if (target_android && ((t->kind == TypeKind::Double && t->alt == 1) || (is_sf(t) && !sf_index(t)))) reject("long double");
    if (!t->is_struct() || is_i128(t) || is_cplx(t) || is_sf(t)) return;
    StructDef* sd = t->sd;
    constexpr bool ndk = target_ndk_sysv;
    if (ndk && t->is_string()) return;
    if (t->is_owning() || sd->fn_wrapper || sd->lib_derived()) reject(layout);
    // A named user forward declaration has no storage to inspect when
    // only a pointer or reference crosses the ABI. A later definition,
    // deferred class body or library type must still pass every check.
    if (indirect_type && !sd->complete && !sd->lazy && !sd->lazy_members && !sd->tmpl && !sd->spec_of
        && itanium_forwards_.contains(sd)) return;
    if (sd->polymorphic)
        if (const char* why = itanium_class_error(sd)) reject(why);
    if (!itanium_shared_.insert(sd).second) return;
    if (sd->tmpl ? sd->tmpl->runtime : !sd->user_class) {
        // One layout in libc++, libstdc++ and here. The tests cover each.
        static constexpr StringView same[] = {"array", "atomic", "initializer_list", "pair", "span", "unique_ptr", "vector"};
        static constexpr StringView plain[] = {"type_info", "tm", "timespec", "timeval", "div_t", "ldiv_t", "lldiv_t"};
        StringView n = interner().name(sd->tmpl ? sd->tmpl->name : sd->name);
        if (ndk && sd->tmpl && n == "bitset" && t->size == 8) return;
        if (!sd->tmpl) {
            if (!(target_android && sd->str_view) && !std::ranges::contains(plain, n)) reject(layout);
            return;
        }
        // A static extent drops the size member. Stateful deleters, locked
        // atomics and vector<bool> have their own representations.
        bool shared = ndk && (n == "shared_ptr" || n == "weak_ptr" || n == "enable_shared_from_this");
        if ((!shared && !std::ranges::contains(same, n)) || (n == "span" && t->size != 16) || (n == "unique_ptr" && t->size != 8)
            || (n == "atomic" && (t->size > 8 || !std::has_single_bit(t->size))))
            reject(layout);
        for (auto& [name, arg] : sd->bindings) {
            Type* e = arg.ty;
            if (!e || (e->is_struct() && e->sd->tmpl && e->sd->tmpl->runtime && e->empty_class())) continue;
            if (n == "vector" && Types::unqual(e)->kind == TypeKind::Bool && !ndk)
                reject(layout);
            itanium_storage(e, at, true);
        }
        return;
    }
    if (!sd->vbases.empty()) reject("virtual inheritance");
    for (const Func* f : sd->vtable) itanium_signature(f->ty, f->hidden, at);
    for (const BaseSpec& b : sd->bases) itanium_storage(b.ty, at, true);
    for (const Field& f : sd->fields) {
        Type* e = f.ty;
        bool indirect = false;
        for (; e->kind == TypeKind::Ref || e->kind == TypeKind::Array || (e->is_ptr() && !e->mem_of); e = e->base)
            indirect |= e->kind != TypeKind::Array;
        if (indirect && e->is_struct() && !e->is_owning() && (e->sd->tmpl ? !e->sd->tmpl->runtime : e->sd->user_class)) continue;
        itanium_storage(f.ty, at, !indirect);
    }
}

void Parser::itanium_signature(const Type* fn, usize hidden, SrcLoc at) {
    auto check = [&](Type* t) {
        if (t->copy_in) t = t->base;
        if (target_ndk_sysv && t->is_struct() && t->sd->complete && passed_by_address(t))
            fatal(at, "--abi=itanium requires a fixed scalar or a record trivial for calls");
        itanium_storage(t, at);
    };
    if (target_ndk_sysv || !fn->base->is_aggregate()) check(fn->base);
    for (usize k = hidden; k < fn->params.size(); ++k) check(fn->params[k]);
}

bool Parser::itanium_inline(const Func* f) {
    return f->declared_inline || f->in_class || f->constexpr_kind > 1 || f->inst_of || f->tmpl_inst;
}

// The host defines these variables too. Without a common symbol each side
// would update its own copy.
void Parser::itanium_merged_vars() {
    auto unnamed = [&](u32 ns) {
        for (; ns; ns = nss_[ns].parent)
            if (!nss_[ns].sym || interner().name(nss_[ns].sym).starts_with("(tu")) return true;
        return false;
    };
    for (auto [v, ns, f] : itanium_merged_) {
        if (parse_setup.apple_itanium && v->undefined) continue; // An external definition is imported by name.
        if ((v->is_const && (v->has_init || v->const_init)) || !(f || v->referenced || v->written || v->addr_taken)
            || unnamed(ns)) continue;
        while (f && f->cls && f->cls->sd->is_closure) f = f->cls->sd->closure_of;
        if (f && ((f->attrs & FnAttr::Internal) || !itanium_inline(f) || !(f->referenced || f->address_used)
                  || (f->cls && unnamed(f->cls->sd->ns))))
            continue;
        StringView n = vtmpl_names_.contains(v) ? StringView(vtmpl_names_.at(v)) : interner().name(v->name);
        // Header definitions can reference each other without being emitted.
        // Apple object lowering checks shared storage before optimization.
        if (prog_.native) {
            prog_.native->unshareable.push_back({v, String(n.substr(0, n.find('.')))});
            continue;
        }
        fatal(v->loc, "--abi=itanium cannot share the variable '{}' with the host. Define it once behind a function",
              n.substr(0, n.find('.')));
    }
}

void Parser::itanium_check(Type* cls, SrcLoc loc) {
    if (const char* why = itanium_class_error(cls->sd))
        fatal(loc, "--abi=itanium does not support {} ('{}')", why, Types::display(cls));
}

// The complete destructor and the deleting destructor take adjacent slots.
u32 Parser::itanium_slot(const Func* f) const {
    u32 slot = u32(f->vslot);
    for (i32 i = 0; i < f->vslot; ++i) slot += f->cls->sd->vtable[i]->method == S_dtor;
    return slot;
}

bool Parser::itanium_internal(const StructDef* sd) const {
    for (;; sd = sd->outer->sd) {
        if (sd->local_class || sd->local_fn || sd->is_closure) {
            const Func* f = sd->local_fn;
            if (f && (f->declared_inline || f->in_class || f->tmpl_inst || f->inst_of || f->constexpr_kind > 1))
                fatal(f->loc, "--abi=itanium does not support a polymorphic local class in an inline function");
            return true;
        }
        if (!sd->outer) break;
    }
    for (u32 ns = sd->ns; ns; ns = nss_[ns].parent)
        if (!nss_[ns].sym || interner().name(nss_[ns].sym).starts_with("(tu")) return true;
    return false;
}

// The first virtual function that is neither pure nor inline in the class
// definition owns the vtable and the type information.
u8 Parser::itanium_linkage(const StructDef* sd) const {
    if (itanium_internal(sd)) return ElfLocal;
    for (const StructDef* s = sd; s; s = s->outer ? s->outer->sd : nullptr)
        if (s->tmpl) return ElfWeak;
    const Func* key = nullptr;
    for (const Func* m : sd->methods.all()) {
        if (!m->is_virtual || m->is_pure || m->implicit || m->defaulted || m->in_class || m->constexpr_kind > 1
            || (m->declared_inline && !m->inline_out_of_class))
            continue;
        if (!key || m->loc.line < key->loc.line || (m->loc.line == key->loc.line && m->loc.col < key->loc.col)) key = m;
    }
    if (!key || key->inline_out_of_class) return ElfWeak;
    return key->body ? ElfGlobal : ElfUndefined;
}

Var* Parser::itanium_data(const String& name, u32 words) {
    Var* g = new_global(name, Types::array(long_type, words));
    g->has_init = g->ro_image = true;
    g->align = 8;
    return g;
}

Func* Parser::itanium_import(StringView symbol, const char* name, Type* ret, ListRef<Type*> ps) {
    Func*& f = itanium_imports_[String(symbol)];
    if (!f) {
        f = internal_func(interner().intern(name ? StringView(name) : symbol), ret, ps);
        f->runtime = f->is_noexcept = true;
        prog_.host_names[f][1] = interner().intern(symbol) + 1;
    }
    return f;
}

Var* Parser::itanium_foreign(StringView symbol) {
    Var*& g = itanium_foreign_[String(symbol)];
    if (!g) g = itanium_data(String(symbol), 1), g->elf_linkage = ElfUndefined;
    return g;
}

// Code reaches _ZTV and _ZTI through a relocated private word. They can live
// in another object, where a PC-relative reference would not survive -shared.
Expr* Parser::itanium_address(Var*& slot, const char* prefix, Type* cls, Var* to, i64 addend, SrcLoc loc) {
    if (!slot) {
        slot = itanium_data(prefix + mangle(cls), 1);
        slot->relocs().push_back({0, -1, to, addend});
    }
    return index(var_ref(slot, loc), int_lit(0, long_type, loc), loc);
}

Expr* Parser::itanium_vptr(Type* cls, SrcLoc loc) {
    cls = Types::unqual(cls);
    itanium_check(cls, loc);
    ItaniumClass& c = itanium_[cls->sd];
    if (!c.vtable) {
        u32 words = 2;
        for (const Func* f : cls->sd->vtable) words += f->method == S_dtor ? 2 : 1;
        c.vtable = itanium_data("_ZTV" + mangle(cls), words);
        itanium_pending_.push_back(cls);
    }
    Var* vtable = c.vtable;
    return itanium_address(itanium_[cls->sd].vptr, "__ftl_vptr.", cls, vtable, 16, loc);
}

const char* Parser::itanium_type_error(const Type* t) {
    if (t->is_scalar() || t->kind == TypeKind::Void)
        return t->is_enum || (t->is_ptr() && !t->nullp) || t->mem_of || t->bitw ? "an enumeration or pointer" : nullptr;
    if (!t->is_class() || t->is_owning()) return "this type";
    if (t->sd->polymorphic) return itanium_class_error(t->sd);
    for (const StructDef* sd = t->sd;; sd = sd->bases[0].ty->sd) {
        if (!sd->user_class) return "a standard library class";
        if (!sd->vbases.empty() || sd->bases.size() > 1) return "multiple or virtual inheritance";
        if (sd->bases.empty()) return nullptr;
        if (!sd->bases[0].is_public || sd->bases[0].offset) return "this inheritance";
    }
}

Expr* Parser::itanium_typeinfo(Type* t, SrcLoc loc) {
    t = Types::unqual(t);
    if (const char* why = itanium_type_error(t))
        fatal(loc, "--abi=itanium does not support type information for {} ('{}')", why, Types::display(t));
    if (!t->is_class()) {
        // The C++ runtime defines these for void and the arithmetic types.
        String m = mangle(t);
        return itanium_address(itanium_scalars_[m], "__ftl_ti.", t, itanium_foreign("_ZTI" + m), 0, loc);
    }
    itanium_type_object(t);
    ItaniumClass& c = itanium_[t->sd];
    return itanium_address(c.type_slot, "__ftl_ti.", t, c.type, 0, loc);
}

Var* Parser::itanium_type_object(Type* cls) {
    ItaniumClass& c = itanium_[cls->sd];
    if (!c.type) {
        c.type = itanium_data("_ZTI" + mangle(cls), cls->sd->bases.empty() ? 2 : 3);
        itanium_types_.push_back(cls);
    }
    return c.type;
}

// Runs once every body in the translation unit is known. Emitting one table
// can instantiate inline functions, which can in turn need further tables.
void Parser::itanium_vtables() {
    SrcLoc loc{};
    for (usize i = 0; i < poly_classes_.size(); ++i) {
        Type* c = poly_classes_[i];
        StructDef* sd = c->sd;
        if (!sd->complete || !sd->user_class || sd->tmpl || itanium_class_error(sd)) continue;
        if (itanium_linkage(sd) == ElfGlobal) itanium_vptr(c, loc);
        // Other objects import the deleting destructor from this definition.
        if (sd->dtor && sd->dtor->is_virtual && sd->dtor->body) itanium_deleting_dtor(c);
    }
    usize tables = 0, types = 0;
    do {
        for (; tables < itanium_pending_.size(); ++tables) itanium_vtable(itanium_pending_[tables]);
        for (; types < itanium_types_.size(); ++types) itanium_type(itanium_types_[types]);
        drain_lazy();
    } while (tables < itanium_pending_.size() || types < itanium_types_.size());
    for (Func* f : dispatch_order_) {
        if (!f->cls->sd->user_class) continue;
        itanium_check(f->cls, f->loc);
        if (!itanium_internal(f->cls->sd)) itanium_storage(f->cls, f->loc);
        prog_.itanium_slots[dispatchers_[f]] = itanium_slot(f);
    }
}

void Parser::itanium_vtable(Type* cls) {
    StructDef* sd = cls->sd;
    Var* vtable = itanium_[sd].vtable;
    if ((vtable->elf_linkage = itanium_linkage(sd)) == ElfUndefined) return;
    if (native_hidden(sd)) prog_.hidden_symbols.insert(String(interner().name(vtable->name)));
    vtable->relocs().push_back({8, -1, itanium_type_object(cls), 0});
    u32 at = 16;
    auto add = [&](Func* f) {
        prog_.itanium_inits.push_back({vtable, at, f});
        at += 8;
    };
    for (usize i = 0; i < sd->vtable.size(); ++i) {
        Func* f = sd->vtable[i];
        for (Type* b = cls; !b->sd->bases.empty();) {
            b = b->sd->bases[0].ty;
            if (i >= b->sd->vtable.size()) break;
            Type *from = f->ty->base, *to = b->sd->vtable[i]->ty->base;
            u32 off = 0;
            if ((from->is_ptr() || from->kind == TypeKind::Ref) && from->base->is_class() && to->base->is_class()
                && from->base->sd != to->base->sd && (!is_base_of(to->base, from->base, &off) || off
                                                      || !from->base->sd->vbases.empty()))
                fatal(f->loc, "--abi=itanium does not support a covariant return that needs adjustment");
        }
        if (f->is_pure) {
            add(itanium_import("__cxa_pure_virtual", nullptr, void_type, {}));
        } else if (f->method == S_dtor) {
            use(f);
            add(f);
            add(itanium_deleting_dtor(cls));
        } else {
            use(f);
            add(f);
        }
    }
    // Nobody else can name the fields of a class with internal linkage.
    SrcLoc at_class = sd->dtor ? sd->dtor->loc : SrcLoc{};
    if (vtable->elf_linkage != ElfLocal) itanium_storage(cls, at_class);
    else if (!sd->bases.empty()) itanium_storage(sd->bases[0].ty, at_class);
}

void Parser::itanium_type(Type* cls) {
    StructDef* sd = cls->sd;
    Var* type = itanium_[sd].type;
    if ((type->elf_linkage = itanium_linkage(sd)) == ElfUndefined) return;
    String m = mangle(cls);
    Var* name = new_global("_ZTS" + m, Types::array(char_type, i64(m.size() + 1)));
    name->data().assign(m.begin(), m.end());
    name->data().push_back(0);
    name->has_init = name->ro_image = true;
    name->elf_linkage = type->elf_linkage;
    if (native_hidden(sd)) {
        prog_.hidden_symbols.insert(String(interner().name(type->name)));
        prog_.hidden_symbols.insert(String(interner().name(name->name)));
    }
    bool base = !sd->bases.empty();
    type->relocs().push_back({0, -1, itanium_foreign(base ? "_ZTVN10__cxxabiv120__si_class_type_infoE"
                                                         : "_ZTVN10__cxxabiv117__class_type_infoE"), 16});
    type->relocs().push_back({8, -1, name, 0});
    if (base) type->relocs().push_back({16, -1, itanium_type_object(sd->bases[0].ty), 0});
}

Func* Parser::itanium_deleting_dtor(Type* cls) {
    ItaniumClass& c = itanium_[cls->sd];
    if (c.deleting) return c.deleting;
    Func* d = cls->sd->dtor;
    Func* f = c.deleting = internal_func(interner().intern(String(interner().name(d->name)) + ".deleting"), void_type, {ptr(cls)});
    f->implicit = true; // itanium_symbols names it with the destructor
    f->is_noexcept = d->is_noexcept;
    f->declared_inline = d->declared_inline;
    f->in_class = d->in_class || d->defaulted || d->implicit;
    f->loc = d->loc;
    if (!d->body && !d->lazy && !d->implicit && !d->inst_of && !cls->sd->tmpl) return f; // defined elsewhere
    Override scope(fn_, f);
    use(d);
    Expr* self = var_ref(f->params[0], d->loc);
    Expr* destroy = call(d, {self}, d->loc);
    Expr* release = class_release(cls, var_ref(f->params[0], d->loc), nullptr, false, false, d->loc);
    f->body = block_of({expr_stmt(destroy, d->loc), expr_stmt(cast(release, void_type), d->loc)}, d->loc);
    return f;
}

// Call the deleting destructor in the object's own vtable. It frees the
// complete object with the operator delete of the class that created it.
Expr* Parser::itanium_delete(Type* t, Expr* object, SrcLoc loc) {
    itanium_check(t, loc);
    ItaniumClass& c = itanium_[Types::unqual(t)->sd];
    if (!c.destroy) {
        Func* d = t->sd->dtor;
        c.destroy = internal_func(interner().intern(String(interner().name(d->name)) + ".delete"), void_type, {ptr(Types::unqual(t))});
        c.destroy->hidden = 1;
        c.destroy->cls = d->cls;
        c.destroy->implicit = true;
        c.destroy->is_noexcept = d->is_noexcept;
        c.destroy->rare.own().dispatch_of = d;
        prog_.itanium_slots[c.destroy] = itanium_slot(d) + 1;
    }
    return call(c.destroy, {cast(object, ptr(Types::unqual(t)))}, loc);
}

Expr* Parser::itanium_dynamic_cast(Expr* p, Type* target, SrcLoc loc) {
    Type* from = Types::unqual(p->ty->base);
    Type* raw = ptr(void_type);
    itanium_check(from, loc);
    Var* pv = new_temp(p->ty, loc);
    Expr* found;
    if (!target) {
        // The word two below the address point is the offset to the top.
        Expr* vptr = member(deref(var_ref(pv, loc), loc), 0, ptr(long_type));
        Expr* top = deref(bin(ExprKind::Sub, ptr(long_type), vptr, int_lit(16, long_type, loc)), loc);
        found = cast(bin(ExprKind::Add, long_type, cast(var_ref(pv, loc), long_type), top), raw);
    } else {
        target = Types::unqual(target);
        if (!target->sd->polymorphic) fatal(loc, "--abi=itanium does not support a dynamic_cast to a non-polymorphic class");
        itanium_check(target, loc);
        // -2 states that the source is not a public base of the target.
        i64 hint = is_base_of(from, target, nullptr) ? 0 : -2;
        Func* f = itanium_import("__dynamic_cast", nullptr, raw, {raw, raw, raw, long_type});
        found = call(f, {cast(var_ref(pv, loc), raw), cast(itanium_typeinfo(from, loc), raw),
                         cast(itanium_typeinfo(target, loc), raw), int_lit(hint, long_type, loc)}, loc);
    }
    Expr* r = cond_of({raw, bin(ExprKind::Ne, int_type, cast(var_ref(pv, loc), long_type), int_lit(0, long_type, loc)),
                       found, int_lit(0, raw, loc)}, loc);
    return comma(assign(var_ref(pv, loc), p), r);
}

Expr* Parser::itanium_alloc(const char* op, const Vec<Expr*>& args, Expr* align, SrcLoc loc) {
    bool is_new = op[9] == 'n', array = StringView(op).ends_with("[]");
    Type* raw = ptr(void_type);
    // Match the operators a peer calls by default. C++11 defines the unsized
    // delete everywhere, while the sized one depends on -fsized-deallocation.
    if (args.size() != 1) return nullptr;
    String symbol = is_new ? (array ? "_Znam" : "_Znwm") : (array ? "_ZdaPv" : "_ZdlPv");
    Vec<Type*> ps{is_new ? ulong_type : raw};
    Vec<Expr*> as{cast(args[0], ps[0])};
    if (align) symbol += "St11align_val_t", ps.push_back(ulong_type), as.push_back(cast(align, ulong_type));
    Func* f = itanium_import(symbol, op, is_new ? raw : void_type, ps);
    if (parse_setup.native_cleanup && is_new) f->is_noexcept = false;
    return call(f, as, loc);
}

}
