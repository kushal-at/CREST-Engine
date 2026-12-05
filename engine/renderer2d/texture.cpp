#include "matrix/renderer2d/texture.hpp"
#include "matrix/core/asset_pack.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>

namespace Matrix {

namespace {

std::uint16_t readU16LE(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8u);
}

std::uint32_t readU32LE(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8u) |
           (static_cast<std::uint32_t>(p[2]) << 16u) |
           (static_cast<std::uint32_t>(p[3]) << 24u);
}

std::int32_t readI32LE(const std::uint8_t* p) noexcept {
    return static_cast<std::int32_t>(readU32LE(p));
}

Result<ImageData> decodeBmp(const std::uint8_t* bytes, std::size_t size) {
    if (size < 54 || bytes[0] != 'B' || bytes[1] != 'M') {
        return Result<ImageData>::err(ErrorCode::IoFailure, "Invalid BMP header");
    }
    const std::uint32_t pixelOffset = readU32LE(bytes + 10);
    const std::uint32_t dibSize = readU32LE(bytes + 14);
    if (dibSize < 40 || size < 14 + dibSize) {
        return Result<ImageData>::err(ErrorCode::IoFailure, "Unsupported BMP DIB header");
    }

    const std::int32_t rawW = readI32LE(bytes + 18);
    const std::int32_t rawH = readI32LE(bytes + 22);
    const std::uint16_t planes = readU16LE(bytes + 26);
    const std::uint16_t bpp = readU16LE(bytes + 28);
    const std::uint32_t compression = readU32LE(bytes + 30);

    if (planes != 1 || (bpp != 24 && bpp != 32) || (compression != 0 && compression != 3)) {
        return Result<ImageData>::err(ErrorCode::NotSupported,
                                      "Only uncompressed 24/32-bit BMP is supported");
    }
    if (rawW <= 0 || rawH == 0) {
        return Result<ImageData>::err(ErrorCode::IoFailure, "Invalid BMP dimensions");
    }
    const std::uint32_t w = static_cast<std::uint32_t>(rawW);
    const bool topDown = rawH < 0;
    const std::int64_t absH = topDown ? -static_cast<std::int64_t>(rawH) : static_cast<std::int64_t>(rawH);
    if (w > ImageLoader::kMaxImageDimension || absH <= 0 ||
        absH > static_cast<std::int64_t>(ImageLoader::kMaxImageDimension)) {
        return Result<ImageData>::err(ErrorCode::InvalidArgument, "BMP exceeds max image dimension");
    }
    const std::uint32_t h = static_cast<std::uint32_t>(absH);

    const std::size_t bytesPerPx = static_cast<std::size_t>(bpp / 8);
    const std::size_t rowStride = ((static_cast<std::size_t>(w) * bytesPerPx + 3u) / 4u) * 4u;
    if (pixelOffset >= size || rowStride == 0u ||
        h > (std::numeric_limits<std::size_t>::max() - static_cast<std::size_t>(pixelOffset)) / rowStride) {
        return Result<ImageData>::err(ErrorCode::IoFailure, "Truncated BMP pixel data");
    }
    const std::size_t needed = static_cast<std::size_t>(pixelOffset) + rowStride * static_cast<std::size_t>(h);
    if (needed > size) {
        return Result<ImageData>::err(ErrorCode::IoFailure, "Truncated BMP pixel data");
    }

    ImageData img;
    img.width = w;
    img.height = h;
    img.rgbaPixels.resize(static_cast<std::size_t>(w) * h * 4u);

    for (std::uint32_t y = 0; y < h; ++y) {
        const std::uint32_t srcY = topDown ? y : (h - 1u - y);
        const std::uint8_t* srcRow = bytes + pixelOffset + static_cast<std::size_t>(srcY) * rowStride;
        std::uint8_t* dstRow = img.rgbaPixels.data() + static_cast<std::size_t>(y) * w * 4u;
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint8_t* px = srcRow + static_cast<std::size_t>(x) * bytesPerPx;
            std::uint8_t* dst = dstRow + static_cast<std::size_t>(x) * 4u;
            dst[0] = px[2]; // R
            dst[1] = px[1]; // G
            dst[2] = px[0]; // B
            dst[3] = (bpp == 32) ? px[3] : 255u;
        }
    }
    return Result<ImageData>::ok(std::move(img));
}

Result<ImageData> decodeTga(const std::uint8_t* bytes, std::size_t size) {
    if (size < 18) {
        return Result<ImageData>::err(ErrorCode::IoFailure, "Truncated TGA header");
    }
    const std::uint8_t idLen = bytes[0];
    const std::uint8_t colorMapType = bytes[1];
    const std::uint8_t imageType = bytes[2];
    const std::uint16_t w = readU16LE(bytes + 12);
    const std::uint16_t h = readU16LE(bytes + 14);
    const std::uint8_t bpp = bytes[16];
    const std::uint8_t descriptor = bytes[17];

    if (colorMapType != 0 || (imageType != 2 && imageType != 10) || (bpp != 24 && bpp != 32)) {
        return Result<ImageData>::err(ErrorCode::NotSupported,
                                      "Only uncompressed/RLE 24/32-bit true-color TGA is supported");
    }
    if (w == 0 || h == 0 || w > ImageLoader::kMaxImageDimension || h > ImageLoader::kMaxImageDimension) {
        return Result<ImageData>::err(ErrorCode::InvalidArgument, "Invalid TGA dimensions");
    }

    const std::size_t headerTotal = 18u + static_cast<std::size_t>(idLen);
    if (headerTotal > size) {
        return Result<ImageData>::err(ErrorCode::IoFailure, "Truncated TGA image ID");
    }

    const std::size_t pxBytes = static_cast<std::size_t>(bpp / 8);
    const std::size_t totalPixels = static_cast<std::size_t>(w) * h;
    ImageData img;
    img.width = w;
    img.height = h;
    img.rgbaPixels.resize(totalPixels * 4u);

    const bool topOrigin = (descriptor & 0x20u) != 0;
    std::size_t pos = headerTotal;

    auto writePixel = [&](std::size_t linearIndex, const std::uint8_t* bgra) {
        const std::size_t row = linearIndex / w;
        const std::size_t col = linearIndex % w;
        const std::size_t dstRow = topOrigin ? row : (h - 1u - row);
        std::uint8_t* dst = img.rgbaPixels.data() + (dstRow * w + col) * 4u;
        dst[0] = bgra[2];
        dst[1] = bgra[1];
        dst[2] = bgra[0];
        dst[3] = (bpp == 32) ? bgra[3] : 255u;
    };

    if (imageType == 2) {
        if (pos + totalPixels * pxBytes > size) {
            return Result<ImageData>::err(ErrorCode::IoFailure, "Truncated uncompressed TGA data");
        }
        for (std::size_t i = 0; i < totalPixels; ++i) {
            writePixel(i, bytes + pos);
            pos += pxBytes;
        }
    } else {
        std::size_t idx = 0;
        while (idx < totalPixels) {
            if (pos >= size) {
                return Result<ImageData>::err(ErrorCode::IoFailure, "Truncated RLE TGA packet");
            }
            const std::uint8_t pkt = bytes[pos++];
            const std::size_t count = static_cast<std::size_t>(pkt & 0x7Fu) + 1u;
            if (idx + count > totalPixels) {
                return Result<ImageData>::err(ErrorCode::IoFailure, "Corrupt RLE TGA packet length");
            }
            if ((pkt & 0x80u) != 0) {
                if (pos + pxBytes > size) {
                    return Result<ImageData>::err(ErrorCode::IoFailure, "Truncated RLE TGA color");
                }
                const std::uint8_t* px = bytes + pos;
                pos += pxBytes;
                for (std::size_t c = 0; c < count; ++c) {
                    writePixel(idx++, px);
                }
            } else {
                if (pos + count * pxBytes > size) {
                    return Result<ImageData>::err(ErrorCode::IoFailure, "Truncated RLE TGA raw run");
                }
                for (std::size_t c = 0; c < count; ++c) {
                    writePixel(idx++, bytes + pos);
                    pos += pxBytes;
                }
            }
        }
    }
    return Result<ImageData>::ok(std::move(img));
}

std::uint32_t readU32BE(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24u) |
           (static_cast<std::uint32_t>(p[1]) << 16u) |
           (static_cast<std::uint32_t>(p[2]) << 8u) |
           static_cast<std::uint32_t>(p[3]);
}

void writeU32BE(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xffu));
    out.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xffu));
    out.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xffu));
    out.push_back(static_cast<std::uint8_t>(v & 0xffu));
}

std::uint32_t crc32Update(std::uint32_t crc, const std::uint8_t* data, std::size_t len) noexcept {
    std::uint32_t c = crc ^ 0xffffffffu;
    for (std::size_t i = 0; i < len; ++i) {
        c ^= data[i];
        for (int b = 0; b < 8; ++b) {
            c = (c & 1u) ? (0xedb88320u ^ (c >> 1u)) : (c >> 1u);
        }
    }
    return c ^ 0xffffffffu;
}

std::uint32_t adler32(const std::uint8_t* data, std::size_t len) noexcept {
    std::uint32_t s1 = 1u;
    std::uint32_t s2 = 0u;
    constexpr std::uint32_t kMod = 65521u;
    for (std::size_t i = 0; i < len; ++i) {
        s1 = (s1 + data[i]) % kMod;
        s2 = (s2 + s1) % kMod;
    }
    return (s2 << 16u) | s1;
}

class BitReaderLSB {
public:
    BitReaderLSB(const std::uint8_t* data, std::size_t size) noexcept : data_(data), size_(size) {}

    bool ensure(std::uint32_t bits) noexcept {
        while (bitCount_ < bits) {
            if (bytePos_ >= size_) {
                return false;
            }
            bitBuf_ |= static_cast<std::uint64_t>(data_[bytePos_++]) << bitCount_;
            bitCount_ += 8u;
        }
        return true;
    }

    bool readBits(std::uint32_t count, std::uint32_t& out) noexcept {
        if (count == 0u) {
            out = 0u;
            return true;
        }
        if (!ensure(count)) {
            return false;
        }
        out = static_cast<std::uint32_t>(bitBuf_ & ((1ULL << count) - 1ULL));
        bitBuf_ >>= count;
        bitCount_ -= count;
        return true;
    }

    void alignToByte() noexcept {
        const std::uint32_t drop = bitCount_ & 7u;
        bitBuf_ >>= drop;
        bitCount_ -= drop;
    }

    bool readAlignedBytes(std::uint8_t* dst, std::size_t len) noexcept {
        alignToByte();
        while (bitCount_ >= 8u && len > 0u) {
            *dst++ = static_cast<std::uint8_t>(bitBuf_ & 0xffu);
            bitBuf_ >>= 8u;
            bitCount_ -= 8u;
            --len;
        }
        if (len > size_ - bytePos_) {
            return false;
        }
        if (len > 0u) {
            std::memcpy(dst, data_ + bytePos_, len);
            bytePos_ += len;
        }
        return true;
    }

private:
    const std::uint8_t* data_ = nullptr;
    std::size_t size_ = 0;
    std::size_t bytePos_ = 0;
    std::uint64_t bitBuf_ = 0;
    std::uint32_t bitCount_ = 0;
};

struct HuffmanTree {
    static constexpr std::uint32_t kMaxBits = 15u;
    std::array<std::uint16_t, kMaxBits + 1u> counts{};
    std::array<std::uint16_t, kMaxBits + 1u> firstCode{};
    std::array<std::uint16_t, kMaxBits + 1u> firstSym{};
    std::vector<std::uint16_t> symbols;

    bool build(const std::uint8_t* lengths, std::size_t count) {
        counts.fill(0);
        for (std::size_t i = 0; i < count; ++i) {
            if (lengths[i] > kMaxBits) {
                return false;
            }
            if (lengths[i] > 0u) {
                ++counts[lengths[i]];
            }
        }
        std::uint32_t left = 1u;
        for (std::uint32_t len = 1u; len <= kMaxBits; ++len) {
            left <<= 1u;
            if (counts[len] > left) {
                return false;
            }
            left -= counts[len];
        }

        std::array<std::uint16_t, kMaxBits + 1u> offsets{};
        std::uint32_t code = 0u;
        std::uint32_t symOffset = 0u;
        for (std::uint32_t len = 1u; len <= kMaxBits; ++len) {
            code = (code + counts[len - 1u]) << 1u;
            firstCode[len] = static_cast<std::uint16_t>(code);
            firstSym[len] = static_cast<std::uint16_t>(symOffset);
            offsets[len] = static_cast<std::uint16_t>(symOffset);
            symOffset += counts[len];
        }
        symbols.resize(symOffset);
        for (std::size_t i = 0; i < count; ++i) {
            if (lengths[i] != 0u) {
                symbols[offsets[lengths[i]]++] = static_cast<std::uint16_t>(i);
            }
        }
        return true;
    }

    bool decode(BitReaderLSB& br, std::uint16_t& outSym) const noexcept {
        std::uint32_t code = 0u;
        for (std::uint32_t len = 1u; len <= kMaxBits; ++len) {
            std::uint32_t bit = 0u;
            if (!br.readBits(1u, bit)) {
                return false;
            }
            code = (code << 1u) | bit;
            const std::uint32_t count = counts[len];
            if (code >= firstCode[len] && (code - firstCode[len]) < count) {
                outSym = symbols[firstSym[len] + (code - firstCode[len])];
                return true;
            }
        }
        return false;
    }
};

Result<std::vector<std::uint8_t>> inflateZlib(const std::uint8_t* src,
                                              std::size_t srcSize,
                                              std::size_t maxOutBytes) {
    if (src == nullptr || srcSize < 6u) {
        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Truncated zlib stream");
    }
    const std::uint8_t cmf = src[0];
    const std::uint8_t flg = src[1];
    if ((cmf & 0x0fu) != 8u || ((static_cast<std::uint32_t>(cmf) * 256u + flg) % 31u) != 0u) {
        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Invalid zlib header");
    }
    if ((flg & 0x20u) != 0u) {
        return Result<std::vector<std::uint8_t>>::err(ErrorCode::NotSupported, "Preset zlib dictionary unsupported");
    }

    BitReaderLSB br(src + 2, srcSize - 2);
    std::vector<std::uint8_t> out;

    static constexpr std::array<std::uint16_t, 29> kLenBase = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static constexpr std::array<std::uint8_t, 29> kLenExtra = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static constexpr std::array<std::uint16_t, 30> kDistBase = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    static constexpr std::array<std::uint8_t, 30> kDistExtra = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };
    static constexpr std::array<std::uint8_t, 19> kCodeOrder = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };

    bool bfinal = false;
    while (!bfinal) {
        std::uint32_t bf = 0u;
        std::uint32_t btype = 0u;
        if (!br.readBits(1u, bf) || !br.readBits(2u, btype)) {
            return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Truncated DEFLATE block");
        }
        bfinal = (bf != 0u);

        if (btype == 0u) {
            std::uint8_t hdr[4]{};
            if (!br.readAlignedBytes(hdr, 4u)) {
                return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Truncated uncompressed DEFLATE header");
            }
            const std::uint16_t len = readU16LE(hdr);
            const std::uint16_t nlen = readU16LE(hdr + 2);
            if (static_cast<std::uint16_t>(len ^ 0xffffu) != nlen) {
                return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Corrupt uncompressed DEFLATE length");
            }
            if (out.size() + len > maxOutBytes) {
                return Result<std::vector<std::uint8_t>>::err(ErrorCode::InvalidArgument, "PNG decompressed output exceeds limit");
            }
            const std::size_t prev = out.size();
            out.resize(prev + len);
            if (len > 0u && !br.readAlignedBytes(out.data() + prev, len)) {
                return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Truncated uncompressed DEFLATE payload");
            }
        } else if (btype == 1u || btype == 2u) {
            HuffmanTree litTree;
            HuffmanTree distTree;
            if (btype == 1u) {
                std::array<std::uint8_t, 288> litLens{};
                for (std::size_t i = 0; i <= 143; ++i) litLens[i] = 8u;
                for (std::size_t i = 144; i <= 255; ++i) litLens[i] = 9u;
                for (std::size_t i = 256; i <= 279; ++i) litLens[i] = 7u;
                for (std::size_t i = 280; i <= 287; ++i) litLens[i] = 8u;
                std::array<std::uint8_t, 32> distLens{};
                distLens.fill(5u);
                if (!litTree.build(litLens.data(), litLens.size()) ||
                    !distTree.build(distLens.data(), distLens.size())) {
                    return Result<std::vector<std::uint8_t>>::err(ErrorCode::InternalError, "Fixed Huffman build failed");
                }
            } else {
                std::uint32_t hlit = 0u, hdist = 0u, hclen = 0u;
                if (!br.readBits(5u, hlit) || !br.readBits(5u, hdist) || !br.readBits(4u, hclen)) {
                    return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Truncated dynamic Huffman header");
                }
                const std::size_t numLit = static_cast<std::size_t>(hlit) + 257u;
                const std::size_t numDist = static_cast<std::size_t>(hdist) + 1u;
                const std::size_t numCode = static_cast<std::size_t>(hclen) + 4u;
                if (numLit > 286u || numDist > 30u) {
                    return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Invalid dynamic Huffman counts");
                }

                std::array<std::uint8_t, 19> codeLens{};
                for (std::size_t i = 0; i < numCode; ++i) {
                    std::uint32_t v = 0u;
                    if (!br.readBits(3u, v)) {
                        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Truncated code-length table");
                    }
                    codeLens[kCodeOrder[i]] = static_cast<std::uint8_t>(v);
                }
                HuffmanTree codeTree;
                if (!codeTree.build(codeLens.data(), codeLens.size())) {
                    return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Invalid dynamic code tree");
                }

                std::vector<std::uint8_t> combined(numLit + numDist, 0u);
                std::size_t idx = 0u;
                while (idx < combined.size()) {
                    std::uint16_t sym = 0u;
                    if (!codeTree.decode(br, sym)) {
                        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Corrupt dynamic Huffman code");
                    }
                    if (sym < 16u) {
                        combined[idx++] = static_cast<std::uint8_t>(sym);
                    } else {
                        std::uint32_t rep = 0u;
                        std::uint8_t fill = 0u;
                        if (sym == 16u) {
                            if (idx == 0u || !br.readBits(2u, rep)) {
                                return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Invalid repeat symbol");
                            }
                            rep += 3u;
                            fill = combined[idx - 1u];
                        } else if (sym == 17u) {
                            if (!br.readBits(3u, rep)) {
                                return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Invalid zero repeat");
                            }
                            rep += 3u;
                        } else {
                            if (!br.readBits(7u, rep)) {
                                return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Invalid long zero repeat");
                            }
                            rep += 11u;
                        }
                        if (idx + rep > combined.size()) {
                            return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Huffman length run overflow");
                        }
                        for (std::uint32_t r = 0u; r < rep; ++r) {
                            combined[idx++] = fill;
                        }
                    }
                }
                if (!litTree.build(combined.data(), numLit) ||
                    !distTree.build(combined.data() + numLit, numDist)) {
                    return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Invalid literal/distance Huffman tree");
                }
            }

            while (true) {
                std::uint16_t sym = 0u;
                if (!litTree.decode(br, sym)) {
                    return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Truncated DEFLATE symbol");
                }
                if (sym < 256u) {
                    if (out.size() >= maxOutBytes) {
                        return Result<std::vector<std::uint8_t>>::err(ErrorCode::InvalidArgument, "PNG decompressed output exceeds limit");
                    }
                    out.push_back(static_cast<std::uint8_t>(sym));
                } else if (sym == 256u) {
                    break;
                } else {
                    const std::size_t lenIdx = static_cast<std::size_t>(sym - 257u);
                    if (lenIdx >= kLenBase.size()) {
                        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Invalid DEFLATE length code");
                    }
                    std::uint32_t extra = 0u;
                    if (!br.readBits(kLenExtra[lenIdx], extra)) {
                        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Truncated DEFLATE length extra");
                    }
                    const std::size_t matchLen = static_cast<std::size_t>(kLenBase[lenIdx]) + extra;

                    std::uint16_t distSym = 0u;
                    if (!distTree.decode(br, distSym) || distSym >= kDistBase.size()) {
                        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Invalid DEFLATE distance code");
                    }
                    std::uint32_t distExtra = 0u;
                    if (!br.readBits(kDistExtra[distSym], distExtra)) {
                        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Truncated DEFLATE distance extra");
                    }
                    const std::size_t dist = static_cast<std::size_t>(kDistBase[distSym]) + distExtra;
                    if (dist == 0u || dist > out.size() || out.size() + matchLen > maxOutBytes) {
                        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Invalid DEFLATE back-reference");
                    }
                    for (std::size_t m = 0u; m < matchLen; ++m) {
                        const std::uint8_t b = out[out.size() - dist];
                        out.push_back(b);
                    }
                }
            }
        } else {
            return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure, "Reserved DEFLATE block type");
        }
    }
    return Result<std::vector<std::uint8_t>>::ok(std::move(out));
}

std::uint8_t paethPredictor(int a, int b, int c) noexcept {
    const int p = a + b - c;
    const int pa = std::abs(p - a);
    const int pb = std::abs(p - b);
    const int pc = std::abs(p - c);
    if (pa <= pb && pa <= pc) return static_cast<std::uint8_t>(a);
    if (pb <= pc) return static_cast<std::uint8_t>(b);
    return static_cast<std::uint8_t>(c);
}

Result<ImageData> decodePng(const std::uint8_t* bytes, std::size_t size) {
    static constexpr std::uint8_t kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (size < 33u || std::memcmp(bytes, kSig, 8u) != 0) {
        return Result<ImageData>::err(ErrorCode::IoFailure, "Invalid PNG signature");
    }

    std::uint32_t w = 0u;
    std::uint32_t h = 0u;
    std::uint8_t bitDepth = 0u;
    std::uint8_t colorType = 0u;
    std::uint8_t compression = 0u;
    std::uint8_t filterMethod = 0u;
    std::uint8_t interlace = 0u;
    bool seenIhdr = false;
    bool seenIend = false;

    std::vector<std::uint8_t> palette;
    std::vector<std::uint8_t> trns;
    std::vector<std::uint8_t> idat;

    std::size_t pos = 8u;
    while (pos + 12u <= size) {
        const std::uint32_t chunkLen = readU32BE(bytes + pos);
        const std::uint8_t* chunkType = bytes + pos + 4u;
        pos += 8u;
        if (chunkLen > size - pos - 4u) {
            return Result<ImageData>::err(ErrorCode::IoFailure, "Truncated PNG chunk");
        }
        const std::uint8_t* chunkData = bytes + pos;

        if (std::memcmp(chunkType, "IHDR", 4) == 0) {
            if (chunkLen != 13u || seenIhdr) {
                return Result<ImageData>::err(ErrorCode::IoFailure, "Invalid PNG IHDR chunk");
            }
            w = readU32BE(chunkData);
            h = readU32BE(chunkData + 4);
            bitDepth = chunkData[8];
            colorType = chunkData[9];
            compression = chunkData[10];
            filterMethod = chunkData[11];
            interlace = chunkData[12];
            seenIhdr = true;
        } else if (std::memcmp(chunkType, "PLTE", 4) == 0) {
            if ((chunkLen % 3u) != 0u || chunkLen > 768u) {
                return Result<ImageData>::err(ErrorCode::IoFailure, "Invalid PNG PLTE chunk");
            }
            palette.assign(chunkData, chunkData + chunkLen);
        } else if (std::memcmp(chunkType, "tRNS", 4) == 0) {
            trns.assign(chunkData, chunkData + chunkLen);
        } else if (std::memcmp(chunkType, "IDAT", 4) == 0) {
            if (idat.size() + chunkLen > 128u * 1024u * 1024u) {
                return Result<ImageData>::err(ErrorCode::InvalidArgument, "PNG IDAT exceeds size limit");
            }
            idat.insert(idat.end(), chunkData, chunkData + chunkLen);
        } else if (std::memcmp(chunkType, "IEND", 4) == 0) {
            seenIend = true;
            pos += chunkLen + 4u;
            break;
        }
        pos += chunkLen + 4u;
    }

    if (!seenIhdr || !seenIend || idat.empty() || w == 0u || h == 0u ||
        w > ImageLoader::kMaxImageDimension || h > ImageLoader::kMaxImageDimension ||
        compression != 0u || filterMethod != 0u || interlace > 1u) {
        return Result<ImageData>::err(ErrorCode::IoFailure, "Unsupported or corrupt PNG IHDR");
    }

    std::uint32_t channels = 0u;
    bool validDepth = false;
    switch (colorType) {
    case 0:
        channels = 1u;
        validDepth = (bitDepth == 1u || bitDepth == 2u || bitDepth == 4u || bitDepth == 8u || bitDepth == 16u);
        break;
    case 2:
        channels = 3u;
        validDepth = (bitDepth == 8u || bitDepth == 16u);
        break;
    case 3:
        channels = 1u;
        validDepth = (bitDepth == 1u || bitDepth == 2u || bitDepth == 4u || bitDepth == 8u) && !palette.empty();
        break;
    case 4:
        channels = 2u;
        validDepth = (bitDepth == 8u || bitDepth == 16u);
        break;
    case 6:
        channels = 4u;
        validDepth = (bitDepth == 8u || bitDepth == 16u);
        break;
    default:
        break;
    }
    if (!validDepth) {
        return Result<ImageData>::err(ErrorCode::NotSupported, "Unsupported PNG color/bit depth");
    }

    static constexpr std::uint32_t kAdam7[7][4] = {
        {0, 0, 8, 8},
        {4, 0, 8, 8},
        {0, 4, 4, 8},
        {2, 0, 4, 4},
        {0, 2, 2, 4},
        {1, 0, 2, 2},
        {0, 1, 1, 2},
    };
    const std::size_t bitsPerPixel = static_cast<std::size_t>(channels) * bitDepth;
    std::size_t exactRawBytes = 0u;
    auto accumulatePass = [&](std::uint32_t x0, std::uint32_t y0, std::uint32_t xStep, std::uint32_t yStep) {
        if (x0 >= w || y0 >= h) return;
        const std::uint32_t passW = (w - x0 + xStep - 1u) / xStep;
        const std::uint32_t passH = (h - y0 + yStep - 1u) / yStep;
        const std::size_t scanBytes = (static_cast<std::size_t>(passW) * bitsPerPixel + 7u) / 8u;
        exactRawBytes += static_cast<std::size_t>(passH) * (1u + scanBytes);
    };
    if (interlace == 0u) {
        accumulatePass(0u, 0u, 1u, 1u);
    } else {
        for (const auto& p : kAdam7) {
            accumulatePass(p[0], p[1], p[2], p[3]);
        }
    }
    const std::size_t maxRawBytes = exactRawBytes + 1024u;
    auto inflatedRes = inflateZlib(idat.data(), idat.size(), std::max<std::size_t>(maxRawBytes, 64u * 1024u));
    if (!inflatedRes) {
        return Result<ImageData>::err(inflatedRes.error());
    }
    const std::vector<std::uint8_t>& raw = inflatedRes.value();

    ImageData img;
    img.width = w;
    img.height = h;
    img.rgbaPixels.resize(static_cast<std::size_t>(w) * h * 4u, 255u);

    const std::size_t filterBpp = std::max<std::size_t>(1u, bitsPerPixel / 8u);
    std::size_t rawPos = 0u;

    auto decodePass = [&](std::uint32_t x0, std::uint32_t y0, std::uint32_t xStep, std::uint32_t yStep) -> Result<void> {
        if (x0 >= w || y0 >= h) {
            return Result<void>::ok();
        }
        const std::uint32_t passW = (w - x0 + xStep - 1u) / xStep;
        const std::uint32_t passH = (h - y0 + yStep - 1u) / yStep;
        const std::size_t scanBytes = (static_cast<std::size_t>(passW) * bitsPerPixel + 7u) / 8u;
        std::vector<std::uint8_t> prevRow(scanBytes, 0u);
        std::vector<std::uint8_t> curRow(scanBytes, 0u);

        for (std::uint32_t py = 0u; py < passH; ++py) {
            if (rawPos + 1u + scanBytes > raw.size()) {
                return Result<void>::err(ErrorCode::IoFailure, "Truncated PNG scanline");
            }
            const std::uint8_t filterType = raw[rawPos++];
            const std::uint8_t* src = raw.data() + rawPos;
            rawPos += scanBytes;

            for (std::size_t i = 0u; i < scanBytes; ++i) {
                const int a = (i >= filterBpp) ? curRow[i - filterBpp] : 0;
                const int b = prevRow[i];
                const int c = (i >= filterBpp) ? prevRow[i - filterBpp] : 0;
                int val = src[i];
                switch (filterType) {
                case 0: break;
                case 1: val = (val + a) & 0xff; break;
                case 2: val = (val + b) & 0xff; break;
                case 3: val = (val + ((a + b) >> 1)) & 0xff; break;
                case 4: val = (val + paethPredictor(a, b, c)) & 0xff; break;
                default:
                    return Result<void>::err(ErrorCode::IoFailure, "Invalid PNG scanline filter");
                }
                curRow[i] = static_cast<std::uint8_t>(val);
            }

            const std::uint32_t outY = y0 + py * yStep;
            for (std::uint32_t px = 0u; px < passW; ++px) {
                const std::uint32_t outX = x0 + px * xStep;
                std::uint8_t* dst = img.rgbaPixels.data() + (static_cast<std::size_t>(outY) * w + outX) * 4u;

                auto readRawSample = [&](std::uint32_t chIdx) -> std::uint16_t {
                    if (bitDepth == 8u) {
                        return curRow[static_cast<std::size_t>(px) * channels + chIdx];
                    }
                    if (bitDepth == 16u) {
                        const std::size_t off = (static_cast<std::size_t>(px) * channels + chIdx) * 2u;
                        return static_cast<std::uint16_t>((static_cast<std::uint16_t>(curRow[off]) << 8u) |
                                                          curRow[off + 1u]);
                    }
                    const std::size_t bitOff = static_cast<std::size_t>(px) * bitDepth;
                    const std::uint8_t byteVal = curRow[bitOff >> 3u];
                    const std::uint32_t shift = 8u - bitDepth - static_cast<std::uint32_t>(bitOff & 7u);
                    const std::uint32_t mask = (1u << bitDepth) - 1u;
                    return static_cast<std::uint16_t>((byteVal >> shift) & mask);
                };

                auto readSample8 = [&](std::uint32_t chIdx) -> std::uint8_t {
                    const std::uint16_t rawVal = readRawSample(chIdx);
                    if (bitDepth == 8u) {
                        return static_cast<std::uint8_t>(rawVal);
                    }
                    if (bitDepth == 16u) {
                        return static_cast<std::uint8_t>(rawVal >> 8u);
                    }
                    const std::uint32_t mask = (1u << bitDepth) - 1u;
                    return (colorType == 3u) ? static_cast<std::uint8_t>(rawVal)
                                             : static_cast<std::uint8_t>((static_cast<std::uint32_t>(rawVal) * 255u) / mask);
                };

                if (colorType == 0u) {
                    const std::uint16_t rawG = readRawSample(0u);
                    const std::uint8_t g = readSample8(0u);
                    dst[0] = g;
                    dst[1] = g;
                    dst[2] = g;
                    const std::uint16_t trnsVal = (trns.size() >= 2u)
                        ? static_cast<std::uint16_t>((static_cast<std::uint16_t>(trns[0]) << 8u) | trns[1])
                        : 0u;
                    dst[3] = (trns.size() >= 2u && rawG == trnsVal) ? 0u : 255u;
                } else if (colorType == 2u) {
                    const std::uint16_t rRaw = readRawSample(0u);
                    const std::uint16_t gRaw = readRawSample(1u);
                    const std::uint16_t bRaw = readRawSample(2u);
                    dst[0] = readSample8(0u);
                    dst[1] = readSample8(1u);
                    dst[2] = readSample8(2u);
                    bool trans = false;
                    if (trns.size() >= 6u) {
                        const std::uint16_t tr = static_cast<std::uint16_t>((static_cast<std::uint16_t>(trns[0]) << 8u) | trns[1]);
                        const std::uint16_t tg = static_cast<std::uint16_t>((static_cast<std::uint16_t>(trns[2]) << 8u) | trns[3]);
                        const std::uint16_t tb = static_cast<std::uint16_t>((static_cast<std::uint16_t>(trns[4]) << 8u) | trns[5]);
                        trans = (rRaw == tr && gRaw == tg && bRaw == tb);
                    }
                    dst[3] = trans ? 0u : 255u;
                } else if (colorType == 3u) {
                    const std::size_t idx = readSample8(0u);
                    if (idx * 3u + 2u >= palette.size()) {
                        return Result<void>::err(ErrorCode::IoFailure, "PNG palette index out of range");
                    }
                    dst[0] = palette[idx * 3u + 0u];
                    dst[1] = palette[idx * 3u + 1u];
                    dst[2] = palette[idx * 3u + 2u];
                    dst[3] = (idx < trns.size()) ? trns[idx] : 255u;
                } else if (colorType == 4u) {
                    const std::uint8_t g = readSample8(0u);
                    dst[0] = g;
                    dst[1] = g;
                    dst[2] = g;
                    dst[3] = readSample8(1u);
                } else {
                    dst[0] = readSample8(0u);
                    dst[1] = readSample8(1u);
                    dst[2] = readSample8(2u);
                    dst[3] = readSample8(3u);
                }
            }
            std::swap(prevRow, curRow);
        }
        return Result<void>::ok();
    };

    if (interlace == 0u) {
        auto res = decodePass(0u, 0u, 1u, 1u);
        if (!res) {
            return Result<ImageData>::err(res.error());
        }
    } else {
        for (const auto& p : kAdam7) {
            auto res = decodePass(p[0], p[1], p[2], p[3]);
            if (!res) {
                return Result<ImageData>::err(res.error());
            }
        }
    }
    return Result<ImageData>::ok(std::move(img));
}

} // namespace

Result<ImageData> ImageLoader::loadFromMemory(const std::uint8_t* bytes, std::size_t sizeBytes) {
    if (bytes == nullptr || sizeBytes < 18u) {
        return Result<ImageData>::err(ErrorCode::InvalidArgument, "Empty or invalid image buffer");
    }
    static constexpr std::uint8_t kPngSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (sizeBytes >= 33u && std::memcmp(bytes, kPngSig, 8u) == 0) {
        return decodePng(bytes, sizeBytes);
    }
    if (bytes[0] == 'B' && bytes[1] == 'M') {
        return decodeBmp(bytes, sizeBytes);
    }
    return decodeTga(bytes, sizeBytes);
}

Result<ImageData> ImageLoader::loadFromFile(const std::string& path) {
    constexpr std::size_t kMaxFileBytes = 128u * 1024u * 1024u; // 128 MiB cap
    auto fileRes = AssetVFS::readFile(path, kMaxFileBytes);
    if (!fileRes) {
        return Result<ImageData>::err(fileRes.error());
    }
    const auto& data = fileRes.value();
    return loadFromMemory(data.data(), data.size());
}

Result<std::vector<std::uint8_t>> ImageLoader::encodePng(const ImageData& image) {
    if (image.width == 0u || image.height == 0u ||
        image.width > kMaxImageDimension || image.height > kMaxImageDimension ||
        image.rgbaPixels.size() != static_cast<std::size_t>(image.width) * image.height * 4u) {
        return Result<std::vector<std::uint8_t>>::err(ErrorCode::InvalidArgument, "Invalid ImageData for PNG encode");
    }

    const std::size_t rowBytes = static_cast<std::size_t>(image.width) * 4u;
    std::vector<std::uint8_t> raw;
    raw.reserve(static_cast<std::size_t>(image.height) * (rowBytes + 1u));
    for (std::uint32_t y = 0u; y < image.height; ++y) {
        raw.push_back(0u); // Filter None
        const std::uint8_t* row = image.rgbaPixels.data() + static_cast<std::size_t>(y) * rowBytes;
        raw.insert(raw.end(), row, row + rowBytes);
    }

    // Stored zlib stream (RFC 1950 + stored DEFLATE blocks)
    std::vector<std::uint8_t> zlibStream;
    zlibStream.push_back(0x78u);
    zlibStream.push_back(0x01u);
    std::size_t offset = 0u;
    while (offset < raw.size() || offset == 0u) {
        const std::size_t chunk = std::min<std::size_t>(65535u, raw.size() - offset);
        const bool isLast = (offset + chunk) >= raw.size();
        zlibStream.push_back(isLast ? 0x01u : 0x00u);
        const std::uint16_t len = static_cast<std::uint16_t>(chunk);
        const std::uint16_t nlen = static_cast<std::uint16_t>(~len);
        zlibStream.push_back(static_cast<std::uint8_t>(len & 0xffu));
        zlibStream.push_back(static_cast<std::uint8_t>((len >> 8u) & 0xffu));
        zlibStream.push_back(static_cast<std::uint8_t>(nlen & 0xffu));
        zlibStream.push_back(static_cast<std::uint8_t>((nlen >> 8u) & 0xffu));
        if (chunk > 0u) {
            zlibStream.insert(zlibStream.end(), raw.data() + offset, raw.data() + offset + chunk);
        }
        offset += chunk;
        if (isLast) {
            break;
        }
    }
    writeU32BE(zlibStream, adler32(raw.data(), raw.size()));

    std::vector<std::uint8_t> out = {137, 80, 78, 71, 13, 10, 26, 10};
    auto appendChunk = [&](const char type[4], const std::uint8_t* data, std::size_t len) {
        writeU32BE(out, static_cast<std::uint32_t>(len));
        const std::size_t crcStart = out.size();
        out.insert(out.end(), reinterpret_cast<const std::uint8_t*>(type),
                   reinterpret_cast<const std::uint8_t*>(type) + 4u);
        if (len > 0u) {
            out.insert(out.end(), data, data + len);
        }
        const std::uint32_t crc = crc32Update(0u, out.data() + crcStart, out.size() - crcStart);
        writeU32BE(out, crc);
    };

    std::vector<std::uint8_t> ihdr;
    writeU32BE(ihdr, image.width);
    writeU32BE(ihdr, image.height);
    ihdr.push_back(8u); // bit depth
    ihdr.push_back(6u); // RGBA
    ihdr.push_back(0u); // compression
    ihdr.push_back(0u); // filter
    ihdr.push_back(0u); // interlace
    appendChunk("IHDR", ihdr.data(), ihdr.size());
    appendChunk("IDAT", zlibStream.data(), zlibStream.size());
    appendChunk("IEND", nullptr, 0u);
    return Result<std::vector<std::uint8_t>>::ok(std::move(out));
}

void TextureAtlas::addRegion(std::string name,
                             std::uint32_t pixelX,
                             std::uint32_t pixelY,
                             std::uint32_t pixelW,
                             std::uint32_t pixelH) {
    const float texW = static_cast<float>(std::max(1u, texture_.width));
    const float texH = static_cast<float>(std::max(1u, texture_.height));
    SubTexture sub;
    sub.texture = texture_;
    sub.pixelWidth = pixelW;
    sub.pixelHeight = pixelH;
    sub.uv = RectF{
        static_cast<float>(pixelX) / texW,
        static_cast<float>(pixelY) / texH,
        static_cast<float>(pixelW) / texW,
        static_cast<float>(pixelH) / texH,
    };
    regions_.insert_or_assign(std::move(name), sub);
}

SubTexture TextureAtlas::getRegion(const std::string& name) const {
    const auto it = regions_.find(name);
    if (it != regions_.end()) {
        return it->second;
    }
    return SubTexture{texture_, RectF{0.0f, 0.0f, 1.0f, 1.0f}, texture_.width, texture_.height};
}

SubTexture TextureAtlas::gridCell(std::uint32_t col,
                                  std::uint32_t row,
                                  std::uint32_t cellWidth,
                                  std::uint32_t cellHeight) const noexcept {
    const float texW = static_cast<float>(std::max(1u, texture_.width));
    const float texH = static_cast<float>(std::max(1u, texture_.height));
    return SubTexture{
        texture_,
        RectF{
            static_cast<float>(col * cellWidth) / texW,
            static_cast<float>(row * cellHeight) / texH,
            static_cast<float>(cellWidth) / texW,
            static_cast<float>(cellHeight) / texH,
        },
        cellWidth,
        cellHeight,
    };
}

} // namespace Matrix
