#pragma once

namespace coop::impl {
template <class T>
struct RemoveReferenceT {
    using Type = T;
};

template <class T>
struct RemoveReferenceT<T&> {
    using Type = T;
};

template <class T>
struct RemoveReferenceT<T&&> {
    using Type = T;
};

template <class T>
using RemoveReference = typename RemoveReferenceT<T>::Type;

template <class A, class B>
constexpr auto is_same = false;

template <class A>
constexpr auto is_same<A, A> = true;

template <class A, class B>
concept SameAs = is_same<A, B> && is_same<B, A>;

template <bool cond, class A, class B>
struct ConditionalT {
    using Type = A;
};

template <class A, class B>
struct ConditionalT<false, A, B> {
    using Type = B;
};

template <bool cond, class A, class B>
using Conditional = typename ConditionalT<cond, A, B>::Type;

template <class T>
constexpr auto move(T&& value) -> RemoveReference<T>&& {
    return static_cast<RemoveReference<T>&&>(value);
}

template <class T>
constexpr auto forward(RemoveReference<T>& value) -> T&& {
    return static_cast<T&&>(value);
}

template <class T>
constexpr auto forward(RemoveReference<T>&& value) -> T&& {
    return static_cast<T&&>(value);
}

template <class T, class U = T>
constexpr auto exchange(T& object, U&& value) -> T {
    auto old = impl::move(object);
    object   = impl::forward<U>(value);
    return old;
}

template <class T>
constexpr auto swap(T& a, T& b) -> void {
    auto tmp = impl::move(a);
    a        = impl::move(b);
    b        = impl::move(tmp);
}
} // namespace coop::impl
