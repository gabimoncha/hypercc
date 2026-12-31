// MIT License, see LICENSE
#include "plugin/plugin.h"

namespace Ftl::Plugins::Mobile {
using Plugin::Decl;
using Plugin::Type;

struct Scalar {
    String c, swift, kotlin, jni;
};

Scalar scalar(const Type* t) {
    if (t && !t->is_const && !t->is_volatile) {
        if (t->is(Type::Kind::Int) && !t->is_unsigned && t->size == 4 && t->name == "int")
            return {"int", "Int32", "Int", "jint"};
        if (t->is(Type::Kind::Float) && t->name == "float")
            return {"float", "Float", "Float", "jfloat"};
        if (t->is(Type::Kind::Float) && t->name == "double")
            return {"double", "Double", "Double", "jdouble"};
    }
    return {};
}

struct Bridge {
    Scalar result;
    Vec<Scalar> args;
    bool record = false;
};

Bridge describe(const Decl& d, Plugin::Diags& diags) {
    Bridge b;
    auto reject = [&](StringView why) {
        diags.error(d.pos, why);
        return Bridge{};
    };
    if (d.name.empty() || d.qualified != d.name || d.is_method || d.is_static || d.is_internal)
        return reject("mobile exports must be public global declarations");
    for (char c : d.name)
        if (!(('a' <= c && c <= 'z') || ('A' <= c && c <= 'Z') || ('0' <= c && c <= '9')))
            return reject("mobile names accept only ASCII letters and digits");

    const Decl* fn = &d;
    if (d.is(Decl::Kind::Class)) {
        if (!d.is_struct || !d.bases.empty() || d.fields.empty())
            return reject("expected a nonempty aggregate struct without bases");
        b.record = true;
        for (const auto& f : d.fields) {
            if (f.is_nonpublic) return reject("mobile fields must be public");
            if (f.in_union || f.bit_width) return reject("unions and bit-fields cannot cross the bridge");
            b.args.push_back(scalar(f.type));
        }
        fn = nullptr;
        for (const Decl* m : d.members) {
            if (m->is_ctor || m->is_dtor || m->is_virtual)
                return reject("mobile structs cannot declare constructors, destructors or virtual methods");
            if (m->name != "invoke") continue;
            if (fn || !m->is_method || m->is_static || m->is_nonpublic || !m->is_const_method || !m->params.empty())
                return reject("expected one invoke() const noexcept method");
            fn = m;
        }
    } else {
        for (const auto& p : d.params) b.args.push_back(scalar(p.type));
    }
    if (!fn || !fn->is(Decl::Kind::Function) || !fn->has_body || !fn->is_noexcept)
        return reject("expected a noexcept function definition or invoke() const noexcept method");
    if (fn->is_variadic) return reject("variadic exports are unsupported");
    b.result = scalar(fn->type);
    if (b.args.size() > 6) return reject("at most six scalar arguments are supported");
    if (b.result.c.empty() || any_of(b.args, [](const Scalar& a) { return a.c.empty(); }))
        return reject("mobile values must be int, float or double");
    return b;
}

void derive(const Plugin::DeriveIn& in, Plugin::Out& out) {
    if (!in.attr.args.empty()) return out.error(in.attr.pos, "mobile::export takes no arguments");
    describe(in.decl, out);
}

void emit(const Plugin::Program& program, Plugin::Files& files) {
    String header = "#pragma once\n#ifdef __cplusplus\nextern \"C\" {\n#endif\n";
    String swift = "public enum MobileBridge {\n";
    String kotlin = "package org.hypercc.bridge\n\nobject MobileBridge {\n";
    String jni = "#include <jni.h>\n#include \"MobileBridge.h\"\n";
    String shim, callbacks, exports;
    StringSet names;
    for (const Decl* d : program.marked("mobile", "export")) {
        Bridge b = describe(*d, files);
        if (files.failed()) return;
        String name(d->name);
        String symbol = "mobile_" + name, method = "call" + name;
        if (method[4] >= 'a' && method[4] <= 'z') method[4] -= 'a' - 'A';
        if (!names.insert(method).second) return files.error(d->pos, "duplicate mobile export");
        String args, c, sw, kt, j;
        for (usize i = 0; i < b.args.size(); ++i) {
            const Scalar& a = b.args[i];
            String p = "arg_" + std::to_string(i);
            if (i) args += ", ", c += ", ", sw += ", ", kt += ", ";
            args += p;
            c += a.c + " " + p;
            sw += "_ " + p + ": " + a.swift;
            kt += p + ": " + a.kotlin;
            j += ", " + a.jni + " " + p;
        }
        const Scalar& r = b.result;
        String signature = r.c + " " + symbol + "(" + (c.empty() ? "void" : c) + ")";
        String call = symbol + "(" + args + ")";
        String expr = name + (b.record ? "{" + args + "}.invoke()" : "(" + args + ")");
        header += signature + "\n#ifdef __cplusplus\nnoexcept\n#endif\n;\n";
        shim += "extern \"C\"\n#ifdef MOBILE_MACHO\n__attribute__((export_name(\"" + symbol +
                "\")))\n#endif\n" + signature + " noexcept { return " + expr + "; }\n";
        // Loaded-library callbacks use compiler trampolines. Mobile hosts can take
        // the address of the exported C symbol directly, outside the private ABI.
        callbacks += "static auto callback_" + name + "() { return __builtin_ftl_callback(" + symbol + "); }\n";
        exports += "--export=" + symbol + "\n";
        swift += "    public static func " + method + "(" + sw + ") -> " + r.swift + " { " + call + " }\n";
        kotlin += "    external fun " + method + "(" + kt + "): " + r.kotlin + "\n";
        jni += "JNIEXPORT " + r.jni + " JNICALL Java_org_hypercc_bridge_MobileBridge_" + method +
               "(JNIEnv *env, jobject self" + j + ") {\n    (void)env; (void)self; return " + call + ";\n}\n";
    }
    if (names.empty()) return files.error(0, "no mobile declarations found");
    files.write("MobileBridge.inc", shim);
    files.write("MobileCallbacks.inc", callbacks);
    files.write("MobileBridge.h", header + "#ifdef __cplusplus\n}\n#endif\n");
    files.write("MobileBridge.swift", swift + "}\n");
    files.write("MobileBridge.kt", kotlin + "}\n");
    files.write("MobileBridge.c", jni);
    files.write("android.exports", exports);
}

FTLC_PLUGIN({.name = "mobile", .derives = {"export"}, .derive = derive, .emit = emit});
}
