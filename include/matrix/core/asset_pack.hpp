#pragma once

#include "matrix/core/result.hpp"

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace Matrix {

struct AssetId128 {
    std::uint64_t high = 0;
    std::uint64_t low = 0;

    [[nodiscard]] bool operator==(const AssetId128& o) const noexcept {
        return high == o.high && low == o.low;
    }

    [[nodiscard]] static AssetId128 fromBytes(const std::uint8_t* data, std::size_t size) noexcept;
};

/// In-memory mountable reader for Rust `matrix_assets` `.matrixpack` (`MXPK`) bundles.
class AssetPack {
public:
    static constexpr std::uint32_t kFormatVersion = 1;
    static constexpr std::size_t kMaxPackBytes = 512u * 1024u * 1024u;

    [[nodiscard]] Result<void> loadFromMemory(const std::uint8_t* bytes, std::size_t sizeBytes);
    [[nodiscard]] Result<void> loadFromFile(const std::string& path);

    [[nodiscard]] bool contains(const std::string& relativePath) const;
    [[nodiscard]] Result<std::vector<std::uint8_t>> readBytes(const std::string& relativePath) const;
    [[nodiscard]] std::vector<std::string> listPaths() const;
    [[nodiscard]] std::size_t entryCount() const noexcept { return entries_.size(); }

    [[nodiscard]] static std::string normalizePath(std::string_view path);

private:
    struct Entry {
        AssetId128 id{};
        std::vector<std::uint8_t> data;
    };

    std::unordered_map<std::string, Entry> entries_;
};

/// Thread-safe global virtual file system resolving mounted `.matrixpack` archives first
/// before falling back to local filesystem paths and optional platform asset hooks (e.g. Android AAssetManager).
class AssetVFS {
public:
    using FallbackExistsFn = bool (*)(const std::string& path);
    using FallbackReadFn = Result<std::vector<std::uint8_t>> (*)(const std::string& path,
                                                                 std::size_t maxBytes);

    static Result<void> mountPackFile(const std::string& packPath);
    static Result<void> mountPackMemory(const std::uint8_t* bytes, std::size_t sizeBytes);
    static void clearMounts();
    static void setFallbackHooks(FallbackExistsFn existsFn, FallbackReadFn readFn) noexcept;

    [[nodiscard]] static bool exists(const std::string& path);
    [[nodiscard]] static Result<std::vector<std::uint8_t>> readFile(const std::string& path,
                                                                    std::size_t maxBytes = 128u * 1024u * 1024u);
    [[nodiscard]] static std::size_t mountedPackCount();
    [[nodiscard]] static std::vector<std::string> listMountedEntries();
};

} // namespace Matrix
