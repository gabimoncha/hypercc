// MIT License, see LICENSE
// Objective-C declarations. Object, class and block pointers are ordinary
// pointers to opaque structs. These side tables give those structs meaning.
#pragma once

#include "front/ast.h"

namespace Ftl {

struct ObjCMethod {
    u32 sel = 0;
    bool is_class = false, variadic = false, optional = false;
    // The method hands its caller a reference (alloc, new, copy, mutableCopy, init).
    bool retained = false;
    bool consumes_self = false;
    bool returns_inner_pointer = false;
    bool init_family = false;
    bool explicit_consumes_self = false, explicit_ret_own = false;
    u8 explicit_family = 0;
    u64 consumed_params = 0;
    Type* ret = nullptr;
    Vec<Type*> params;
    Vec<u32> names;
    Func* fn = nullptr;
    SrcLoc loc;
};

struct ObjCProperty {
    enum Own : u8 { Assign, Strong, Copy, Weak };
    Type* ty = nullptr;
    u32 name = 0, getter = 0, setter = 0, ivar = 0;
    // The category that declares it.
    u32 category = 0;
    SrcLoc loc;
    bool readonly = false, nonatomic = false, is_class = false, dynamic = false, optional = false, own_given = false;
    bool custom_getter = false, custom_setter = false, returns_inner_pointer = false;
    Own own = Assign;
    // Accessors to write for it.
    bool make_getter = false, make_setter = false;
};

struct ObjCIvar {
    Type* ty = nullptr;
    // The runtime slides this offset when a superclass grows.
    u32 name = 0, offset = 0;
    ObjCProperty::Own own = ObjCProperty::Assign;
    bool bitfield = false, hidden = false;
    u8 bit_width = 0, bit_offset = 0;
    SrcLoc loc;
};

struct ObjCClass {
    Type* ty = nullptr;
    ObjCClass* super = nullptr;
    Vec<Type*> super_args;
    // `adopted` holds the protocols that only a category lists.
    Vec<ObjCClass*> protocols, adopted;
    Vec<Type*> type_params;
    UnorderedMap<u64, ObjCMethod*> methods;
    Vec<ObjCMethod*> order;
    Vec<ObjCProperty*> properties;
    Vec<ObjCIvar> ivars;
    UnorderedMap<u32, Vec<ObjCClass*>> category_protocols;
    u32 name = 0, instance_start = 0, instance_size = 0;
    SrcLoc loc;
    bool is_protocol = false, defined = false, implemented = false;
    bool laid = false, constructs = false, destructs = false;
    static u64 key(u32 sel, bool cls) { return u64{sel} << 1 | cls; }
};

// What an opaque struct stands for.
struct ObjCType {
    enum Kind : u8 { Id, Class, Object, Block, Param, Instance };
    ObjCClass* cls = nullptr;
    Vec<Type*> args;
    Vec<ObjCClass*> protocols;
    Type* sig = nullptr;
    Type* bound = nullptr;
    Kind kind = Id;
    // __strong, __weak, __unsafe_unretained or __autoreleasing storage.
    u8 own = 0;
};

// How the Apple arm64 procedure call standard passes one value.
struct NativeClass {
    enum Kind : u8 { Void, Int, Float, Floats, Ints, Memory } kind = Void;
    u8 n = 0;
    Type* elem = nullptr;
};

}
