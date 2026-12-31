// MIT License, see LICENSE
#pragma once
#include "targets.h"

namespace Ftl {

// Fixed Bionic and Darwin prototypes append the bound after the ordinary
// arguments. Only __bos / __darwin_obsz use a member bound at level 2.
struct FortifyApi {
    StringView name;
    usize buffer;
    bool member;
};

inline const FortifyApi* fortify_api(StringView name) {
    static constexpr FortifyApi common[] = {
        {"memcpy", 0, false}, {"memmove", 0, false}, {"memset", 0, false},
        {"strcpy", 0, true}, {"stpcpy", 0, true}, {"strcat", 0, true},
        {"strncat", 0, true}, {"strncpy", 0, true}, {"stpncpy", 0, true},
        {"strlcpy", 0, true}, {"strlcat", 0, true}};
    static constexpr FortifyApi darwin{"memccpy", 0, false};
    static constexpr FortifyApi bionic[] = {
        {"strlen", 0, false},
        {"read", 1, false}, {"write", 1, false}, {"pread", 1, false}, {"pread64", 1, false},
        {"pwrite", 1, false}, {"pwrite64", 1, false}, {"getcwd", 0, true}, {"readlink", 1, true},
        {"readlinkat", 2, true}, {"memchr", 0, true}, {"memrchr", 0, true}, {"strchr", 0, true},
        {"strrchr", 0, true}};
    for (const auto& api : common) if (name == api.name) return &api;
    if (target_os_macos && name == darwin.name) return &darwin;
    if (target_android)
        for (const auto& api : bionic) if (name == api.name) return &api;
    return nullptr;
}

inline bool fortify_open(StringView n) {
    return n == "open" || n == "open64" || n == "openat" || n == "openat64";
}

inline bool fortify_unsupported_android(StringView n) {
    // FILE and va_list have private layouts. Other unsupported overloads
    // also need a diagnostic instead of an unchecked fallback.
    static constexpr StringView names[] = {"fgets", "fread", "fwrite", "sprintf", "snprintf", "vsprintf",
        "vsnprintf", "poll", "ppoll", "ppoll64", "send", "recv", "sendto", "recvfrom", "mempcpy", "realpath",
        "FD_SET", "FD_CLR", "FD_ISSET", "bzero", "bcopy"};
    return std::ranges::contains(names, n);
}

// A source prototype without its libc header may describe an unrelated
// external symbol even when the bundled prototype happens to match.
inline bool custom_fortify_decl(StringView n, bool same, const Vec<String>& headers) {
    if (!fortify_api(n) && !fortify_open(n) && n != "umask" && !fortify_unsupported_android(n)) return false;
    if (!same) return true;
    auto has = [&](StringView h) { return contains(headers, h); };
    if (fortify_open(n)) return !has("fcntl.h") && !has("sys/fcntl.h");
    if (n == "poll" || n == "ppoll" || n == "ppoll64") return !has("poll.h") && !has("sys/poll.h");
    if (n.starts_with("send") || n.starts_with("recv")) return !has("sys/socket.h");
    if (n == "umask") return !has("sys/stat.h");
    if (n.starts_with("FD_")) return !has("sys/select.h");
    if (n == "realpath") return !has("stdlib.h") && !has("cstdlib");
    if (n.starts_with("mem") || n.starts_with("str") || n.starts_with("stp") || n == "bzero" || n == "bcopy")
        return !has("string.h") && !has("strings.h") && !has("memory.h") && !has("cstring");
    if (n.ends_with("printf") || n == "fgets" || n == "fread" || n == "fwrite")
        return !has("stdio.h") && !has("cstdio");
    return !has("unistd.h") && !has("sys/unistd.h");
}

}
