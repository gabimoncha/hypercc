// MIT License, see LICENSE
// Objective-C type encodings and the class, category and protocol records
// that the Apple runtime reads from __DATA.
#pragma once

#include "front/parser_impl.h"

namespace Ftl {
namespace {

// ---- @encode

// `names` can add class names, as protocols and blocks use, and field names,
// as instance variables use.
void Parser::objc_encode_type(String& s, Type* t, u8 names, bool expand, int level, SrcLoc loc) {
    if (t->kind == TypeKind::Ref && t->copy_in) t = t->base;
    if (const ObjCType* o = objc_pointer(t)) {
        switch (o->kind) {
            case ObjCType::Class: s += '#'; return;
            case ObjCType::Block:
                s += "@?";
                if (names != EncodeClasses) return;
                s += '<';
                objc_encode_type(s, o->sig->base, names, true, 0, loc);
                s += "@?";
                for (Type* p : o->sig->params) objc_encode_type(s, p, names, true, 0, loc);
                s += '>';
                return;
            default: break;
        }
        s += '@';
        if (!names || (!o->cls && o->protocols.empty())) return;
        s += '"';
        if (o->cls) s += interner().name(o->cls->name);
        for (const ObjCClass* p : o->protocols) s += '<', s += interner().name(p->name), s += '>';
        s += '"';
        return;
    }
    Type* u = Types::unqual(t);
    static const u32 selector = interner().intern("objc_selector");
    switch (u->kind) {
        case TypeKind::Void: s += 'v'; return;
        case TypeKind::Bool: s += 'B'; return;
        case TypeKind::Char: s += 'c'; return;
        case TypeKind::UChar: s += 'C'; return;
        case TypeKind::Short: s += 's'; return;
        case TypeKind::UShort: s += 'S'; return;
        case TypeKind::Int: s += 'i'; return;
        case TypeKind::UInt: s += 'I'; return;
        case TypeKind::Long: s += 'q'; return;
        case TypeKind::ULong: s += 'Q'; return;
        case TypeKind::Float: s += 'f'; return;
        case TypeKind::Double: s += 'd'; return;
        case TypeKind::Ref:
        case TypeKind::Ptr: {
            if (u->mem_of || u->nullp) return void(s += '?');
            Type* b = u->base;
            Type* bu = Types::unqual(b);
            if (bu->kind == TypeKind::Func) return void(s += "^?");
            if (bu->kind == TypeKind::Struct && bu->sd && bu->sd->name == selector) return void(s += ':');
            bool constant = (b->cv & Type::cv_const) || (!cxx() && u != b && Types::display(u).starts_with("const "));
            if (constant) s += 'r';
            if (bu->kind == TypeKind::Char && bu->alt == 0 && u->kind == TypeKind::Ptr) return void(s += '*');
            s += '^';
            return objc_encode_type(s, b, EncodePlain, level == 0, level + 1, loc);
        }
        case TypeKind::Array: {
            if (u->count < 0) {
                s += '^';
                return objc_encode_type(s, u->base, EncodePlain, expand, level + 1, loc);
            }
            s += '[', s += std::to_string(u->count);
            objc_encode_type(s, u->base, names, expand, level, loc);
            s += ']';
            return;
        }
        case TypeKind::Struct: {
            if (!u->sd || is_gnu_vector(u)) return void(s += '?');
            StringView n = interner().name(u->sd->name);
            bool unnamed = n.empty() || !(std::isalpha(u8(n[0])) || n[0] == '_') || n.starts_with("__anon") || n.contains('<') || n.contains(' ');
            s += u->sd->is_union ? '(' : '{';
            if (parse_setup.apple_itanium && u->sd->tmpl) {
                String name = display_canonical(u);
                usize pos = name.rfind("::", name.find('<'));
                s += pos == String::npos ? name : name.substr(pos + 2);
            } else s += unnamed ? StringView("?") : n;
            if (expand) {
                s += '=';
                if (u->sd->complete) {
                    for (const BaseSpec& b : u->sd->bases) objc_encode_type(s, b.ty, names, true, level, loc);
                    u32 seen = ~0u;
                    for (const Field& f : u->sd->fields) {
                        if (f.zero_size || f.offset == seen) continue;
                        if (names == EncodeFields) s += '"', s += interner().name(f.name), s += '"';
                        if (f.bit_width) s += 'b', s += std::to_string(f.bit_width);
                        else objc_encode_type(s, f.ty, names, true, level ? level : 1, loc);
                    }
                }
            }
            s += u->sd->is_union ? ')' : '}';
            return;
        }
        default: s += '?';
    }
}

String Parser::objc_encode(Type* t, SrcLoc loc) {
    String s;
    objc_encode_type(s, t, EncodePlain, true, 0, loc);
    return s;
}

String Parser::objc_method_types(const ObjCMethod* m, bool names, SrcLoc loc) {
    auto put = [&](String& s, Type* t) { objc_encode_type(s, objc_subst(t, {}, {}, names && objc_impl_ ? ptr(objc_impl_->ty) : nullptr), names ? EncodeClasses : EncodePlain, true, 0, loc); };
    auto width = [](Type* t) -> u32 {
        if (t->kind == TypeKind::Ref && t->copy_in) t = t->base;
        return t->kind == TypeKind::Ref || t->kind == TypeKind::Array ? 8 : max<u32>(t->size, t->is_scalar() ? 4 : 0);
    };
    String args = "@0:8";
    u32 at = 16;
    for (Type* p : m->params) put(args, p), args += std::to_string(at), at += width(p);
    String s;
    put(s, m->ret);
    return s + std::to_string(at) + args;
}

String Parser::objc_property_types(const ObjCProperty* p, bool synthesized, SrcLoc loc) {
    String s = "T";
    if (objc_pointer(p->ty)) objc_encode_type(s, p->ty, EncodeFields, true, 0, loc);
    else s += objc_encode(p->ty, loc);
    if (p->optional) s += ",?";
    if (p->readonly) s += ",R";
    if (objc_pointer(p->ty) && (!p->readonly || p->own_given)) {
        if (p->own == ObjCProperty::Copy) s += ",C";
        else if (p->own == ObjCProperty::Strong) s += ",&";
        else if (p->own == ObjCProperty::Weak) s += ",W";
    }
    if (p->dynamic) s += ",D";
    if (p->nonatomic) s += ",N";
    if (p->custom_getter) s += ",G", s += interner().name(p->getter);
    if (p->custom_setter) s += ",S", s += interner().name(p->setter);
    if (synthesized && p->ivar) s += ",V", s += interner().name(p->ivar);
    return s;
}

// ---- Records

Var* Parser::objc_define(const String& symbol, HostSection section, usize bytes, u32 align, bool hidden, bool weak) {
    Var* g = objc_global("__objc_def." + symbol, section, bytes, align);
    HostVar& h = prog_.host_vars[g];
    h.exported = true, h.hidden = hidden, h.weak = weak, h.symbol = interner().intern(symbol);
    return g;
}

void Parser::objc_code(Var* g, u32 at, Func* f) {
    prog_.native_pointers.push_back({f, g, at});
    f->address_used = f->referenced = true;
}

// {entry size, count, entries}. Protocols have no implementations.
Var* Parser::objc_method_list(const Vec<Pair<ObjCMethod*, Func*>>& list, bool cls, SrcLoc loc) {
    u32 n = 0;
    for (const auto& [m, f] : list) n += m->is_class == cls;
    if (!n) return nullptr;
    Var* g = objc_global("_OBJC_METHODS_" + std::to_string(objc_serial_++), HostSection::Const, 8 + 24 * n, 8);
    objc_put(g, 0, 24, 4), objc_put(g, 4, n, 4);
    u32 at = 8;
    for (const auto& [m, f] : list) {
        if (m->is_class != cls) continue;
        objc_point(g, at, objc_text(interner().name(m->sel), HostSection::MethodName));
        objc_point(g, at + 8, objc_text(objc_method_types(m, false, loc), HostSection::MethodType));
        if (f) objc_code(g, at + 16, f);
        at += 24;
    }
    return g;
}

void Parser::objc_collect_protocol_properties(const ObjCClass* p, bool cls, Vec<const ObjCProperty*>& out, int left) {
    if (!left) return;
    for (const ObjCProperty* q : p->properties)
        if (q->is_class == cls && none_of(out, [&](const ObjCProperty* o) { return o->name == q->name; })) out.push_back(q);
    for (const ObjCClass* q : p->protocols) objc_collect_protocol_properties(q, cls, out, left - 1);
}

Var* Parser::objc_property_list(const Vec<const ObjCProperty*>& list, bool synthesized, SrcLoc loc) {
    if (list.empty()) return nullptr;
    Var* g = objc_global("_OBJC_PROPERTIES_" + std::to_string(objc_serial_++), HostSection::Const, 8 + 16 * list.size(), 8);
    objc_put(g, 0, 16, 4), objc_put(g, 4, list.size(), 4);
    u32 at = 8;
    for (const ObjCProperty* p : list) {
        objc_point(g, at, objc_text(interner().name(p->name), HostSection::MethodName));
        objc_point(g, at + 8, objc_text(objc_property_types(p, synthesized, loc), HostSection::MethodName));
        at += 16;
    }
    return g;
}

Var* Parser::objc_protocol_refs(const Vec<ObjCClass*>& list, SrcLoc loc) {
    Vec<ObjCClass*> used;
    for (ObjCClass* p : list)
        if (p->defined && !contains(used, p)) used.push_back(p);
    if (used.empty()) return nullptr;
    Var* g = objc_global("_OBJC_PROTOCOLS_" + std::to_string(objc_serial_++), HostSection::Const, 16 + 8 * used.size(), 8);
    objc_put(g, 0, used.size(), 8);
    for (usize i = 0; i < used.size(); ++i) objc_point(g, u32(8 + 8 * i), objc_protocol(used[i], loc));
    return g;
}

// Every object that mentions a protocol carries a copy. The linker keeps one.
Var* Parser::objc_protocol(ObjCClass* p, SrcLoc loc) {
    if (auto it = objc_protocol_records_.find(p); it != objc_protocol_records_.end()) return it->second;
    String name(interner().name(p->name));
    if (!p->defined) fatal(loc, "protocol '{}' is only a forward declaration: import its definition", name);
    Var* g = objc_define("_OBJC_PROTOCOL_$_" + name, HostSection::Private, 96, 8, true, true);
    objc_protocol_records_[p] = g;
    Vec<Pair<ObjCMethod*, Func*>> lists[2];
    // Accessors of declared properties count as methods.
    for (ObjCMethod* m : p->order) lists[m->optional].push_back({m, nullptr});
    objc_point(g, 8, objc_text(name, HostSection::ClassName));
    auto point = [&](u32 at, Var* v) { if (v) objc_point(g, at, v); };
    point(16, objc_protocol_refs(p->protocols, loc));
    point(24, objc_method_list(lists[0], false, loc)), point(32, objc_method_list(lists[0], true, loc));
    point(40, objc_method_list(lists[1], false, loc)), point(48, objc_method_list(lists[1], true, loc));
    Vec<const ObjCProperty*> props[2];
    for (const ObjCProperty* q : p->properties) props[q->is_class].push_back(q);
    point(56, objc_property_list(props[0], false, loc));
    objc_put(g, 64, 96, 4);
    if (!p->order.empty()) {
        Var* types = objc_global("_OBJC_METHOD_TYPES_" + std::to_string(objc_serial_++), HostSection::Const, 8 * p->order.size(), 8);
        // A one-entry array still holds a pointer, not a scalar value.
        u32 at = 0;
        for (bool optional : {false, true})
            for (bool cls : {false, true})
                for (const auto& [m, f] : lists[optional])
                    if (m->is_class == cls) objc_point(types, at, objc_text(objc_method_types(m, true, loc), HostSection::MethodType)), at += 8;
        objc_point(g, 72, types);
    }
    point(88, objc_property_list(props[1], false, loc));
    Var* label = objc_define("_OBJC_LABEL_PROTOCOL_$_" + name, HostSection::ProtocolList, 8, 8, true, true);
    objc_point(label, 0, g);
    prog_.host_vars[label].keep = true;
    return g;
}

Expr* Parser::objc_protocol_expr(ObjCClass* p, SrcLoc loc) {
    Var*& ref = objc_protocol_refs_[p];
    if (!ref) {
        ref = objc_define("_OBJC_PROTOCOL_REFERENCE_$_" + String(interner().name(p->name)), HostSection::ProtocolRefs, 8, 8, true, true);
        objc_point(ref, 0, objc_protocol(p, loc));
    }
    Expr* e = var_ref(ref, loc);
    ObjCClass* c = objc_class_named(interner().intern("Protocol"));
    e->ty = ptr(c->ty);
    return rvalue(e);
}

void Parser::objc_list_entry(Var* record, HostSection section) {
    Var* g = objc_global("OBJC_LABEL_" + std::to_string(objc_serial_++), section, 8, 8);
    objc_point(g, 0, record);
    prog_.host_vars[g].keep = true;
}

// Alternating runs of other words and object words, four bits each.
String Parser::objc_ivar_layout(const ObjCClass* c, bool weak) {
    Vec<u32> words;
    for (const ObjCIvar& v : c->ivars)
        if (objc_retainable(v.ty) && (objc_type_own(v.ty) == ObjCWeak) == weak) words.push_back((v.offset - c->instance_start / 8 * 8) / 8);
    String s;
    u32 at = 0;
    for (usize i = 0; i < words.size();) {
        u32 skip = words[i] - at, run = 1;
        while (i + run < words.size() && words[i + run] == words[i] + run) ++run;
        i += run, at = words[i - 1] + 1;
        for (; skip > 15; skip -= 15) s += char(0xf0);
        for (; run > 15; run -= 15, skip = 0) s += char(skip << 4 | 15);
        s += char(skip << 4 | run);
    }
    return s;
}

void Parser::objc_class_metadata() {
    ObjCClass* c = objc_impl_;
    SrcLoc loc = objc_code_.loc;
    String name(interner().name(c->name));
    enum : u32 { Meta = 1, Root = 2, Structors = 4, Arc = 0x80, OnlyDestructs = 0x100 };
    u32 flags = c->super ? 0u : u32(Root);
    if (c->constructs || c->destructs) flags |= Structors;
    if (c->destructs && !c->constructs) flags |= OnlyDestructs;
    if (lex_options.objc_arc) flags |= Arc;
    // Any visible attribute that hides the class is ignored: the symbol stays external.
    Var *cls = objc_define("OBJC_CLASS_$_" + name, HostSection::Data, 40, 8);
    Var *meta = objc_define("OBJC_METACLASS_$_" + name, HostSection::Data, 40, 8);
    Var* protocols = objc_protocol_refs(c->protocols, loc);
    ObjCClass* root = c;
    while (root->super) root = root->super;
    auto symbol = [&](const char* prefix, const ObjCClass* k) { return objc_extern(prefix + String(interner().name(k->name))); };
    for (bool m : {true, false}) {
        Var* ro = objc_global((m ? "_OBJC_METACLASS_RO_$_" : "_OBJC_CLASS_RO_$_") + name, HostSection::Const, 72, 8);
        objc_put(ro, 0, flags | (m ? Meta : 0), 4);
        objc_put(ro, 4, m ? 40 : c->instance_start, 4);
        objc_put(ro, 8, m ? 40 : c->instance_size, 4);
        auto point = [&](u32 at, Var* v) { if (v) objc_point(ro, at, v); };
        point(24, objc_text(name, HostSection::ClassName));
        point(32, objc_method_list(objc_code_.methods, m, loc));
        point(40, protocols);
        if (!m) {
            if (!c->ivars.empty()) {
                Var* list = objc_global("_OBJC_INSTANCE_VARIABLES_" + name, HostSection::Const, 8 + 32 * c->ivars.size(), 8);
                objc_put(list, 0, 32, 4), objc_put(list, 4, c->ivars.size(), 4);
                u32 at = 8;
                for (const ObjCIvar& v : c->ivars) {
                    Var* off = objc_define("OBJC_IVAR_$_" + name + "." + String(interner().name(v.name)), HostSection::IvarOffsets, 4, 4, v.hidden);
                    objc_put(off, 0, v.offset, 4);
                    objc_point(list, at, off);
                    objc_point(list, at + 8, objc_text(interner().name(v.name), HostSection::MethodName));
                    String t;
                    if (v.bitfield) t = "b" + std::to_string(v.bit_width);
                    else objc_encode_type(t, v.ty, EncodeFields, true, 0, loc);
                    objc_point(list, at + 16, objc_text(t, HostSection::MethodType));
                    objc_put(list, at + 24, u32(std::countr_zero(v.ty->align)), 4);
                    objc_put(list, at + 28, v.ty->size, 4);
                    at += 32;
                }
                point(48, list);
            }
            if (lex_options.objc_arc) {
                if (String s = objc_ivar_layout(c, false); !s.empty()) point(16, objc_text(s, HostSection::ClassName));
                if (String s = objc_ivar_layout(c, true); !s.empty()) point(56, objc_text(s, HostSection::ClassName));
            }
        }
        Vec<const ObjCProperty*> props;
        for (const ObjCProperty* p : c->properties)
            if (p->is_class == m && !p->category) props.push_back(p);
        for (const ObjCProperty* p : objc_code_.adopted)
            if (!m) props.push_back(p);
        for (const ObjCClass* p : c->protocols) objc_collect_protocol_properties(p, m, props, 64);
        point(64, objc_property_list(props, true, loc));
        Var* k = m ? meta : cls;
        objc_point(k, 0, m ? symbol("OBJC_METACLASS_$_", root) : meta);
        if (c->super) objc_point(k, 8, symbol(m ? "OBJC_METACLASS_$_" : "OBJC_CLASS_$_", c->super));
        else if (m) objc_point(k, 8, cls);
        objc_point(k, 16, objc_extern("_objc_empty_cache"));
        objc_point(k, 32, ro);
    }
    objc_list_entry(cls, HostSection::ClassList);
    if (objc_loads()) objc_list_entry(cls, HostSection::NonlazyClassList);
}

bool Parser::objc_loads() const {
    static const u32 load = interner().intern("load");
    return any_of(objc_code_.methods, [&](const auto& d) { return d.first->is_class && d.first->sel == load; });
}

void Parser::objc_category_metadata() {
    ObjCClass* c = objc_impl_;
    SrcLoc loc = objc_code_.loc;
    String cat(interner().name(objc_code_.category));
    Var* g = objc_global("_OBJC_CATEGORY_" + String(interner().name(c->name)) + "_$_" + cat, HostSection::Const, 64, 8);
    auto point = [&](u32 at, Var* v) { if (v) objc_point(g, at, v); };
    point(0, objc_text(cat, HostSection::ClassName));
    point(8, objc_extern("OBJC_CLASS_$_" + String(interner().name(c->name))));
    point(16, objc_method_list(objc_code_.methods, false, loc));
    point(24, objc_method_list(objc_code_.methods, true, loc));
    Vec<const ObjCProperty*> props[2];
    for (const ObjCProperty* p : c->properties)
        if (p->category == objc_code_.category) props[p->is_class].push_back(p);
    if (auto it = c->category_protocols.find(objc_code_.category); it != c->category_protocols.end()) {
        point(32, objc_protocol_refs(it->second, loc));
        for (const ObjCClass* p : it->second)
            for (bool cls : {false, true}) objc_collect_protocol_properties(p, cls, props[cls], 64);
    }
    point(40, objc_property_list(props[0], false, loc)), point(48, objc_property_list(props[1], false, loc));
    objc_put(g, 56, 64, 4);
    objc_list_entry(g, HostSection::CategoryList);
    if (objc_loads()) objc_list_entry(g, HostSection::NonlazyCategoryList);
}

void Parser::objc_finish_metadata() {
    // Bit 6: class properties. Bit 5: the simulator.
    Var* g = objc_global("OBJC_IMAGE_INFO", HostSection::ImageInfo, 8, 8);
    if (g->ty->kind == TypeKind::Ptr) g->ty = array(char_type, 8);
    objc_put(g, 4, 64 | (lex_options.apple_os == 7 ? 32 : 0), 4);
    prog_.host_vars[g].keep = true;
    if (!global_init_ || global_init_->body->list().empty()) return;
    // The loader runs C++ initializers before +load of later images and main.
    Var* init = objc_global("__objc_mod_init", HostSection::Initializers, 8, 8);
    prog_.host_vars[init].keep = true;
    objc_code(init, 0, global_init_);
    erase_if(prog_.roots, [&](const Func* f) { return f == global_init_; });
}

}
}
