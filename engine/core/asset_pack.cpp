#include "matrix/core/asset_pack.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <mutex>
#include <vector>

namespace Matrix {

namespace {

std::uint32_t readU32LE(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8u) |
           (static_cast<std::uint32_t>(p[2]) << 16u) |
           (static_cast<std::uint32_t>(p[3]) << 24u);
}

std::uint64_t readU64LE(const std::uint8_t* p) noexcept {
    return static_cast<std::uint64_t>(readU32LE(p)) |
           (static_cast<std::uint64_t>(readU32LE(p + 4)) << 32u);
}

struct VfsState {
    std::mutex mutex;
    std::vector<AssetPack> packs;
    AssetVFS::FallbackExistsFn fallbackExists = nullptr;
    AssetVFS::FallbackReadFn fallbackRead = nullptr;
};

VfsState& vfsState() {
    static VfsState state;
    return state;
}

} // namespace

AssetId128 AssetId128::fromBytes(const std::uint8_t* data, std::size_t size) noexcept {
    constexpr std::uint64_t kOffset1 = 0xcbf29ce484222325ULL;
    constexpr std::uint64_t kPrime1 = 0x100000001b3ULL;
    constexpr std::uint64_t kOffset2 = 0x84222325cbf29ce4ULL;
    constexpr std::uint64_t kPrime2 = 0x100000001b3ULL;

    std::uint64_t h1 = kOffset1;
    std::uint64_t h2 = kOffset2;
    for (std::size_t i = 0; i < size; ++i) {
        const std::uint64_t b = data[i];
        h1 ^= b;
        h1 *= kPrime1;
        h2 ^= b + (i & 0xffu);
        h2 *= kPrime2;
    }
    return AssetId128{h1, h2};
}

std::string AssetPack::normalizePath(std::string_view path) {
    std::string out;
    out.reserve(path.size());
    for (char ch : path) {
        if (ch == '\\') {
            out.push_back('/');
        } else {
            out.push_back(ch);
        }
    }
    while (out.rfind("./", 0) == 0) {
        out.erase(0, 2);
    }
    while (!out.empty() && out.front() == '/') {
        out.erase(out.begin());
    }
    return out;
}

Result<void> AssetPack::loadFromMemory(const std::uint8_t* bytes, std::size_t sizeBytes) {
    if (bytes == nullptr || sizeBytes < 12 || sizeBytes > kMaxPackBytes) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Invalid .matrixpack buffer");
    }
    if (std::memcmp(bytes, "MXPK", 4) != 0) {
        return Result<void>::err(ErrorCode::IoFailure, "Invalid .matrixpack magic");
    }
    const std::uint32_t version = readU32LE(bytes + 4);
    if (version != kFormatVersion) {
        return Result<void>::err(ErrorCode::NotSupported, "Unsupported .matrixpack version");
    }
    const std::uint32_t count = readU32LE(bytes + 8);

    std::unordered_map<std::string, Entry> parsed;
    parsed.reserve(count);

    std::size_t pos = 12;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (pos + 4 > sizeBytes) {
            return Result<void>::err(ErrorCode::IoFailure, "Truncated .matrixpack entry path length");
        }
        const std::uint32_t pathLen = readU32LE(bytes + pos);
        pos += 4;
        if (pathLen == 0 || pathLen > 4096u || pos + pathLen + 24u > sizeBytes) {
            return Result<void>::err(ErrorCode::IoFailure, "Invalid or truncated .matrixpack entry");
        }
        std::string path(reinterpret_cast<const char*>(bytes + pos), pathLen);
        pos += pathLen;
        if (path.find("..") != std::string::npos) {
            return Result<void>::err(ErrorCode::InvalidArgument, "Unsafe path traversal in .matrixpack");
        }

        // Rust writes u128 as little-endian (low 64 bits first, then high 64 bits).
        const std::uint64_t expectedLow = readU64LE(bytes + pos);
        const std::uint64_t expectedHigh = readU64LE(bytes + pos + 8);
        pos += 16;

        const std::uint64_t dataLen64 = readU64LE(bytes + pos);
        pos += 8;
        if (dataLen64 > sizeBytes - pos) {
            return Result<void>::err(ErrorCode::IoFailure, "Truncated .matrixpack entry payload");
        }
        const std::size_t dataLen = static_cast<std::size_t>(dataLen64);
        const AssetId128 actual = AssetId128::fromBytes(bytes + pos, dataLen);
        if (actual.high != expectedHigh || actual.low != expectedLow) {
            return Result<void>::err(ErrorCode::IoFailure,
                                     "Corrupt .matrixpack entry (hash mismatch): " + path);
        }

        Entry e;
        e.id = actual;
        e.data.assign(bytes + pos, bytes + pos + dataLen);
        pos += dataLen;
        parsed.insert_or_assign(normalizePath(path), std::move(e));
    }

    entries_ = std::move(parsed);
    return Result<void>::ok();
}

Result<void> AssetPack::loadFromFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        return Result<void>::err(ErrorCode::IoFailure, "Failed to open .matrixpack: " + path);
    }
    const std::streamoff sz = in.tellg();
    if (sz <= 0 || static_cast<std::size_t>(sz) > kMaxPackBytes) {
        return Result<void>::err(ErrorCode::IoFailure, "Invalid .matrixpack size: " + path);
    }
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
    in.seekg(0, std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(buf.data()), sz)) {
        return Result<void>::err(ErrorCode::IoFailure, "Failed to read .matrixpack: " + path);
    }
    return loadFromMemory(buf.data(), buf.size());
}

bool AssetPack::contains(const std::string& relativePath) const {
    return entries_.find(normalizePath(relativePath)) != entries_.end();
}

Result<std::vector<std::uint8_t>> AssetPack::readBytes(const std::string& relativePath) const {
    const auto it = entries_.find(normalizePath(relativePath));
    if (it == entries_.end()) {
        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure,
                                                     "Asset not found in pack: " + relativePath);
    }
    return Result<std::vector<std::uint8_t>>::ok(it->second.data);
}

std::vector<std::string> AssetPack::listPaths() const {
    std::vector<std::string> out;
    out.reserve(entries_.size());
    for (const auto& [k, v] : entries_) {
        (void)v;
        out.push_back(k);
    }
    std::sort(out.begin(), out.end());
    return out;
}

Result<void> AssetVFS::mountPackFile(const std::string& packPath) {
    AssetPack pack;
    auto res = pack.loadFromFile(packPath);
    if (!res) {
        FallbackReadFn readHook = nullptr;
        {
            auto& st = vfsState();
            std::lock_guard<std::mutex> lock(st.mutex);
            readHook = st.fallbackRead;
        }
        if (readHook != nullptr) {
            auto memRes = readHook(packPath, AssetPack::kMaxPackBytes);
            if (memRes) {
                res = pack.loadFromMemory(memRes.value().data(), memRes.value().size());
            }
        }
        if (!res) {
            return res;
        }
    }
    auto& st = vfsState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.packs.push_back(std::move(pack));
    return Result<void>::ok();
}

Result<void> AssetVFS::mountPackMemory(const std::uint8_t* bytes, std::size_t sizeBytes) {
    AssetPack pack;
    auto res = pack.loadFromMemory(bytes, sizeBytes);
    if (!res) {
        return res;
    }
    auto& st = vfsState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.packs.push_back(std::move(pack));
    return Result<void>::ok();
}

void AssetVFS::clearMounts() {
    auto& st = vfsState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.packs.clear();
}

void AssetVFS::setFallbackHooks(FallbackExistsFn existsFn, FallbackReadFn readFn) noexcept {
    auto& st = vfsState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.fallbackExists = existsFn;
    st.fallbackRead = readFn;
}

bool AssetVFS::exists(const std::string& path) {
    FallbackExistsFn existsHook = nullptr;
    {
        auto& st = vfsState();
        std::lock_guard<std::mutex> lock(st.mutex);
        existsHook = st.fallbackExists;
        for (auto it = st.packs.rbegin(); it != st.packs.rend(); ++it) {
            if (it->contains(path)) {
                return true;
            }
        }
    }
    std::ifstream in(path, std::ios::binary);
    if (in.is_open()) {
        return true;
    }
    return existsHook != nullptr ? existsHook(path) : false;
}

Result<std::vector<std::uint8_t>> AssetVFS::readFile(const std::string& path, std::size_t maxBytes) {
    FallbackReadFn readHook = nullptr;
    {
        auto& st = vfsState();
        std::lock_guard<std::mutex> lock(st.mutex);
        readHook = st.fallbackRead;
        for (auto it = st.packs.rbegin(); it != st.packs.rend(); ++it) {
            if (it->contains(path)) {
                auto packRes = it->readBytes(path);
                if (packRes && packRes.value().size() <= maxBytes) {
                    return packRes;
                }
            }
        }
    }

    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        if (readHook != nullptr) {
            auto hookRes = readHook(path, maxBytes);
            if (hookRes) {
                return hookRes;
            }
        }
        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure,
                                                     "Failed to open file: " + path);
    }
    const std::streamoff sz = in.tellg();
    if (sz <= 0 || static_cast<std::size_t>(sz) > maxBytes) {
        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure,
                                                     "File empty or exceeds size limit: " + path);
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(sz));
    in.seekg(0, std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(data.data()), sz)) {
        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure,
                                                     "Failed reading file: " + path);
    }
    return Result<std::vector<std::uint8_t>>::ok(std::move(data));
}

std::size_t AssetVFS::mountedPackCount() {
    auto& st = vfsState();
    std::lock_guard<std::mutex> lock(st.mutex);
    return st.packs.size();
}

std::vector<std::string> AssetVFS::listMountedEntries() {
    auto& st = vfsState();
    std::lock_guard<std::mutex> lock(st.mutex);
    std::vector<std::string> out;
    for (const auto& pack : st.packs) {
        auto list = pack.listPaths();
        out.insert(out.end(), list.begin(), list.end());
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

} // namespace Matrix
