#pragma once

/// \file expected.hpp
/// A small, dependency-free subset of C++23 `std::expected` for C++20.
///
/// The interface intentionally mirrors the standard (`has_value`, `value`,
/// `error`, `value_or`, `and_then`, `transform`, `Unexpected`) so that moving
/// to `std::expected` when the project adopts C++23 is a mechanical rename.
/// Differences from the standard are limited to what lobster does not need:
/// no `or_else`, `transform_error`, or `swap`.

#include <concepts>
#include <exception>
#include <functional>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

#include "lobster/core/assert.hpp"
#include "lobster/core/error.hpp"

namespace lobster {

/// Wrapper that marks a value as an error when constructing an Expected.
template <typename E>
class Unexpected {
 public:
  constexpr explicit Unexpected(E error) noexcept(std::is_nothrow_move_constructible_v<E>)
      : error_(std::move(error)) {}

  [[nodiscard]] constexpr const E& error() const& noexcept { return error_; }
  [[nodiscard]] constexpr E&& error() && noexcept { return std::move(error_); }

 private:
  E error_;
};

template <typename E>
Unexpected(E) -> Unexpected<E>;

/// Convenience: `return fail(ErrorCode::kInvalidPrice, "price must be > 0");`
[[nodiscard]] inline Unexpected<Error> fail(ErrorCode code, std::string message = {}) {
  return Unexpected<Error>{Error{code, std::move(message)}};
}

/// Thrown by Expected::value() when no value is present.
class BadExpectedAccess : public std::exception {
 public:
  [[nodiscard]] const char* what() const noexcept override {
    return "lobster::Expected: value() called on an error";
  }
};

namespace detail {
template <typename T>
inline constexpr bool kIsUnexpected = false;
template <typename E>
inline constexpr bool kIsUnexpected<Unexpected<E>> = true;
}  // namespace detail

template <typename T, typename E = Error>
class [[nodiscard]] Expected {
  static_assert(!std::is_reference_v<T>, "Expected<T&> is not supported");
  static_assert(!detail::kIsUnexpected<std::remove_cv_t<T>>);

 public:
  using value_type = T;
  using error_type = E;

  constexpr Expected()
    requires std::default_initializable<T>
      : storage_(std::in_place_index<0>) {}

  template <typename U = T>
    requires(std::constructible_from<T, U &&> && !std::same_as<std::remove_cvref_t<U>, Expected> &&
             !detail::kIsUnexpected<std::remove_cvref_t<U>> &&
             !std::same_as<std::remove_cvref_t<U>, std::in_place_t>)
  constexpr explicit(!std::is_convertible_v<U&&, T>) Expected(U&& value)
      : storage_(std::in_place_index<0>, std::forward<U>(value)) {}

  template <typename G>
    requires std::constructible_from<E, const G&>
  constexpr Expected(const Unexpected<G>& unexpected)  // NOLINT(google-explicit-constructor)
      : storage_(std::in_place_index<1>, unexpected.error()) {}

  template <typename G>
    requires std::constructible_from<E, G&&>
  constexpr Expected(Unexpected<G>&& unexpected)  // NOLINT(google-explicit-constructor)
      : storage_(std::in_place_index<1>, std::move(unexpected).error()) {}

  template <typename... Args>
  constexpr explicit Expected(std::in_place_t /*tag*/, Args&&... args)
      : storage_(std::in_place_index<0>, std::forward<Args>(args)...) {}

  [[nodiscard]] constexpr bool has_value() const noexcept { return storage_.index() == 0; }
  constexpr explicit operator bool() const noexcept { return has_value(); }

  [[nodiscard]] constexpr T& value() & {
    check_value();
    return std::get<0>(storage_);
  }
  [[nodiscard]] constexpr const T& value() const& {
    check_value();
    return std::get<0>(storage_);
  }
  [[nodiscard]] constexpr T&& value() && {
    check_value();
    return std::get<0>(std::move(storage_));
  }

  [[nodiscard]] constexpr const E& error() const& noexcept { return *checked_error(); }
  [[nodiscard]] constexpr E&& error() && noexcept { return std::move(*checked_error()); }

  [[nodiscard]] constexpr T& operator*() & noexcept { return *checked_ptr(); }
  [[nodiscard]] constexpr const T& operator*() const& noexcept { return *checked_ptr(); }
  [[nodiscard]] constexpr T&& operator*() && noexcept { return std::move(*checked_ptr()); }
  [[nodiscard]] constexpr T* operator->() noexcept { return checked_ptr(); }
  [[nodiscard]] constexpr const T* operator->() const noexcept { return checked_ptr(); }

  template <typename U>
  [[nodiscard]] constexpr T value_or(U&& fallback) const& {
    return has_value() ? **this : static_cast<T>(std::forward<U>(fallback));
  }
  template <typename U>
  [[nodiscard]] constexpr T value_or(U&& fallback) && {
    return has_value() ? std::move(**this) : static_cast<T>(std::forward<U>(fallback));
  }

  /// f: T -> Expected<U, E>
  template <typename F>
  constexpr auto and_then(F&& f) const& {
    using Result = std::remove_cvref_t<std::invoke_result_t<F, const T&>>;
    if (has_value()) return std::invoke(std::forward<F>(f), **this);
    return Result{Unexpected<E>{error()}};
  }

  /// f: T -> U, giving Expected<U, E>
  template <typename F>
  constexpr auto transform(F&& f) const& {
    using U = std::remove_cv_t<std::invoke_result_t<F, const T&>>;
    if constexpr (std::is_void_v<U>) {
      if (!has_value()) return Expected<void, E>{Unexpected<E>{error()}};
      std::invoke(std::forward<F>(f), **this);
      return Expected<void, E>{};
    } else {
      if (!has_value()) return Expected<U, E>{Unexpected<E>{error()}};
      return Expected<U, E>{std::invoke(std::forward<F>(f), **this)};
    }
  }

 private:
  constexpr void check_value() const {
    if (!has_value()) throw BadExpectedAccess{};
  }
  // The pointer itself is asserted (rather than has_value()) so that both
  // compilers' null-dereference analysis and clang-tidy can see it is never
  // null past the check; std::get would add an unreachable throwing path to
  // these noexcept accessors.
  constexpr T* checked_ptr() noexcept {
    T* ptr = std::get_if<0>(&storage_);
    LOBSTER_ASSERT(ptr != nullptr, "Expected dereferenced while holding an error");
    return ptr;
  }
  constexpr const T* checked_ptr() const noexcept {
    const T* ptr = std::get_if<0>(&storage_);
    LOBSTER_ASSERT(ptr != nullptr, "Expected dereferenced while holding an error");
    return ptr;
  }
  constexpr E* checked_error() noexcept {
    E* ptr = std::get_if<1>(&storage_);
    LOBSTER_ASSERT(ptr != nullptr, "Expected::error() called on a value");
    return ptr;
  }
  constexpr const E* checked_error() const noexcept {
    const E* ptr = std::get_if<1>(&storage_);
    LOBSTER_ASSERT(ptr != nullptr, "Expected::error() called on a value");
    return ptr;
  }

  std::variant<T, E> storage_;
};

/// Specialisation for operations that either succeed or report an error.
template <typename E>
class [[nodiscard]] Expected<void, E> {
 public:
  using value_type = void;
  using error_type = E;

  constexpr Expected() noexcept = default;

  template <typename G>
    requires std::constructible_from<E, const G&>
  constexpr Expected(const Unexpected<G>& unexpected)  // NOLINT(google-explicit-constructor)
      : error_(std::in_place, unexpected.error()) {}

  template <typename G>
    requires std::constructible_from<E, G&&>
  constexpr Expected(Unexpected<G>&& unexpected)  // NOLINT(google-explicit-constructor)
      : error_(std::in_place, std::move(unexpected).error()) {}

  [[nodiscard]] constexpr bool has_value() const noexcept { return !error_.has_value(); }
  constexpr explicit operator bool() const noexcept { return has_value(); }

  constexpr void value() const {
    if (!has_value()) throw BadExpectedAccess{};
  }

  [[nodiscard]] constexpr const E& error() const& noexcept {
    LOBSTER_ASSERT(!has_value(), "Expected::error() called on a value");
    return *error_;  // NOLINT(bugprone-unchecked-optional-access): asserted above
  }
  [[nodiscard]] constexpr E&& error() && noexcept {
    LOBSTER_ASSERT(!has_value(), "Expected::error() called on a value");
    return std::move(*error_);  // NOLINT(bugprone-unchecked-optional-access): asserted above
  }

  /// f: () -> Expected<U, E>
  template <typename F>
  constexpr auto and_then(F&& f) const& {
    using Result = std::remove_cvref_t<std::invoke_result_t<F>>;
    if (has_value()) return std::invoke(std::forward<F>(f));
    return Result{Unexpected<E>{error()}};
  }

 private:
  std::optional<E> error_;
};

}  // namespace lobster
