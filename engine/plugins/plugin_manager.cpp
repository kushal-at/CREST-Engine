#include "matrix/plugins/plugin_api.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace Matrix::Plugins {

namespace {

void closeDynamicLibrary(void* handle) noexcept {
    if (handle == nullptr) {
        return;
    }
#if defined(_WIN32)
    FreeLibrary(static_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
}

} // namespace

PluginManager::~PluginManager() {
    unloadAll();
}

Result<void> PluginManager::registerPlugin(std::unique_ptr<IPlugin> plugin) {
    if (!plugin) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Plugin pointer is null");
    }
    const auto& m = plugin->manifest();
    if (m.apiVersion != kPluginApiVersion) {
        return Result<void>::err(ErrorCode::InvalidArgument,
                                 "Incompatible plugin API version for " + m.id);
    }
    auto loadRes = plugin->onLoad();
    if (!loadRes) {
        return loadRes;
    }
    LoadedEntry entry;
    entry.rawPlugin = plugin.get();
    entry.ownedPlugin = std::move(plugin);
    entries_.push_back(std::move(entry));
    return Result<void>::ok();
}

Result<void> PluginManager::loadDynamicLibrary(const std::string& path) {
    if (path.empty()) {
        return Result<void>::err(ErrorCode::InvalidArgument, "Plugin library path is empty");
    }
    void* libHandle = nullptr;
#if defined(_WIN32)
    const int needed = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    std::wstring widePath;
    if (needed > 0) {
        widePath.resize(static_cast<std::size_t>(needed));
        MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, widePath.data(), needed);
    }
    HMODULE mod = LoadLibraryW(widePath.c_str());
    if (mod == nullptr) {
        return Result<void>::err(ErrorCode::IoFailure, "Failed to load plugin DLL: " + path);
    }
    libHandle = static_cast<void*>(mod);
    auto createSym = GetProcAddress(mod, "matrix_create_plugin");
    auto destroySym = GetProcAddress(mod, "matrix_destroy_plugin");
    CreatePluginFn createFn = nullptr;
    DestroyPluginFn destroyFn = nullptr;
    if (createSym != nullptr) {
        createFn = reinterpret_cast<CreatePluginFn>(createSym);
    }
    if (destroySym != nullptr) {
        destroyFn = reinterpret_cast<DestroyPluginFn>(destroySym);
    }
#else
    libHandle = dlopen(path.c_str(), RTLD_NOW);
    if (libHandle == nullptr) {
        return Result<void>::err(ErrorCode::IoFailure, "Failed to load plugin SO: " + path);
    }
    CreatePluginFn createFn = reinterpret_cast<CreatePluginFn>(dlsym(libHandle, "matrix_create_plugin"));
    DestroyPluginFn destroyFn = reinterpret_cast<DestroyPluginFn>(dlsym(libHandle, "matrix_destroy_plugin"));
#endif
    if (createFn == nullptr) {
        closeDynamicLibrary(libHandle);
        return Result<void>::err(ErrorCode::InvalidArgument,
                                 "Missing matrix_create_plugin entry point in " + path);
    }
    IPlugin* instance = createFn();
    if (instance == nullptr) {
        closeDynamicLibrary(libHandle);
        return Result<void>::err(ErrorCode::InvalidState,
                                 "matrix_create_plugin returned null for " + path);
    }
    const auto& m = instance->manifest();
    if (m.apiVersion != kPluginApiVersion) {
        if (destroyFn != nullptr) {
            destroyFn(instance);
        } else {
            delete instance;
        }
        closeDynamicLibrary(libHandle);
        return Result<void>::err(ErrorCode::InvalidArgument,
                                 "Incompatible dynamic plugin API version for " + m.id);
    }
    auto loadRes = instance->onLoad();
    if (!loadRes) {
        if (destroyFn != nullptr) {
            destroyFn(instance);
        } else {
            delete instance;
        }
        closeDynamicLibrary(libHandle);
        return loadRes;
    }

    LoadedEntry entry;
    entry.rawPlugin = instance;
    entry.destroyFn = destroyFn;
    entry.libraryHandle = libHandle;
    entries_.push_back(std::move(entry));
    return Result<void>::ok();
}

void PluginManager::updateAll(double dt) {
    for (auto& e : entries_) {
        if (e.rawPlugin != nullptr) {
            e.rawPlugin->onUpdate(dt);
        }
    }
}

void PluginManager::unloadAll() noexcept {
    for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) {
        if (it->rawPlugin != nullptr) {
            it->rawPlugin->onUnload();
            if (it->libraryHandle != nullptr) {
                if (it->destroyFn != nullptr) {
                    it->destroyFn(it->rawPlugin);
                } else {
                    delete it->rawPlugin;
                }
            }
            it->rawPlugin = nullptr;
        }
        it->ownedPlugin.reset();
        if (it->libraryHandle != nullptr) {
            closeDynamicLibrary(it->libraryHandle);
            it->libraryHandle = nullptr;
        }
    }
    entries_.clear();
}

} // namespace Matrix::Plugins
