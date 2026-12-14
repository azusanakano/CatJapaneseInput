#pragma once
#include <functional>

// Needed only for the signature of the unused model scorer in catj_reranker.cc.
namespace absl {
template <class Signature>
using FunctionRef = std::function<Signature>;
}  // namespace absl
