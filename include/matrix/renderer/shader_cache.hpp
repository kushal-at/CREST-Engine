#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Matrix::RHI {

struct CachedShaderBlob {
    std::uint64_t hash = 0;
    std::vector<std::uint8_t> vertexBytecode;
    std::vector<std::uint8_t> pixelBytecode;
};

/// In-memory content-addressed shader bytecode cache keyed by shader source and entry points.
class ShaderCache {
public:
    [[nodiscard]] static std::uint64_t computeKey(std::string_view vsSource,
                                                  std::string_view psSource,
                                                  std::string_view vsEntry,
                                                  std::string_view psEntry) noexcept;

    [[nodiscard]] const CachedShaderBlob* find(std::uint64_t key) const noexcept;
    void insert(CachedShaderBlob blob);
    void clear() noexcept { entries_.clear(); }
    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }

private:
    std::unordered_map<std::uint64_t, CachedShaderBlob> entries_;
};

} // namespace Matrix::RHI
