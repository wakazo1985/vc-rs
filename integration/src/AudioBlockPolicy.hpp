#pragma once
#include <algorithm>
#include <cstddef>
namespace rvc {
// A converted block is valid only when every requested sample was received
// and none belongs to startup priming. Previous successful blocks are irrelevant.
inline bool consumeConvertedBlock(std::size_t requested, std::size_t received,
                                  std::size_t& primeRemaining) noexcept {
    const auto priming = std::min(primeRemaining, received);
    primeRemaining -= priming;
    return requested != 0 && received == requested && priming == 0;
}
}
