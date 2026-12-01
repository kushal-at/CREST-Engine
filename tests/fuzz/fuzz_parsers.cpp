#include "test_harness.hpp"

#include "matrix/networking/networking.hpp"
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

        // ImageLoader BMP/TGA parser
        (void)Matrix::ImageLoader::loadFromMemory(junk.data(), junk.size());

        // Binary & text scene parsers
        Matrix::Scene sc("Fuzz");
        (void)sc.deserializeFromBinary(junk.data(), junk.size());
        (void)sc.deserializeFromText(std::string(reinterpret_cast<const char*>(junk.data()), junk.size()));

        // Tilemap parser
        Matrix::Tilemap::TileMap tm;
        (void)tm.deserializeFromText(std::string(reinterpret_cast<const char*>(junk.data()), junk.size()));

        // Network packet codec
        (void)Matrix::Networking::NetworkPeer::decodePacket(junk.data(), junk.size());
    }
    MATRIX_EXPECT_TRUE(true);
}

int main() {
    return MatrixTest::runAll("matrix_fuzz_parsers");
}
