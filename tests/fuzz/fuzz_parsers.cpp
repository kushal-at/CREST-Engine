#include "test_harness.hpp"

#if defined(MATRIX_HAS_NETWORKING)
#include "matrix/networking/networking.hpp"
#endif
#include "matrix/renderer2d/texture.hpp"
#include "matrix/scene/scene.hpp"
#include "matrix/tilemap/tilemap.hpp"

#include <cstdint>
#include <vector>

MATRIX_TEST(fuzz_corrupt_inputs_never_crash) {
    std::uint64_t rng = 0xdeadbeefcafebabeULL;
    auto nextByte = [&]() -> std::uint8_t {
        rng ^= rng >> 12u;
        rng ^= rng << 25u;
        rng ^= rng >> 27u;
        return static_cast<std::uint8_t>((rng * 0x2545F4914F6CDD1DULL) >> 56u);
    };

    for (int iter = 0; iter < 500; ++iter) {
        const std::size_t len = static_cast<std::size_t>(iter % 128);
        std::vector<std::uint8_t> junk(len);
        for (auto& b : junk) {
            b = nextByte();
        }

        // Seed valid container magic headers on half of iterations to hit deeper parser branches
        if ((iter & 1) == 0 && junk.size() >= 4u) {
            if (iter % 6 == 0) {
                junk[0] = 'B';
                junk[1] = 'M';
            } else if (iter % 6 == 2) {
                junk[0] = 'M';
                junk[1] = 'S';
                junk[2] = 'C';
                junk[3] = 'N';
            }
#if defined(MATRIX_HAS_NETWORKING)
            else if (junk.size() >= 20u) {
                const std::uint32_t magic = Matrix::Networking::kPacketMagic;
                junk[0] = static_cast<std::uint8_t>(magic & 0xFFu);
                junk[1] = static_cast<std::uint8_t>((magic >> 8u) & 0xFFu);
                junk[2] = static_cast<std::uint8_t>((magic >> 16u) & 0xFFu);
                junk[3] = static_cast<std::uint8_t>((magic >> 24u) & 0xFFu);
            }
#endif
        }

        // ImageLoader BMP/TGA parser
        (void)Matrix::ImageLoader::loadFromMemory(junk.data(), junk.size());

        // Binary & text scene parsers
        Matrix::Scene sc("Fuzz");
        (void)sc.deserializeFromBinary(junk.data(), junk.size());
        (void)sc.deserializeFromText(std::string(reinterpret_cast<const char*>(junk.data()), junk.size()));

        // Tilemap parser
        Matrix::Tilemap::TileMap tm;
        (void)tm.deserializeFromText(std::string(reinterpret_cast<const char*>(junk.data()), junk.size()));

#if defined(MATRIX_HAS_NETWORKING)
        // Network packet codec
        (void)Matrix::Networking::NetworkPeer::decodePacket(junk.data(), junk.size());
#endif
    }
    MATRIX_EXPECT_TRUE(true);
}

int main() {
    return MatrixTest::runAll("matrix_fuzz_parsers");
}
