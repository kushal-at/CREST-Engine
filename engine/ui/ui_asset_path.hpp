#pragma once
#include <filesystem>
namespace Matrix::UI {
inline std::filesystem::path relayAssetPath(const char* file) {
    auto local = std::filesystem::path("assets/ui/shooter-ui") / file;
    if (std::filesystem::exists(local)) return local;
    return std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "assets/ui/shooter-ui" / file;
}
}
