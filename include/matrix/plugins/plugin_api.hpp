#pragma once

#include "matrix/core/result.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Matrix::Plugins {

inline constexpr std::uint32_t kPluginApiVersion = 1;

struct PluginManifest {
    std::string id;
    std::string version;
    std::uint32_t apiVersion = kPluginApiVersion;
};

class IPlugin {
public:
    virtual ~IPlugin() = default;
    [[nodiscard]] virtual const PluginManifest& manifest() const noexcept = 0;
    virtual Result<void> onLoad() = 0;
    virtual void onUpdate(double dt) = 0;
    virtual void onUnload() noexcept = 0;
};

class PluginManager {
public:
    using CreatePluginFn = IPlugin* (*)();
    using DestroyPluginFn = void (*)(IPlugin*);

    ~PluginManager();

    Result<void> registerPlugin(std::unique_ptr<IPlugin> plugin);
    Result<void> loadDynamicLibrary(const std::string& path);
    void updateAll(double dt);
    void unloadAll() noexcept;
    [[nodiscard]] std::size_t pluginCount() const noexcept { return entries_.size(); }

private:
    struct LoadedEntry {
        std::unique_ptr<IPlugin> ownedPlugin;
        IPlugin* rawPlugin = nullptr;
        DestroyPluginFn destroyFn = nullptr;
        void* libraryHandle = nullptr;
    };

    std::vector<LoadedEntry> entries_;
};

} // namespace Matrix::Plugins
