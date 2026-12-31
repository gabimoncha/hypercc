// MIT License, see LICENSE
// Experimental Android cross target hosted on little-endian Linux or Apple silicon.
#include <elf.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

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

// API 24 uses compiler-rt's emulated TLS. Each private descriptor holds
// size, alignment, runtime-assigned index and a null initializer pointer.
// Materialize calls before register allocation so that neither backend
// emits standalone thread-pointer addressing.
void android_cxx_runtime(Module& m, bool defer_flag) {
    // A DSO has no standalone thread launcher to switch mutexes and shared
    // ownership to atomic operations. Publish that state in the initial image.
    for (Global& g : m.globals) {
        if (g.name != "__ftl_threaded") continue;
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
        "__ftl_futex_wake", "__ftl_futex_wait_ns", "__ftl_gettid"};
    static const StringSet tls{
        "__ftl_exc_active", "__ftl_exc_parked", "__ftl_exc_obj", "__ftl_exc_type",
        "__ftl_exc_hobj", "__ftl_exc_htype", "__ftl_cap_depth", "__ftl_cap_stack",
        "__ftl_cap_room", "__ftl_cap", "__ftl_tid", "__ftl_fmt_direct", "__ftl_fmt_base",
        "__ftl_fmt_fail", "__ftl_sink_cap", "__ftl_sink_n", "__ftl_sink_room",
        "__ftl_sink_p", "__ftl_strerror_buf", "__ftl_fmt_rmode", "__ftl_fmt_long",
        "__ftl_dg", "__ftl_big", "__ftl_out_held", "errno"};
    auto* lookup = arena().make<Function>();
    lookup->name = "__emutls_get_address";
    lookup->params = {ptr_ty};
    lookup->ret_ty = ptr_ty;
    lookup->undefined = true;
    lookup->keeps_exc_flag = true;
    m.host_imports[lookup] = {"env", lookup->name};
    Vec<i32> descriptors(m.globals.size(), -1);
    for (auto* f : m.funcs) {
        for (auto* b : f->blocks) {
            for (usize k = 0; k < b->insts.size(); ++k) {
                Inst* i = b->insts[k];
                if (i->op == Op::Syscall && (asm_kind(i) == AsmOp::ThreadPtr ||
                    (asm_kind(i) == AsmOp::Syscall && (!f->is_runtime || !kernel_helpers.contains(f->name)))))
                    fatal("unsupported Android C++ process runtime in '{}'", f->name);
                if (i->op != Op::GlobalAddr || i->imm < 0 || !m.globals[i->imm].tls) continue;
                i32& id = descriptors[i->imm];
                if (id < 0) {
                    auto& g = m.globals[i->imm];
                    if (!g.zero || !tls.contains(g.name))
                        fatal("unsupported Android C++ TLS: '{}'", g.name);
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

// The dispatcher receives the function pointer as the last integer argument.
// A tail branch leaves all scalar arguments and the return address in place.
void callback_branch(String& text, const Function& f) {
    u32 gp = 0, fp = 0;
    for (Ty t : f.params) {
        if (t == Ty::F32 || t == Ty::F64) ++fp;
        else ++gp;
    }
    if (!gp || gp > target_int_arg_regs || fp > target_fp_arg_regs)
        fatal("Android callback and its address must fit in argument registers");
    if (target_is_x64) {
        constexpr u8 regs[] = {7, 6, 2, 1, 8, 9}; // SysV rdi, rsi, rdx, rcx, r8, r9
        u8 reg = regs[gp - 1];
        if (reg >= 8) text += char(0x41);
        text += char(0xff);
        text += char(0xe0 | (reg & 7)); // jmp *reg
    } else {
        u32 br = 0xd61f0000 | ((gp - 1) << 5);
        text.append(reinterpret_cast<const char*>(&br), sizeof br);
    }
}

struct AndroidObject {
    enum { Null, Text, Ro, Relro, Data, TextRel, RelroRel, DataRel, Symbols, Names, Count };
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
    u32 symbol(u32 n, u8 info, u16 index, u64 value) {
        Elf64_Sym s{n, info, 0, index, value, 0};
        u32 id = u32(bytes[Symbols].size() / sizeof s);
        bytes[Symbols].append(reinterpret_cast<const char*>(&s), sizeof s);
        return id;
    }
    explicit AndroidObject(u32 align) {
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
        sh[Symbols].sh_link = Names;
        sh[Symbols].sh_entsize = sizeof(Elf64_Sym);
        symbol(0, 0, 0, 0);
        // Keep section symbol IDs equal to section indices.
        for (u16 i : {Text, Ro, Relro, Data}) symbol(0, STT_SECTION, i, 0);
        sh[Symbols].sh_info = Data + 1;
    }
    void relocate(int section, u64 at, Ref to, u32 type, i64 delta = 0) {
        Elf64_Rela r{at, ELF64_R_INFO(to.symbol, type), to.offset + delta};
        bytes[section].append(reinterpret_cast<const char*>(&r), sizeof r);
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
        h.e_shnum = Count;
        h.e_shstrndx = Names;
        String out(sizeof h, 0);
        auto pad = [&](u64 a) { out.resize((out.size() + a - 1) & ~(a - 1)); };
        for (int i = 1; i < Count; ++i) {
            pad(sh[i].sh_addralign);
            sh[i].sh_offset = out.size();
            sh[i].sh_size = bytes[i].size();
            out += bytes[i];
        }
        pad(8);
        h.e_shoff = out.size();
        out.append(reinterpret_cast<const char*>(sh), sizeof sh);
        std::memcpy(out.data(), &h, sizeof h);
        write_output_file(path, {out}, false);
    }
};

} // namespace

static void write_android_object(const char* path, LinkImage& img, IR::Module& m) {
    using O = AndroidObject;
    O o(img.code_align);
    o.bytes[O::Text].assign(reinterpret_cast<const char*>(img.code), img.code_size);
    if (m.host_exports.empty()) fatal("Android requires at least one --export=<function>");
    StringSet names;
    for (auto& [f, name] : m.host_exports) {
        if (f->text_pos < 0 || name.empty() || !names.insert(name).second)
            fatal("invalid Android export '{}'", name);
        o.symbol(o.name(name), ELF64_ST_INFO(STB_GLOBAL, STT_FUNC), O::Text, f->text_pos);
    }
    UnorderedMap<const Function*, O::Ref> targets;
    UnorderedMap<String, u32> imports;
    auto function = [&](const Function* f) -> O::Ref {
        if (f->text_pos >= 0) return {O::Text, f->text_pos};
        auto [it, fresh] = targets.try_emplace(f);
        if (!fresh) return it->second;
        if (f->dispatch_arg >= 0) {
            it->second = {O::Text, i64(o.bytes[O::Text].size())};
            callback_branch(o.bytes[O::Text], *f);
        } else {
            auto imp = m.host_imports.find(f);
            if (imp == m.host_imports.end()) fatal("unresolved Android function '{}'", f->name);
            auto& id = imports[imp->second.second];
            if (!id) id = o.symbol(o.name(imp->second.second), ELF64_ST_INFO(STB_GLOBAL, STT_FUNC), SHN_UNDEF, 0);
            it->second = {id, 0};
        }
        return it->second;
    };
    Vec<u8> live(m.globals.size()), strings(m.strings.size());
    mark_live(img, m, live, strings);
    Vec<O::Ref> vars(live.size()), str(strings.size());
    for (usize i = 0; i < strings.size(); ++i) if (strings[i]) {
        str[i] = {O::Ro, i64(o.bytes[O::Ro].size())};
        o.bytes[O::Ro] += m.strings[i];
        o.bytes[O::Ro] += '\0';
    }
    for (usize i = 0; i < live.size(); ++i) if (live[i]) {
        auto& g = m.globals[i];
        if (g.tls) fatal("Android TLS is unsupported: '{}'", g.name);
        u32 part = !g.readonly ? O::Data : g.relocs.empty() ? O::Ro : O::Relro;
        auto& b = o.bytes[part];
        usize align = max<u32>(1, g.align);
        o.sh[part].sh_addralign = max<u64>(o.sh[part].sh_addralign, align);
        b.resize((b.size() + align - 1) & ~(align - 1));
        vars[i] = {part, i64(b.size())};
        if (!g.zero && !g.data.empty()) b.append(reinterpret_cast<const char*>(g.data.data()), g.data.size());
        b.resize(usize(vars[i].offset) + g.size);
    }
    for (usize i = 0; i < live.size(); ++i) if (live[i]) {
        for (auto& r : m.globals[i].relocs) {
            auto ref = r.callback ? function(r.callback) :
                r.global_index >= 0 ? vars[r.global_index] : str[r.string_index];
            o.relocate(vars[i].symbol == O::Relro ? O::RelroRel : O::DataRel, vars[i].offset + r.offset,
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
    o.write(path);
}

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
} // namespace Ftl::Backend
