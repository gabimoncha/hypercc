// MIT License, see LICENSE
// Native relocatable ELF objects and the experimental Android cross target.
#include <elf.h>
#if defined(HYPERCC_ANDROID)
#include <spawn.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace Ftl::Backend {
namespace {

#if defined(__FTLC__)
// The bootstrap compiler's <elf.h> supplies ELF types but no relocation numbers.
constexpr u32 SHF_INFO_LINK = 0x40;
constexpr u64 ELF64_R_INFO(u32 symbol, u32 type) { return (u64{symbol} << 32) | type; }
constexpr u32 R_X86_64_64 = 1, R_X86_64_PC32 = 2, R_X86_64_PLT32 = 4;
constexpr u32 R_AARCH64_ABS64 = 257, R_AARCH64_ADR_PREL_PG_HI21 = 275, R_AARCH64_ADD_ABS_LO12_NC = 277,
              R_AARCH64_LDST8_ABS_LO12_NC = 278, R_AARCH64_JUMP26 = 282, R_AARCH64_CALL26 = 283,
              R_AARCH64_LDST16_ABS_LO12_NC = 284, R_AARCH64_LDST32_ABS_LO12_NC = 285,
              R_AARCH64_LDST64_ABS_LO12_NC = 286, R_AARCH64_LDST128_ABS_LO12_NC = 299;
#endif

// The host owns threads and errno. Standalone programs raise the flag when
// they start a thread, so mutexes and shared ownership must always synchronize.
void itanium_runtime(Module& m) {
    for (Global& g : m.globals)
        if (g.name == "__ftl_threaded") g.data = {1, 0, 0, 0}, g.zero = false;
    Function* location = nullptr;
    for (Function* f : m.funcs)
        for (Block* b : f->blocks)
            for (Inst* i : b->insts) {
                if (i->op != Op::GlobalAddr || i->imm < 0) continue;
                if (m.globals[i->imm].name == "environ") fatal("--abi=itanium does not import the 'environ' variable");
                if (const Global& g = m.globals[i->imm]; !g.tls || g.name != "errno" || g.size != 4 || !g.zero) continue;
                if (!location) {
                    location = arena().make<Function>();
                    location->name = target_android ? "__errno" : "__errno_location";
                    location->ret_ty = ptr_ty;
                    location->undefined = location->keeps_exc_flag = true;
                    m.host_imports[location] = {"env", location->name};
                }
                i->op = Op::Call;
                i->callee = location;
                m.global_uses_ready = false;
            }
}

#if defined(HYPERCC_ANDROID)
// A private variadic reads its arguments from a list of eight-byte slots.
// Integers can be spilled into one without knowing their types. The parser
// marks functions that name any other type in va_arg. Reading a
// floating-point value, or handing the list to another function, needs the
// types from the caller.
static bool integer_variadic(const Function& f) {
    UnorderedSet<const Inst*> list, homes;
    for (bool more = true; more;) {
        more = false;
        for (const Block* b : f.blocks)
            for (const Inst* i : b->insts) {
                auto held = [&](usize k) { return k < i->ops.size() && list.contains(i->ops[k]); };
                bool from = false;
                if (i->op == Op::Arg) from = usize(i->imm) + 1 == f.params.size();
                else if (i->op == Op::Store) {
                    if (!held(1)) continue;
                    if (i->ops[0]->op != Op::Alloca) return false;
                    more |= homes.insert(i->ops[0]).second;
                    continue;
                } else if (i->op == Op::Load) {
                    if (homes.contains(i->ops[0])) from = true;
                    else if (held(0) && i->ty != Ty::I32 && i->ty != Ty::I64) return false;
                } else if (i->op == Op::Add || i->op == Op::Sub) from = held(0) || held(1);
                else if (i->op == Op::Eq || i->op == Op::Ne) continue;
                else
                    for (usize k = 0; k < i->ops.size(); ++k)
                        if (held(k) || homes.contains(i->ops[k])) return false;
                if (from) more |= list.insert(i).second;
            }
    }
    return true;
}


// API 24 uses compiler-rt's emulated TLS. Each private descriptor holds
// size, alignment, runtime-assigned index and a null initializer pointer.
// Materialize calls before register allocation so that neither backend
// emits standalone thread-pointer addressing.
void android_runtime(Module& m, bool defer_flag) {
    // A DSO has no standalone thread launcher to switch mutexes and shared
    // ownership to atomic operations. Publish that state in the initial image.
    for (Global& g : m.globals) {
        if (g.name != "__ftl_threaded" || parse_setup.itanium) continue; // itanium_runtime already initialized it
        if (g.size != 4 || !g.zero || g.tls) fatal("unexpected Android threading flag layout");
        g.data = {1, 0, 0, 0};
        g.zero = false;
    }
    // These private Linux runtime helpers use the same kernel ABI on
    // Android. Do not admit standalone startup, process or thread setup.
    static const StringSet kernel_helpers{
        "__ftl_fnptr_raw", "__ftl_heap_die", "__ftl_err_puts", "__ftl_stdout_is_tty",
        "__ftl_flush_raw", "__ftl_put_fmt_real", "__ftl_fd_write", "__ftl_fbuf_write",
        "__ftl_wseek", "__ftl_wflush", "__ftl_write_fd", "__ftl_futex_wait",
        "__ftl_futex_wake", "__ftl_futex_wait_ns", "__ftl_gettid", "__ftl_dl_say"};
    static const StringSet c_syscalls{"open", "fcntl", "mremap"};
    // These keep records that Bionic's threads never consult, or read a Bionic
    // thread as one of ours. Bionic has no thread cancellation or tryjoin.
    static const StringSet thread_records{
        "pthread_cancel", "pthread_tryjoin_np", "pthread_key_create", "pthread_key_delete",
        "tss_create", "tss_delete", "pthread_setattr_default_np"};
    static const StringSet tls{
        "__ftl_exc_active", "__ftl_exc_parked", "__ftl_exc_obj", "__ftl_exc_type",
        "__ftl_exc_hobj", "__ftl_exc_htype", "__ftl_cap_depth", "__ftl_cap_stack",
        "__ftl_cap_room", "__ftl_cap", "__ftl_tid", "__ftl_fmt_direct", "__ftl_fmt_base",
        "__ftl_fmt_fail", "__ftl_sink_cap", "__ftl_sink_n", "__ftl_sink_room",
        "__ftl_sink_p", "__ftl_strerror_buf", "__ftl_fmt_rmode", "__ftl_fmt_long",
        "__ftl_dg", "__ftl_big", "__ftl_out_held", "errno"};
    auto address_function = [&](const char* name) {
        auto* fn = arena().make<Function>();
        fn->name = name;
        fn->ret_ty = ptr_ty;
        fn->undefined = true;
        fn->keeps_exc_flag = true;
        m.host_imports[fn] = {"env", fn->name};
        return fn;
    };
    auto* lookup = address_function("__emutls_get_address");
    lookup->params = {ptr_ty};
    // Both the bundled syscall wrappers and Bionic must update the
    // same per-thread errno slot, including calls through the VFS table.
    auto* error = parse_setup.android_c_runtime ? address_function("__errno") : nullptr;
    // Classify before optimization, while each list still lives in its variable.
    for (const Function* f : m.packed_targets)
        if ((!parse_setup.export_all_c || f->is_runtime) && !m.typed_variadics.contains(f) && integer_variadic(*f))
            m.integer_variadics.insert(f);
    Vec<i32> descriptors(m.globals.size(), -1);
    for (auto* f : m.funcs) {
        if (parse_setup.android_c_runtime && f->is_runtime && thread_records.contains(f->name))
            fatal("unsupported Android C thread function '{}'", f->name);
        bool kernel = f->is_runtime && (kernel_helpers.contains(f->name)
            || (parse_setup.android_c_runtime && c_syscalls.contains(f->name)));
        for (auto* b : f->blocks) {
            for (usize k = 0; k < b->insts.size(); ++k) {
                Inst* i = b->insts[k];
                if (i->op == Op::Syscall && (asm_kind(i) == AsmOp::ThreadPtr ||
                    (asm_kind(i) == AsmOp::Syscall && !kernel)))
                    fatal("unsupported Android {} process runtime in '{}'", parse_setup.android_cxx ? "C++" : "C", f->name);
                if (i->op != Op::GlobalAddr || i->imm < 0) continue;
                if (parse_setup.android_c_runtime && f->is_runtime && m.globals[i->imm].name == "environ")
                    fatal("unsupported Android C runtime global 'environ' in '{}'", f->name);
                if (!m.globals[i->imm].tls) continue;
                if (error && m.globals[i->imm].name == "errno") {
                    if (m.globals[i->imm].size != 4 || !m.globals[i->imm].zero)
                        fatal("unexpected Android errno layout");
                    i->op = Op::Call;
                    i->callee = error;
                    continue;
                }
                i32& id = descriptors[i->imm];
                if (id < 0) {
                    auto& g = m.globals[i->imm];
                    if (!g.zero || !tls.contains(g.name))
                        fatal("unsupported Android {} TLS: '{}'", parse_setup.android_cxx ? "C++" : "C", g.name);
                    u64 control[] = {g.size, g.align, 0, 0};
                    Global desc;
                    desc.name = "emutls." + g.name;
                    desc.zero = false;
                    desc.size = sizeof control;
                    desc.data.resize(desc.size);
                    std::memcpy(desc.data.data(), control, desc.size);
                    id = i32(m.globals.size());
                    m.globals.push_back(std::move(desc));
                }
                // Preserve the private flag's identity through inlining and
                // exception dataflow. Only the surviving accesses need TLS.
                if (defer_flag && i->imm == m.exc_flag) {
                    m.exc_lookup = lookup;
                    m.exc_descriptor = id;
                    continue;
                }
                Inst* arg = IRBuilder(*f).at(b, k).make(Op::GlobalAddr, ptr_ty);
                arg->imm = id;
                i->op = Op::Call;
                i->callee = lookup;
                i->ops = {arg};
            }
        }
    }
    if (!m.exc_lookup) m.exc_flag = -1;
    m.global_uses_ready = false;
}

#endif

// The address of a private variadic is a native entry. It stores the unnamed
// integer registers directly below the caller's stack arguments, so that both
// form one packed list. Module calls skip it, to the branch at packed_entry.
constexpr usize packed_entry = 64;
void variadic_entry(String& text, const Function& f, bool integers, LinkImage& img) {
    text.resize((text.size() + 15) & ~usize{15}, target_is_x64 ? '\xcc' : '\0');
    usize start = text.size();
    FuncDebug frame;
    u32 gp = 0, fp = 0;
    for (Ty t : f.params) ++(t == Ty::F32 || t == Ty::F64 ? fp : gp);
    --gp; // the list itself
    integers &= gp < target_int_arg_regs && fp <= target_fp_arg_regs;
    auto x64 = [&](std::initializer_list<int> bytes) { for (int b : bytes) text += char(b); };
    auto a64 = [&](u32 ins) { text.append(reinterpret_cast<const char*>(&ins), sizeof ins); };
    auto near = [&](u8 op) {
        text += char(op);
        i32 to = i32(i64(f.text_pos) - i64(text.size()) - 4);
        text.append(reinterpret_cast<const char*>(&to), sizeof to);
    };
    auto branch = [&](u32 op) { a64(op | (u32((i64(f.text_pos) - i64(text.size())) / 4) & 0x3ffffff)); };
    if (!integers) {
        // A wrong result would be silent, so stop instead.
        if (target_is_x64) x64({0x0f, 0x0b}); // ud2
        else a64(0xd4200000);                 // brk #0
    } else if (target_is_x64) {
        constexpr u8 regs[] = {7, 6, 2, 1, 8, 9};
        int saved = int(target_int_arg_regs - gp);
        x64({0x41, 0x5b}); // pop %r11, the return address
        for (u32 r = target_int_arg_regs; r-- > gp;) {
            if (regs[r] >= 8) x64({0x41});
            x64({0x50 | (regs[r] & 7)}); // push
        }
        x64({regs[gp] >= 8 ? 0x49 : 0x48, 0x89, 0xe0 | (regs[gp] & 7)}); // mov %rsp, reg
        if (saved % 2 == 0) x64({0x50});                                 // align
        x64({0x41, 0x53});                                               // push %r11
        // Only the call can unwind. The caller's return address moved
        // below the packed arguments and alignment word, to (%rsp).
        if (img.unwind_tables) {
            i32 depth = 8 * (saved + (saved % 2 == 0) + 1);
            frame.saves.push_back({16, i16(-depth)}); // DWARF RIP
            frame.cfi.push_back({u32(text.size()), depth, 7, 1}); // CFA = rsp + depth
        }
        near(0xe8);
        x64({0x41, 0x5b});                                               // pop %r11
        x64({0x48, 0x83, 0xc4, 8 * (saved + (saved % 2 == 0))});         // add, %rsp
        x64({0x41, 0xff, 0xe3});                                         // jmp *%r11
    } else {
        u32 saved = target_int_arg_regs - gp, frame = ((8 * saved + 15) & ~15u) + 16;
        a64(0xd10003ff | frame << 10); // sub sp, sp, #frame
        for (u32 r = gp; r < target_int_arg_regs; ++r)
            a64(0xf90003e0 | (frame / 8 - (target_int_arg_regs - r)) << 10 | r); // str x, [sp, #slot]
        a64(0xf90003fe);                                                         // str x30, [sp]
        a64(0x910003e0 | (frame - 8 * saved) << 10 | gp);                        // add x, sp, #list
        branch(0x94000000);
        a64(0xf94003fe);               // ldr x30, [sp]
        a64(0x910003ff | frame << 10); // add sp, sp, #frame
        a64(0xd65f03c0);               // ret
    }
    if (text.size() - start > packed_entry) fatal("internal: Android variadic entry is too large");
    text.resize(start + packed_entry, target_is_x64 ? '\xcc' : '\0');
    if (img.unwind_tables && integers) frame.cfi.push_back({u32(text.size()), 8, 7, 0});
    if (target_is_x64) near(0xe9);
    else branch(0x14000000);
    if (img.unwind_tables) {
        frame.start = u32(start), frame.end = u32(text.size()), frame.has_cfi = true;
        img.funcs.push_back(std::move(frame));
    }
}

// The native entry saves both register banks and builds the platform va_list.
// Private callers still jump to +packed_entry with a pointer to eight-byte
// slots. The low bit on the hidden argument distinguishes the two forms.
static i64 native_variadic_entry(String& text, const Function& f, LinkImage& img) {
    u32 gp = 0, fp = 0;
    for (Ty t : f.params) ++(t == Ty::F32 || t == Ty::F64 ? fp : gp);
    if (!gp || --gp >= target_int_arg_regs || fp > target_fp_arg_regs)
        fatal("native variadic entry needs a free integer register and no fixed stack arguments for '{}'", f.name);
    text.resize((text.size() + 15) & ~usize{15}, target_is_x64 ? '\xcc' : '\0');
    usize start = text.size();
    auto word = [&](u32 value) { text.append(reinterpret_cast<const char*>(&value), 4); };
    if (target_is_x64) {
        auto bytes = [&](std::initializer_list<int> data) { for (int b : data) text += char(b); };
        auto branch = [&](int op) {
            bytes({op});
            word(u32(f.text_pos - i64(text.size()) - 4));
        };
        bytes({0xeb, int(packed_entry + 5 - 2)}); // skip the private jump
        text.resize(start + packed_entry, '\xcc');
        branch(0xe9);
        // SysV: offsets at 0 and 4, overflow and register areas at 8 and
        // 16. The register area starts at 32 and holds 6 GP + 8 XMM slots.
        constexpr int frame = 216;
        constexpr int regs[] = {7, 6, 2, 1, 8, 9};
        FuncDebug d;
        d.start = u32(start);
        bytes({0x48, 0x81, 0xec}), word(frame); // sub rsp, frame
        d.cfi.push_back({u32(text.size()), frame + 8, 7, 0});
        for (u32 k = gp; k < 6; ++k)
            bytes({regs[k] >= 8 ? 0x4c : 0x48, 0x89, 0x44 | ((regs[k] & 7) << 3), 0x24, 32 + 8 * int(k)});
        for (u32 k = fp; k < 8; ++k) {
            bytes({0x66, 0x0f, 0x7f, 0x84 | (int(k) << 3), 0x24}); // movdqa [rsp+disp32], xmm
            word(80 + 16 * k);
        }
        bytes({0xc7, 0x04, 0x24}), word(8 * gp);
        bytes({0xc7, 0x44, 0x24, 4}), word(48 + 16 * fp);
        bytes({0x48, 0x8d, 0x84, 0x24}), word(frame + 8); // lea rax, caller's stack arguments
        bytes({0x48, 0x89, 0x44, 0x24, 8, 0x48, 0x8d, 0x44, 0x24, 32, 0x48, 0x89, 0x44, 0x24, 16});
        bytes({regs[gp] >= 8 ? 0x4c : 0x48, 0x8d, 0x44 | ((regs[gp] & 7) << 3), 0x24, 1});
        branch(0xe8);
        bytes({0x48, 0x81, 0xc4}), word(frame);
        d.cfi.push_back({u32(text.size()), 8, 7, 0});
        bytes({0xc3});
        if (img.unwind_tables) {
            d.has_cfi = true, d.end = u32(text.size());
            img.funcs.push_back(std::move(d));
        }
    } else {
        // AAPCS64: stack, gr_top, vr_top and two signed offsets. Keep x30
        // at +32, x0..x7 at +48, q0..q7 at +112, caller's stack at +240.
        auto branch = [&](u32 op) { word(op | (u32((f.text_pos - i64(text.size())) / 4) & 0x3ffffff)); };
        word(0x14000000 | u32(packed_entry / 4 + 1));
        text.resize(start + packed_entry, 0);
        branch(0x14000000);
        word(0xd10003ff | 240 << 10);
        word(0xf90013fe);
        for (u32 k = gp; k < 8; ++k) word(0xf90003e0 | (6 + k) << 10 | k);
        for (u32 k = fp; k < 8; ++k) word(0x3d8003e0 | (7 + k) << 10 | k);
        word(0x910003e9 | 240 << 10); // add x9, sp, #240
        word(0xf90003e9), word(0xf9000be9);
        word(0x910003e9 | 112 << 10), word(0xf90007e9);
        word(0x12800009 | ((8 - gp) * 8 - 1) << 5), word(0xb9001be9);
        word(fp == 8 ? 0x52800009 : 0x12800009 | ((8 - fp) * 16 - 1) << 5), word(0xb9001fe9);
        word(0x910007e0 | gp); // add x[gp], sp, #1
        branch(0x94000000);
        word(0xf94013fe), word(0x910003ff | 240 << 10), word(0xd65f03c0);
    }
    return i64(start);
}

// The dispatcher receives the function pointer as the last integer argument.
// FP overflow is rejected, so a spilled target follows all other stack slots.
// A tail branch leaves all scalar arguments and the return address in place.
void callback_branch(String& text, const Function& f, bool packed) {
    u32 gp = 0, fp = 0;
    for (Ty t : f.params) {
        if (t == Ty::F32 || t == Ty::F64) ++fp;
        else ++gp;
    }
    if (!gp || fp > target_fp_arg_regs) fatal("invalid Android callback signature");
    if (target_is_x64 && fp && !packed && parse_setup.android_c_runtime) {
        // The target can be a host variadic, which reads its vector count.
        text += char(0xb0); // mov $fp, %al
        text += char(fp);
    }
    if (gp > target_int_arg_regs) {
        u32 slot = gp - target_int_arg_regs - 1;
        if (target_is_x64) {
            u32 off = (slot + 1) * 8;
            if (packed) {
                text.append("\x48\x83\x84\x24", 4); // addq $packed_entry, disp32(%rsp)
                text.append(reinterpret_cast<const char*>(&off), sizeof off);
                text += char(packed_entry);
            }
            text.append("\xff\xa4\x24", 3); // jmp *disp32(%rsp), past the return address
            text.append(reinterpret_cast<const char*>(&off), sizeof off);
        } else {
            u32 ins[] = {0xf94003f0 | (slot << 10), 0x91000210 | u32(packed_entry << 10), 0xd61f0200};
            text.append(reinterpret_cast<const char*>(ins), sizeof *ins);             // ldr x16, [sp, #slot*8]
            if (packed) text.append(reinterpret_cast<const char*>(ins + 1), sizeof *ins); // add x16, x16, #packed_entry
            text.append(reinterpret_cast<const char*>(ins + 2), sizeof *ins);         // br x16
        }
        return;
    }
    if (target_is_x64) {
        constexpr u8 regs[] = {7, 6, 2, 1, 8, 9}; // SysV rdi, rsi, rdx, rcx, r8, r9
        u8 reg = regs[gp - 1];
        if (packed) { // add $packed_entry, reg
            text += char(reg >= 8 ? 0x49 : 0x48);
            text += char(0x83);
            text += char(0xc0 | (reg & 7));
            text += char(packed_entry);
        }
        if (reg >= 8) text += char(0x41);
        text += char(0xff);
        text += char(0xe0 | (reg & 7)); // jmp *reg
    } else {
        if (packed) {
            u32 add = 0x91000000 | u32(packed_entry << 10) | ((gp - 1) << 5) | (gp - 1); // add x, x, #packed_entry
            text.append(reinterpret_cast<const char*>(&add), sizeof add);
        }
        u32 br = 0xd61f0000 | ((gp - 1) << 5);
        text.append(reinterpret_cast<const char*>(&br), sizeof br);
    }
}

struct AndroidObject {
    enum { Null, Text, Ro, Relro, Data, TextRel, RelroRel, DataRel, Symbols, Names, Stack, Frames, FrameRel, Exceptions, Count };
    u32 exception_symbol = 0;
    String bytes[Count];
    Elf64_Shdr sh[Count] = {};
    struct Ref { u32 symbol; i64 offset; };
    u32 name(StringView s) {
        u32 at = u32(bytes[Names].size());
        bytes[Names].append(s);
        bytes[Names] += '\0';
        return at;
    }
    void section(int i, const char* n, u32 type, u64 flags, u64 align) {
        sh[i].sh_name = name(n);
        sh[i].sh_type = type;
        sh[i].sh_flags = flags;
        sh[i].sh_addralign = align;
    }
    u32 symbol(u32 n, u8 info, u16 index, u64 value, u64 size = 0, bool hidden = false) {
        Elf64_Sym s{n, info, u8(hidden ? 2 : 0), index, value, size}; // STV_HIDDEN or STV_DEFAULT
        u32 id = u32(bytes[Symbols].size() / sizeof s);
        bytes[Symbols].append(reinterpret_cast<const char*>(&s), sizeof s);
        return id;
    }
    explicit AndroidObject(u32 align, bool handlers) {
        name("");
        section(Text, ".text", SHT_PROGBITS, SHF_ALLOC | SHF_EXECINSTR, align);
        section(Ro, ".rodata", SHT_PROGBITS, SHF_ALLOC, 1);
        section(Relro, ".data.rel.ro", SHT_PROGBITS, SHF_ALLOC | SHF_WRITE, 8);
        section(Data, ".data", SHT_PROGBITS, SHF_ALLOC | SHF_WRITE, 8);
        section(TextRel, ".rela.text", SHT_RELA, SHF_INFO_LINK, 8);
        section(RelroRel, ".rela.data.rel.ro", SHT_RELA, SHF_INFO_LINK, 8);
        section(DataRel, ".rela.data", SHT_RELA, SHF_INFO_LINK, 8);
        for (int i : {TextRel, RelroRel, DataRel}) {
            sh[i].sh_link = Symbols;
            sh[i].sh_info = i == TextRel ? Text : i == RelroRel ? Relro : Data;
            sh[i].sh_entsize = sizeof(Elf64_Rela);
        }
        section(Symbols, ".symtab", SHT_SYMTAB, 0, 8);
        section(Names, ".strtab", SHT_STRTAB, 0, 1);
        section(Stack, ".note.GNU-stack", SHT_PROGBITS, 0, 1);
        sh[Symbols].sh_link = Names;
        sh[Symbols].sh_entsize = sizeof(Elf64_Sym);
        symbol(0, 0, 0, 0);
        // Keep section symbol IDs equal to section indices.
        for (u16 i : {Text, Ro, Relro, Data}) symbol(0, STT_SECTION, i, 0);
        sh[Symbols].sh_info = Data + 1;
        if (handlers) {
            section(Exceptions, ".gcc_except_table", SHT_PROGBITS, SHF_ALLOC, 4);
            exception_symbol = symbol(0, STT_SECTION, Exceptions, 0);
            ++sh[Symbols].sh_info;
        }
    }
    void relocate(int section, u64 at, Ref to, u32 type, i64 delta = 0) {
        Elf64_Rela r{at, ELF64_R_INFO(to.symbol, type), to.offset + delta};
        bytes[section].append(reinterpret_cast<const char*>(&r), sizeof r);
    }
    void frames(const LinkImage& img, UnorderedMap<String, u32>& imports) {
        section(Frames, ".eh_frame", SHT_PROGBITS, SHF_ALLOC, 8);
        section(FrameRel, ".rela.eh_frame", SHT_RELA, SHF_INFO_LINK, 8);
        sh[FrameRel].sh_link = Symbols;
        sh[FrameRel].sh_info = Frames;
        sh[FrameRel].sh_entsize = sizeof(Elf64_Rela);
        Vec<Pair<u32, u32>> fixups;
        ExceptionFrames eh;
        bytes[Frames] = frame_section(img, 0, &fixups, &eh);
        Vec<Pair<u32, Ref>> refs;
        for (auto [at, pc] : fixups) refs.push_back({at, {Text, pc}});
        if (!eh.tables.empty()) {
            if (!target_is_x64 || !exception_symbol) fatal("unsupported ELF exception handler");
            auto external = [&](const char* n) {
                u32& id = imports[n];
                if (!id) id = symbol(name(n), ELF64_ST_INFO(STB_GLOBAL, STT_FUNC), SHN_UNDEF, 0);
                return Ref{id, 0};
            };
            // The CIE's indirect personality pointer must remain position
            // independent in shared libraries. Only the data cell is dynamic.
            String& cells = bytes[Relro];
            cells.resize((cells.size() + 7) & ~usize{7}, 0);
            refs.push_back({eh.personality, {Relro, i64(cells.size())}});
            relocate(RelroRel, cells.size(), external("__gxx_personality_v0"), R_X86_64_64);
            put_le<u64>(cells, 0);
            // SysV lands with the unwind object in rax and the stack aligned
            // for a call. Begin the catch so a terminate handler can inspect
            // the active exception. No code ever returns to this frame.
            String& code = bytes[Text];
            u32 landing = u32(code.size());
            if (any_of(eh.tables, [](const auto& t) { return t.second->elf_cleanups.empty(); })) {
                code.append("\x48\x89\xc7", 3); // mov rdi, rax
                for (const char* n : {"__cxa_begin_catch", "_ZSt9terminatev"}) {
                    code += char(0xe8);
                    relocate(TextRel, code.size(), external(n), R_X86_64_PLT32, -4);
                    put_le<u32>(code, 0);
                }
                code.append("\x0f\x0b", 2);
            }
            String& table = bytes[Exceptions];
            for (const auto& [at, frame] : eh.tables) {
                refs.push_back({at, {exception_symbol, i64(table.size())}});
                if (!frame->elf_cleanups.empty()) {
                    // The personality searches for return PC minus one. Cover
                    // every gap with an explicit no-action range, including
                    // calls before guard acquisition and _Unwind_Resume.
                    String sites;
                    u32 start = 0, size = frame->end - frame->start;
                    auto range = [&](u32 end, u32 pad) {
                        if (end == start) return;
                        put_uleb(sites, start);
                        put_uleb(sites, end - start);
                        put_uleb(sites, pad);
                        put_uleb(sites, 0); // cleanup only
                        start = end;
                    };
                    for (auto [pc, pad] : frame->elf_cleanups) {
                        if (pc <= start || pc > size || !pad || pad >= size)
                            fatal("invalid ELF cleanup call site");
                        range(pc - 1, 0);
                        range(pc, pad);
                    }
                    range(size, 0);
                    table.append("\xff\xff\x01", 3); // no LPStart or types, uleb128 sites
                    put_uleb(table, sites.size());
                    table += sites;
                    continue;
                }
                // LPStart defaults to the FDE start. TType is 21 bytes from
                // the end of its offset. One udata4 call-site record spans
                // the function and selects the sole catch-all action.
                table.append("\xff\x9b\x15\x03\x0d", 5);
                put_le<u32>(table, 0);
                put_le<u32>(table, frame->end - frame->start);
                put_le<u32>(table, landing - frame->start);
                table.append("\x01\x01\x00", 3);
                put_le<u32>(table, 0);
            }
        }
        sort(refs, [](const auto& a, const auto& b) { return a.first < b.first; });
        for (auto [at, to] : refs) relocate(FrameRel, at, to, R_X86_64_PC32);
    }
    void write(const char* path) {
        Elf64_Ehdr h{};
        std::memcpy(h.e_ident, ELFMAG, SELFMAG);
        h.e_ident[EI_CLASS] = ELFCLASS64;
        h.e_ident[EI_DATA] = ELFDATA2LSB;
        h.e_ident[EI_VERSION] = h.e_version = EV_CURRENT;
        h.e_type = ET_REL;
        h.e_machine = arch_info.elf_machine;
        h.e_ehsize = sizeof h;
        h.e_shentsize = sizeof(Elf64_Shdr);
        h.e_shnum = bytes[Frames].empty() ? Frames : exception_symbol ? Count : Exceptions;
        h.e_shstrndx = Names;
        String out(sizeof h, 0);
        auto pad = [&](u64 a) { out.resize((out.size() + a - 1) & ~(a - 1)); };
        for (int i = 1; i < h.e_shnum; ++i) {
            pad(sh[i].sh_addralign);
            sh[i].sh_offset = out.size();
            sh[i].sh_size = bytes[i].size();
            out += bytes[i];
        }
        pad(8);
        h.e_shoff = out.size();
        out.append(reinterpret_cast<const char*>(sh), sizeof(Elf64_Shdr) * h.e_shnum);
        std::memcpy(out.data(), &h, sizeof h);
        write_output_file(path, {out}, false);
    }
};

} // namespace

static void write_android_object(const char* path, LinkImage& img, IR::Module& m) {
    using O = AndroidObject;
    bool handlers = any_of(img.funcs, [](const FuncDebug& d) {
        return (d.func && d.func->elf_terminate) || !d.elf_cleanups.empty();
    });
    if (handlers && !img.unwind_tables) fatal("ELF exception handlers require unwind tables");
    O o(img.code_align, handlers);
    o.bytes[O::Text].assign(reinterpret_cast<const char*>(img.code), img.code_size);
    if (!parse_setup.itanium && !parse_setup.export_all_c && m.host_exports.empty()) fatal("Android requires at least one --export=<function>");
    StringSet names;
    UnorderedMap<const Function*, O::Ref> targets;
    UnorderedMap<const Function*, O::Ref> entries;
    auto native_entry = [&](const Function* f) {
        auto [it, fresh] = entries.try_emplace(f);
        if (fresh) it->second = {O::Text, native_variadic_entry(o.bytes[O::Text], *f, img)};
        return it->second;
    };
    for (auto& [f, name] : m.host_exports) {
        if (f->text_pos < 0 || name.empty() || !names.insert(name).second)
            fatal("invalid ELF export '{}'", name);
        bool weak = parse_setup.itanium && (f->declared_inline || f->in_class);
        bool variadic = (parse_setup.export_all_c || parse_setup.sysv_variadic_entries) && m.packed_targets.contains(f);
        i64 at = variadic ? native_entry(f).offset : f->text_pos;
        u32 id = o.symbol(o.name(name), ELF64_ST_INFO(weak ? STB_WEAK : STB_GLOBAL, STT_FUNC), O::Text, at,
                          0, m.hidden_symbols.contains(name));
        // The public entry expects SysV registers. A call from this object
        // already has the packed tail and must go straight to the body.
        if (parse_setup.itanium && !variadic) targets.try_emplace(f, O::Ref{id, 0});
    }
    UnorderedMap<String, u32> imports;
    auto function = [&](const Function* f) -> O::Ref {
        auto [it, fresh] = targets.try_emplace(f);
        if (!fresh) return it->second;
        if (f->text_pos >= 0) return it->second = {O::Text, f->text_pos};
        usize start = o.bytes[O::Text].size();
        if (auto slot = m.itanium_slots.find(f); slot != m.itanium_slots.end()) {
            // The object is the first integer argument. Load its vtable pointer
            // and tail jump, preserving all argument and result registers.
            String& text = o.bytes[O::Text];
            it->second = {O::Text, i64(text.size())};
            if (target_is_x64) {
                text.append("\x48\x8b\x07\xff\xa0", 5); // mov (%rdi), %rax; jmp *disp32(%rax)
                u32 offset = slot->second * 8;
                text.append(reinterpret_cast<const char*>(&offset), sizeof offset);
            } else {
                // The scaled load immediate has 12 bits.
                if (slot->second > 4095) fatal("Itanium virtual table is too large");
                u32 ins[] = {0xf9400010, 0xf9400210 | (slot->second << 10), 0xd61f0200}; // ldr x16, [x0]; ldr x16, [x16, #slot*8]; br x16
                text.append(reinterpret_cast<const char*>(ins), sizeof ins);
            }
        } else if (f->dispatch_arg >= 0) {
            it->second = {O::Text, i64(o.bytes[O::Text].size())};
            callback_branch(o.bytes[O::Text], *f, m.packed_calls.contains(f));
        } else {
            auto imp = m.host_imports.find(f);
            if (imp == m.host_imports.end()) fatal("unresolved Android function '{}'", f->name);
            auto& id = imports[imp->second.second];
            if (!id) id = o.symbol(o.name(imp->second.second), ELF64_ST_INFO(STB_GLOBAL, STT_FUNC), SHN_UNDEF, 0,
                                   0, m.hidden_symbols.contains(imp->second.second));
            it->second = {id, 0};
        }
        // Virtual and callback dispatchers only tail-jump.
        if (img.unwind_tables && o.bytes[O::Text].size() != start) {
            FuncDebug d;
            d.start = u32(start), d.end = u32(o.bytes[O::Text].size()), d.has_cfi = true;
            img.funcs.push_back(std::move(d));
        }
        return it->second;
    };
    auto address = [&](const Function* f) -> O::Ref {
        if (!m.packed_targets.contains(f) || f->text_pos < 0) return function(f);
        if ((parse_setup.export_all_c || parse_setup.sysv_variadic_entries) && !f->is_runtime) return native_entry(f);
        auto [it, fresh] = entries.try_emplace(f);
        if (fresh) {
            String& text = o.bytes[O::Text];
            variadic_entry(text, *f, m.integer_variadics.contains(f), img);
            it->second = {O::Text, i64(text.size() - packed_entry - (target_is_x64 ? 5 : 4))};
        }
        return it->second;
    };
    Vec<u8> live(m.globals.size()), strings(m.strings.size());
    mark_live(img, m, live, strings);
    // A named object is referenced through its symbol, which can resolve to
    // another definition. Its own relocations still apply to the local copy.
    Vec<O::Ref> vars(live.size()), places(live.size()), str(strings.size());
    for (usize i = 0; i < strings.size(); ++i) if (strings[i]) {
        str[i] = {O::Ro, i64(o.bytes[O::Ro].size())};
        o.bytes[O::Ro] += m.strings[i];
        o.bytes[O::Ro] += '\0';
    }
    for (usize i = 0; i < live.size(); ++i) if (live[i]) {
        auto& g = m.globals[i];
        if (g.tls) fatal("native ELF TLS is unsupported: '{}'", g.name);
        const String& symbol = g.symbol.empty() ? g.name : g.symbol;
        if (g.linkage == ElfUndefined) {
            vars[i] = {o.symbol(o.name(symbol), ELF64_ST_INFO(STB_GLOBAL, STT_NOTYPE), SHN_UNDEF, 0, 0, g.place.hidden), 0};
            continue;
        }
        u32 part = !g.readonly ? O::Data : g.relocs.empty() ? O::Ro : O::Relro;
        auto& b = o.bytes[part];
        usize align = max<u32>(1, g.align);
        o.sh[part].sh_addralign = max<u64>(o.sh[part].sh_addralign, align);
        b.resize((b.size() + align - 1) & ~(align - 1));
        vars[i] = places[i] = {part, i64(b.size())};
        if (g.linkage && parse_setup.export_all_c && (symbol.empty() || !names.insert(symbol).second))
            fatal("invalid ELF export '{}'", symbol);
        if (g.linkage)
            vars[i] = {o.symbol(o.name(symbol), ELF64_ST_INFO(g.linkage == ElfWeak ? STB_WEAK : STB_GLOBAL, STT_OBJECT),
                                u16(part), b.size(), g.size, g.place.hidden || m.hidden_symbols.contains(symbol)), 0};
        if (!g.zero && !g.data.empty()) b.append(reinterpret_cast<const char*>(g.data.data()), g.data.size());
        b.resize(usize(places[i].offset) + g.size);
    }
    for (const auto& [i, h] : m.c_data) {
        String symbol(interner().name(h.symbol));
        if (symbol.empty() || !names.insert(symbol).second) fatal("invalid ELF export '{}'", symbol);
        o.symbol(o.name(symbol), ELF64_ST_INFO(h.weak ? STB_WEAK : STB_GLOBAL, STT_OBJECT),
                 u16(places[i].symbol), places[i].offset, m.globals[i].size, h.hidden);
    }
    for (usize i = 0; i < live.size(); ++i) if (live[i]) {
        for (auto& r : m.globals[i].relocs) {
            auto ref = r.callback ? address(r.callback) :
                r.global_index >= 0 ? vars[r.global_index] : str[r.string_index];
            o.relocate(places[i].symbol == O::Relro ? O::RelroRel : O::DataRel, places[i].offset + r.offset,
                       ref, target_is_x64 ? R_X86_64_64 : R_AARCH64_ABS64, r.addend);
        }
    }
    for (auto& r : img.relocs) {
        auto data = [&] { return r.is_string ? str[r.index] : vars[r.index]; };
        u32 word = 0;
        if (!target_is_x64) std::memcpy(&word, img.code + r.at, sizeof word);
        switch (r.kind) {
            case RelocKind::TableRel32:
                if (r.func->table_pos < 0) fatal("missing Android dispatch table");
                o.relocate(O::TextRel, r.at, {O::Text, r.func->table_pos}, R_X86_64_PC32, -4);
                break;
            case RelocKind::FuncTable64: {
                if (r.func->text_pos < 0) fatal("missing Android dispatch target");
                i64 offset = r.func->text_pos - r.addend;
                std::memcpy(o.bytes[O::Text].data() + r.at, &offset, sizeof offset);
                break;
            }
            case RelocKind::CallRel32:
                o.relocate(O::TextRel, r.at, function(r.func), R_X86_64_PLT32, -4);
                break;
            case RelocKind::Rel32:
                o.relocate(O::TextRel, r.at, data(), R_X86_64_PC32, r.addend - 4);
                break;
            case RelocKind::A64Call26:
                o.relocate(O::TextRel, r.at, function(r.func), word >> 31 ? R_AARCH64_CALL26 : R_AARCH64_JUMP26);
                break;
            case RelocKind::A64AdrPage21:
                o.relocate(O::TextRel, r.at, data(), R_AARCH64_ADR_PREL_PG_HI21, r.addend);
                break;
            case RelocKind::A64Lo12: {
                constexpr u32 loads[] = {R_AARCH64_LDST8_ABS_LO12_NC, R_AARCH64_LDST16_ABS_LO12_NC,
                    R_AARCH64_LDST32_ABS_LO12_NC, R_AARCH64_LDST64_ABS_LO12_NC, R_AARCH64_LDST128_ABS_LO12_NC};
                u32 type = (word & 0x3b000000) == 0x39000000 ? loads[a64_lo12_scale(word)] : R_AARCH64_ADD_ABS_LO12_NC;
                o.relocate(O::TextRel, r.at, data(), type, r.addend);
                break;
            }
            default: fatal("unsupported Android relocation {}", int(r.kind));
        }
    }
    if (img.unwind_tables) o.frames(img, imports);
    o.write(path);
}

#if defined(HYPERCC_ANDROID)
// Let the NDK linker own PLT/GOT synthesis, dynamic tags and Bionic page layout.
static void link_android(Executable& exe, const String& output, const Vec<String>& libs) {
    const char* ndk = std::getenv("ANDROID_NDK_HOME");
    if (!ndk || !*ndk) fatal("set ANDROID_NDK_HOME for -shared");
#if defined(__APPLE__)
    String toolchain = String(ndk) + "/toolchains/llvm/prebuilt/darwin-x86_64";
#else
    String toolchain = String(ndk) + "/toolchains/llvm/prebuilt/linux-x86_64";
#endif
    // Keep the intermediate private and let the kernel reclaim it on a diagnostic.
    int fd = memfd_create("hypercc-object", 0);
    if (fd < 0) fatal("cannot create temporary Android object");
    String obj = "/dev/fd/" + std::to_string(fd);
    exe.write(obj.c_str());
    if (lseek(fd, 0, SEEK_SET) < 0) fatal("cannot rewind temporary Android object");
    Vec<String> args{toolchain + "/bin/ld.lld", "-shared", "--no-undefined", "-z", "text", "-z", "relro",
                     "-z", "now", "-z", "noexecstack", "-z", "max-page-size=16384", "-soname",
                     output.substr(output.rfind('/') + 1), "-o", output, obj};
    args.insert(args.end(), libs.begin(), libs.end());
    if (parse_setup.android_cxx) {
        args.push_back("--exclude-libs=ALL");
        args.push_back(toolchain + "/lib/clang/18/lib/linux/libclang_rt.builtins-" +
                       (target_is_x64 ? "x86_64" : "aarch64") + "-android.a");
    }
    args.push_back(toolchain + "/sysroot/usr/lib/" + (target_is_x64 ? "x86_64" : "aarch64") + "-linux-android/24/libc.so");
    Vec<char*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);
    pid_t pid;
    int err = posix_spawn(&pid, argv[0], nullptr, nullptr, argv.data(), environ);
    int status = -1;
    if (!err) while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    close(fd);
    if (err) fatal("cannot launch Android NDK ld.lld: {}", std::strerror(err));
    if (status != 0) fatal("Android NDK link failed");
}
#endif
} // namespace Ftl::Backend
