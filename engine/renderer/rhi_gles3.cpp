#include "matrix/renderer/rhi_device.hpp"
#include "matrix/core/logger.hpp"

#if defined(__ANDROID__)

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/native_window.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Matrix::RHI {

namespace {

constexpr std::uint32_t kHandleShift = 16u;
constexpr std::uint32_t kIndexMask = 0xFFFFu;

template <typename HandleT>
HandleT makeHandle(std::size_t index, std::uint32_t generation) noexcept {
    HandleT h;
    h.id = static_cast<std::uint32_t>(index + 1u) | (generation << kHandleShift);
    h.generation = generation;
    return h;
}

std::size_t extractIndex(std::uint32_t id) noexcept {
    return static_cast<std::size_t>((id & kIndexMask) - 1u);
}

struct GlBufferEntry {
    bool alive = false;
    std::uint32_t generation = 1;
    BufferDesc desc{};
    GLuint glBuffer = 0;
    GLenum glTarget = GL_ARRAY_BUFFER;
};

struct GlTextureEntry {
    bool alive = false;
    std::uint32_t generation = 1;
    TextureDesc desc{};
    GLuint glTexture = 0;
    GLenum glFormat = GL_RGBA;
    GLenum glInternalFormat = GL_RGBA8;
    GLenum glType = GL_UNSIGNED_BYTE;
    bool isDepth = false;
};

struct GlShaderEntry {
    bool alive = false;
    std::uint32_t generation = 1;
    GLuint program = 0;
};

struct GlPipelineEntry {
    bool alive = false;
    std::uint32_t generation = 1;
    PipelineDesc desc{};
    std::vector<VertexAttribute> ownedAttribs;
    GLuint program = 0;
    GLuint vao = 0;
};

std::string compileShaderStage(GLenum stage, const std::string& source, GLuint& outShader) {
    outShader = glCreateShader(stage);
    if (outShader == 0) {
        return "glCreateShader returned 0";
    }
    const char* srcPtr = source.c_str();
    const GLint len = static_cast<GLint>(source.size());
    glShaderSource(outShader, 1, &srcPtr, &len);
    glCompileShader(outShader);

    GLint ok = GL_FALSE;
    glGetShaderiv(outShader, GL_COMPILE_STATUS, &ok);
    if (ok == GL_TRUE) {
        return {};
    }
    GLint logLen = 0;
    glGetShaderiv(outShader, GL_INFO_LOG_LENGTH, &logLen);
    std::string logStr(static_cast<std::size_t>(std::max(logLen, 1)), '\0');
    glGetShaderInfoLog(outShader, logLen, nullptr, logStr.data());
    glDeleteShader(outShader);
    outShader = 0;
    return logStr;
}

std::uint32_t uniformBlockSlotForName(const char* name) noexcept {
    if (std::strcmp(name, "ObjectCB") == 0) return 1u;
    if (std::strcmp(name, "MaterialCB") == 0) return 2u;
    if (std::strcmp(name, "SkinCB") == 0) return 3u;
    return 0u; // FrameCB, CameraCB, DebugCB, PostCB
}

void bindProgramSamplersAndBlocks(GLuint program) {
    glUseProgram(program);

    GLint blockCount = 0;
    glGetProgramiv(program, GL_ACTIVE_UNIFORM_BLOCKS, &blockCount);
    for (GLint b = 0; b < blockCount; ++b) {
        char nameBuf[128]{};
        GLsizei len = 0;
        glGetActiveUniformBlockName(program, static_cast<GLuint>(b), sizeof(nameBuf), &len, nameBuf);
        const std::uint32_t slot = uniformBlockSlotForName(nameBuf);
        glUniformBlockBinding(program, static_cast<GLuint>(b), slot);
    }

    struct SamplerSlotPair {
        const char* name;
        GLint slot;
    };
    static constexpr SamplerSlotPair kKnownSamplers[] = {
        {"uTex0", 0},      {"uTex1", 1},     {"uTex2", 2},      {"uTex3", 3},
        {"uTex4", 4},      {"uTex5", 5},     {"uTex6", 6},      {"uTex7", 7},
        {"uAlbedoTex", 0}, {"uNormalTex", 1},{"uMetalRough", 2},{"uEmissiveTex", 3},
        {"uShadowMap", 4}, {"uSrc", 0},      {"uSceneHdr", 0},  {"uBloom", 1},
    };
    for (const auto& s : kKnownSamplers) {
        const GLint loc = glGetUniformLocation(program, s.name);
        if (loc >= 0) {
            glUniform1i(loc, s.slot);
        }
    }
    glUseProgram(0);
}

GLint attribLocationForSemantic(const VertexAttribute& a) noexcept {
    if (std::strcmp(a.semanticName, "POSITION") == 0) return 0;
    if (std::strcmp(a.semanticName, "NORMAL") == 0) return 1;
    if (std::strcmp(a.semanticName, "TEXCOORD") == 0) {
        // SpriteVertex: POS(0), UV(TEXCOORD0 -> 1), COL(COLOR0 -> 2), TEX(TEXCOORD1 -> 3)
        // SdfVertex: POS(0), local(TEXCOORD0->1), half(TEXCOORD1->2), radii(TEXCOORD2->3), params(TEXCOORD3->4)
        // Vertex3D: POS(0), NORM(1), UV(TEXCOORD0->2), TANG(3), JOINTS(4), WEIGHTS(5)
        return static_cast<GLint>(a.semanticIndex);
    }
    if (std::strcmp(a.semanticName, "TANGENT") == 0) return 3;
    if (std::strcmp(a.semanticName, "BLENDINDICES") == 0) return 4;
    if (std::strcmp(a.semanticName, "BLENDWEIGHT") == 0) return 5;
    if (std::strcmp(a.semanticName, "COLOR") == 0) {
        return static_cast<GLint>(a.semanticIndex);
    }
    return 0;
}

class GLES3RHIDevice final : public IRHIDevice {
public:
    ~GLES3RHIDevice() override {
        destroyAllResources();
        destroyEgl();
    }

    Result<void> initialize(const DeviceDesc& desc) {
        width_ = std::max(1u, desc.width);
        height_ = std::max(1u, desc.height);
        vsync_ = desc.vsync;
        nativeWindow_ = desc.nativeWindowHandle;

        eglDisplay_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (eglDisplay_ == EGL_NO_DISPLAY) {
            return Result<void>::err(ErrorCode::PlatformFailure, "eglGetDisplay failed");
        }
        if (eglInitialize(eglDisplay_, nullptr, nullptr) != EGL_TRUE) {
            eglDisplay_ = EGL_NO_DISPLAY;
            return Result<void>::err(ErrorCode::PlatformFailure, "eglInitialize failed");
        }

        const EGLint surfaceBits = (nativeWindow_ != nullptr)
                                       ? (EGL_WINDOW_BIT | EGL_PBUFFER_BIT)
                                       : EGL_PBUFFER_BIT;
        const EGLint cfgAttribs[] = {
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
            EGL_SURFACE_TYPE, surfaceBits,
            EGL_RED_SIZE, 8,
            EGL_GREEN_SIZE, 8,
            EGL_BLUE_SIZE, 8,
            EGL_ALPHA_SIZE, 8,
            EGL_DEPTH_SIZE, 24,
            EGL_STENCIL_SIZE, 8,
            EGL_NONE
        };
        EGLint numConfigs = 0;
        if (eglChooseConfig(eglDisplay_, cfgAttribs, &eglConfig_, 1, &numConfigs) != EGL_TRUE ||
            numConfigs < 1) {
            destroyEgl();
            return Result<void>::err(ErrorCode::PlatformFailure, "No suitable EGL ES 3.0 config found");
        }

        const EGLint ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        eglContext_ = eglCreateContext(eglDisplay_, eglConfig_, EGL_NO_CONTEXT, ctxAttribs);
        if (eglContext_ == EGL_NO_CONTEXT) {
            destroyEgl();
            return Result<void>::err(ErrorCode::PlatformFailure, "eglCreateContext (ES 3.0) failed");
        }

        // Always keep a tiny 1x1 Pbuffer as fallback when native ANativeWindow is temporarily absent.
        const EGLint pbufAttribs[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
        pbufferSurface_ = eglCreatePbufferSurface(eglDisplay_, eglConfig_, pbufAttribs);

        auto surfRes = createSurfaceForWindow(nativeWindow_);
        if (!surfRes) {
            destroyEgl();
            return surfRes;
        }

        const char* rendererStr = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
        const char* versionStr = reinterpret_cast<const char*>(glGetString(GL_VERSION));
        adapterName_ = std::string(rendererStr != nullptr ? rendererStr : "OpenGL ES 3.0") +
                       (versionStr != nullptr ? (std::string(" (") + versionStr + ")") : "");

        const char* exts = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
        if (exts != nullptr) {
            std::string extStr(exts);
            supportsFloatRenderTarget_ =
                (extStr.find("GL_EXT_color_buffer_float") != std::string::npos) ||
                (extStr.find("GL_EXT_color_buffer_half_float") != std::string::npos);
        }

        MATRIX_LOG_INFO("RHI", "Initialized OpenGL ES 3.0 device: " + adapterName_);
        return Result<void>::ok();
    }

    BackendKind backendKind() const noexcept override { return BackendKind::OpenGLES3; }
    const char* adapterName() const noexcept override { return adapterName_.c_str(); }
    std::uint32_t swapchainWidth() const noexcept override { return width_; }
    std::uint32_t swapchainHeight() const noexcept override { return height_; }

    Result<void> resizeSwapchain(std::uint32_t width, std::uint32_t height) override {
        width_ = std::max(1u, width);
        height_ = std::max(1u, height);
        return Result<void>::ok();
    }

    Result<void> rebindNativeWindow(void* nativeWindowHandle,
                                    std::uint32_t width,
                                    std::uint32_t height) override {
        nativeWindow_ = nativeWindowHandle;
        width_ = std::max(1u, width);
        height_ = std::max(1u, height);
        return createSurfaceForWindow(nativeWindowHandle);
    }

    void releaseNativeSurface() noexcept override {
        if (eglDisplay_ == EGL_NO_DISPLAY) {
            return;
        }
        if (pbufferSurface_ != EGL_NO_SURFACE) {
            eglMakeCurrent(eglDisplay_, pbufferSurface_, pbufferSurface_, eglContext_);
        } else {
            eglMakeCurrent(eglDisplay_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        }
        if (windowSurface_ != EGL_NO_SURFACE) {
            eglDestroySurface(eglDisplay_, windowSurface_);
            windowSurface_ = EGL_NO_SURFACE;
        }
        activeSurface_ = pbufferSurface_;
    }

    Result<BufferHandle> createBuffer(const BufferDesc& desc) override {
        if (desc.sizeBytes == 0) {
            return Result<BufferHandle>::err(ErrorCode::InvalidArgument, "Buffer size cannot be 0");
        }
        GLenum target = GL_ARRAY_BUFFER;
        if (desc.usage == BufferUsage::Index) {
            target = GL_ELEMENT_ARRAY_BUFFER;
        } else if (desc.usage == BufferUsage::Constant) {
            target = GL_UNIFORM_BUFFER;
        }

        GLuint buf = 0;
        glGenBuffers(1, &buf);
        if (buf == 0) {
            return Result<BufferHandle>::err(ErrorCode::PlatformFailure, "glGenBuffers failed");
        }
        glBindBuffer(target, buf);
        glBufferData(target, static_cast<GLsizeiptr>(desc.sizeBytes), desc.initialData,
                     desc.dynamic ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
        glBindBuffer(target, 0);

        const std::size_t idx = buffers_.size();
        buffers_.push_back(GlBufferEntry{true, 1u, desc, buf, target});
        stats_.bufferCount += 1u;
        return Result<BufferHandle>::ok(makeHandle<BufferHandle>(idx, 1u));
    }

    Result<void> updateBuffer(BufferHandle handle,
                              std::size_t offsetBytes,
                              const void* data,
                              std::size_t sizeBytes) override {
        auto* entry = findBuffer(handle);
        if (entry == nullptr) {
            return Result<void>::err(ErrorCode::InvalidArgument, "Invalid buffer handle");
        }
        if (sizeBytes == 0 || data == nullptr) {
            return Result<void>::ok();
        }
        if (offsetBytes + sizeBytes > entry->desc.sizeBytes) {
            return Result<void>::err(ErrorCode::InvalidArgument, "Buffer update exceeds buffer size");
        }
        glBindBuffer(entry->glTarget, entry->glBuffer);
        glBufferSubData(entry->glTarget, static_cast<GLintptr>(offsetBytes),
                        static_cast<GLsizeiptr>(sizeBytes), data);
        glBindBuffer(entry->glTarget, 0);
        return Result<void>::ok();
    }

    void destroyBuffer(BufferHandle handle) noexcept override {
        if (auto* entry = findBuffer(handle); entry != nullptr) {
            if (entry->glBuffer != 0) {
                glDeleteBuffers(1, &entry->glBuffer);
            }
            entry->alive = false;
            entry->glBuffer = 0;
            if (stats_.bufferCount > 0) {
                stats_.bufferCount -= 1u;
            }
        }
    }

    Result<TextureHandle> createTexture(const TextureDesc& desc) override {
        if (desc.width == 0 || desc.height == 0) {
            return Result<TextureHandle>::err(ErrorCode::InvalidArgument, "Invalid texture dimensions");
        }

        GlTextureEntry entry;
        entry.alive = true;
        entry.desc = desc;

        switch (desc.format) {
        case TextureFormat::RGBA8Unorm:
        case TextureFormat::BGRA8Unorm:
            entry.glInternalFormat = GL_RGBA8;
            entry.glFormat = GL_RGBA;
            entry.glType = GL_UNSIGNED_BYTE;
            break;
        case TextureFormat::R8Unorm:
            entry.glInternalFormat = GL_R8;
            entry.glFormat = GL_RED;
            entry.glType = GL_UNSIGNED_BYTE;
            break;
        case TextureFormat::Depth32F:
            entry.glInternalFormat = GL_DEPTH_COMPONENT24;
            entry.glFormat = GL_DEPTH_COMPONENT;
            entry.glType = GL_UNSIGNED_INT;
            entry.isDepth = true;
            break;
        case TextureFormat::RGBA16F:
            if (supportsFloatRenderTarget_) {
                entry.glInternalFormat = GL_RGBA16F;
                entry.glFormat = GL_RGBA;
                entry.glType = GL_FLOAT;
            } else {
                entry.glInternalFormat = GL_RGBA8;
                entry.glFormat = GL_RGBA;
                entry.glType = GL_UNSIGNED_BYTE;
            }
            break;
        }

        glGenTextures(1, &entry.glTexture);
        if (entry.glTexture == 0) {
            return Result<TextureHandle>::err(ErrorCode::PlatformFailure, "glGenTextures failed");
        }
        glBindTexture(GL_TEXTURE_2D, entry.glTexture);
        const GLint filter = (desc.filter == FilterMode::Linear && !entry.isDepth) ? GL_LINEAR : GL_NEAREST;
        const GLint wrap = (desc.wrap == WrapMode::Repeat && !entry.isDepth) ? GL_REPEAT : GL_CLAMP_TO_EDGE;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
        if (desc.format == TextureFormat::R8Unorm) {
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        }

        std::vector<std::uint8_t> swizzled;
        const void* uploadPtr = desc.initialData;
        if (uploadPtr != nullptr && desc.format == TextureFormat::BGRA8Unorm) {
            const std::size_t pxCount = static_cast<std::size_t>(desc.width) * desc.height;
            swizzled.resize(pxCount * 4u);
            const auto* src = static_cast<const std::uint8_t*>(uploadPtr);
            for (std::size_t i = 0; i < pxCount; ++i) {
                swizzled[i * 4u + 0u] = src[i * 4u + 2u];
                swizzled[i * 4u + 1u] = src[i * 4u + 1u];
                swizzled[i * 4u + 2u] = src[i * 4u + 0u];
                swizzled[i * 4u + 3u] = src[i * 4u + 3u];
            }
            uploadPtr = swizzled.data();
        } else if (uploadPtr != nullptr && desc.format == TextureFormat::RGBA16F &&
                   entry.glType == GL_FLOAT) {
            // CPU uploads to RGBA16F aren't used for render targets; pass nullptr if initialData null.
            uploadPtr = nullptr;
        }

        glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(entry.glInternalFormat),
                     static_cast<GLsizei>(desc.width), static_cast<GLsizei>(desc.height),
                     0, entry.glFormat, entry.glType, uploadPtr);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glBindTexture(GL_TEXTURE_2D, 0);

        const std::size_t idx = textures_.size();
        textures_.push_back(std::move(entry));
        stats_.textureCount += 1u;
        return Result<TextureHandle>::ok(makeHandle<TextureHandle>(idx, 1u));
    }

    Result<void> updateTexture(TextureHandle handle,
                               const void* data,
                               std::size_t sizeBytes) override {
        auto* entry = findTexture(handle);
        if (entry == nullptr || data == nullptr) {
            return Result<void>::err(ErrorCode::InvalidArgument, "Invalid texture update");
        }
        (void)sizeBytes;
        glBindTexture(GL_TEXTURE_2D, entry->glTexture);
        if (entry->desc.format == TextureFormat::R8Unorm) {
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        }
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0,
                        static_cast<GLsizei>(entry->desc.width),
                        static_cast<GLsizei>(entry->desc.height),
                        entry->glFormat, entry->glType, data);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glBindTexture(GL_TEXTURE_2D, 0);
        return Result<void>::ok();
    }

    void destroyTexture(TextureHandle handle) noexcept override {
        if (auto* entry = findTexture(handle); entry != nullptr) {
            invalidateFbosReferencing(handle.id);
            if (entry->glTexture != 0) {
                glDeleteTextures(1, &entry->glTexture);
            }
            entry->alive = false;
            entry->glTexture = 0;
            if (stats_.textureCount > 0) {
                stats_.textureCount -= 1u;
            }
        }
    }

    Result<ShaderHandle> createShader(const ShaderDesc& desc) override {
        const std::string& vsSrc = !desc.glslVertexSource.empty() ? desc.glslVertexSource : desc.vertexSource;
        const std::string& psSrc = !desc.glslPixelSource.empty() ? desc.glslPixelSource : desc.pixelSource;
        if (vsSrc.find("#version") == std::string::npos || psSrc.find("#version") == std::string::npos) {
            return Result<ShaderHandle>::err(
                ErrorCode::InternalError,
                "OpenGL ES 3.0 requires GLSL ES 3.00 shader sources (missing glslVertexSource / #version 300 es)");
        }

        GLuint vs = 0;
        if (const std::string err = compileShaderStage(GL_VERTEX_SHADER, vsSrc, vs); !err.empty()) {
            return Result<ShaderHandle>::err(ErrorCode::InternalError,
                                             "GLSL ES vertex shader compile error: " + err);
        }
        GLuint ps = 0;
        if (const std::string err = compileShaderStage(GL_FRAGMENT_SHADER, psSrc, ps); !err.empty()) {
            glDeleteShader(vs);
            return Result<ShaderHandle>::err(ErrorCode::InternalError,
                                             "GLSL ES fragment shader compile error: " + err);
        }

        GLuint prog = glCreateProgram();
        glAttachShader(prog, vs);
        glAttachShader(prog, ps);
        glLinkProgram(prog);
        glDeleteShader(vs);
        glDeleteShader(ps);

        GLint linked = GL_FALSE;
        glGetProgramiv(prog, GL_LINK_STATUS, &linked);
        if (linked != GL_TRUE) {
            GLint logLen = 0;
            glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &logLen);
            std::string logStr(static_cast<std::size_t>(std::max(logLen, 1)), '\0');
            glGetProgramInfoLog(prog, logLen, nullptr, logStr.data());
            glDeleteProgram(prog);
            return Result<ShaderHandle>::err(ErrorCode::InternalError,
                                             "GLSL ES program link error: " + logStr);
        }

        bindProgramSamplersAndBlocks(prog);

        const std::size_t idx = shaders_.size();
        shaders_.push_back(GlShaderEntry{true, 1u, prog});
        stats_.shaderCount += 1u;
        return Result<ShaderHandle>::ok(makeHandle<ShaderHandle>(idx, 1u));
    }

    void destroyShader(ShaderHandle handle) noexcept override {
        if (auto* entry = findShader(handle); entry != nullptr) {
            if (entry->program != 0) {
                glDeleteProgram(entry->program);
            }
            entry->alive = false;
            entry->program = 0;
            if (stats_.shaderCount > 0) {
                stats_.shaderCount -= 1u;
            }
        }
    }

    Result<PipelineHandle> createPipeline(const PipelineDesc& desc) override {
        auto* sh = findShader(desc.shader);
        if (sh == nullptr) {
            return Result<PipelineHandle>::err(ErrorCode::InvalidArgument, "Invalid shader handle");
        }
        GlPipelineEntry entry;
        entry.alive = true;
        entry.desc = desc;
        if (desc.attributes != nullptr && desc.attributeCount > 0) {
            entry.ownedAttribs.assign(desc.attributes, desc.attributes + desc.attributeCount);
            entry.desc.attributes = entry.ownedAttribs.data();
        }
        entry.program = sh->program;
        glGenVertexArrays(1, &entry.vao);

        const std::size_t idx = pipelines_.size();
        pipelines_.push_back(std::move(entry));
        stats_.pipelineCount += 1u;
        return Result<PipelineHandle>::ok(makeHandle<PipelineHandle>(idx, 1u));
    }

    void destroyPipeline(PipelineHandle handle) noexcept override {
        if (auto* entry = findPipeline(handle); entry != nullptr) {
            if (entry->vao != 0) {
                glDeleteVertexArrays(1, &entry->vao);
            }
            entry->alive = false;
            entry->vao = 0;
            if (stats_.pipelineCount > 0) {
                stats_.pipelineCount -= 1u;
            }
        }
    }

    Result<void> beginFrame() override {
        stats_.drawCalls = 0;
        stats_.triangles = 0;
        stats_.vertices = 0;
        currentPipeline_.reset();
        currentVertexBuffer_ = {};
        currentIndexBuffer_ = {};
        vertexLayoutDirty_ = true;
        return Result<void>::ok();
    }

    Result<void> beginRenderPass(const RenderPassDesc& desc) override {
        if (!desc.renderTarget.isValid() && !desc.depthTarget.isValid()) {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            currentTargetWidth_ = width_;
            currentTargetHeight_ = height_;
        } else {
            const GLuint fbo = getOrCreateFbo(desc.renderTarget, desc.depthTarget);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            if (auto* colorTex = findTexture(desc.renderTarget); colorTex != nullptr) {
                currentTargetWidth_ = colorTex->desc.width;
                currentTargetHeight_ = colorTex->desc.height;
            } else if (auto* depthTex = findTexture(desc.depthTarget); depthTex != nullptr) {
                currentTargetWidth_ = depthTex->desc.width;
                currentTargetHeight_ = depthTex->desc.height;
            }
        }

        glDisable(GL_SCISSOR_TEST);
        glViewport(0, 0, static_cast<GLsizei>(currentTargetWidth_),
                   static_cast<GLsizei>(currentTargetHeight_));

        GLbitfield clearMask = 0;
        if (desc.clear && (desc.renderTarget.isValid() || !desc.depthTarget.isValid())) {
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glClearColor(desc.clearColor[0], desc.clearColor[1],
                         desc.clearColor[2], desc.clearColor[3]);
            clearMask |= GL_COLOR_BUFFER_BIT;
        }
        if (desc.clearDepth && (desc.enableDepth || desc.depthTarget.isValid() || !desc.renderTarget.isValid())) {
            glDepthMask(GL_TRUE);
            glClearDepthf(1.0f);
            clearMask |= GL_DEPTH_BUFFER_BIT;
        }
        if (clearMask != 0) {
            glClear(clearMask);
        }
        return Result<void>::ok();
    }

    void setViewport(float x, float y, float width, float height) override {
        const GLint glY = static_cast<GLint>(currentTargetHeight_) -
                          static_cast<GLint>(y + height);
        glViewport(static_cast<GLint>(x), glY,
                   static_cast<GLsizei>(std::max(1.0f, width)),
                   static_cast<GLsizei>(std::max(1.0f, height)));
    }

    void setScissor(std::int32_t x, std::int32_t y, std::uint32_t width, std::uint32_t height) override {
        const GLint glY = static_cast<GLint>(currentTargetHeight_) -
                          (static_cast<GLint>(y) + static_cast<GLint>(height));
        glEnable(GL_SCISSOR_TEST);
        glScissor(static_cast<GLint>(x), glY,
                  static_cast<GLsizei>(width), static_cast<GLsizei>(height));
    }

    void setPipeline(PipelineHandle pipeline) override {
        auto* pso = findPipeline(pipeline);
        if (pso == nullptr) {
            return;
        }
        currentPipeline_ = pso;
        vertexLayoutDirty_ = true;

        glUseProgram(pso->program);
        glBindVertexArray(pso->vao);

        if (pso->desc.depthOnly) {
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        } else {
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        }

        if (pso->desc.depthTest) {
            glEnable(GL_DEPTH_TEST);
            GLenum cmp = GL_LEQUAL;
            switch (pso->desc.depthCompare) {
            case DepthCompare::LessEqual: cmp = GL_LEQUAL; break;
            case DepthCompare::Less:      cmp = GL_LESS; break;
            case DepthCompare::Greater:   cmp = GL_GREATER; break;
            case DepthCompare::Always:    cmp = GL_ALWAYS; break;
            }
            glDepthFunc(cmp);
        } else {
            glDisable(GL_DEPTH_TEST);
        }
        glDepthMask(pso->desc.depthWrite ? GL_TRUE : GL_FALSE);

        switch (pso->desc.cullMode) {
        case CullMode::None:
            glDisable(GL_CULL_FACE);
            break;
        case CullMode::Back:
            glEnable(GL_CULL_FACE);
            glFrontFace(GL_CW); // Matches Direct3D12 FrontCounterClockwise = FALSE winding
            glCullFace(GL_BACK);
            break;
        case CullMode::Front:
            glEnable(GL_CULL_FACE);
            glFrontFace(GL_CW);
            glCullFace(GL_FRONT);
            break;
        }

        switch (pso->desc.blendMode) {
        case BlendMode::Opaque:
            glDisable(GL_BLEND);
            break;
        case BlendMode::AlphaBlend:
            glEnable(GL_BLEND);
            glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            break;
        case BlendMode::Additive:
            glEnable(GL_BLEND);
            glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ONE);
            break;
        }
    }

    void setVertexBuffer(BufferHandle buffer, std::uint32_t strideBytes) override {
        currentVertexBuffer_ = buffer;
        currentVertexStride_ = strideBytes;
        vertexLayoutDirty_ = true;
    }

    void setIndexBuffer(BufferHandle buffer) override {
        currentIndexBuffer_ = buffer;
        if (currentPipeline_ != nullptr) {
            glBindVertexArray(currentPipeline_->vao);
        }
        if (auto* idxBuf = findBuffer(buffer); idxBuf != nullptr) {
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, idxBuf->glBuffer);
        } else {
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        }
    }

    void setConstantBuffer(std::uint32_t slot, BufferHandle buffer) override {
        if (auto* cb = findBuffer(buffer); cb != nullptr) {
            glBindBufferBase(GL_UNIFORM_BUFFER, slot, cb->glBuffer);
        }
    }

    void bindTexture(std::uint32_t slot, TextureHandle texture) override {
        glActiveTexture(GL_TEXTURE0 + slot);
        if (auto* tex = findTexture(texture); tex != nullptr) {
            glBindTexture(GL_TEXTURE_2D, tex->glTexture);
        } else {
            glBindTexture(GL_TEXTURE_2D, 0);
        }
    }

    void drawIndexed(std::uint32_t indexCount,
                     std::uint32_t startIndex,
                     std::int32_t baseVertex) override {
        if (currentPipeline_ == nullptr || indexCount == 0) {
            return;
        }
        (void)baseVertex;
        applyVertexLayout();
        if (auto* idxBuf = findBuffer(currentIndexBuffer_); idxBuf != nullptr) {
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, idxBuf->glBuffer);
        }
        const GLenum mode = (currentPipeline_->desc.topology == PrimitiveTopology::LineList)
                                ? GL_LINES
                                : GL_TRIANGLES;
        const auto byteOffset = static_cast<std::uintptr_t>(startIndex) * sizeof(std::uint32_t);
        glDrawElements(mode, static_cast<GLsizei>(indexCount), GL_UNSIGNED_INT,
                       reinterpret_cast<const void*>(byteOffset));
        stats_.drawCalls += 1u;
        stats_.triangles += (mode == GL_TRIANGLES) ? (indexCount / 3u) : (indexCount / 2u);
        stats_.vertices += indexCount;
    }

    void draw(std::uint32_t vertexCount, std::uint32_t startVertex) override {
        if (currentPipeline_ == nullptr || vertexCount == 0) {
            return;
        }
        applyVertexLayout();
        const GLenum mode = (currentPipeline_->desc.topology == PrimitiveTopology::LineList)
                                ? GL_LINES
                                : GL_TRIANGLES;
        glDrawArrays(mode, static_cast<GLint>(startVertex), static_cast<GLsizei>(vertexCount));
        stats_.drawCalls += 1u;
        stats_.triangles += (mode == GL_TRIANGLES) ? (vertexCount / 3u) : (vertexCount / 2u);
        stats_.vertices += vertexCount;
    }

    void endRenderPass() override {
        glDisable(GL_SCISSOR_TEST);
    }

    Result<void> endFrame() override {
        if (eglDisplay_ != EGL_NO_DISPLAY && windowSurface_ != EGL_NO_SURFACE &&
            activeSurface_ == windowSurface_) {
            if (eglSwapBuffers(eglDisplay_, windowSurface_) != EGL_TRUE) {
                const EGLint err = eglGetError();
                if (err == EGL_BAD_SURFACE) {
                    return Result<void>::ok();
                }
            }
        }
        return Result<void>::ok();
    }

    void pushDebugMarker(std::string_view /*name*/) noexcept override {}
    void popDebugMarker() noexcept override {}
    void waitIdle() noexcept override { glFinish(); }

    Result<void> readbackBackbuffer(std::vector<std::uint8_t>& outRgba,
                                    std::uint32_t& outWidth,
                                    std::uint32_t& outHeight) override {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        outWidth = width_;
        outHeight = height_;
        const std::size_t rowBytes = static_cast<std::size_t>(width_) * 4u;
        std::vector<std::uint8_t> bottomUp(rowBytes * height_, 0u);
        glReadPixels(0, 0, static_cast<GLsizei>(width_), static_cast<GLsizei>(height_),
                     GL_RGBA, GL_UNSIGNED_BYTE, bottomUp.data());

        outRgba.resize(bottomUp.size());
        for (std::uint32_t y = 0; y < height_; ++y) {
            const std::uint32_t srcY = height_ - 1u - y;
            std::memcpy(outRgba.data() + static_cast<std::size_t>(y) * rowBytes,
                        bottomUp.data() + static_cast<std::size_t>(srcY) * rowBytes,
                        rowBytes);
        }
        return Result<void>::ok();
    }

    RHIStats stats() const noexcept override { return stats_; }

private:
    Result<void> createSurfaceForWindow(void* nativeWindow) {
        releaseNativeSurface();
        if (nativeWindow != nullptr) {
            auto* anw = static_cast<ANativeWindow*>(nativeWindow);
            ANativeWindow_setBuffersGeometry(anw, static_cast<int32_t>(width_),
                                             static_cast<int32_t>(height_),
                                             WINDOW_FORMAT_RGBA_8888);
            windowSurface_ = eglCreateWindowSurface(eglDisplay_, eglConfig_, anw, nullptr);
            if (windowSurface_ == EGL_NO_SURFACE) {
                return Result<void>::err(ErrorCode::PlatformFailure, "eglCreateWindowSurface failed");
            }
            activeSurface_ = windowSurface_;
        } else {
            activeSurface_ = pbufferSurface_;
        }

        if (eglMakeCurrent(eglDisplay_, activeSurface_, activeSurface_, eglContext_) != EGL_TRUE) {
            return Result<void>::err(ErrorCode::PlatformFailure, "eglMakeCurrent failed");
        }
        eglSwapInterval(eglDisplay_, vsync_ ? 1 : 0);
        return Result<void>::ok();
    }

    void applyVertexLayout() {
        if (currentPipeline_ == nullptr || !vertexLayoutDirty_) {
            return;
        }
        vertexLayoutDirty_ = false;
        glBindVertexArray(currentPipeline_->vao);

        if (currentPipeline_->ownedAttribs.empty()) {
            return;
        }
        auto* vb = findBuffer(currentVertexBuffer_);
        if (vb == nullptr) {
            return;
        }
        glBindBuffer(GL_ARRAY_BUFFER, vb->glBuffer);
        const GLsizei stride = static_cast<GLsizei>(
            currentVertexStride_ > 0 ? currentVertexStride_ : currentPipeline_->desc.vertexStride);

        for (std::size_t i = 0; i < currentPipeline_->ownedAttribs.size(); ++i) {
            const auto& attr = currentPipeline_->ownedAttribs[i];
            const GLuint loc = static_cast<GLuint>(i);
            glEnableVertexAttribArray(loc);
            const auto ptr = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(attr.offset));
            switch (attr.format) {
            case VertexAttribFormat::Float2:
                glVertexAttribPointer(loc, 2, GL_FLOAT, GL_FALSE, stride, ptr);
                break;
            case VertexAttribFormat::Float3:
                glVertexAttribPointer(loc, 3, GL_FLOAT, GL_FALSE, stride, ptr);
                break;
            case VertexAttribFormat::Float4:
                glVertexAttribPointer(loc, 4, GL_FLOAT, GL_FALSE, stride, ptr);
                break;
            case VertexAttribFormat::UByte4Norm:
                glVertexAttribPointer(loc, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, ptr);
                break;
            case VertexAttribFormat::UInt1:
                glVertexAttribIPointer(loc, 1, GL_UNSIGNED_INT, stride, ptr);
                break;
            case VertexAttribFormat::UShort4:
                glVertexAttribIPointer(loc, 4, GL_UNSIGNED_SHORT, stride, ptr);
                break;
            }
        }
    }

    GLuint getOrCreateFbo(TextureHandle color, TextureHandle depth) {
        const std::uint64_t key = (static_cast<std::uint64_t>(color.id) << 32u) | depth.id;
        if (const auto it = fbos_.find(key); it != fbos_.end()) {
            return it->second;
        }
        GLuint fbo = 0;
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        if (auto* c = findTexture(color); c != nullptr) {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, c->glTexture, 0);
            static constexpr GLenum drawBufs[1] = {GL_COLOR_ATTACHMENT0};
            glDrawBuffers(1, drawBufs);
        } else {
            static constexpr GLenum noneBufs[1] = {GL_NONE};
            glDrawBuffers(1, noneBufs);
        }
        if (auto* d = findTexture(depth); d != nullptr) {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, d->glTexture, 0);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        fbos_.emplace(key, fbo);
        return fbo;
    }

    void invalidateFbosReferencing(std::uint32_t texId) noexcept {
        for (auto it = fbos_.begin(); it != fbos_.end();) {
            const std::uint32_t cId = static_cast<std::uint32_t>(it->first >> 32u);
            const std::uint32_t dId = static_cast<std::uint32_t>(it->first & 0xFFFFFFFFu);
            if (cId == texId || dId == texId) {
                if (it->second != 0) {
                    glDeleteFramebuffers(1, &it->second);
                }
                it = fbos_.erase(it);
            } else {
                ++it;
            }
        }
    }

    GlBufferEntry* findBuffer(BufferHandle h) noexcept {
        if (!h.isValid()) return nullptr;
        const std::size_t idx = extractIndex(h.id);
        if (idx >= buffers_.size() || !buffers_[idx].alive || buffers_[idx].generation != h.generation) {
            return nullptr;
        }
        return &buffers_[idx];
    }

    GlTextureEntry* findTexture(TextureHandle h) noexcept {
        if (!h.isValid()) return nullptr;
        const std::size_t idx = extractIndex(h.id);
        if (idx >= textures_.size() || !textures_[idx].alive || textures_[idx].generation != h.generation) {
            return nullptr;
        }
        return &textures_[idx];
    }

    GlShaderEntry* findShader(ShaderHandle h) noexcept {
        if (!h.isValid()) return nullptr;
        const std::size_t idx = extractIndex(h.id);
        if (idx >= shaders_.size() || !shaders_[idx].alive || shaders_[idx].generation != h.generation) {
            return nullptr;
        }
        return &shaders_[idx];
    }

    GlPipelineEntry* findPipeline(PipelineHandle h) noexcept {
        if (!h.isValid()) return nullptr;
        const std::size_t idx = extractIndex(h.id);
        if (idx >= pipelines_.size() || !pipelines_[idx].alive || pipelines_[idx].generation != h.generation) {
            return nullptr;
        }
        return &pipelines_[idx];
    }

    void destroyAllResources() noexcept {
        if (eglDisplay_ != EGL_NO_DISPLAY && eglContext_ != EGL_NO_CONTEXT &&
            activeSurface_ != EGL_NO_SURFACE) {
            eglMakeCurrent(eglDisplay_, activeSurface_, activeSurface_, eglContext_);
        }
        for (auto& [k, fbo] : fbos_) {
            (void)k;
            if (fbo != 0) glDeleteFramebuffers(1, &fbo);
        }
        fbos_.clear();
        for (auto& p : pipelines_) {
            if (p.alive && p.vao != 0) glDeleteVertexArrays(1, &p.vao);
        }
        pipelines_.clear();
        for (auto& s : shaders_) {
            if (s.alive && s.program != 0) glDeleteProgram(s.program);
        }
        shaders_.clear();
        for (auto& t : textures_) {
            if (t.alive && t.glTexture != 0) glDeleteTextures(1, &t.glTexture);
        }
        textures_.clear();
        for (auto& b : buffers_) {
            if (b.alive && b.glBuffer != 0) glDeleteBuffers(1, &b.glBuffer);
        }
        buffers_.clear();
    }

    void destroyEgl() noexcept {
        if (eglDisplay_ != EGL_NO_DISPLAY) {
            eglMakeCurrent(eglDisplay_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (windowSurface_ != EGL_NO_SURFACE) {
                eglDestroySurface(eglDisplay_, windowSurface_);
                windowSurface_ = EGL_NO_SURFACE;
            }
            if (pbufferSurface_ != EGL_NO_SURFACE) {
                eglDestroySurface(eglDisplay_, pbufferSurface_);
                pbufferSurface_ = EGL_NO_SURFACE;
            }
            if (eglContext_ != EGL_NO_CONTEXT) {
                eglDestroyContext(eglDisplay_, eglContext_);
                eglContext_ = EGL_NO_CONTEXT;
            }
            eglTerminate(eglDisplay_);
            eglDisplay_ = EGL_NO_DISPLAY;
        }
        activeSurface_ = EGL_NO_SURFACE;
    }

    EGLDisplay eglDisplay_ = EGL_NO_DISPLAY;
    EGLConfig eglConfig_{};
    EGLContext eglContext_ = EGL_NO_CONTEXT;
    EGLSurface windowSurface_ = EGL_NO_SURFACE;
    EGLSurface pbufferSurface_ = EGL_NO_SURFACE;
    EGLSurface activeSurface_ = EGL_NO_SURFACE;

    void* nativeWindow_ = nullptr;
    std::uint32_t width_ = 1280;
    std::uint32_t height_ = 720;
    std::uint32_t currentTargetWidth_ = 1280;
    std::uint32_t currentTargetHeight_ = 720;
    bool vsync_ = true;
    bool supportsFloatRenderTarget_ = false;
    std::string adapterName_ = "OpenGL ES 3.0";

    std::vector<GlBufferEntry> buffers_;
    std::vector<GlTextureEntry> textures_;
    std::vector<GlShaderEntry> shaders_;
    std::vector<GlPipelineEntry> pipelines_;
    std::unordered_map<std::uint64_t, GLuint> fbos_;

    GlPipelineEntry* currentPipeline_ = nullptr;
    BufferHandle currentVertexBuffer_{};
    BufferHandle currentIndexBuffer_{};
    std::uint32_t currentVertexStride_ = 0;
    bool vertexLayoutDirty_ = true;

    RHIStats stats_{};
};

} // namespace

Result<std::unique_ptr<IRHIDevice>> createGLES3RHIDevice(const DeviceDesc& desc) {
    auto dev = std::make_unique<GLES3RHIDevice>();
    auto initRes = dev->initialize(desc);
    if (!initRes) {
        return Result<std::unique_ptr<IRHIDevice>>::err(initRes.error());
    }
    return Result<std::unique_ptr<IRHIDevice>>::ok(std::move(dev));
}

} // namespace Matrix::RHI

#endif // defined(__ANDROID__)
