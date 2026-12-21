#pragma once

// Force-included in every C++ source of the iOS build, compiled by Apple's Clang against libc++: what the game uses of
// the standard library that libc++ does not have yet, defined as GCC's libstdc++ defines it. Each part steps aside once
// libc++ has its own.
#if defined(__cplusplus) && __cplusplus >= 202002L
#include <algorithm>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>
#include <version>

#ifndef __cpp_lib_function_ref
namespace std {

// C++26's non-owning reference to something callable; only what the game uses: const and non-const signatures, made
// from a callable object.
template<typename signature> class function_ref;
template<typename result, typename... arguments> class function_ref<result(arguments...) const> {
private:
  void const *object{nullptr};
  result (*call)(void const *, arguments...){nullptr};

public:
  template<typename callable>
    requires(!is_same_v<remove_cvref_t<callable>, function_ref> && is_invocable_r_v<result, callable const &, arguments...>)
  function_ref(callable const &target) noexcept :
    object{static_cast<void const *>(addressof(target))},
    call{[](void const *const bound, arguments... values)->result {
      return invoke_r<result>(*static_cast<callable const *>(bound), std::forward<arguments>(values)...);
    }} {}
  result operator()(arguments... values) const {return call(object, std::forward<arguments>(values)...);}
};
template<typename result, typename... arguments> class function_ref<result(arguments...)> {
private:
  void *object{nullptr};
  result (*call)(void *, arguments...){nullptr};

public:
  template<typename callable>
    requires(!is_same_v<remove_cvref_t<callable>, function_ref> && is_invocable_r_v<result, callable &, arguments...>)
  function_ref(callable &&target) noexcept :
    object{const_cast<void *>(static_cast<void const *>(addressof(target)))},
    call{[](void *const bound, arguments... values)->result {
      return invoke_r<result>(*static_cast<remove_reference_t<callable> *>(bound), std::forward<arguments>(values)...);
    }} {}
  result operator()(arguments... values) const {return call(object, std::forward<arguments>(values)...);}
};

} // namespace std
#endif // __cpp_lib_function_ref
#endif // __cplusplus
