#ifndef HOP_LIB_INCLUDE_HOP_DETAIL_OVERLOADED_HPP
#define HOP_LIB_INCLUDE_HOP_DETAIL_OVERLOADED_HPP

namespace hop::detail {

/** Combine lambdas into one std::visit visitor. A missing alternative fails to compile. */
template <typename... Handlers> struct Overloaded : Handlers... {
    using Handlers::operator()...;
};

} // namespace hop::detail

#endif // HOP_LIB_INCLUDE_HOP_DETAIL_OVERLOADED_HPP
