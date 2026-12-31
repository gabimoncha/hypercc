// MIT License, see LICENSE
// Objective-C state and functions of the parser, included inside its class.

    // Words the declaration parser consumes. Their symbols are made in this
    // order, but other text can intern some of them earlier, so map them.
    enum : u8 { ObjCNone, ObjCWeak, ObjCStrong, ObjCUnretained, ObjCAutoreleasing, ObjCByref, ObjCBridge, ObjCBridgeRetained,
                ObjCBridgeTransfer };
    UnorderedMap<u32, u8> objc_words_;
    u8 objc_word_kind(usize k = 0) const {
        if (peek(k).kind != Tok::Ident || in_runtime()) return ObjCNone;
        auto it = objc_words_.find(peek(k).sym);
        return it == objc_words_.end() ? u8(ObjCNone) : it->second;
    }

    struct LocalDeclarator;
    bool objc_local(const LocalDeclarator& ld);
    bool objc_ready_ = false, objc_byref_ = false;
    u8 objc_own_ = 0, objc_bridge_ = 0, objc_pending_ = 0;
    u32 objc_object_ = ~0u, objc_class_ = ~0u, objc_serial_ = 0;
    Type *objc_id_ = nullptr, *objc_instance_ = nullptr;
    ObjCClass* objc_impl_ = nullptr;
    ObjCMethod* objc_method_ = nullptr;
    // The implementation being compiled.
    struct ObjCCode {
        Vec<Pair<ObjCMethod*, Func*>> methods;
        // Bodies wait for @end, so they can use whatever the implementation declares.
        Vec<Pair<ObjCMethod*, usize>> bodies;
        struct Body {
            Func* f;
            Vec<Var*> params;
            usize at;
        };
        Vec<Body> functions;
        Vec<ObjCProperty*> properties, adopted;
        u32 category = 0;
        SrcLoc loc;
        bool ended = false;
    } objc_code_;
    // An expression that reads through one message, or weakly, and is stored
    // through another. `from` and `to` bound the temporaries of the read.
    struct ObjCRef {
        Expr *place = nullptr, *recv = nullptr, *key = nullptr;
        ObjCType what;
        Type *self = nullptr, *ty = nullptr;
        bool cls = false, super = false;
        u32 getter = 0, setter = 0;
        usize from = 0, to = 0;
    };
    UnorderedMap<const Expr*, ObjCRef> objc_refs_;
    UnorderedMap<const Expr*, Pair<Expr*, Var*>> objc_owned_;
    enum : u8 { objc_pool = 64, objc_lock, objc_literal, objc_shared, objc_catch, objc_record_cleanup, objc_compound, objc_cxx_catch };
    Vec<Stmt*>* objc_prologue_ = nullptr;
    UnorderedMap<const Var*, Var*> objc_temp_flags_;
    Expr* objc_arm_temp(Var* v, Expr* init);
    bool objc_exchange_target(const Func* f);
    Expr* objc_exchange(Expr* place, Expr* value, SrcLoc loc);
    bool objc_forwarding_ = false;
    Func *objc_try_fn_ = nullptr, *objc_catch_fn_ = nullptr;
    Func* objc_cleanup_fn_ = nullptr;
    bool objc_needs_cleanup_ = false;
    bool objc_native_cleanup() const {
        return fn_ && (objc_try_fn_ == fn_ || objc_cleanup_fn_ == fn_);
    }
    // Constructor initializers precede function_block. Array helpers have
    // their own frame and can be generated during another function's parse.
    struct ObjCCleanupScope {
        Vec<Stmt*> pre;
        Override<Vec<Stmt*>*> prologue;
        Override<Func*> function;
        Override<bool> needed;
        ObjCCleanupScope(Parser& p, bool enabled)
            : prologue(p.objc_prologue_, &pre),
              function(p.objc_cleanup_fn_, enabled && (lex_options.objc || parse_setup.native_cleanup) && p.cxx() ? p.fn_ : nullptr),
              needed(p.objc_needs_cleanup_, false) {}
    };
    void objc_finish_cleanup(Stmt* block);
    bool objc_protected_temps() const {
        return lex_options.objc_arc && objc_native_cleanup() && objc_prologue_;
    }
    UnorderedMap<const Var*, Stmt*> objc_exits_;
    Stmt* objc_region(Expr* cleanup, SrcLoc loc);
    Stmt* objc_try(SrcLoc loc, bool cpp = false);
    // The fields that a block on the stack releases.
    UnorderedMap<const Var*, Vec<Pair<u32, u8>>> objc_block_fields_;
    enum : u8 { HeldPlain, HeldStrong, HeldWeak, HeldObject, HeldBlock, HeldByref, HeldClass };
    // A __block variable maps to a pointer at its shared storage.
    struct ObjCShared {
        Type* type = nullptr;
        Var* at = nullptr;
        u32 field = 0;
        u8 held = 0;
    };
    UnorderedMap<const Var*, Var*> objc_byrefs_;
    UnorderedMap<const Var*, ObjCShared> objc_byref_info_;
    bool objc_byref_next_ = false;
    enum : u8 { EncodePlain, EncodeClasses, EncodeFields };
    UnorderedMap<const Var*, u8> objc_cleanups_;
    UnorderedMap<u64, Type*> objc_owned_types_;
    UnorderedMap<const StructDef*, Type*> objc_plain_;
    // Functions whose callers receive a reference.
    UnorderedSet<const Func*> objc_retaining_;
    UnorderedMap<const ObjCClass*, Var*> objc_protocol_records_, objc_protocol_refs_;
    bool objc_calling_dealloc_ = false, objc_plain_call_ = false;
    UnorderedMap<const StructDef*, ObjCType> objc_types_;
    UnorderedMap<const StructDef*, u32> objc_param_names_;
    UnorderedMap<String, Type*> objc_special_, objc_blocks_;
    UnorderedMap<const Type*, u64> objc_consumed_ty_;
    UnorderedMap<const Func*, u64> objc_consumed_fn_;
    UnorderedMap<u32, ObjCClass*> objc_classes_, objc_protocols_;
    UnorderedMap<u64, Vec<ObjCMethod*>> objc_selectors_;
    UnorderedMap<String, Var*> objc_texts_, objc_externs_, objc_strings_;
    UnorderedMap<u32, Var*> objc_selrefs_, objc_classrefs_;
    UnorderedMap<u64, Var*> objc_superrefs_;
    UnorderedMap<const Expr*, const Type*> objc_class_values_;
    UnorderedMap<String, Func*> native_imports_;
    UnorderedMap<const Func*, Func*> native_entries_;
    UnorderedSet<const Func*> objc_internal_, objc_raw_entries_, objc_weak_cxx_;
    UnorderedSet<const Func*> objc_block_imports_;
    Expr* objc_block_import(Func* f, Expr* block, const Type* sig, SrcLoc loc);
    // A reference to a class with private, host-only storage must stay opaque.
    UnorderedSet<const StructDef*> objc_layout_uses_;
    void objc_note_layout(const Type* t) {
        t = t->elem();
        if (t->is_struct() && t->sd && t->sd->user_class) objc_layout_uses_.insert(t->sd);
    }
    Vec<Pair<Var*, bool>> objc_external_vars_;
    struct ObjCParams;
    struct NativeCall {
        Vec<Type*> types;
        Vec<Expr*> args;
        // Darwin packs narrow stack arguments by their own alignment.
        struct Word {
            usize arg;
            Expr* bits;
            bool fp;
        };
        Vec<Word> words;
        Expr* pre = nullptr;
        int gp = 0, fp = 0, stack = 0;
        u32 bytes = 0;
    };

    void objc_init();
    void objc_finish();
    void objc_finish_metadata();
    bool objc_top_level();
    const ObjCType* objc_info(const Type* t);
    const ObjCType* objc_pointer(const Type* t);
    Type* objc_opaque(const String& name, ObjCType&& info);
    Type* objc_id();
    Type* objc_named_type(StringView name);
    Type* objc_specialize(Type* base);
    Type* objc_block_pointer(Type* sig);
    static Type* objc_value_type(Type* t);
    static Type* objc_by_value(Type* t);
    Type* objc_subst(Type* t, const Vec<Type*>& params, const Vec<Type*>& args, Type* self);
    static bool objc_derives(const ObjCClass* c, const ObjCClass* base);
    bool objc_convertible(const Type* from, const Type* to);
    ObjCClass* objc_class_named(u32 sym, bool make = true);
    ObjCClass* objc_protocol_named(u32 sym);
    Vec<ObjCClass*> objc_protocol_list();
    bool objc_qualifier();
    static constexpr u32 objc_no_word = ~0u;
    u32 objc_word(usize k) const;
    Type* objc_method_type(bool* consumed = nullptr);
    ObjCMethod* objc_method_decl(bool is_class);
    void objc_inherit_method(ObjCClass* c, ObjCMethod* m);
    void objc_add_method(ObjCClass* c, ObjCMethod* m);
    Type* objc_method_sig(const ObjCMethod* m);
    ObjCProperty* objc_property_decl();
    void objc_add_property(ObjCClass* c, ObjCProperty* p);
    Vec<Type*> objc_type_params();
    void objc_ivar_block(ObjCClass* c, bool hidden);
    void objc_members(ObjCClass* c, u32 category = 0);
    void objc_interface(usize from);
    void objc_protocol_decl();
    void objc_implementation();
    void objc_end_implementation();
    void objc_synthesize(bool dynamic);
    void objc_method_body();
    void objc_compile_method(ObjCMethod* m);
    void objc_scan_implementation(UnorderedSet<u64>& defined, UnorderedSet<u32>& dynamic, Vec<Pair<u32, u32>>& named);
    Func* objc_method_func(const ObjCMethod* m, Vec<Var*>& params);
    Func* objc_make(ObjCMethod* m, StringView tag, const Function<Stmt*()>& body);
    void objc_accessors(ObjCProperty* p);
    void objc_lifecycle();
    const ObjCIvar* objc_find_ivar(const ObjCClass* c, u32 name, const ObjCClass** owner) const;
    void objc_layout(ObjCClass* c);
    Var* objc_ivar_offset(const ObjCClass* c, const ObjCIvar& v);
    Expr* objc_ivar(Expr* obj, const ObjCClass* c, const ObjCIvar& v, SrcLoc loc);
    Expr* objc_ident();
    ObjCProperty* objc_find_property(const ObjCType& what, u32 name, bool cls);
    ObjCMethod* objc_method_for(const ObjCType& what, bool cls, u32 sel, SrcLoc loc);
    void objc_receiver(Expr*& recv, ObjCType& what, Type*& self, bool& cls, SrcLoc loc);
    Expr* objc_dot(Expr* recv, SrcLoc loc);

    u8 objc_type_own(const Type* t);
    Type* objc_qualified(Type* t, u8 own);
    Type* objc_applied(Type* t);
    bool objc_retainable(const Type* t);
    bool objc_strong_field(Type* t);
    bool objc_same_slot(Type* a, Type* b);
    Expr* objc_bind_slot(Type* rt, Expr* init, bool local = false);
    bool objc_record(const Type* t);
    Expr* objc_record_copy(Expr* dst, Expr* src, bool init, SrcLoc loc);
    Expr* objc_record_drop(Expr* object, SrcLoc loc);
    Expr* objc_record_temp(Var* v, Expr* init);
    Expr* objc_copy_field(Expr* dst, Expr* src, bool construct, bool move, SrcLoc loc);
    void objc_unify(Expr*& a, Expr*& b, usize* split = nullptr);
    Type* objc_param_type(Type* t);
    u8 objc_lvalue_own(const Expr* l);
    Expr* objc_rt(StringView name, Type* ret, InitList<Expr*> args, SrcLoc loc);
    bool objc_immortal(const Expr* e);
    Expr* objc_own(Expr* e, SrcLoc loc);
    void objc_drop_temps(usize from, usize to);
    Expr* objc_take(Expr* e);
    Expr* objc_retained(Expr* e, SrcLoc loc);
    Expr* objc_autoreleased(Expr* e, SrcLoc loc);
    Expr* objc_converted(Expr* e, Type* to);
    Expr* objc_store(Expr* l, Expr* r, SrcLoc loc);
    Expr* objc_destroy(Var* v);
    void objc_live(Var* v, u8 kind, u32 at);
    Expr* objc_static_init(Expr* init, Type* ty, SrcLoc loc);
    void objc_enter(u32 at, Vec<Stmt*>& pre);
    Expr* objc_returned(Expr* e, Type* to, bool& later, SrcLoc loc);
    Expr* objc_claim(Expr* e, SrcLoc loc);
    void objc_check_template(const TemplateDef* td, const Vec<TArg>& args);
    void objc_check_fields(const Type* t, SrcLoc loc, bool allow_record = true);
    Expr* objc_bridge(Expr* e, Type* to, u8 how, SrcLoc loc);
    void objc_writeback(const ThinVec<Type*>& params, usize hidden, Vec<Expr*>& args, Expr*& pre, Expr*& post, SrcLoc loc);
    Expr* objc_sequence(Expr* pre, Expr* value, Expr* post, SrcLoc loc);
    const ObjCRef* objc_ref(const Expr* e) const;
    Expr* objc_load(Expr* l, SrcLoc loc);
    Expr* objc_ref_load(const ObjCRef& r, SrcLoc loc);
    Expr* objc_ref_store(const ObjCRef& r, Expr* value, SrcLoc loc);
    Expr* objc_pin(ObjCRef& r, SrcLoc loc);
    Expr* objc_assignment(Expr* l, SrcLoc loc);
    Expr* objc_incdec(Expr* e, bool inc, bool post, SrcLoc loc);
    Expr* objc_address(Expr* e, SrcLoc loc);
    u8 objc_held(Type* t, SrcLoc loc);
    Expr* objc_block_assign(Expr* to, Expr* from, i64 how, SrcLoc loc);
    Expr* objc_block_dispose(Expr* e, i64 how, SrcLoc loc);
    Expr* objc_hold(Expr* to, Expr* from, u8 held, bool move, SrcLoc loc);
    Expr* objc_drop(Expr* e, u8 held, SrcLoc loc);
    Expr* objc_raw_field(Expr* object, const Field& f);
    Func* objc_field_helper(Type* st, const Vec<Pair<u32, u8>>& fields, bool copy, bool move, SrcLoc loc);
    Expr* objc_block_object(Expr* e, SrcLoc loc);
    Var* objc_byref_declare(u32 name, Type* ty, Stmt* group, SrcLoc loc);
    Expr* objc_byref_value(Var* v, SrcLoc loc);
    void objc_byref_local(const LocalDeclarator& ld, Var* v);
    Stmt* objc_statement(SrcLoc loc);
    Stmt* objc_for_in(SrcLoc loc);

    void objc_encode_type(String& s, Type* t, u8 names, bool expand, int level, SrcLoc loc);
    String objc_method_types(const ObjCMethod* m, bool names, SrcLoc loc);
    String objc_property_types(const ObjCProperty* p, bool synthesized, SrcLoc loc);
    Var* objc_define(const String& symbol, HostSection section, usize bytes, u32 align, bool hidden = false, bool weak = false);
    void objc_code(Var* g, u32 at, Func* f);
    Var* objc_method_list(const Vec<Pair<ObjCMethod*, Func*>>& list, bool cls, SrcLoc loc);
    void objc_collect_protocol_properties(const ObjCClass* p, bool cls, Vec<const ObjCProperty*>& out, int left);
    Var* objc_property_list(const Vec<const ObjCProperty*>& list, bool synthesized, SrcLoc loc);
    Var* objc_protocol_refs(const Vec<ObjCClass*>& list, SrcLoc loc);
    Var* objc_protocol(ObjCClass* p, SrcLoc loc);
    void objc_list_entry(Var* record, HostSection section);
    String objc_ivar_layout(const ObjCClass* c, bool weak);
    void objc_class_metadata();
    bool objc_loads() const;
    void objc_category_metadata();
    Var* objc_global(const String& name, HostSection section, usize bytes, u32 align);
    static void objc_put(Var* g, u32 at, u64 v, usize bytes);
    static void objc_point(Var* g, u32 at, Var* to, i64 addend = 0);
    Var* objc_text(StringView s, HostSection section);
    Var* objc_extern(const String& symbol);
    Expr* objc_selector(u32 sel, SrcLoc loc);
    Expr* objc_class_ref(ObjCClass* c, SrcLoc loc);
    Expr* objc_string(SrcLoc loc);
    ObjCMethod* objc_find_in(ObjCClass* c, u32 sel, bool cls, int depth_left = 64);
    ObjCMethod* objc_find(const ObjCType& recv, u32 sel, bool cls, Vec<Type*>* params, Vec<Type*>* args);
    ObjCMethod* objc_find_any(u32 sel, bool cls, SrcLoc loc);
    Expr* objc_message(SrcLoc loc);
    const Type* objc_class_value(const Expr* e) const;
    Expr* objc_send(Expr* recv, const ObjCType& what, Type* self, bool cls, bool super, u32 sel, Vec<Expr*> args, SrcLoc loc);
    Expr* objc_at_expr(SrcLoc loc);
    Expr* objc_class_message(StringView cls, StringView sel, Vec<Expr*> args, SrcLoc loc);
    Expr* objc_boxed(SrcLoc loc);
    Expr* objc_postfix(Expr* e, SrcLoc loc);
    Expr* objc_block_literal(SrcLoc loc);
    Expr* objc_block_call(Expr* block, Type* sig, Vec<Expr*> args, SrcLoc loc);
    bool lambda_ahead() const;
    Expr* objc_object_operand(SrcLoc loc);
    Expr* objc_array_literal(SrcLoc loc);
    Expr* objc_dictionary_literal(SrcLoc loc);
    Expr* objc_object_buffer(const Vec<Expr*>& es, Expr*& pre, SrcLoc loc);
    Expr* objc_available(SrcLoc loc);
    Expr* objc_log_format(SrcLoc loc, bool size_only);
    Expr* objc_protocol_expr(ObjCClass* p, SrcLoc loc);
    Expr* objc_self(SrcLoc loc);
    Expr* objc_result(Expr* call, const ObjCMethod* m, Expr* recv, SrcLoc loc);
    Expr* objc_consume(Expr* e, bool owned, SrcLoc loc);
    String objc_encode(Type* t, SrcLoc loc);

    NativeClass native_class(Type* t, SrcLoc loc);
    String native_key(const Type* sig);
    static String native_shape(const Vec<Type*>& types);
    void native_arg(NativeCall& c, Expr* e, Type* t, bool vararg, SrcLoc loc);
    Expr* native_bits(Expr* e, SrcLoc loc);
    Expr* native_from_bits(Expr* bits, Type* t, SrcLoc loc);
    Expr* native_call(Expr* target, StringView import, Type* sig, Vec<Expr*> args, SrcLoc loc);
    Func* native_import(StringView symbol, Type* ret, const Vec<Type*>& types);
    Func* native_thunk(const NativeThunk& th, Func* target, Type* ret, const Vec<Type*>& types);
    Var* native_slot(Func* f);
    Func* native_entry(Func* f);
    bool objc_native_function(const Func* f) const;
    UnorderedMap<u32, u32> objc_var_labels_;
    u32 objc_symbol(u32 name);
    u32 objc_symbol(const Func* f) { return objc_symbol(f->name); }
    Expr* objc_native_call(Func* f, Vec<Expr*> args, SrcLoc loc);
    bool unnamed_namespace(u32 ns) const;
