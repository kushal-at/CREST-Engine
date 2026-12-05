#include "matrix/renderer/shader_cache.hpp"

namespace Matrix::RHI {

namespace {

std::uint64_t fnv1aAppend(std::uint64_t hash, std::string_view data) noexcept {
    constexpr std::uint64_t kPrime = 0x100000001b3ULL;
    for (char rawCh : data) {
        const auto ch = static_cast<unsigned char>(rawCh);
        hash ^= static_cast<std::uint64_t>(ch);
        hash *= kPrime;
    }
    hash ^= 0xffULL;
    hash *= kPrime;
    return hash;
}

} // namespace

std::uint64_t ShaderCache::computeKey(std::string_view vsSource,
                                      std::string_view psSource,
                                      std::string_view vsEntry,
                                      std::string_view psEntry) noexcept {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    h = fnv1aAppend(h, vsSource);
    h = fnv1aAppend(h, psSource);
    h = fnv1aAppend(h, vsEntry);
    h = fnv1aAppend(h, psEntry);
    return h;
}

const CachedShaderBlob* ShaderCache::find(std::uint64_t key) const noexcept {
    const auto it = entries_.find(key);
    return (it != entries_.end()) ? &it->second : nullptr;
}

void ShaderCache::insert(CachedShaderBlob blob) {
    const std::uint64_t key = blob.hash;
    entries_.insert_or_assign(key, std::move(blob));
}

} // namespace Matrix::RHI
