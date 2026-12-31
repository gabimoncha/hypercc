// MIT License, see LICENSE
// Copyright (c) 2026 Rysana, Inc.

#include "backend/backend.h"
#include "support/parallel.h"
#include "support/sha256.h"

namespace Ftl::Backend {

using namespace IR;

namespace {

// A host application can enter these objects concurrently from the start.
void macho_threaded_runtime(Module& m) {
    for (Global& g : m.globals) {
        if (g.name != "__ftl_threaded") continue;
        if (g.size != 4 || !g.zero || g.tls) fatal("unexpected Apple threading flag layout");
        g.data = {1, 0, 0, 0};
        g.zero = false;
    }
}

// Lower only the six zero-initialized slots created by Parser::init_exceptions.
// The addresses of their local data symbols identify the slots to the adapter,
// even when several independent modules share one adapter in a host.
void macho_exception_runtime(Module& m, const Program& prog) {
    if (!prog.exc_active) return;
    constexpr StringView slots[] = {
        "__ftl_exc_active", "__ftl_exc_obj", "__ftl_exc_type",
        "__ftl_exc_hobj", "__ftl_exc_htype", "__ftl_exc_parked"
    };
    i32 first = prog.exc_active->id;
    for (usize n = 0; n < std::size(slots); ++n) {
        if (first + n >= m.globals.size()) fatal("missing Apple exception slots");
        Global& g = m.globals[first + n];
        if (g.name != slots[n] || !g.tls || !g.zero || g.size > 8 || g.align > 8)
            fatal("unexpected Apple exception slot layout");
        g.tls = false;
    }
    auto* lookup = arena().make<Function>();
    lookup->name = "hypercc_macho_exception_slot";
    lookup->params = {ptr_ty};
    lookup->ret_ty = ptr_ty;
    lookup->undefined = true;
    m.host_imports[lookup] = {"env", lookup->name};
    for (Function* f : m.funcs)
        for (auto* b : f->blocks)
            for (usize k = 0; k < b->insts.size(); ++k) {
                Inst* i = b->insts[k];
                if (i->op != Op::GlobalAddr || i->imm < first || usize(i->imm - first) >= std::size(slots)) continue;
                Inst* key = IRBuilder(*f).at(b, k).make(Op::GlobalAddr, ptr_ty);
                key->imm = i->imm;
                i->op = Op::Call;
                i->callee = lookup;
                i->ops = {key};
            }
    m.exc_flag = -1;
    m.global_uses_ready = false;
}

void macho_c_runtime(Module& m) {
    auto* lookup = arena().make<Function>();
    lookup->name = "hypercc_macho_errno";
    lookup->ret_ty = ptr_ty;
    lookup->undefined = true;
    for (Function* f : m.funcs)
        for (Inst* i : insts_of(*f)) {
            if (i->op == Op::GlobalAddr) {
                const Global& g = m.globals[i->imm];
                if (g.name != "errno" || !g.tls || !g.zero || g.size != 4) continue;
                i->op = Op::Call;
                i->imm = 0;
                i->callee = lookup;
                m.host_imports.try_emplace(lookup, "env", lookup->name);
                f->lowered_scan = 0;
                m.global_uses_ready = false;
            }
            if (i->op != Op::Call || !i->callee->undefined || !target_host_function(i->callee->name)) continue;
            // Reuse the bundled Darwin conversions, including the padded
            // openat/fcntl prototypes for arm64's stacked variadic argument.
            if (!f->is_runtime || !i->callee->is_runtime)
                fatal("--macho-closed cannot call Darwin runtime imports directly");
            String name = i->callee->name.substr(target_host_prefixes[0].prefix.size());
            static constexpr StringView leaves[] = {
                "_NSGetExecutablePath", "__error", "arc4random_buf", "clock_gettime", "close", "faccessat",
                "fchmod", "fchown", "fcntl", "fstat", "fstatat", "fstatfs", "fsync", "ftruncate", "futimens",
                "getcwd", "geteuid", "getpid", "getrlimit", "mkdirat", "mmap", "munmap", "nanosleep", "openat",
                "pread", "pwrite", "read", "readlinkat", "realpath", "statfs", "sysconf", "sysctlbyname",
                "unlinkat", "utimensat", "write"
            };
            if (!std::ranges::contains(leaves, StringView(name)))
                fatal("--macho-closed unsupported Darwin import '{}'", name);
            if (name == "realpath") name += "$DARWIN_EXTSN";
            m.host_imports[i->callee] = {"env", name};
        }
}

constexpr u64 image_base = 0x100000000;
constexpr u64 page = os_info.max_page;
constexpr usize headers_size = 4096;
constexpr usize stub_size = 12, sign_page = 4096;
constexpr u32 min_macos = 11 << 16, sdk_macos = 14 << 16;

struct Section {
    StringView name;
    u64 addr, size, off;
    u32 align = 0, flags = 0;
};
struct Segment {
    StringView name;
    u64 addr = 0, vm_size = 0, off = 0, size = 0;
    u32 prot = 0, flags = 0;
    Vec<Section> sections = {};
};
struct Bytes {
    u64 addr;
    Vec<u8> data = {};
    [[nodiscard]] u64 end() const { return addr + data.size(); }
    void align(u64 al) { data.resize((end() + al - 1) / al * al - addr, 0); }
    u64 put(const void* p, usize n) {
        u64 at = end();
        data.insert(data.end(), static_cast<const u8*>(p), static_cast<const u8*>(p) + n);
        return at;
    }
    void set(u64 at, u64 v) { std::memcpy(data.data() + (at - addr), &v, 8); }
};

u64 round_page(u64 n) { return (n + page - 1) & ~(page - 1); }

void put_name16(String& o, StringView s) {
    o += s.substr(0, 16);
    o.append(16 - min<usize>(s.size(), 16), '\0');
}
void put_segment(String& o, const Segment& s) {
    put_le<u32>(o, 0x19), put_le<u32>(o, u32(72 + 80 * s.sections.size()));
    put_name16(o, s.name);
    for (u64 v : {s.addr, s.vm_size, s.off, s.size}) put_le(o, v);
    for (u32 v : {s.prot, s.prot, u32(s.sections.size()), s.flags}) put_le(o, v);
    for (const Section& x : s.sections) {
        put_name16(o, x.name), put_name16(o, s.name);
        put_le(o, x.addr), put_le(o, x.size);
        for (u32 v : {u32(x.off), x.align, 0u, 0u, x.flags, 0u, 0u, 0u}) put_le(o, v);
    }
}
void put_string_command(String& o, u32 cmd, InitList<u32> fields, StringView s) {
    u32 at = u32(12 + 4 * fields.size()), size = (at + u32(s.size()) + 8) & ~7u;
    for (u32 v : {cmd, size, at}) put_le(o, v);
    for (u32 v : fields) put_le(o, v);
    o += s;
    o.append(size - at - s.size(), '\0');
}

String rebase_opcodes(const Vec<u64>& at, const Vec<Segment>& segs) {
    String o = "\x11";
    for (usize i = 0; i < at.size();) {
        usize n = 1;
        while (i + n < at.size() && at[i + n] == at[i] + 8 * n) ++n;
        usize s = 0;
        while (at[i] >= segs[s].addr + segs[s].vm_size) ++s;
        o += char(0x20 | s), put_uleb(o, at[i] - segs[s].addr);
        o += '\x60', put_uleb(o, n);
        i += n;
    }
    return o += '\0';
}
struct Import {
    String symbol;
    usize library;
};
String bind_opcodes(const Vec<Import>& imports, usize seg, u64 off) {
    String o = "\x51";
    o += char(0x70 | seg), put_uleb(o, off);
    for (const Import& i : imports)
        o += '\x20', put_uleb(o, i.library), o += '\x40', o += i.symbol, o += '\0', o += '\x90';
    return o += '\0';
}
void put_export_node(String& o, Span<const Pair<String, u64>> names, usize depth) {
    auto put3 = [](String& to, usize v) {
        for (u32 k = 0; k < 3; ++k) to += char((v >> 7 * k & 127) | (k < 2 ? 128 : 0));
    };
    String leaf;
    if (names[0].first.size() == depth) leaf += '\0', put_uleb(leaf, names[0].second), names = names.subspan(1);
    o += char(leaf.size()), o += leaf;
    usize count = o.size();
    o += '\0';
    Vec<Pair<usize, Span<const Pair<String, u64>>>> children;
    while (!names.empty()) {
        char c = names[0].first[depth];
        usize n = 1;
        while (n < names.size() && names[n].first[depth] == c) ++n;
        o += c, o += '\0', children.push_back({o.size(), names.first(n)}), put3(o, 0);
        ++o[count], names = names.subspan(n);
    }
    for (auto [at, group] : children) {
        String here;
        put3(here, o.size()), o.replace(at, 3, here);
        put_export_node(o, group, depth + 1);
    }
}

usize signature_size(usize file_size, StringView ident) {
    return (20 + 88 + ident.size() + 1 + 32 * ((file_size + sign_page - 1) / sign_page) + 15) & ~usize{15};
}
void put_be32(String& o, u32 v) { put_le(o, std::byteswap(v)); }
void put_be64(String& o, u64 v) { put_le(o, std::byteswap(v)); }
String signature(StringView file, StringView ident, u64 text_size, Vec<Array<u8, 32>>& hashes) {
    usize pages = hashes.size(), hash_off = 88 + ident.size() + 1, cd_size = hash_off + 32 * pages;
    String o;
    for (u32 v : {0xfade0cc0u, u32(20 + cd_size), 1u, 0u, 20u}) put_be32(o, v);
    for (u32 v : {0xfade0c02u, u32(cd_size), 0x20400u, 0x20002u,
                  u32(hash_off), 88u, 0u, u32(pages), u32(file.size())})
        put_be32(o, v);
    o += "\x20\x02", o += '\0', o += '\x0c';
    for (int k = 0; k < 4; ++k) put_be32(o, 0);
    for (u64 v : {u64{0}, u64{0}, text_size, u64{1}}) put_be64(o, v);
    o += ident, o += '\0';
    for (const auto& h : hashes) o.append(reinterpret_cast<const char*>(h.data()), h.size());
    return o;
}

}

usize text_start(const LinkImage& img) { return (headers_size + img.code_align - 1) & ~usize(img.code_align - 1); }

static u32 guard_relocation(RelocKind kind) {
    // ARM64_RELOC_GOT_LOAD_PAGE21 and ARM64_RELOC_GOT_LOAD_PAGEOFF12.
    return kind == RelocKind::A64GuardPage ? 0x5d000000u : kind == RelocKind::A64GuardLoad ? 0x6c000000u : 0;
}

void write_macho_object(const char* path, LinkImage& img, const Module& m, MachOPlatform platform, u32 minimum, bool closed) {
    // Keep __text as one atom (no MH_SUBSECTIONS_VIA_SYMBOLS). Local B/BL
    // displacements then remain valid when ld moves the section as a unit.
    if (img.code_size >= (1u << 27)) fatal("--emit-macho text exceeds arm64 branch range");
    for (const Function* f : m.funcs)
        if (!closed && f->is_runtime && f->text_pos >= 0)
            fatal("--emit-macho cannot embed the executable runtime function '{}'", f->name);
    String strings(1, '\0'), symbols;
    // Closed modules keep one private data atom. Each page reference uses
    // its local N_SECT symbol plus a signed ARM64_RELOC_ADDEND. Discover
    // storage transitively, including pointers in constant initializers.
    Bytes data{0};
    u32 alignment = 16;
    Vec<i32> globals(closed ? m.globals.size() : 0, -1), literals(closed ? m.strings.size() : 0, -1), pending;
    auto storage = [&](bool literal, i32 index) -> u32 {
        auto& table = literal ? literals : globals;
        if (usize(index) >= table.size()) fatal("--macho-closed invalid data reference");
        i32& at = table[index];
        if (at >= 0) return u32(at);
        constexpr u32 limit = 1u << 23;
        if (literal) {
            const String& s = m.strings[index];
            if (data.end() + s.size() + 1 >= limit) fatal("--macho-closed data exceeds 8 MiB");
            at = i32(data.put(s.c_str(), s.size() + 1));
        } else {
            const auto& g = m.globals[index];
            if (g.tls || !g.align || g.align > 16384) fatal("--macho-closed unsupported TLS or alignment for '{}'", g.name);
            alignment = max(alignment, g.align);
            data.align(g.align);
            at = i32(data.end());
            if (data.end() + g.size >= limit) fatal("--macho-closed data exceeds 8 MiB");
            if (!g.zero && !g.data.empty()) data.put(g.data.data(), g.data.size());
            data.data.resize(usize(at) + max(1u, g.size), 0);
            pending.push_back(index);
        }
        return u32(at);
    };
    Vec<Pair<u32, u32>> fixups;
    for (const Reloc& r : img.relocs) {
        if (r.kind == RelocKind::A64Call26 || guard_relocation(r.kind)) continue;
        if (!closed) fatal("--emit-macho supports text only. Data, TLS and jump table relocations are unsupported");
        if (r.kind != RelocKind::A64AdrPage21 && r.kind != RelocKind::A64Lo12)
            fatal("--emit-macho unsupported data, TLS or jump table relocation");
        if (r.addend < -(1 << 24) || r.addend >= (1 << 23)) fatal("--macho-closed addend out of range");
        i64 offset = i64(storage(r.is_string, r.index)) + r.addend;
        if (offset < -(1 << 23) || offset >= (1 << 23)) fatal("--macho-closed addend out of range");
        bool page21 = r.kind == RelocKind::A64AdrPage21;
        if (!page21) {
            u32 ins;
            std::memcpy(&ins, img.code + r.at, 4);
            if (offset & ((1u << a64_lo12_scale(ins)) - 1)) fatal("--macho-closed unaligned page offset");
        }
        // Descending word order at the same address puts ADDEND first.
        if (offset) fixups.push_back({r.at, 0xa4000000u | (u32(offset) & 0xffffff)});
        fixups.push_back({r.at, page21 ? 0x3d000000u : 0x4c000000u});
    }
    // Variables another file can name live in the object whether or not this
    // file reads them.
    for (usize k = 0; k < globals.size(); ++k)
        if (m.globals[k].link == Global::Strong || m.globals[k].link == Global::Weak) storage(false, i32(k));
    struct Pointer {
        u32 at;
        enum : u8 { Data, Text, Named } base;
        String symbol;
    };
    Vec<Pointer> pointers;
    StringSet weak_imports;
    for (const auto& [f, binding] : m.host_imports)
        if (f->weak_import) weak_imports.insert(binding.second);
    bool text_symbol = m.initializer;
    while (!pending.empty()) {
        i32 index = take_back(pending);
        const auto& g = m.globals[index];
        for (const auto& r : g.relocs) {
            if (u64(r.offset) + 8 > g.size) fatal("--macho-closed invalid pointer initializer");
            u32 at = u32(globals[index]) + r.offset;
            if (const Function* f = r.callback) {
                auto it = m.host_imports.find(f);
                bool own = it == m.host_imports.end();
                if (own && f->text_pos < 0) fatal("--emit-macho missing code for '{}'", f->name);
                data.set(at, u64(own ? f->text_pos : 0) + u64(r.addend));
                pointers.push_back({at, own ? Pointer::Text : Pointer::Named, own ? String() : it->second.second});
                text_symbol |= own;
                continue;
            }
            if (r.global_index >= 0 && (m.globals[r.global_index].link == Global::Import
                                        || m.globals[r.global_index].link == Global::Weak)) {
                data.set(at, u64(r.addend));
                if (m.globals[r.global_index].place.weak) weak_imports.insert(m.globals[r.global_index].symbol);
                pointers.push_back({at, Pointer::Named, m.globals[r.global_index].symbol});
                continue;
            }
            bool literal = r.global_index < 0;
            u32 base = storage(literal, literal ? r.string_index : r.global_index);
            data.set(at, u64(base) + u64(r.addend));
            pointers.push_back({at, Pointer::Data, {}});
        }
    }
    std::ranges::sort(pointers, std::ranges::greater{}, &Pointer::at);
    u32 size = u32(img.code_size), data_at = (size + alignment - 1) & ~(alignment - 1);
    bool has_data = !data.data.empty();
    u32 locals = 0;
    if (has_data) {
        ++locals;
        put_le(symbols, u32(strings.size()));
        put_le(symbols, 0x20eu);
        put_le(symbols, u64(data_at));
        strings += "l_hypercc_data", strings += '\0';
    }
    u32 text_local = locals;
    if (text_symbol) {
        ++locals;
        put_le(symbols, u32(strings.size()));
        put_le(symbols, 0x10eu);
        put_le(symbols, u64{0});
        strings += "l_hypercc_text", strings += '\0';
    }
    u32 defined = 0;
    UnorderedMap<String, u32> indices;
    // `section` is 1 for text and 2 for data.
    auto symbol = [&](const String& name, i64 pos, u32 section = 1, bool weak = false) {
        if (name.empty() || name.find('\0') != String::npos)
            fatal("--emit-macho requires nonempty symbol names without NUL");
        auto [it, fresh] = indices.try_emplace(name, u32(indices.size()));
        if (!fresh) {
            if (pos >= 0 || (it->second < defined && !m.apple_itanium))
                fatal("--emit-macho conflicting symbol '{}'", name);
            return it->second;
        }
        if (it->second + locals >= (1u << 24) || strings.size() + name.size() >= (1u << 30))
            fatal("--emit-macho symbol table too large");
        put_le(symbols, u32(strings.size()));
        // nlist_64: external definition in section 1 or undefined external.
        u32 type = m.hidden_symbols.contains(name) ? 0x1fu : 0x0fu;
        // N_WEAK_REF is bit 6 of n_desc, following n_type and n_sect.
        put_le(symbols, pos >= 0 ? type | section << 8 | (weak ? 0x800000u : 0)
                                 : 1u | (weak_imports.contains(name) ? 0x400000u : 0));
        defined += pos >= 0;
        put_le(symbols, pos >= 0 ? u64(pos) : u64{0});
        strings += '_', strings += name, strings += '\0';
        return it->second;
    };
    for (const auto& [f, name] : m.host_exports) {
        if (f->text_pos < 0) fatal("--emit-macho missing code for '{}'", name);
        symbol(name, f->text_pos);
    }
    for (usize k = 0; k < globals.size(); ++k)
        if (const Global& g = m.globals[k]; g.link == Global::Strong || g.link == Global::Weak)
            symbol(g.symbol, i64(data_at) + globals[k], 2, g.link == Global::Weak);
    // One pointer for dyld to call when the image loads.
    bool has_init = m.initializer;
    if (has_init && m.initializer->text_pos < 0) fatal("--emit-macho missing code for the initializer");
    String data_relocs;
    for (const Pointer& p : pointers) {
        put_le(data_relocs, p.at);
        // UNSIGNED, 64 bits, against a symbol.
        put_le(data_relocs, 0x0e000000u | (p.base == Pointer::Data ? 0u : p.base == Pointer::Text ? text_local
                                                                                                  : locals + symbol(p.symbol, -1)));
    }

    for (const Reloc& r : img.relocs) {
        if (u32 kind = guard_relocation(r.kind)) {
            fixups.push_back({r.at, kind | (locals + symbol("__stack_chk_guard", -1))});
            continue;
        }
        if (r.kind != RelocKind::A64Call26) continue;
        if (r.func->text_pos >= 0) {
            i64 delta = r.func->text_pos - r.at;
            u32 word;
            std::memcpy(&word, img.code + r.at, 4);
            word |= u32(delta >> 2) & 0x3ffffff;
            std::memcpy(img.code + r.at, &word, 4);
        } else {
            auto it = m.host_imports.find(r.func);
            if (it == m.host_imports.end() || it->second.first != "env")
                fatal("--emit-macho requires import_name for external call '{}'", r.func->name);
            fixups.push_back({r.at, 0x2d000000u | (locals + symbol(it->second.second, -1))});
        }
    }
    sort(fixups);
    String relocs;
    while (!fixups.empty()) {
        auto [at, word] = take_back(fixups);
        put_le(relocs, at), put_le(relocs, word);
    }
    // With a single text atom, use section-relative UNSIGNED relocations
    // for the start of each compact range, including private functions.
    String unwind, unwind_relocs;
    for (const ObjCUnwind& f : img.objc_unwind) {
        if (!f.sites.empty()) fatal("unexpected landing pad in plain Mach-O object");
        put_le(unwind, u64(f.func->text_pos)), put_le(unwind, f.size), put_le(unwind, f.encoding);
        put_le(unwind, u64{0}), put_le(unwind, u64{0});
    }
    for (usize n = unwind.size(); n; n -= 32)
        put_le(unwind_relocs, u32(n - 32)), put_le(unwind_relocs, 0x06000001u);
    bool has_unwind = !unwind.empty();
    u32 segment = 152 + 80 * (has_data + has_init + has_unwind), commands = segment + 24 + 24 + 80, text = 32 + commands;
    u32 end = has_data ? data_at + u32(data.end()) : size, init_at = (end + 7) & ~7u;
    if (has_init) end = init_at + 8;
    u32 unwind_at = (end + 7) & ~7u;
    if (has_unwind) end = unwind_at + u32(unwind.size());
    u32 reloc = (text + end + 7) & ~7u;
    u32 dr = reloc + u32(relocs.size()), ir = dr + u32(data_relocs.size()), ur = ir + 8 * has_init;
    u32 sym = ur + u32(unwind_relocs.size()), str = sym + u32(symbols.size());
    u32 count = locals + u32(indices.size()), exports = defined;
    String head;
    auto words = [&](InitList<u32> fields) { for (u32 v : fields) put_le(head, v); };
    words({0xfeedfacf, 0x0100000c, 0, 1, 4, commands, 0, 0}); // MH_OBJECT
    words({0x19, segment});
    put_name16(head, "");
    words({0, 0, end, 0, text, 0, end, 0, 7, 7, 1u + has_data + has_init + has_unwind, 0});
    put_name16(head, "__text"), put_name16(head, "__TEXT");
    words({0, 0, size, 0, text, u32(std::countr_zero(img.code_align)),
           relocs.empty() ? 0u : reloc, u32(relocs.size() / 8), 0x80000400, 0, 0, 0});
    if (has_data) {
        put_name16(head, "__data"), put_name16(head, "__DATA");
        words({data_at, 0, u32(data.end()), 0, text + data_at, u32(std::countr_zero(alignment)),
               data_relocs.empty() ? 0u : dr, u32(data_relocs.size() / 8), 0, 0, 0, 0});
    }
    if (has_init) {
        put_name16(head, "__mod_init_func"), put_name16(head, "__DATA");
        words({init_at, 0, 8, 0, text + init_at, 3, ir, 1, 9, 0, 0, 0}); // S_MOD_INIT_FUNC_POINTERS
        put_le(data_relocs, 0u);
        put_le(data_relocs, 0x0e000000u | text_local);
    }
    if (has_unwind) {
        put_name16(head, "__compact_unwind"), put_name16(head, "__LD");
        words({unwind_at, 0, u32(unwind.size()), 0, text + unwind_at, 3, ur, u32(unwind.size() / 32), 0x02000000, 0, 0, 0});
    }
    words({0x32, 24, u32(platform), minimum, 0, 0});
    words({2, 24, sym, count, str, u32(strings.size())});
    words({0xb, 80, 0, locals, locals, exports, locals + exports, count - locals - exports,
           0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    if (head.size() != text) fatal("internal: incorrect Mach-O header size");
    StringView code(reinterpret_cast<const char*>(img.code), size);
    String pad(data_at - size, '\0');
    if (has_data) pad.append(reinterpret_cast<const char*>(data.data.data()), data.data.size());
    pad.resize(reloc - text - size, '\0');
    if (has_init) {
        u64 at = u64(m.initializer->text_pos);
        std::memcpy(pad.data() + (init_at - size), &at, 8);
    }
    if (has_unwind) std::memcpy(pad.data() + unwind_at - size, unwind.data(), unwind.size());
    write_output_file(path, {head, code, pad, relocs, data_relocs, unwind_relocs, symbols, strings}, false);
}

// Redirect code that addresses another image's data through a cell that the
// loader binds. ld applies the same rule to a non-lazy pointer.
void macho_import_globals(Module& m) {
    Vec<i32> cells(m.globals.size(), -1);
    for (Function* f : m.funcs)
        for (Block* b : f->blocks)
            for (usize k = 0; k < b->insts.size(); ++k) {
                Inst* i = b->insts[k];
                if (i->op != Op::GlobalAddr || i->imm < 0 || usize(i->imm) >= cells.size() || !m.globals[i->imm].place.imported) continue;
                i32& cell = cells[i->imm];
                if (cell < 0) {
                    Global g;
                    g.name = "__objc_nonlazy." + m.globals[i->imm].name;
                    g.size = 8, g.zero = false, g.host = true;
                    g.data.resize(8);
                    g.relocs.push_back({0, -1, i32(i->imm), 0});
                    cell = i32(m.globals.size());
                    m.globals.push_back(std::move(g));
                }
                Inst* at = IRBuilder(*f).at(b, k).make(Op::GlobalAddr, ptr_ty);
                at->imm = cell;
                i->op = Op::Load, i->mem = Ty::I64, i->imm = 0;
                i->ops = {at};
                ++k;
            }
    m.global_uses_ready = false;
}

namespace {

struct HostSectionInfo {
    StringView segment, name;
    u32 flags;
};
constexpr u32 no_dead_strip = 0x10000000;
constexpr HostSectionInfo host_sections[] = {
    {"__DATA", "__data", 0},
    {"__TEXT", "__objc_methname", 2}, {"__TEXT", "__objc_methtype", 2}, {"__TEXT", "__objc_classname", 2},
    {"__TEXT", "__cstring", 2}, {"__TEXT", "__ustring", 0}, {"__DATA", "__cfstring", 0},
    {"__DATA", "__objc_selrefs", 5 | no_dead_strip}, {"__DATA", "__objc_classrefs", no_dead_strip},
    {"__DATA", "__objc_superrefs", no_dead_strip}, {"__DATA", "__objc_protorefs", 0xb | no_dead_strip},
    {"__DATA", "__objc_ivar", 0}, {"__DATA", "__objc_const", 0}, {"__DATA", "__objc_data", 0},
    {"__DATA", "__objc_classlist", no_dead_strip}, {"__DATA", "__objc_nlclslist", no_dead_strip},
    {"__DATA", "__objc_catlist", no_dead_strip}, {"__DATA", "__objc_protolist", 0xb | no_dead_strip},
    {"__DATA", "__objc_imageinfo", no_dead_strip}, {"__DATA", "__mod_init_func", 9},
    {"__DATA", "__objc_nlcatlist", no_dead_strip},
    {"__TEXT", "__oslogstring", 2},
};
static_assert(std::size(host_sections) == usize(HostSection::Count));

// Darwin uses the Itanium LSDA with indirect PC-relative type references.
// Cover gaps with explicit no-pad entries so unrelated calls can propagate.
String objc_lsda(const ObjCUnwind& f, u8& types) {
    String sites, actions;
    u32 offsets[1 << AppleEH::Count] = {};
    auto range = [&](u32 from, u32 size, u32 pad, u32 action) {
        if (!size) return;
        put_uleb(sites, from), put_uleb(sites, size), put_uleb(sites, pad), put_uleb(sites, action);
    };
    u32 end = 0;
    for (auto [call, landing, mask] : f.sites) {
        if (call < end || call + 4 > f.size || landing >= f.size) fatal("invalid Objective-C call site");
        range(end, call - end, 0, 0);
        types |= mask;
        if (mask != AppleEH::bit(AppleEH::Cleanup) && !offsets[mask]) {
            offsets[mask] = u32(actions.size()) + 1;
            // Matching handlers precede the cleanup. The signed link is
            // relative to the link field itself, one byte before the next.
            for (int k = 1; k < AppleEH::Count; ++k)
                if (mask & (1 << k)) put_sleb(actions, k), put_sleb(actions, 1);
            put_sleb(actions, 0), put_sleb(actions, 0);
        }
        range(call, 4, landing, offsets[mask]);
        end = call + 4;
    }
    range(end, f.size - end, 0, 0);
    String body(1, char(1)); // DW_EH_PE_uleb128
    put_uleb(body, sites.size());
    body += sites;
    body += actions;
    String table;
    table += char(0xff); // LPStart defaults to the function start
    if (types == AppleEH::bit(AppleEH::Cleanup)) return table + char(0xff) + body;
    table += char(0x9b); // indirect | pcrel | sdata4
    // 32-bit type slots, indexed backwards from TType. Put alignment
    // padding before them, accounting for the variable-width offset itself.
    for (usize distance = body.size() + 4 * (std::bit_width(types) - 1);; ++distance) {
        String offset;
        put_uleb(offset, distance);
        usize len = table.size() + offset.size() + distance;
        if (len % 4) continue;
        table += offset;
        table += body;
        table.resize(len, 0);
        return table;
    }
}

}

// An Objective-C object follows the platform ABI. Each global keeps its own
// symbol, so ld can merge selectors, strings and class references.
void write_objc_object(const char* path, LinkImage& img, const Module& m, MachOPlatform platform, u32 minimum) {
    if (img.code_size >= (1u << 27)) fatal("--emit-macho text exceeds arm64 branch range");
    enum : usize { Text = usize(HostSection::Count), Literals, ReadOnly, Relocated, Exceptions, Unwind, Zero, SectionCount };
    struct Part {
        HostSectionInfo info;
        Vec<u32> globals;
        Bytes bytes{0};
        String relocs;
        Vec<Pair<u32, u32>> fixups;
        u64 zero_size = 0;
        u32 align = 1, ordinal = 0;
    };
    Vec<Part> parts(SectionCount);
    for (usize k = 0; k < std::size(host_sections); ++k) parts[k].info = host_sections[k];
    parts[Text].info = {"__TEXT", "__text", 0x80000400};
    parts[Literals].info = {"__TEXT", "__const", 0};
    parts[ReadOnly].info = {"__TEXT", "__literal_const", 0};
    parts[Relocated].info = {"__DATA", "__const", 0};
    parts[Exceptions].info = {"__TEXT", "__gcc_except_tab", 0};
    parts[Unwind].info = {"__LD", "__compact_unwind", 0x02000000};
    parts[Zero].info = {"__DATA", "__bss", 1};
    parts[Text].align = img.code_align;

    // Keep what code, exports, metadata lists and their pointers reach.
    Vec<u8> live(m.globals.size(), 0), strings(m.strings.size(), 0);
    Vec<i32> work;
    auto keep = [&](bool literal, i32 k) {
        if (k < 0 || usize(k) >= (literal ? strings.size() : live.size())) fatal("internal: invalid Objective-C data reference");
        u8& l = (literal ? strings : live)[k];
        if (!l && !literal) work.push_back(k);
        l = 1;
    };
    for (const Reloc& r : img.relocs)
        if (r.kind != RelocKind::A64Call26 && !guard_relocation(r.kind)) keep(r.is_string, r.index);
    for (usize k = 0; k < m.globals.size(); ++k)
        if (m.globals[k].place.exported || m.globals[k].place.keep) keep(false, i32(k));
    while (!work.empty())
        for (const auto& r : m.globals[take_back(work)].relocs)
            if (!r.callback) keep(r.global_index < 0, r.global_index < 0 ? r.string_index : r.global_index);

    struct Place {
        usize part = SIZE_MAX;
        u64 at = 0;
        i32 symbol = -1;
    };
    Vec<Place> globals(m.globals.size()), literals(m.strings.size());
    auto align_part = [](Part& p, u32 al) { p.align = max(p.align, al), p.bytes.align(al); };
    for (usize k = 0; k < m.strings.size(); ++k)
        if (strings[k]) literals[k] = {Literals, parts[Literals].bytes.put(m.strings[k].c_str(), m.strings[k].size() + 1)};
    for (usize k = 0; k < m.globals.size(); ++k) {
        const Global& g = m.globals[k];
        if (!live[k] || g.place.imported) continue;
        if (g.tls) fatal("thread-local storage is not supported in an Objective-C object yet: '{}'", g.name);
        if (!g.align || g.align > 16384) fatal("unsupported alignment of '{}'", g.name);
        usize part = usize(g.place.section);
        if (g.place.section == HostSection::Private)
            part = g.zero ? usize(Zero) : !g.readonly ? part : g.relocs.empty() ? usize(ReadOnly) : usize(Relocated);
        Part& p = parts[part];
        u32 al = p.info.flags == 2 ? 1 : p.info.segment == "__TEXT" && g.place.section == HostSection::UString ? 2 : g.align;
        // The runtime walks these arrays by element size.
        if (g.place.section != HostSection::Private && g.place.section >= HostSection::CFString) al = min(al, 8u);
        if (part == Zero) {
            p.align = max(p.align, al), p.zero_size = (p.zero_size + al - 1) & ~u64(al - 1);
            globals[k] = {part, p.zero_size}, p.zero_size += max(1u, g.size);
            continue;
        }
        align_part(p, al);
        globals[k] = {part, p.bytes.end()};
        p.bytes.data.resize(p.bytes.data.size() + g.size, 0);
        if (!g.zero && !g.data.empty()) std::memcpy(p.bytes.data.data() + globals[k].at, g.data.data(), min<usize>(g.data.size(), g.size));
        p.globals.push_back(u32(k));
    }

    // Local symbols precede external definitions, which precede imports.
    struct Symbol {
        String name;
        u8 type;
        usize part;
        u64 at;
        u16 desc;
    };
    Vec<Symbol> symbols[3];
    UnorderedMap<String, i32> defined, imported;
    UnorderedMap<const Function*, i32> code;
    constexpr i32 group = 1 << 28;
    auto add = [&](int g, Symbol s) {
        symbols[g].push_back(std::move(s));
        return i32(g) * group + i32(symbols[g].size() - 1);
    };
    auto check = [](const String& n) {
        if (n.empty() || n.find('\0') != String::npos) fatal("--emit-macho requires nonempty symbol names without NUL");
    };
    auto import = [&](const String& name, bool weak = false) {
        check(name);
        if (auto d = defined.find(name); d != defined.end()) return d->second;
        auto [it, fresh] = imported.try_emplace(name, 0);
        if (fresh) it->second = add(2, {"_" + name, 1, SIZE_MAX, 0, u16(weak ? 0x40 : 0)});
        return it->second;
    };
    auto define = [&](const String& name, usize part, u64 at, const HostVar& how = {}) {
        check(name);
        // The linker keeps one copy of a weak definition.
        bool hidden = how.hidden || m.hidden_symbols.contains(name);
        i32 s = add(1, {"_" + name, u8(hidden ? 0x1f : 0xf), part, at, u16(how.weak ? 0xa0 : 0)});
        if (!defined.try_emplace(name, s).second) fatal("--emit-macho conflicting symbol '{}'", name);
        return s;
    };
    for (const auto& [f, name] : m.host_exports) {
        if (f->text_pos < 0) fatal("--emit-macho missing code for '{}'", name);
        code[f] = define(name, Text, u64(f->text_pos));
    }
    for (usize k = 0; k < m.globals.size(); ++k)
        if (globals[k].part != SIZE_MAX && m.globals[k].place.exported)
            globals[k].symbol = define(String(interner().name(m.globals[k].place.symbol)), globals[k].part, globals[k].at, m.globals[k].place);
    for (const auto& [k, h] : m.c_data)
        define(String(interner().name(h.symbol)), globals[k].part, globals[k].at, h);
    u32 serial = 0;
    auto of_global = [&](i32 k) {
        Place& p = globals[k];
        if (p.symbol < 0) {
            const Global& g = m.globals[k];
            p.symbol = g.place.imported ? import(String(interner().name(g.place.symbol)), g.place.weak)
                                        : add(0, {"l_hypercc_" + std::to_string(serial++), 0xe, p.part, p.at, 0});
        }
        return p.symbol;
    };
    auto of_string = [&](i32 k) {
        Place& p = literals[k];
        if (p.symbol < 0) p.symbol = add(0, {"l_hypercc_" + std::to_string(serial++), 0xe, p.part, p.at, 0});
        return p.symbol;
    };
    auto of_function = [&](const Function* f) {
        auto [it, fresh] = code.try_emplace(f, 0);
        if (!fresh) return it->second;
        if (f->text_pos >= 0) return it->second = add(0, {"l_" + f->name, 0xe, Text, u64(f->text_pos), 0});
        auto imp = m.host_imports.find(f);
        if (imp == m.host_imports.end() || imp->second.first != "env") fatal("unresolved Objective-C function '{}'", f->name);
        return it->second = import(imp->second.second, f->weak_import);
    };

    auto& text = parts[Text].fixups;
    struct Fix {
        u32 at, kind;
        i32 symbol;
    };
    Vec<Fix> fixes;
    for (const Reloc& r : img.relocs) {
        if (u32 kind = guard_relocation(r.kind)) {
            fixes.push_back({r.at, kind, import("__stack_chk_guard")});
            continue;
        }
        if (r.kind == RelocKind::A64Call26) {
            // Even local B/BL targets can move or be dead-stripped independently.
            fixes.push_back({r.at, 0x2d000000u, of_function(r.func)});
            continue;
        }
        u32 word;
        std::memcpy(&word, img.code + r.at, 4);
        if (r.kind != RelocKind::A64AdrPage21 && r.kind != RelocKind::A64Lo12) fatal("--emit-macho unsupported data or jump table relocation");
        if (!r.is_string && m.globals[r.index].place.imported) fatal("internal: a direct reference to the imported '{}'", m.globals[r.index].name);
        if (r.addend < -(1 << 23) || r.addend >= (1 << 23)) fatal("--emit-macho data addend out of range");
        const Place& p = r.is_string ? literals[r.index] : globals[r.index];
        if (r.kind == RelocKind::A64Lo12 && ((p.at + u64(r.addend)) & ((1u << a64_lo12_scale(word)) - 1)))
            fatal("internal: a misaligned page offset in an Objective-C object");
        i32 s = r.is_string ? of_string(r.index) : of_global(r.index);
        fixes.push_back({r.at, r.kind == RelocKind::A64AdrPage21 ? 0x3d000000u : 0x4c000000u, s});
        if (r.addend) fixes.push_back({r.at, 0xa4000000u | (u32(r.addend) & 0xffffff), -1});
    }
    struct Pointer {
        usize part;
        u32 at;
        i32 symbol;
    };
    Vec<Pointer> pointers;
    if (m.initializer) {
        auto& init = parts[usize(HostSection::Initializers)];
        align_part(init, 8);
        pointers.push_back({usize(HostSection::Initializers), u32(init.bytes.end()), of_function(m.initializer)});
        init.bytes.data.resize(init.bytes.data.size() + 8);
    }
    for (usize k = 0; k < m.globals.size(); ++k) {
        if (globals[k].part == SIZE_MAX) continue;
        const Global& g = m.globals[k];
        for (const auto& r : g.relocs) {
            if (u64(r.offset) + 8 > g.size) fatal("internal: a pointer outside '{}'", g.name);
            u64 at = globals[k].at + r.offset;
            parts[globals[k].part].bytes.set(at, u64(r.addend));
            i32 s = r.callback ? of_function(r.callback) : r.global_index >= 0 ? of_global(r.global_index) : of_string(r.string_index);
            pointers.push_back({globals[k].part, u32(at), s});
        }
    }
    for (const ObjCUnwind& f : img.objc_unwind) {
        Part &u = parts[Unwind], &e = parts[Exceptions];
        u.align = 8;
        u32 at = u32(u.bytes.end());
        String entry;
        put_le(entry, u64{0}), put_le(entry, f.size);
        put_le(entry, f.encoding | (f.sites.empty() ? 0u : 0x40000000u));
        entry.resize(32, 0);
        u.bytes.put(entry.data(), entry.size());
        pointers.push_back({Unwind, at, of_function(f.func)});
        if (f.sites.empty()) continue;
        align_part(e, 4);
        u8 types = 0;
        String table = objc_lsda(f, types);
        u64 start = e.bytes.put(table.data(), table.size());
        i32 lsda = add(0, {"GCC_except_table" + std::to_string(serial++), 0xe, Exceptions, start, 0});
        pointers.push_back({Unwind, at + 16, import(m.cxx_personality ? "__gxx_personality_v0" : "__objc_personality_v0")});
        pointers.push_back({Unwind, at + 24, lsda});
        // ARM64_RELOC_POINTER_TO_GOT. A zero slot is the catch-all.
        auto type = [&](AppleEH::Selector selector, const char* symbol) {
            if (types & AppleEH::bit(selector))
                e.fixups.push_back({u32(e.bytes.end()) - 4u * selector, u32(import(symbol))});
        };
        type(AppleEH::NSException, "OBJC_EHTYPE_$_NSException");
        type(AppleEH::Id, "OBJC_EHTYPE_id");
        type(AppleEH::StdException, "_ZTISt9exception");
    }
    const u32 count[3] = {u32(symbols[0].size()), u32(symbols[1].size()), u32(symbols[2].size())};
    auto number = [&](i32 s) {
        u32 g = u32(s) / u32(group), n = u32(s) % u32(group);
        return n + (g > 0 ? count[0] : 0) + (g > 1 ? count[1] : 0);
    };
    if (count[0] + count[1] + count[2] >= (1u << 24)) fatal("--emit-macho symbol table too large");
    for (const Fix& f : fixes) text.push_back({f.at, f.symbol < 0 ? f.kind : f.kind | number(f.symbol)});
    // Relocations run from high to low addresses. An addend leads its pair.
    sort(text);
    while (!text.empty()) {
        auto [at, word] = take_back(text);
        put_le(parts[Text].relocs, at), put_le(parts[Text].relocs, word);
    }
    std::ranges::sort(pointers, [](const Pointer& a, const Pointer& b) { return a.part != b.part ? a.part < b.part : a.at > b.at; });
    for (const Pointer& p : pointers) put_le(parts[p.part].relocs, p.at), put_le(parts[p.part].relocs, 0x0e000000u | number(p.symbol));
    Part& exceptions = parts[Exceptions];
    sort(exceptions.fixups);
    while (!exceptions.fixups.empty()) {
        auto [at, sym] = take_back(exceptions.fixups);
        put_le(exceptions.relocs, at), put_le(exceptions.relocs, 0x7d000000u | number(i32(sym)));
    }

    // Lay out sections in one segment. Zero-filled storage takes no file space.
    Vec<usize> order{Text};
    for (usize k = 0; k < SectionCount; ++k)
        if (k != Text && k != Zero && !parts[k].bytes.data.empty()) order.push_back(k);
    if (parts[Zero].zero_size) order.push_back(Zero);
    if (order.size() > 255) fatal("internal: too many Mach-O sections");
    const u32 nsects = u32(order.size()), commands = 72 + 80 * nsects + 24 + 24 + 80, begin = 32 + commands;
    u64 address = 0, file_end = 0;
    Vec<u64> addresses(SectionCount, 0);
    for (usize n = 0; n < order.size(); ++n) {
        Part& p = parts[order[n]];
        p.ordinal = u32(n + 1);
        address = (address + p.align - 1) & ~u64(p.align - 1);
        addresses[order[n]] = address;
        address += order[n] == Text ? img.code_size : order[n] == Zero ? p.zero_size : p.bytes.data.size();
        if (order[n] != Zero) file_end = address;
    }
    if (address >= (u64{1} << 31)) fatal("--emit-macho object is too large");
    u32 at = (begin + u32(file_end) + 7) & ~7u;
    Vec<u32> reloc_at(SectionCount, 0);
    for (usize k : order)
        if (!parts[k].relocs.empty()) reloc_at[k] = at, at += u32(parts[k].relocs.size());
    const u32 sym_at = at;
    String table, names(1, '\0');
    for (const auto& list : symbols)
        for (const Symbol& s : list) {
            put_le(table, u32(names.size())), put_le(table, s.type), put_le(table, u8(s.part == SIZE_MAX ? 0 : parts[s.part].ordinal));
            put_le(table, s.desc), put_le(table, s.part == SIZE_MAX ? u64{0} : addresses[s.part] + s.at);
            names += s.name, names += '\0';
        }
    String head;
    auto words = [&](InitList<u32> fields) { for (u32 v : fields) put_le(head, v); };
    // MH_SUBSECTIONS_VIA_SYMBOLS lets ld coalesce each weak protocol record
    // separately from the other definitions in __data.
    words({0xfeedfacf, 0x0100000c, 0, 1, 4, commands, 0x2000, 0});
    words({0x19, 72 + 80 * nsects});
    put_name16(head, "");
    put_le(head, u64{0}), put_le(head, address), put_le(head, u64{begin}), put_le(head, file_end);
    words({7, 7, nsects, 0});
    for (usize k : order) {
        const Part& p = parts[k];
        put_name16(head, p.info.name), put_name16(head, p.info.segment);
        put_le(head, addresses[k]);
        put_le(head, u64(k == Text ? img.code_size : k == Zero ? p.zero_size : p.bytes.data.size()));
        words({k == Zero ? 0 : begin + u32(addresses[k]), u32(std::countr_zero(p.align)), reloc_at[k], u32(p.relocs.size() / 8), p.info.flags, 0, 0, 0});
    }
    words({0x32, 24, u32(platform), minimum, 0, 0});
    words({2, 24, sym_at, count[0] + count[1] + count[2], sym_at + u32(table.size()), u32(names.size())});
    words({0xb, 80, 0, count[0], count[0], count[1], count[0] + count[1], count[2], 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    if (head.size() != begin) fatal("internal: incorrect Mach-O header size");
    String body;
    for (usize k : order) {
        if (k == Zero) continue;
        body.append(addresses[k] - body.size(), '\0');
        if (k == Text) body.append(reinterpret_cast<const char*>(img.code), img.code_size);
        else body.append(reinterpret_cast<const char*>(parts[k].bytes.data.data()), parts[k].bytes.data.size());
    }
    body.resize((begin + body.size() + 7) / 8 * 8 - begin, '\0');
    for (usize k : order) body += parts[k].relocs;
    write_output_file(path, {head, body, table, names}, false);
}

void write_executable(const char* path, LinkImage& img, IR::Module& m) {
    usize text_off = text_start(img);
    u64 text_addr = image_base + text_off;
    Vec<u8> glob_live(m.globals.size(), 0), str_live(m.strings.size(), 0);
    Vec<i32> work;
    auto live = [&](bool is_string, i32 k) {
        u8& l = (is_string ? str_live : glob_live)[k];
        if (!l && !is_string) work.push_back(k);
        l = 1;
    };
    Vec<StringView> libraries{target_host_prefixes[0].module};
    Vec<Import> imports;
    UnorderedMap<const Function*, usize> import_index;
    for (const Reloc& r : img.relocs) {
        if (r.kind != RelocKind::A64Call26) live(r.is_string, r.index);
        else if (auto it = m.host_imports.find(r.func); r.func->text_pos < 0
                 && (it != m.host_imports.end() || target_host_function(r.func->name))
                 && import_index.try_emplace(r.func, imports.size()).second) {
            if (it == m.host_imports.end()) {
                String name = "_" + r.func->name.substr(target_host_prefixes[0].prefix.size());
                if (name == "_realpath") name += "$DARWIN_EXTSN";
                imports.push_back({std::move(name), 1});
                continue;
            }
            StringView library =
                it->second.first == "env" ? libraries[0] : StringView(it->second.first);
            auto at = find(libraries, library);
            imports.push_back({"_" + it->second.second, usize(at - libraries.begin()) + 1});
            if (at == libraries.end()) libraries.push_back(library);
        }
    }
    while (!work.empty())
        for (const auto& r : m.globals[take_back(work)].relocs)
            if (r.global_index >= 0 || r.string_index >= 0)
                live(r.global_index < 0, r.global_index < 0 ? r.string_index : r.global_index);

    enum : u8 { Text, Const, Data };
    Vec<u8> place(m.globals.size(), Data);
    auto constant = [&](usize i) { place[i] = m.globals[i].relocs.empty() ? Text : Const; };
    for (usize i = 0; i < m.globals.size(); ++i)
        if (m.globals[i].readonly && !m.globals[i].zero && !m.globals[i].tls) constant(i);
    for (i32 g : m.const_pool) constant(usize(g));
    Vec<u64> str_addr(m.strings.size(), 0), glob_addr(m.globals.size(), 0);
    auto put_globals = [&](Bytes& to, u8 where) {
        for (usize i = 0; i < m.globals.size(); ++i) {
            const auto& g = m.globals[i];
            if (g.zero || g.tls || !glob_live[i] || i32(i) == img.tcb || place[i] != where) continue;
            to.align(g.align);
            glob_addr[i] = to.put(g.data.data(), g.data.size());
        }
    };
    u64 stubs = (text_addr + img.code_size + 15) & ~u64{15};
    Bytes ro{stubs + imports.size() * stub_size};
    UnorderedMap<StringView, u64> pooled;
    for (usize i = 0; i < m.strings.size(); ++i) {
        if (!str_live[i]) continue;
        auto [it, fresh] = pooled.emplace(StringView(m.strings[i]), ro.end());
        str_addr[i] = it->second;
        if (fresh) ro.put(m.strings[i].c_str(), m.strings[i].size() + 1);
    }
    put_globals(ro, Text);
    Bytes con{round_page(ro.end())};
    u64 got = con.addr;
    con.data.resize(imports.size() * 8, 0);
    put_globals(con, Const);
    Bytes data{round_page(con.end())};
    put_globals(data, Data);
    u32 tls_align = 64;
    for (usize i = 0; i < m.globals.size(); ++i)
        if (m.globals[i].tls && glob_live[i]) {
            if (m.globals[i].align > 4096)
                fatal(
                    "thread-local '%s' is aligned to %u bytes: hypercc supports at most 4096", m.globals[i].name.c_str(),
                    m.globals[i].align
                );
            tls_align = max(tls_align, m.globals[i].align);
        }
    data.align(tls_align);
    u64 tls_start = data.end(), tls_init_start = 0;
    for (bool zero : {true, false})
        for (usize i = 0; i < m.globals.size(); ++i) {
            const auto& g = m.globals[i];
            if (!g.tls || !glob_live[i] || g.zero != zero) continue;
            data.align(g.align);
            glob_addr[i] = data.end();
            if (!zero && !tls_init_start) tls_init_start = glob_addr[i];
            if (zero) data.data.resize(data.data.size() + g.size, 0);
            else data.put(g.data.data(), g.data.size());
        }
    data.align(tls_align);
    u64 tcb = data.end(), tls_size = tcb - tls_start, tls_init = tls_init_start ? tcb - tls_init_start : 0;
    glob_addr[img.tcb] = tcb;
    data.data.resize(data.data.size() + 64 + tls_init, 0);
    u64 tls_image = tcb + 64 - (tls_size - tls_init), bss = data.end();
    for (bool big : {false, true})
        for (usize i = 0; i < m.globals.size(); ++i) {
            const auto& g = m.globals[i];
            if (!g.zero || g.tls || !glob_live[i] || (g.size >= (1u << 20)) != big) continue;
            bss = (bss + g.align - 1) / g.align * g.align;
            glob_addr[i] = bss;
            bss += g.size;
        }

    Vec<u64> pointers;
    auto pointer = [&](u64 at, u64 v) { (at < data.addr ? con : data).set(at, v), pointers.push_back(at); };
    pointer(tcb, tcb);
    for (usize i = 0; i < m.globals.size(); ++i) {
        const auto& g = m.globals[i];
        if (g.zero || !glob_live[i]) continue;
        for (const auto& r : g.relocs) {
            u64 v = (r.global_index >= 0 ? glob_addr[r.global_index]
                                         : str_addr[r.string_index]) + u64(r.addend);
            pointer(glob_addr[i] + r.offset, v);
            if (g.tls) pointer(glob_addr[i] + r.offset + 64 + tls_init, v);
        }
        if (g.name == "__ftl_tls_info" && g.size == 40) {
            pointer(glob_addr[i], tls_image), pointer(glob_addr[i] + 16, tcb);
            data.set(glob_addr[i] + 8, tls_size), data.set(glob_addr[i] + 24, tls_align),
                data.set(glob_addr[i] + 32, tls_init);
        }
    }
    if (tls_init)
        std::memcpy(
            data.data.data() + (tcb + 64 - data.addr), data.data.data() + (tls_init_start - data.addr), tls_init
        );
    sort(pointers);

    auto patch = [](u8* at, u32 bits) {
        u32 w;
        std::memcpy(&w, at, 4);
        w |= bits;
        std::memcpy(at, &w, 4);
    };
    auto adrp = [&](u8* at, u64 pc, u64 addr) {
        i64 pages = i64(addr >> 12) - i64(pc >> 12);
        if (pages >= i64{1} << 20 || pages < -(i64{1} << 20))
            fatal("static data too large: an object lies more than 4 GiB from the code");
        patch(at, u32(pages & 3) << 29 | (u32(pages >> 2) & 0x7FFFF) << 5);
    };
    for (const Reloc& r : img.relocs) {
        u8* at = img.code + r.at;
        u64 pc = text_addr + r.at;
        u64 addr = r.kind == RelocKind::A64Call26
            ? 0
            : (r.is_string ? str_addr : glob_addr)[r.index] + u64(r.addend);
        switch (r.kind) {
            case RelocKind::A64Call26: {
                auto it = import_index.find(r.func);
                if (it != import_index.end()) addr = stubs + it->second * stub_size;
                else if (r.func->text_pos >= 0) addr = text_addr + u64(r.func->text_pos);
                else if (r.func->undefined) break;
                else fatal("internal: call to unemitted function '{}'", r.func->name);
                i64 off = i64(addr - pc);
                if (off >= (i64{1} << 27) || off < -(i64{1} << 27)) fatal("text too large for a64 branches");
                patch(at, u32(off >> 2) & 0x3FFFFFF);
                break;
            }
            case RelocKind::A64MovTpOff32: {
                u32 v = u32(addr - tcb);
                patch(at, (v & 0xFFFF) << 5), patch(at + 4, (v >> 16) << 5);
                break;
            }
            case RelocKind::A64AdrPage21: adrp(at, pc, addr); break;
            case RelocKind::A64Lo12: {
                u32 w;
                std::memcpy(&w, at, 4);
                u32 scale = a64_lo12_scale(w);
                if (addr & ((1u << scale) - 1)) fatal("internal: a misaligned low-12 relocation");
                patch(at, u32((addr & 0xFFF) >> scale) << 10);
                break;
            }
            default: fatal("internal: relocation %d in a Mach-O image", int(r.kind));
        }
    }

    Vec<Segment> segs;
    auto off_of = [](u64 addr) { return addr - image_base; };
    segs.push_back({.name = "__PAGEZERO", .vm_size = image_base});
    segs.push_back(
        {.name = "__TEXT",
         .addr = image_base,
         .vm_size = con.addr - image_base,
         .size = con.addr - image_base,
         .prot = 5}
    );
    segs.back().sections = {
        {"__text", text_addr, img.code_size, text_off, u32(std::countr_zero(img.code_align)), 0x80000400},
        {"__stubs", stubs, ro.addr - stubs, off_of(stubs), 2, 0x80000400},
        {"__const", ro.addr, ro.data.size(), off_of(ro.addr)}
    };
    segs.push_back(
        {"__DATA_CONST", con.addr, data.addr - con.addr, off_of(con.addr), data.addr - con.addr, 3, 0x10, {}}
    );
    segs.back().sections = {{"__const", con.addr, con.data.size(), off_of(con.addr), 3}};
    segs.push_back(
        {"__DATA",
         data.addr,
         round_page(bss) - data.addr,
         off_of(data.addr),
         round_page(data.end()) - data.addr,
         3,
         0,
         {}}
    );
    segs.back().sections = {
        {"__data", data.addr, data.data.size(), off_of(data.addr), 3}, {"__bss", data.end(), bss - data.end(), 0, 0, 1}
    };
    u64 vm_end = round_page(bss);
    String file;
    file.reserve(segs.back().off + segs.back().size + (1 << 16));
    file.append(text_off, '\0');
    auto put_at = [&](u64 off, const void* p, usize n) {
        file.append(off - file.size(), '\0');
        file.append(static_cast<const char*>(p), n);
    };
    put_at(text_off, img.code, img.code_size);
    file.append(off_of(stubs) - file.size(), '\0');
    for (usize k = 0; k < imports.size(); ++k) {
        u64 slot = got + 8 * k;
        u32 w[3] = {0x90000010, 0xF9400210 | u32((slot & 0xFFF) >> 3) << 10, 0xD61F0200};
        adrp(reinterpret_cast<u8*>(w), stubs + k * stub_size, slot);
        file.append(reinterpret_cast<const char*>(w), sizeof w);
    }
    put_at(off_of(ro.addr), ro.data.data(), ro.data.size());
    put_at(off_of(con.addr), con.data.data(), con.data.size());
    put_at(off_of(data.addr), data.data.data(), data.data.size());
    file.append(segs.back().off + segs.back().size - file.size(), '\0');

    String symbols, strings(1, '\0');
    u32 n_local = 0;
    auto symbol = [&](StringView name, u8 type, u8 section, u16 desc, u64 addr) {
        put_le(symbols, u32(strings.size())), put_le(symbols, type), put_le(symbols, section);
        put_le(symbols, desc), put_le(symbols, addr);
        strings += name, strings += '\0';
    };
    auto local = [&](StringView name, u8 section, u64 addr) {
        String shown = "_";
        append_shown_name(shown, name);
        symbol(shown, 0x0e, section, 0, addr), ++n_local;
    };
    enum : u8 { InText = 1, InTextConst = 3, InDataConst = 4, InData = 5, InBss = 6 };
    if (img.debug || img.symbols || debug_env().syms)
        for (const Function* f : m.funcs)
            if (f->text_pos >= 0) local(f->name, InText, text_addr + u64(f->text_pos));
    if (img.debug || img.symbols)
        for (usize i = 0; i < m.globals.size(); ++i) {
            const Global& g = m.globals[i];
            if (!glob_live[i] || g.tls || g.name.empty() || g.name[0] == '.') continue;
            local(
                g.name,
                g.zero                  ? InBss
                    : place[i] == Text  ? InTextConst
                    : place[i] == Const ? InDataConst
                                        : InData,
                glob_addr[i]
            );
        }
    for (const Import& i : imports) symbol(i.symbol, 1, 0, u16(i.library << 8), 0);
    Vec<Pair<String, u64>> exported;
    for (const auto& [f, name] : m.host_exports)
        exported.push_back({"_" + name, text_off + u64(f->text_pos)});
    sort(exported);
    String exports;
    if (!exported.empty()) put_export_node(exports, exported, 0);
    Vec<Pair<const char*, String>> parts;
    if (img.debug) parts = dwarf_sections(img, text_addr, m, glob_addr);
    Vec<String> names;
    for (const auto& part : parts) names.push_back("__" + String(part.first + 1));
    if (img.debug) {
        Segment dwarf{.name = "__DWARF", .addr = vm_end, .off = file.size(), .flags = 4};
        for (usize k = 0; k < parts.size(); ++k) {
            const String& bytes = parts[k].second;
            dwarf.sections.push_back(
                {StringView(names[k]), vm_end + file.size() - dwarf.off, bytes.size(), file.size(), 0, 0x02000000}
            );
            file += bytes;
        }
        dwarf.size = file.size() - dwarf.off;
        file.append(round_page(file.size()) - file.size(), '\0');
        segs.push_back(std::move(dwarf));
    }
    Segment link{.name = "__LINKEDIT", .addr = vm_end, .off = file.size(), .prot = 1};
    auto blob = [&](const String& s) {
        file.append((8 - file.size() % 8) % 8, '\0');
        file += s;
        return u32(file.size() - s.size());
    };
    String rebase = rebase_opcodes(pointers, segs), bind = bind_opcodes(imports, 2, 0);
    u32 rebase_off = blob(rebase), bind_off = blob(bind), exports_off = exports.empty() ? 0 : blob(exports),
        sym_off = blob(symbols), str_off = blob(strings);
    file.append((16 - file.size() % 16) % 16, '\0');
    String ident(StringView(path).substr(StringView(path).rfind('/') + 1));
    usize sign_off = file.size(), sign_size = signature_size(sign_off, ident);
    link.size = sign_off + sign_size - link.off, link.vm_size = round_page(link.size);
    segs.push_back(std::move(link));

    String lc;
    for (const Segment& s : segs) put_segment(lc, s);
    u32 n_imports = u32(imports.size());
    auto words = [&](InitList<u32> l) {
        for (u32 v : l) put_le(lc, v);
    };
    words(
        {0x80000022, 48, rebase_off, u32((rebase.size() + 7) & ~7ull), bind_off, u32((bind.size() + 7) & ~7ull), 0, 0, 0,
         0, exports_off, u32((exports.size() + 7) & ~7ull)}
    );
    words({2, 24, sym_off, n_local + n_imports, str_off, u32(strings.size())});
    words({0xb, 80, 0, n_local, n_local, 0, n_local, n_imports, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    put_string_command(lc, 0xe, {}, "/usr/lib/dyld");
    usize uuid = 32 + lc.size() + 8;
    words({0x1b, 24, 0, 0, 0, 0});
    words({0x32, 24, 1, min_macos, sdk_macos, 0});
    words({0x80000028, 24, u32(text_off), 0, 0, 0});
    for (StringView l : libraries)
        put_string_command(
            lc, 0xc, {2, 0x10000, 0x10000},
            l.contains('/') ? String(l) : "/System/Library/Frameworks/" + String(l) + ".framework/" + String(l)
        );
    words({0x1d, 16, u32(sign_off), u32(sign_size)});
    u32 n_commands = u32(segs.size() + libraries.size()) + 8;
    String head;
    for (u32 v : {0xfeedfacfu, 0x0100000cu, 0u, 2u, n_commands, u32(lc.size()), 0x200085u, 0u})
        put_le(head, v);
    head += lc;
    if (head.size() > headers_size) fatal("internal: the Mach-O load commands take %zu bytes", head.size());
    file.replace(0, head.size(), head);

    Vec<Array<u8, 32>> hashes((sign_off + sign_page - 1) / sign_page);
    static constexpr char zeros[sign_page] = {};
    static const Array<u8, 32> zero_hash = sha256(StringView(zeros, sign_page));
    auto hash_page = [&](usize k) {
        StringView page = StringView(file).substr(k * sign_page, sign_page);
        hashes[k] = page == StringView(zeros, sign_page) ? zero_hash : sha256(page);
    };
    parallel_runs(hashes.size(), 32, hashes.size() * 12000, [&](usize, usize from, usize to) {
        for (usize k = from; k < to; ++k) hash_page(k);
    });
    auto id = sha256(StringView(reinterpret_cast<const char*>(hashes.data()), hashes.size() * 32));
    id[6] = u8((id[6] & 0x0F) | 0x40),
    id[8] = u8((id[8] & 0x3F) | 0x80);
    file.replace(uuid, 16, reinterpret_cast<const char*>(id.data()), 16);
    hash_page(0);
    String sign = signature(file, ident, con.addr - image_base, hashes);
    sign.resize(sign_size, '\0');
    write_output_file(path, {file, sign}, true);
}

constexpr StringView object_magic = "FTLCUNIT";
String object_file(const String& payload) {
    String out;
    for (u32 v : {0xfeedfacfu, 0x0100000cu, 0u, 1u, 1u, 40u, 0u, 0u, 0x31u, 40u}) put_le(out, v);
    put_name16(out, "FTLC");
    put_le(out, u64{72}), put_le(out, u64(object_magic.size() + payload.size()));
    out += object_magic, out += payload;
    return out;
}
StringView object_unit_section(StringView o) {
    if (o.size() >= 72 && get_le<u32>(o, 0) == 0xfeedfacf && o.substr(40, 5) == StringView("FTLC\0", 5))
        o = o.substr(72, get_le<u64>(o, 64));
    return o.starts_with(object_magic) ? o.substr(object_magic.size()) : StringView();
}

}
