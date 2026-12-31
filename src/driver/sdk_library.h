// MIT License, see LICENSE
// Copyright (c) 2026 Rysana, Inc.

#pragma once

namespace Ftl {

// Compiled ahead of a file that uses an SDK's libc++ (--abi=itanium with
// -stdlib=libc++). The SDK's library lives in __cxxstd, apart from the bundled
// one, and encodes as `std`. This supplies only what a compiler has to: the
// class of a braced list, and builtins libc++ takes for granted.
inline constexpr char sdk_library_prelude[] = R"cpp(
// Coroutine lowering currently needs the bundled library's frame helpers.
#undef __cpp_impl_coroutine
#undef __cpp_lib_coroutine
namespace __cxxstd { using std::initializer_list; }
namespace __hypercc {
template <class T> struct type_is { using type = T; };
template <class...> using void_t = void;
template <class T, class = void> struct add_lref : type_is<T> {};
template <class T> struct add_lref<T, void_t<T&>> : type_is<T&> {};
template <class T, class = void> struct add_rref : type_is<T> {};
template <class T> struct add_rref<T, void_t<T&&>> : type_is<T&&> {};
template <class T, class = void> struct add_ptr : type_is<T> {};
template <class T> struct add_ptr<T, void_t<__remove_reference(T)*>> : type_is<__remove_reference(T)*> {};
template <class T> struct no_const : type_is<T> {};
template <class T> struct no_const<const T> : type_is<T> {};
template <class T> struct no_volatile : type_is<T> {};
template <class T> struct no_volatile<volatile T> : type_is<T> {};
template <class T> struct no_extent : type_is<T> {};
template <class T> struct no_extent<T[]> : type_is<T> {};
template <class T, unsigned long N> struct no_extent<T[N]> : type_is<T> {};
template <class T> struct no_extents : type_is<T> {};
template <class T> struct no_extents<T[]> : no_extents<T> {};
template <class T, unsigned long N> struct no_extents<T[N]> : no_extents<T> {};
template <class T, bool = __is_function(T)> struct decay_value : type_is<__remove_cv(T)> {};
template <class T> struct decay_value<T, true> : type_is<T*> {};
template <class T> constexpr bool is_nan(T x) { return x != x; }
template <class T> constexpr bool is_inf(T x) { return x == T(__builtin_huge_val()) || x == -T(__builtin_huge_val()); }
template <class T> constexpr bool is_finite(T x) { return !is_nan(x) && !is_inf(x); }
template <class T> constexpr bool is_negative(T x) { return __builtin_copysign(1.0, double(x)) < 0; }
template <class T> struct decay_value<T[], false> : type_is<T*> {};
template <class T, unsigned long N> struct decay_value<T[N], false> : type_is<T*> {};
}
#define __add_lvalue_reference(...) typename ::__hypercc::add_lref<__VA_ARGS__>::type
#define __add_rvalue_reference(...) typename ::__hypercc::add_rref<__VA_ARGS__>::type
#define __add_pointer(...) typename ::__hypercc::add_ptr<__VA_ARGS__>::type
#define __remove_const(...) typename ::__hypercc::no_const<__VA_ARGS__>::type
#define __remove_volatile(...) typename ::__hypercc::no_volatile<__VA_ARGS__>::type
#define __remove_reference_t(...) __remove_reference(__VA_ARGS__)
#define __remove_extent(...) typename ::__hypercc::no_extent<__VA_ARGS__>::type
#define __remove_all_extents(...) typename ::__hypercc::no_extents<__VA_ARGS__>::type
#define __decay(...) typename ::__hypercc::decay_value<__remove_reference(__VA_ARGS__)>::type
#define _LIBCPP_INITIALIZER_LIST
#define _LIBCPP_ABI_ALTERNATE_STRING_LAYOUT
#define std __cxxstd
#define __builtin_operator_new(...) ::operator new(__VA_ARGS__)
#define __builtin_operator_delete(...) ::operator delete(__VA_ARGS__)
#define __builtin_fmax ::fmax
#define __builtin_fmaxf ::fmaxf
#define __builtin_fmaxl ::fmaxl
#define __builtin_fmin ::fmin
#define __builtin_fminf ::fminf
#define __builtin_fminl ::fminl
#define __builtin_isnan(...) ::__hypercc::is_nan(__VA_ARGS__)
#define __builtin_isinf(...) ::__hypercc::is_inf(__VA_ARGS__)
#define __builtin_isfinite(...) ::__hypercc::is_finite(__VA_ARGS__)
#define __builtin_signbit(...) ::__hypercc::is_negative(__VA_ARGS__)
#define _Nonnull
#define _Nullable
#define _Null_unspecified
#define _Nullable_result
)cpp";

}
