#ifndef HOP_LIB_INCLUDE_HOP_DETAIL_OVERLOADED_HPP
#define HOP_LIB_INCLUDE_HOP_DETAIL_OVERLOADED_HPP

namespace hop::detail {

/**
 * Combine lambdas into one visitor for std::visit.
 *
 * Each lambda is a class with one operator(). Overloaded inherits from all of them and brings
 * their operators into one overload set, so std::visit calls the lambda that takes the current
 * type. A type without a lambda fails to compile.
 */
template <typename... Handlers>
struct Overloaded : Handlers... {
    using Handlers::operator()...;
};

} // namespace hop::detail

#endif // HOP_LIB_INCLUDE_HOP_DETAIL_OVERLOADED_HPP
