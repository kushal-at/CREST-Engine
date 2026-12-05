#include "matrix/renderer3d/mesh.hpp"
#include "matrix/core/asset_pack.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <sstream>
#include <unordered_map>
#include <string>

namespace Matrix {

namespace {

constexpr float kPi = 3.14159265359f;

void computeBounds(Mesh3DData& data) noexcept {
    if (data.vertices.empty()) {
        data.bounds = {};
        return;
    }
    Vec3 mn = data.vertices[0].position;
    Vec3 mx = mn;
    for (const auto& v : data.vertices) {
        mn.x = std::min(mn.x, v.position.x);
        mn.y = std::min(mn.y, v.position.y);
        mn.z = std::min(mn.z, v.position.z);
        mx.x = std::max(mx.x, v.position.x);
        mx.y = std::max(mx.y, v.position.y);
        mx.z = std::max(mx.z, v.position.z);
    }
    data.bounds = {mn, mx};
}

} // namespace

void Mesh3DData::recomputeBounds() noexcept {
    computeBounds(*this);
}

void Mesh3DData::recomputeTangents() noexcept {
    for (auto& v : vertices) {
        v.tangent = {0.0f, 0.0f, 0.0f};
    }
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const std::uint32_t i0 = indices[i + 0];
        const std::uint32_t i1 = indices[i + 1];
        const std::uint32_t i2 = indices[i + 2];
        if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size()) {
            continue;
        }
        const Vec3 e1 = vertices[i1].position - vertices[i0].position;
        const Vec3 e2 = vertices[i2].position - vertices[i0].position;
        const Vec2 duv1 = vertices[i1].uv - vertices[i0].uv;
        const Vec2 duv2 = vertices[i2].uv - vertices[i0].uv;
        const float det = duv1.x * duv2.y - duv2.x * duv1.y;
        const Vec3 t = (std::abs(det) > 1e-6f)
                           ? ((e1 * duv2.y - e2 * duv1.y) / det)
                           : Vec3{1.0f, 0.0f, 0.0f};
        vertices[i0].tangent = vertices[i0].tangent + t;
        vertices[i1].tangent = vertices[i1].tangent + t;
        vertices[i2].tangent = vertices[i2].tangent + t;
    }
    for (auto& v : vertices) {
        // Gram-Schmidt orthogonalize
        const Vec3 n = v.normal.normalized({0.0f, 1.0f, 0.0f});
        Vec3 t = v.tangent - n * Vec3::dot(n, v.tangent);
        if (t.lengthSq() < 1e-6f) {
            const Vec3 ref = (std::abs(n.y) < 0.99f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
            t = Vec3::cross(ref, n);
        }
        v.tangent = t.normalized({1.0f, 0.0f, 0.0f});
    }
}

Mesh3DData MeshBuilder::createCube(float size) {
    const float h = size * 0.5f;
    Mesh3DData mesh;
    struct FaceDef {
        Vec3 n;
        Vec3 up;
        Vec3 right;
    };
    const FaceDef faces[6] = {
        {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}},   // Front (-Z)
        {{0, 0, 1}, {0, 1, 0}, {-1, 0, 0}},   // Back (+Z)
        {{-1, 0, 0}, {0, 1, 0}, {0, 0, -1}},  // Left (-X)
        {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},    // Right (+X)
        {{0, 1, 0}, {0, 0, 1}, {1, 0, 0}},    // Top (+Y)
        {{0, -1, 0}, {0, 0, -1}, {1, 0, 0}},  // Bottom (-Y)
    };
    for (const auto& f : faces) {
        const std::uint32_t base = static_cast<std::uint32_t>(mesh.vertices.size());
        const Vec3 c = f.n * h;
        const Vec3 r = f.right * h;
        const Vec3 u = f.up * h;
        mesh.vertices.push_back({c - r - u, f.n, {0.0f, 1.0f}, f.right});
        mesh.vertices.push_back({c - r + u, f.n, {0.0f, 0.0f}, f.right});
        mesh.vertices.push_back({c + r + u, f.n, {1.0f, 0.0f}, f.right});
        mesh.vertices.push_back({c + r - u, f.n, {1.0f, 1.0f}, f.right});
        mesh.indices.push_back(base + 0);
        mesh.indices.push_back(base + 1);
        mesh.indices.push_back(base + 2);
        mesh.indices.push_back(base + 0);
        mesh.indices.push_back(base + 2);
        mesh.indices.push_back(base + 3);
    }
    mesh.recomputeBounds();
    return mesh;
}

Mesh3DData MeshBuilder::createPlane(float width, float depth, std::uint32_t subdivisions) {
    const std::uint32_t seg = std::max(1u, subdivisions);
    Mesh3DData mesh;
    const float hw = width * 0.5f;
    const float hd = depth * 0.5f;
    for (std::uint32_t z = 0; z <= seg; ++z) {
        const float vz = static_cast<float>(z) / static_cast<float>(seg);
        for (std::uint32_t x = 0; x <= seg; ++x) {
            const float ux = static_cast<float>(x) / static_cast<float>(seg);
            mesh.vertices.push_back({
                {-hw + ux * width, 0.0f, -hd + vz * depth},
                {0.0f, 1.0f, 0.0f},
                {ux * 4.0f, vz * 4.0f},
                {1.0f, 0.0f, 0.0f},
            });
        }
    }
    const std::uint32_t stride = seg + 1u;
    for (std::uint32_t z = 0; z < seg; ++z) {
        for (std::uint32_t x = 0; x < seg; ++x) {
            const std::uint32_t i0 = z * stride + x;
            const std::uint32_t i1 = (z + 1u) * stride + x;
            const std::uint32_t i2 = (z + 1u) * stride + (x + 1u);
            const std::uint32_t i3 = z * stride + (x + 1u);
            mesh.indices.push_back(i0);
            mesh.indices.push_back(i1);
            mesh.indices.push_back(i2);
            mesh.indices.push_back(i0);
            mesh.indices.push_back(i2);
            mesh.indices.push_back(i3);
        }
    }
    mesh.recomputeBounds();
    return mesh;
}

Mesh3DData MeshBuilder::createSphere(float radius, std::uint32_t slices, std::uint32_t stacks) {
    const std::uint32_t sl = std::max(6u, slices);
    const std::uint32_t st = std::max(4u, stacks);
    Mesh3DData mesh;

    for (std::uint32_t j = 0; j <= st; ++j) {
        const float v = static_cast<float>(j) / static_cast<float>(st);
        const float phi = v * kPi;
        const float sinPhi = std::sin(phi);
        const float cosPhi = std::cos(phi);
        for (std::uint32_t i = 0; i <= sl; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(sl);
            const float theta = u * 2.0f * kPi;
            const float sinTheta = std::sin(theta);
            const float cosTheta = std::cos(theta);
            const Vec3 n{sinPhi * cosTheta, cosPhi, sinPhi * sinTheta};
            const Vec3 tang{-sinTheta, 0.0f, cosTheta};
            mesh.vertices.push_back({n * radius, n, {u, v}, tang.normalized({1.0f, 0.0f, 0.0f})});
        }
    }
    const std::uint32_t stride = sl + 1u;
    for (std::uint32_t j = 0; j < st; ++j) {
        for (std::uint32_t i = 0; i < sl; ++i) {
            const std::uint32_t a = j * stride + i;
            const std::uint32_t b = a + 1u;
            const std::uint32_t c = (j + 1u) * stride + i;
            const std::uint32_t d = c + 1u;
            mesh.indices.push_back(a);
            mesh.indices.push_back(b);
            mesh.indices.push_back(d);
            mesh.indices.push_back(a);
            mesh.indices.push_back(d);
            mesh.indices.push_back(c);
        }
    }
    mesh.recomputeBounds();
    return mesh;
}

Mesh3DData MeshBuilder::createCapsule(float radius,
                                      float halfHeight,
                                      std::uint32_t slices,
                                      std::uint32_t rings) {
    const std::uint32_t sl = std::max(6u, slices);
    const std::uint32_t rg = std::max(2u, rings);
    const std::uint32_t totalStacks = rg * 2u + 1u;
    Mesh3DData mesh;

    for (std::uint32_t j = 0; j <= totalStacks; ++j) {
        float phi = 0.0f;
        float yOffset = 0.0f;
        if (j <= rg) {
            phi = (static_cast<float>(j) / static_cast<float>(rg)) * (kPi * 0.5f);
            yOffset = halfHeight;
        } else {
            phi = (kPi * 0.5f) + (static_cast<float>(j - rg - 1u) / static_cast<float>(rg)) * (kPi * 0.5f);
            yOffset = -halfHeight;
        }
        const float sinPhi = std::sin(phi);
        const float cosPhi = std::cos(phi);
        const float v = static_cast<float>(j) / static_cast<float>(totalStacks);
        for (std::uint32_t i = 0; i <= sl; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(sl);
            const float theta = u * 2.0f * kPi;
            const float sinTheta = std::sin(theta);
            const float cosTheta = std::cos(theta);
            const Vec3 n{sinPhi * cosTheta, cosPhi, sinPhi * sinTheta};
            const Vec3 pos{n.x * radius, n.y * radius + yOffset, n.z * radius};
            const Vec3 tang{-sinTheta, 0.0f, cosTheta};
            mesh.vertices.push_back({pos, n.normalized(), {u, v}, tang.normalized({1.0f, 0.0f, 0.0f})});
        }
    }
    const std::uint32_t stride = sl + 1u;
    for (std::uint32_t j = 0; j < totalStacks; ++j) {
        for (std::uint32_t i = 0; i < sl; ++i) {
            const std::uint32_t a = j * stride + i;
            const std::uint32_t b = a + 1u;
            const std::uint32_t c = (j + 1u) * stride + i;
            const std::uint32_t d = c + 1u;
            mesh.indices.push_back(a);
            mesh.indices.push_back(b);
            mesh.indices.push_back(d);
            mesh.indices.push_back(a);
            mesh.indices.push_back(d);
            mesh.indices.push_back(c);
        }
    }
    mesh.recomputeBounds();
    return mesh;
}

Mesh3DData MeshBuilder::createCylinder(float radius, float height, std::uint32_t slices) {
    const std::uint32_t sl = std::max(6u, slices);
    const float hh = height * 0.5f;
    Mesh3DData mesh;

    // Side band
    const std::uint32_t sideBase = 0;
    for (std::uint32_t j = 0; j <= 1; ++j) {
        const float y = (j == 0) ? hh : -hh;
        for (std::uint32_t i = 0; i <= sl; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(sl);
            const float theta = u * 2.0f * kPi;
            const float c = std::cos(theta);
            const float s = std::sin(theta);
            mesh.vertices.push_back({{c * radius, y, s * radius}, {c, 0.0f, s}, {u, static_cast<float>(j)}, {-s, 0.0f, c}});
        }
    }
    const std::uint32_t stride = sl + 1u;
    for (std::uint32_t i = 0; i < sl; ++i) {
        const std::uint32_t a = sideBase + i;
        const std::uint32_t b = a + 1u;
        const std::uint32_t c = sideBase + stride + i;
        const std::uint32_t d = c + 1u;
        mesh.indices.push_back(a);
        mesh.indices.push_back(b);
        mesh.indices.push_back(d);
        mesh.indices.push_back(a);
        mesh.indices.push_back(d);
        mesh.indices.push_back(c);
    }

    auto addCap = [&](float y, Vec3 n, bool top) {
        const std::uint32_t centerIdx = static_cast<std::uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back({{0.0f, y, 0.0f}, n, {0.5f, 0.5f}, {1.0f, 0.0f, 0.0f}});
        for (std::uint32_t i = 0; i <= sl; ++i) {
            const float theta = (static_cast<float>(i) / static_cast<float>(sl)) * 2.0f * kPi;
            const float c = std::cos(theta);
            const float s = std::sin(theta);
            mesh.vertices.push_back({{c * radius, y, s * radius}, n, {0.5f + c * 0.5f, 0.5f + s * 0.5f}, {1.0f, 0.0f, 0.0f}});
        }
        for (std::uint32_t i = 0; i < sl; ++i) {
            const std::uint32_t v1 = centerIdx + 1u + i;
            const std::uint32_t v2 = v1 + 1u;
            if (top) {
                mesh.indices.push_back(centerIdx);
                mesh.indices.push_back(v2);
                mesh.indices.push_back(v1);
            } else {
                mesh.indices.push_back(centerIdx);
                mesh.indices.push_back(v1);
                mesh.indices.push_back(v2);
            }
        }
    };
    addCap(hh, {0.0f, 1.0f, 0.0f}, true);
    addCap(-hh, {0.0f, -1.0f, 0.0f}, false);
    mesh.recomputeBounds();
    return mesh;
}

Result<Mesh3DData> MeshBuilder::loadObjFromMemory(const std::uint8_t* bytes, std::size_t sizeBytes) {
    if (bytes == nullptr || sizeBytes == 0u || sizeBytes > 64u * 1024u * 1024u) {
        return Result<Mesh3DData>::err(ErrorCode::InvalidArgument, "Invalid OBJ buffer");
    }

    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;
    struct ObjVertKey {
        int v = -1;
        int vt = -1;
        int vn = -1;
        bool operator==(const ObjVertKey& o) const noexcept {
            return v == o.v && vt == o.vt && vn == o.vn;
        }
    };
    struct ObjVertKeyHash {
        std::size_t operator()(const ObjVertKey& k) const noexcept {
            std::size_t h = static_cast<std::size_t>(k.v) * 73856093u;
            h ^= static_cast<std::size_t>(k.vt) * 19349663u;
            h ^= static_cast<std::size_t>(k.vn) * 83492791u;
            return h;
        }
    };
    std::unordered_map<ObjVertKey, std::uint32_t, ObjVertKeyHash> vertCache;
    Mesh3DData mesh;

    std::istringstream is(std::string(reinterpret_cast<const char*>(bytes), sizeBytes));
    std::string line;
    auto resolveIdx = [](int idx, std::size_t count) -> int {
        if (idx > 0) return idx - 1;
        if (idx < 0) return static_cast<int>(count) + idx;
        return -1;
    };

    while (std::getline(is, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::istringstream ls(line);
        std::string tag;
        ls >> tag;
        if (tag == "v") {
            Vec3 p{};
            ls >> p.x >> p.y >> p.z;
            positions.push_back(p);
        } else if (tag == "vn") {
            Vec3 n{};
            ls >> n.x >> n.y >> n.z;
            normals.push_back(n.normalized({0.0f, 1.0f, 0.0f}));
        } else if (tag == "vt") {
            Vec2 uv{};
            ls >> uv.x >> uv.y;
            uv.y = 1.0f - uv.y;
            uvs.push_back(uv);
        } else if (tag == "f") {
            std::vector<std::uint32_t> faceVerts;
            std::string tok;
            while (ls >> tok) {
                int vIdx = 0, vtIdx = 0, vnIdx = 0;
                const auto s1 = tok.find('/');
                if (s1 == std::string::npos) {
                    vIdx = std::atoi(tok.c_str());
                } else {
                    vIdx = std::atoi(tok.substr(0, s1).c_str());
                    const auto s2 = tok.find('/', s1 + 1);
                    if (s2 == std::string::npos) {
                        vtIdx = std::atoi(tok.substr(s1 + 1).c_str());
                    } else {
                        if (s2 > s1 + 1) {
                            vtIdx = std::atoi(tok.substr(s1 + 1, s2 - s1 - 1).c_str());
                        }
                        vnIdx = std::atoi(tok.substr(s2 + 1).c_str());
                    }
                }
                const int ri = resolveIdx(vIdx, positions.size());
                if (ri < 0 || static_cast<std::size_t>(ri) >= positions.size()) {
                    continue;
                }
                const int rawUv = resolveIdx(vtIdx, uvs.size());
                const int ruv = (rawUv >= 0 && static_cast<std::size_t>(rawUv) < uvs.size()) ? rawUv : -1;
                const int rawVn = resolveIdx(vnIdx, normals.size());
                const int rvn = (rawVn >= 0 && static_cast<std::size_t>(rawVn) < normals.size()) ? rawVn : -1;

                const ObjVertKey key{ri, ruv, rvn};
                auto it = vertCache.find(key);
                if (it != vertCache.end()) {
                    faceVerts.push_back(it->second);
                } else {
                    Vertex3D vert;
                    vert.position = positions[static_cast<std::size_t>(ri)];
                    if (ruv >= 0) {
                        vert.uv = uvs[static_cast<std::size_t>(ruv)];
                    }
                    if (rvn >= 0) {
                        vert.normal = normals[static_cast<std::size_t>(rvn)];
                    }
                    const std::uint32_t newIdx = static_cast<std::uint32_t>(mesh.vertices.size());
                    mesh.vertices.push_back(vert);
                    vertCache.emplace(key, newIdx);
                    faceVerts.push_back(newIdx);
                }
            }
            for (std::size_t k = 1; k + 1 < faceVerts.size(); ++k) {
                mesh.indices.push_back(faceVerts[0]);
                mesh.indices.push_back(faceVerts[k]);
                mesh.indices.push_back(faceVerts[k + 1]);
            }
        }
    }

    if (mesh.vertices.empty() || mesh.indices.empty()) {
        return Result<Mesh3DData>::err(ErrorCode::IoFailure, "OBJ contained no valid triangles");
    }

    if (normals.empty()) {
        for (auto& v : mesh.vertices) {
            v.normal = {0.0f, 0.0f, 0.0f};
        }
        for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            auto& a = mesh.vertices[mesh.indices[i]];
            auto& b = mesh.vertices[mesh.indices[i + 1]];
            auto& c = mesh.vertices[mesh.indices[i + 2]];
            const Vec3 fn = Vec3::cross(b.position - a.position, c.position - a.position);
            a.normal = a.normal + fn;
            b.normal = b.normal + fn;
            c.normal = c.normal + fn;
        }
        for (auto& v : mesh.vertices) {
            v.normal = v.normal.normalized({0.0f, 1.0f, 0.0f});
        }
    }
    mesh.recomputeTangents();
    mesh.recomputeBounds();
    return Result<Mesh3DData>::ok(std::move(mesh));
}

Result<Mesh3DData> MeshBuilder::loadObjFile(const std::string& path) {
    auto fileRes = AssetVFS::readFile(path, 64u * 1024u * 1024u);
    if (!fileRes) {
        return Result<Mesh3DData>::err(fileRes.error());
    }
    const auto& bytes = fileRes.value();
    return loadObjFromMemory(bytes.data(), bytes.size());
}

namespace {

struct JsonVal {
    enum class Kind { Null, Bool, Number, String, Array, Object };
    Kind kind = Kind::Null;
    bool bVal = false;
    double nVal = 0.0;
    std::string sVal;
    std::vector<JsonVal> arr;
    std::unordered_map<std::string, JsonVal> obj;

    const JsonVal* get(const char* key) const noexcept {
        if (kind != Kind::Object) return nullptr;
        auto it = obj.find(key);
        return (it != obj.end()) ? &it->second : nullptr;
    }
    double num(const char* key, double fallback = 0.0) const noexcept {
        const JsonVal* v = get(key);
        return (v != nullptr && v->kind == Kind::Number) ? v->nVal : fallback;
    }
    int integer(const char* key, int fallback = -1) const noexcept {
        const JsonVal* v = get(key);
        return (v != nullptr && v->kind == Kind::Number) ? static_cast<int>(v->nVal) : fallback;
    }
    bool boolean(const char* key, bool fallback = false) const noexcept {
        const JsonVal* v = get(key);
        return (v != nullptr && v->kind == Kind::Bool) ? v->bVal : fallback;
    }
    std::string str(const char* key, const char* fallback = "") const {
        const JsonVal* v = get(key);
        return (v != nullptr && v->kind == Kind::String) ? v->sVal : std::string(fallback);
    }
};

class MiniJsonParser {
public:
    MiniJsonParser(const char* src, std::size_t len) noexcept : p_(src), end_(src + len) {}

    bool parse(JsonVal& out) {
        skipWs();
        if (!parseValue(out, 0)) return false;
        skipWs();
        return true;
    }

private:
    void skipWs() noexcept {
        while (p_ < end_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r')) {
            ++p_;
        }
    }

    bool parseValue(JsonVal& out, int depth) {
        if (depth > 64) return false;
        skipWs();
        if (p_ >= end_) return false;
        const char ch = *p_;
        if (ch == '{') return parseObject(out, depth + 1);
        if (ch == '[') return parseArray(out, depth + 1);
        if (ch == '"') {
            out = JsonVal{};
            out.kind = JsonVal::Kind::String;
            return parseString(out.sVal);
        }
        if (ch == 't' && (end_ - p_) >= 4 && std::memcmp(p_, "true", 4) == 0) {
            p_ += 4;
            out = JsonVal{};
            out.kind = JsonVal::Kind::Bool;
            out.bVal = true;
            return true;
        }
        if (ch == 'f' && (end_ - p_) >= 5 && std::memcmp(p_, "false", 5) == 0) {
            p_ += 5;
            out = JsonVal{};
            out.kind = JsonVal::Kind::Bool;
            out.bVal = false;
            return true;
        }
        if (ch == 'n' && (end_ - p_) >= 4 && std::memcmp(p_, "null", 4) == 0) {
            p_ += 4;
            out = JsonVal{};
            return true;
        }
        if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch))) {
            const char* scan = p_;
            if (*scan == '-') {
                ++scan;
            }
            if (scan >= end_ || !std::isdigit(static_cast<unsigned char>(*scan))) {
                return false;
            }
            if (*scan == '0') {
                ++scan;
                if (scan < end_ && (*scan == 'x' || *scan == 'X' ||
                                     std::isdigit(static_cast<unsigned char>(*scan)))) {
                    return false;
                }
            } else {
                while (scan < end_ && std::isdigit(static_cast<unsigned char>(*scan))) {
                    ++scan;
                }
            }
            if (scan < end_ && *scan == '.') {
                ++scan;
                if (scan >= end_ || !std::isdigit(static_cast<unsigned char>(*scan))) {
                    return false;
                }
                while (scan < end_ && std::isdigit(static_cast<unsigned char>(*scan))) {
                    ++scan;
                }
            }
            if (scan < end_ && (*scan == 'e' || *scan == 'E')) {
                ++scan;
                if (scan < end_ && (*scan == '+' || *scan == '-')) {
                    ++scan;
                }
                if (scan >= end_ || !std::isdigit(static_cast<unsigned char>(*scan))) {
                    return false;
                }
                while (scan < end_ && std::isdigit(static_cast<unsigned char>(*scan))) {
                    ++scan;
                }
            }
            double v = 0.0;
#if defined(__ANDROID__)
            char numBuf[128];
            const std::size_t nLen = static_cast<std::size_t>(scan - p_);
            if (nLen == 0 || nLen >= sizeof(numBuf)) {
                return false;
            }
            std::memcpy(numBuf, p_, nLen);
            numBuf[nLen] = '\0';
            char* endPtr = nullptr;
            v = std::strtod(numBuf, &endPtr);
            if (endPtr != numBuf + nLen || !std::isfinite(v)) {
                return false;
            }
#else
            const auto [ptr, ec] = std::from_chars(p_, scan, v);
            if (ec != std::errc{} || ptr != scan || !std::isfinite(v)) {
                return false;
            }
#endif
            p_ = scan;
            out = JsonVal{};
            out.kind = JsonVal::Kind::Number;
            out.nVal = v;
            return true;
        }
        return false;
    }

    bool parseString(std::string& out) {
        if (p_ >= end_ || *p_ != '"') return false;
        ++p_;
        out.clear();
        while (p_ < end_) {
            const char c = *p_++;
            if (c == '"') return true;
            if (c == '\\') {
                if (p_ >= end_) return false;
                const char esc = *p_++;
                switch (esc) {
                case '"': case '\\': case '/': out.push_back(esc); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u':
                    if ((end_ - p_) >= 4) p_ += 4;
                    out.push_back('?');
                    break;
                default: out.push_back(esc); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parseArray(JsonVal& out, int depth) {
        ++p_;
        out = JsonVal{};
        out.kind = JsonVal::Kind::Array;
        skipWs();
        if (p_ < end_ && *p_ == ']') { ++p_; return true; }
        while (p_ < end_) {
            JsonVal elem;
            if (!parseValue(elem, depth)) return false;
            out.arr.push_back(std::move(elem));
            skipWs();
            if (p_ < end_ && *p_ == ',') { ++p_; continue; }
            if (p_ < end_ && *p_ == ']') { ++p_; return true; }
            return false;
        }
        return false;
    }

    bool parseObject(JsonVal& out, int depth) {
        ++p_;
        out = JsonVal{};
        out.kind = JsonVal::Kind::Object;
        skipWs();
        if (p_ < end_ && *p_ == '}') { ++p_; return true; }
        while (p_ < end_) {
            skipWs();
            std::string key;
            if (!parseString(key)) return false;
            skipWs();
            if (p_ >= end_ || *p_ != ':') return false;
            ++p_;
            JsonVal val;
            if (!parseValue(val, depth)) return false;
            out.obj.emplace(std::move(key), std::move(val));
            skipWs();
            if (p_ < end_ && *p_ == ',') { ++p_; continue; }
            if (p_ < end_ && *p_ == '}') { ++p_; return true; }
            return false;
        }
        return false;
    }

    const char* p_ = nullptr;
    const char* end_ = nullptr;
};

std::uint32_t readU32LE(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8u) |
           (static_cast<std::uint32_t>(p[2]) << 16u) |
           (static_cast<std::uint32_t>(p[3]) << 24u);
}

std::size_t gltfComponentBytes(int compType) noexcept {
    switch (compType) {
    case 5120: case 5121: return 1;
    case 5122: case 5123: return 2;
    case 5125: case 5126: return 4;
    default: return 0;
    }
}

std::size_t gltfTypeComponents(const std::string& typeStr) noexcept {
    if (typeStr == "SCALAR") return 1;
    if (typeStr == "VEC2") return 2;
    if (typeStr == "VEC3") return 3;
    if (typeStr == "VEC4") return 4;
    if (typeStr == "MAT4") return 16;
    return 0;
}

float readAccessorScalarAsFloat(const std::uint8_t* elemPtr, int compType, bool normalized) noexcept {
    switch (compType) {
    case 5126: {
        float v = 0.0f;
        std::memcpy(&v, elemPtr, sizeof(float));
        return v;
    }
    case 5121: {
        const std::uint8_t v = *elemPtr;
        return normalized ? (static_cast<float>(v) / 255.0f) : static_cast<float>(v);
    }
    case 5120: {
        const std::int8_t v = static_cast<std::int8_t>(*elemPtr);
        return normalized ? std::max(-1.0f, static_cast<float>(v) / 127.0f) : static_cast<float>(v);
    }
    case 5123: {
        std::uint16_t v = 0;
        std::memcpy(&v, elemPtr, sizeof(std::uint16_t));
        return normalized ? (static_cast<float>(v) / 65535.0f) : static_cast<float>(v);
    }
    case 5122: {
        std::int16_t v = 0;
        std::memcpy(&v, elemPtr, sizeof(std::int16_t));
        return normalized ? std::max(-1.0f, static_cast<float>(v) / 32767.0f) : static_cast<float>(v);
    }
    case 5125: {
        std::uint32_t v = 0;
        std::memcpy(&v, elemPtr, sizeof(std::uint32_t));
        return static_cast<float>(v);
    }
    default: return 0.0f;
    }
}

std::uint32_t readAccessorIndexU32(const std::uint8_t* elemPtr, int compType) noexcept {
    switch (compType) {
    case 5121: return static_cast<std::uint32_t>(*elemPtr);
    case 5123: {
        std::uint16_t v = 0;
        std::memcpy(&v, elemPtr, sizeof(std::uint16_t));
        return static_cast<std::uint32_t>(v);
    }
    case 5125: {
        std::uint32_t v = 0;
        std::memcpy(&v, elemPtr, sizeof(std::uint32_t));
        return v;
    }
    default: return 0u;
    }
}

Mat4 gltfNodeLocalMatrix(const JsonVal& node) noexcept {
    if (const auto* matArr = node.get("matrix"); matArr != nullptr && matArr->kind == JsonVal::Kind::Array && matArr->arr.size() == 16) {
        Mat4 m{};
        for (std::size_t i = 0; i < 16; ++i) {
            m.m[i] = static_cast<float>(matArr->arr[i].nVal);
        }
        return m;
    }
    Vec3 t{0.0f, 0.0f, 0.0f};
    Quat r = Quat::identity();
    Vec3 s{1.0f, 1.0f, 1.0f};
    if (const auto* ta = node.get("translation"); ta != nullptr && ta->kind == JsonVal::Kind::Array && ta->arr.size() == 3) {
        t = {static_cast<float>(ta->arr[0].nVal), static_cast<float>(ta->arr[1].nVal), static_cast<float>(ta->arr[2].nVal)};
    }
    if (const auto* ra = node.get("rotation"); ra != nullptr && ra->kind == JsonVal::Kind::Array && ra->arr.size() == 4) {
        r = Quat{static_cast<float>(ra->arr[0].nVal), static_cast<float>(ra->arr[1].nVal),
                 static_cast<float>(ra->arr[2].nVal), static_cast<float>(ra->arr[3].nVal)}.normalized();
    }
    if (const auto* sa = node.get("scale"); sa != nullptr && sa->kind == JsonVal::Kind::Array && sa->arr.size() == 3) {
        s = {static_cast<float>(sa->arr[0].nVal), static_cast<float>(sa->arr[1].nVal), static_cast<float>(sa->arr[2].nVal)};
    }
    return Math3D::translation(t) * Math3D::fromQuat(r) * Math3D::scale(s);
}

Mat4 invertUpper3x3Transpose(const Mat4& mat) noexcept {
    Mat4 out = Mat4::identity();
    const float* m = mat.m.data();
    const float c00 = m[5] * m[10] - m[9] * m[6];
    const float c01 = -(m[1] * m[10] - m[9] * m[2]);
    const float c02 = m[1] * m[6] - m[5] * m[2];
    const float c10 = -(m[4] * m[10] - m[8] * m[6]);
    const float c11 = m[0] * m[10] - m[8] * m[2];
    const float c12 = -(m[0] * m[6] - m[4] * m[2]);
    const float c20 = m[4] * m[9] - m[8] * m[5];
    const float c21 = -(m[0] * m[9] - m[8] * m[1]);
    const float c22 = m[0] * m[5] - m[4] * m[1];
    const float det = m[0] * c00 + m[4] * c01 + m[8] * c02;
    if (std::abs(det) > 1e-8f) {
        const float inv = 1.0f / det;
        out.m[0] = c00 * inv; out.m[4] = c01 * inv; out.m[8]  = c02 * inv;
        out.m[1] = c10 * inv; out.m[5] = c11 * inv; out.m[9]  = c12 * inv;
        out.m[2] = c20 * inv; out.m[6] = c21 * inv; out.m[10] = c22 * inv;
    }
    return out;
}

bool decodeBase64(std::string_view input, std::vector<std::uint8_t>& out) {
    static constexpr int kInvalid = -1;
    auto valOf = [](unsigned char c) noexcept -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return kInvalid;
    };
    out.clear();
    out.reserve((input.size() * 3u) / 4u + 4u);
    int val = 0;
    int valb = -8;
    for (char rawC : input) {
        const auto c = static_cast<unsigned char>(rawC);
        if (c == '=') break;
        if (std::isspace(c)) continue;
        const int d = valOf(c);
        if (d == kInvalid) return false;
        val = (val << 6) + d;
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<std::uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return true;
}

bool decodeDataUri(const std::string& uri, std::vector<std::uint8_t>& outBytes) {
    if (uri.rfind("data:", 0) != 0) {
        return false;
    }
    const std::size_t comma = uri.find(',');
    if (comma == std::string::npos) {
        return false;
    }
    const std::string_view header(uri.data(), comma);
    const std::string_view payload(uri.data() + comma + 1u, uri.size() - comma - 1u);
    if (header.find(";base64") != std::string_view::npos) {
        return decodeBase64(payload, outBytes);
    }
    return false;
}

std::string resolveGltfResourcePath(const std::string& baseDir, const std::string& uri) {
    if (uri.empty() || uri.rfind("data:", 0) == 0) {
        return uri;
    }
    namespace fs = std::filesystem;
    const fs::path raw(uri);
    if (raw.is_absolute() && AssetVFS::exists(uri)) {
        return uri;
    }
    if (!baseDir.empty()) {
        const fs::path base(baseDir);
        const std::array<fs::path, 4> candidates = {
            base / raw,
            base / "Textures" / raw.filename(),
            base.parent_path() / "Textures" / raw.filename(),
            base.parent_path().parent_path() / "Textures" / raw.filename(),
        };
        for (const auto& c : candidates) {
            const std::string s = c.lexically_normal().generic_string();
            if (AssetVFS::exists(s)) {
                return s;
            }
        }
        return (base / raw).lexically_normal().generic_string();
    }
    return uri;
}

Result<GlbRiggedAsset> parseGltfJsonDocument(const char* jsonText,
                                             std::size_t jsonLen,
                                             std::vector<std::vector<std::uint8_t>> ownedBuffers,
                                             const std::uint8_t* binChunkPtr,
                                             std::size_t binChunkLen,
                                             const std::string& baseDir,
                                             bool bakeNodeTransforms) {
    JsonVal root;
    MiniJsonParser parser(jsonText, jsonLen);
    if (!parser.parse(root) || root.kind != JsonVal::Kind::Object) {
        return Result<GlbRiggedAsset>::err(ErrorCode::IoFailure, "Failed to parse glTF JSON");
    }

    struct BufferSpan {
        const std::uint8_t* data = nullptr;
        std::size_t size = 0;
    };
    std::vector<BufferSpan> buffersSpan;
    if (binChunkPtr != nullptr && binChunkLen > 0u) {
        buffersSpan.push_back({binChunkPtr, binChunkLen});
    } else if (!ownedBuffers.empty()) {
        for (const auto& b : ownedBuffers) {
            buffersSpan.push_back({b.data(), b.size()});
        }
    }

    // Load external or data-URI buffers declared in glTF JSON when not already supplied by GLB chunk.
    if (const JsonVal* jBufs = root.get("buffers"); jBufs != nullptr && jBufs->kind == JsonVal::Kind::Array) {
        for (std::size_t bi = 0; bi < jBufs->arr.size(); ++bi) {
            if (bi < buffersSpan.size() && buffersSpan[bi].data != nullptr) {
                continue;
            }
            const std::string uri = jBufs->arr[bi].str("uri", "");
            std::vector<std::uint8_t> bufData;
            if (!decodeDataUri(uri, bufData) && !uri.empty()) {
                const std::string resolved = resolveGltfResourcePath(baseDir, uri);
                auto readRes = AssetVFS::readFile(resolved, 128u * 1024u * 1024u);
                if (readRes) {
                    bufData = std::move(readRes.value());
                }
            }
            if (bi >= ownedBuffers.size()) {
                ownedBuffers.resize(bi + 1u);
            }
            ownedBuffers[bi] = std::move(bufData);
            if (bi >= buffersSpan.size()) {
                buffersSpan.resize(bi + 1u);
            }
            buffersSpan[bi] = {ownedBuffers[bi].data(), ownedBuffers[bi].size()};
        }
    }

    const JsonVal* bufferViews = root.get("bufferViews");
    const JsonVal* accessors = root.get("accessors");
    const JsonVal* meshes = root.get("meshes");
    const JsonVal* nodes = root.get("nodes");
    const JsonVal* materials = root.get("materials");
    const JsonVal* textures = root.get("textures");
    const JsonVal* images = root.get("images");

    if (accessors == nullptr || bufferViews == nullptr || meshes == nullptr ||
        accessors->kind != JsonVal::Kind::Array || bufferViews->kind != JsonVal::Kind::Array ||
        meshes->kind != JsonVal::Kind::Array) {
        return Result<GlbRiggedAsset>::err(ErrorCode::IoFailure, "glTF missing accessors/bufferViews/meshes");
    }

    struct AccessorSlice {
        const std::uint8_t* base = nullptr;
        std::size_t stride = 0;
        std::size_t count = 0;
        int compType = 0;
        std::size_t numComps = 0;
        bool normalized = false;
    };

    auto readNonNegSize = [](const JsonVal& objVal, const char* key, std::size_t fallback, std::size_t& outSize) -> bool {
        const JsonVal* v = objVal.get(key);
        if (v == nullptr) {
            outSize = fallback;
            return true;
        }
        if (v->kind != JsonVal::Kind::Number || !std::isfinite(v->nVal) ||
            v->nVal < 0.0 || v->nVal > static_cast<double>(std::numeric_limits<std::uint32_t>::max())) {
            return false;
        }
        outSize = static_cast<std::size_t>(v->nVal);
        return true;
    };

    auto getBufferForView = [&](const JsonVal& bv) -> BufferSpan {
        const int bufIdx = bv.integer("buffer", 0);
        if (bufIdx < 0 || static_cast<std::size_t>(bufIdx) >= buffersSpan.size()) {
            return {};
        }
        return buffersSpan[static_cast<std::size_t>(bufIdx)];
    };

    auto getAccessor = [&](int accIdx, AccessorSlice& out) -> bool {
        if (accIdx < 0 || static_cast<std::size_t>(accIdx) >= accessors->arr.size()) {
            return false;
        }
        const JsonVal& acc = accessors->arr[static_cast<std::size_t>(accIdx)];
        const int bvIdx = acc.integer("bufferView", -1);
        if (bvIdx < 0 || static_cast<std::size_t>(bvIdx) >= bufferViews->arr.size()) {
            return false;
        }
        const JsonVal& bv = bufferViews->arr[static_cast<std::size_t>(bvIdx)];
        const BufferSpan buf = getBufferForView(bv);
        if (buf.data == nullptr || buf.size == 0u) {
            return false;
        }
        std::size_t bvOffset = 0u;
        std::size_t accOffset = 0u;
        std::size_t accCount = 0u;
        if (!readNonNegSize(bv, "byteOffset", 0u, bvOffset) ||
            !readNonNegSize(acc, "byteOffset", 0u, accOffset) ||
            !readNonNegSize(acc, "count", 0u, accCount)) {
            return false;
        }
        out.compType = acc.integer("componentType", 0);
        out.count = accCount;
        out.numComps = gltfTypeComponents(acc.str("type", ""));
        out.normalized = acc.boolean("normalized", false);
        const std::size_t elemBytes = gltfComponentBytes(out.compType) * out.numComps;
        if (elemBytes == 0u || out.count == 0u) return false;

        std::size_t bvStride = elemBytes;
        if (bv.get("byteStride") != nullptr) {
            if (!readNonNegSize(bv, "byteStride", 0u, bvStride) || bvStride < elemBytes || bvStride > 4096u) {
                return false;
            }
        }
        out.stride = bvStride;

        if (out.count - 1u > (buf.size / out.stride)) {
            return false;
        }
        const std::size_t accSpan = (out.count - 1u) * out.stride + elemBytes;
        if (bvOffset > buf.size || accOffset > buf.size - bvOffset) {
            return false;
        }
        const std::size_t start = bvOffset + accOffset;
        if (accSpan > buf.size - start) {
            return false;
        }
        if (bv.get("byteLength") != nullptr) {
            std::size_t bvLength = 0u;
            if (!readNonNegSize(bv, "byteLength", 0u, bvLength) || bvLength > buf.size - bvOffset ||
                accOffset > bvLength || accSpan > bvLength - accOffset) {
                return false;
            }
        }
        out.base = buf.data + start;
        return true;
    };

    auto extractImageRef = [&](const JsonVal* texInfo,
                               std::string& outUri,
                               std::vector<std::uint8_t>& outBytes) -> bool {
        if (texInfo == nullptr) return false;
        const int texIdx = texInfo->integer("index", -1);
        if (textures == nullptr || textures->kind != JsonVal::Kind::Array ||
            texIdx < 0 || static_cast<std::size_t>(texIdx) >= textures->arr.size()) {
            return false;
        }
        const int srcIdx = textures->arr[static_cast<std::size_t>(texIdx)].integer("source", -1);
        if (images == nullptr || images->kind != JsonVal::Kind::Array ||
            srcIdx < 0 || static_cast<std::size_t>(srcIdx) >= images->arr.size()) {
            return false;
        }
        const JsonVal& imgJson = images->arr[static_cast<std::size_t>(srcIdx)];
        const std::string rawUri = imgJson.str("uri", "");
        if (!rawUri.empty()) {
            if (!decodeDataUri(rawUri, outBytes)) {
                outUri = resolveGltfResourcePath(baseDir, rawUri);
            }
        }
        const int imgBv = imgJson.integer("bufferView", -1);
        if (imgBv >= 0 && static_cast<std::size_t>(imgBv) < bufferViews->arr.size()) {
            const JsonVal& bv = bufferViews->arr[static_cast<std::size_t>(imgBv)];
            const BufferSpan buf = getBufferForView(bv);
            const std::size_t off = static_cast<std::size_t>(std::max(0, bv.integer("byteOffset", 0)));
            const std::size_t len = static_cast<std::size_t>(std::max(0, bv.integer("byteLength", 0)));
            if (buf.data != nullptr && off <= buf.size && len <= buf.size - off && len > 0u) {
                outBytes.assign(buf.data + off, buf.data + off + len);
            }
        }
        return !outUri.empty() || !outBytes.empty();
    };

    GlbRiggedAsset assetOut;

    auto emitMeshForNode = [&](int meshIdx, const std::string& nodeName, const Mat4& worldMat, int skinIdx) {
        if (meshIdx < 0 || static_cast<std::size_t>(meshIdx) >= meshes->arr.size()) return;
        const JsonVal& meshJson = meshes->arr[static_cast<std::size_t>(meshIdx)];
        const JsonVal* prims = meshJson.get("primitives");
        if (prims == nullptr || prims->kind != JsonVal::Kind::Array) return;
        const bool skinnedNode = (skinIdx >= 0);
        const Mat4 bakeMat = (skinnedNode || !bakeNodeTransforms) ? Mat4::identity() : worldMat;
        const Mat4 normMat = invertUpper3x3Transpose(bakeMat);

        for (const JsonVal& prim : prims->arr) {
            const int mode = prim.integer("mode", 4);
            if (mode != 4) continue;
            const JsonVal* attrs = prim.get("attributes");
            if (attrs == nullptr) continue;

            const int posIdx = attrs->integer("POSITION", -1);
            AccessorSlice posAcc{};
            if (!getAccessor(posIdx, posAcc) || posAcc.numComps < 3u) continue;

            AccessorSlice normAcc{};
            const bool hasNorm = getAccessor(attrs->integer("NORMAL", -1), normAcc) && normAcc.numComps >= 3u;
            AccessorSlice uvAcc{};
            const bool hasUv = getAccessor(attrs->integer("TEXCOORD_0", -1), uvAcc) && uvAcc.numComps >= 2u;
            AccessorSlice jointsAcc{};
            const bool hasJoints = getAccessor(attrs->integer("JOINTS_0", -1), jointsAcc) && jointsAcc.numComps >= 4u;
            AccessorSlice weightsAcc{};
            const bool hasWeights = getAccessor(attrs->integer("WEIGHTS_0", -1), weightsAcc) && weightsAcc.numComps >= 4u;

            GlbSubMesh sub;
            sub.nodeName = nodeName;
            sub.nodeWorldTransform = worldMat;
            sub.isSkinned = skinnedNode || (hasJoints && hasWeights);
            sub.geometry.vertices.resize(posAcc.count);
            for (std::size_t v = 0; v < posAcc.count; ++v) {
                const std::uint8_t* pp = posAcc.base + v * posAcc.stride;
                const std::size_t csz = gltfComponentBytes(posAcc.compType);
                const Vec3 localP{
                    readAccessorScalarAsFloat(pp, posAcc.compType, posAcc.normalized),
                    readAccessorScalarAsFloat(pp + csz, posAcc.compType, posAcc.normalized),
                    readAccessorScalarAsFloat(pp + csz * 2u, posAcc.compType, posAcc.normalized),
                };
                Vertex3D vert;
                vert.position = Math3D::transformPoint(bakeMat, localP);
                if (hasNorm && v < normAcc.count) {
                    const std::uint8_t* np = normAcc.base + v * normAcc.stride;
                    const std::size_t nsz = gltfComponentBytes(normAcc.compType);
                    const Vec3 localN{
                        readAccessorScalarAsFloat(np, normAcc.compType, normAcc.normalized),
                        readAccessorScalarAsFloat(np + nsz, normAcc.compType, normAcc.normalized),
                        readAccessorScalarAsFloat(np + nsz * 2u, normAcc.compType, normAcc.normalized),
                    };
                    vert.normal = Math3D::transformVector(normMat, localN).normalized({0.0f, 1.0f, 0.0f});
                }
                if (hasUv && v < uvAcc.count) {
                    const std::uint8_t* up = uvAcc.base + v * uvAcc.stride;
                    const std::size_t usz = gltfComponentBytes(uvAcc.compType);
                    vert.uv.x = readAccessorScalarAsFloat(up, uvAcc.compType, uvAcc.normalized);
                    vert.uv.y = readAccessorScalarAsFloat(up + usz, uvAcc.compType, uvAcc.normalized);
                }
                if (hasJoints && v < jointsAcc.count) {
                    const std::uint8_t* jp = jointsAcc.base + v * jointsAcc.stride;
                    const std::size_t jsz = gltfComponentBytes(jointsAcc.compType);
                    for (std::size_t k = 0; k < 4u; ++k) {
                        const std::uint32_t jv = readAccessorIndexU32(jp + jsz * k, jointsAcc.compType);
                        vert.joints[k] = static_cast<std::uint16_t>(std::min<std::uint32_t>(jv, kMaxSkinBones - 1u));
                    }
                }
                if (hasWeights && v < weightsAcc.count) {
                    const std::uint8_t* wp = weightsAcc.base + v * weightsAcc.stride;
                    const std::size_t wsz = gltfComponentBytes(weightsAcc.compType);
                    float wSum = 0.0f;
                    for (std::size_t k = 0; k < 4u; ++k) {
                        vert.weights[k] = std::max(0.0f, readAccessorScalarAsFloat(wp + wsz * k, weightsAcc.compType, weightsAcc.normalized));
                        wSum += vert.weights[k];
                    }
                    if (wSum > 1e-5f) {
                        const float invW = 1.0f / wSum;
                        for (std::size_t k = 0; k < 4u; ++k) vert.weights[k] *= invW;
                    } else {
                        vert.weights[0] = 1.0f; vert.weights[1] = 0.0f; vert.weights[2] = 0.0f; vert.weights[3] = 0.0f;
                    }
                }
                sub.geometry.vertices[v] = vert;
            }

            AccessorSlice idxAcc{};
            if (getAccessor(prim.integer("indices", -1), idxAcc) && idxAcc.numComps == 1u) {
                sub.geometry.indices.reserve(idxAcc.count);
                for (std::size_t k = 0; k < idxAcc.count; ++k) {
                    const std::uint32_t idx = readAccessorIndexU32(idxAcc.base + k * idxAcc.stride, idxAcc.compType);
                    if (idx < posAcc.count) {
                        sub.geometry.indices.push_back(idx);
                    }
                }
            } else {
                sub.geometry.indices.reserve(posAcc.count);
                for (std::size_t k = 0; k < posAcc.count; ++k) {
                    sub.geometry.indices.push_back(static_cast<std::uint32_t>(k));
                }
            }

            if (sub.geometry.indices.size() < 3u) continue;

            if (!hasNorm) {
                for (auto& v : sub.geometry.vertices) v.normal = {0.0f, 0.0f, 0.0f};
                for (std::size_t i = 0; i + 2 < sub.geometry.indices.size(); i += 3) {
                    auto& a = sub.geometry.vertices[sub.geometry.indices[i]];
                    auto& b = sub.geometry.vertices[sub.geometry.indices[i + 1]];
                    auto& c = sub.geometry.vertices[sub.geometry.indices[i + 2]];
                    const Vec3 fn = Vec3::cross(b.position - a.position, c.position - a.position);
                    a.normal = a.normal + fn;
                    b.normal = b.normal + fn;
                    c.normal = c.normal + fn;
                }
                for (auto& v : sub.geometry.vertices) {
                    v.normal = v.normal.normalized({0.0f, 1.0f, 0.0f});
                }
            }

            const int matIdx = prim.integer("material", -1);
            if (materials != nullptr && materials->kind == JsonVal::Kind::Array &&
                matIdx >= 0 && static_cast<std::size_t>(matIdx) < materials->arr.size()) {
                const JsonVal& mat = materials->arr[static_cast<std::size_t>(matIdx)];
                sub.materialName = mat.str("name", "");
                sub.doubleSided = mat.boolean("doubleSided", false);
                const std::string alphaMode = mat.str("alphaMode", "OPAQUE");
                if (alphaMode == "BLEND") {
                    sub.alphaBlend = true;
                } else if (alphaMode == "MASK") {
                    sub.alphaCutoff = static_cast<float>(mat.num("alphaCutoff", 0.5));
                }
                if (const JsonVal* ef = mat.get("emissiveFactor");
                    ef != nullptr && ef->kind == JsonVal::Kind::Array && ef->arr.size() >= 3) {
                    sub.emissiveFactor = {
                        static_cast<float>(ef->arr[0].nVal),
                        static_cast<float>(ef->arr[1].nVal),
                        static_cast<float>(ef->arr[2].nVal),
                        1.0f,
                    };
                }
                (void)extractImageRef(mat.get("normalTexture"),
                                      sub.normalTextureUri, sub.embeddedNormalTextureBytes);
                (void)extractImageRef(mat.get("occlusionTexture"),
                                      sub.occlusionTextureUri, sub.embeddedOcclusionTextureBytes);
                (void)extractImageRef(mat.get("emissiveTexture"),
                                      sub.emissiveTextureUri, sub.embeddedEmissiveTextureBytes);

                if (const JsonVal* pbr = mat.get("pbrMetallicRoughness")) {
                    sub.hasMetallicRoughnessTexture = extractImageRef(
                        pbr->get("metallicRoughnessTexture"),
                        sub.metallicRoughnessTextureUri,
                        sub.embeddedMetallicRoughnessTextureBytes);
                    sub.metallicFactor = static_cast<float>(
                        pbr->num("metallicFactor", sub.hasMetallicRoughnessTexture ? 1.0 : 0.0));
                    sub.roughnessFactor = static_cast<float>(
                        pbr->num("roughnessFactor", sub.hasMetallicRoughnessTexture ? 1.0 : 0.7));
                    if (const JsonVal* bcf = pbr->get("baseColorFactor");
                        bcf != nullptr && bcf->kind == JsonVal::Kind::Array && bcf->arr.size() >= 3) {
                        sub.baseColorFactor = {
                            static_cast<float>(bcf->arr[0].nVal),
                            static_cast<float>(bcf->arr[1].nVal),
                            static_cast<float>(bcf->arr[2].nVal),
                            (bcf->arr.size() >= 4) ? static_cast<float>(bcf->arr[3].nVal) : 1.0f,
                        };
                    }
                    (void)extractImageRef(pbr->get("baseColorTexture"),
                                          sub.textureUri, sub.embeddedTextureBytes);
                }
            }

            sub.geometry.recomputeTangents();
            sub.geometry.recomputeBounds();
            assetOut.submeshes.push_back(std::move(sub));
        }
    };

    int primarySkinIdx = -1;
    std::unordered_map<int, int> nodeParentMap;
    if (nodes != nullptr && nodes->kind == JsonVal::Kind::Array && !nodes->arr.empty()) {
        for (std::size_t ni = 0; ni < nodes->arr.size(); ++ni) {
            if (const JsonVal* ch = nodes->arr[ni].get("children"); ch != nullptr && ch->kind == JsonVal::Kind::Array) {
                for (const JsonVal& c : ch->arr) {
                    if (c.kind == JsonVal::Kind::Number) {
                        nodeParentMap[static_cast<int>(c.nVal)] = static_cast<int>(ni);
                    }
                }
            }
        }

        std::vector<int> rootNodes;
        const JsonVal* scenes = root.get("scenes");
        const int sceneIdx = std::max(0, root.integer("scene", 0));
        if (scenes != nullptr && scenes->kind == JsonVal::Kind::Array &&
            static_cast<std::size_t>(sceneIdx) < scenes->arr.size()) {
            if (const JsonVal* sn = scenes->arr[static_cast<std::size_t>(sceneIdx)].get("nodes");
                sn != nullptr && sn->kind == JsonVal::Kind::Array) {
                for (const JsonVal& nIdx : sn->arr) {
                    if (nIdx.kind == JsonVal::Kind::Number) {
                        rootNodes.push_back(static_cast<int>(nIdx.nVal));
                    }
                }
            }
        }
        if (rootNodes.empty()) {
            rootNodes.push_back(0);
        }

        std::vector<std::uint8_t> visitedNodes(nodes->arr.size(), 0u);
        auto traverseNode = [&](auto& self, int nodeIdx, const Mat4& parentWorld, int depth) -> void {
            if (depth > 64 || nodeIdx < 0 || static_cast<std::size_t>(nodeIdx) >= nodes->arr.size()) return;
            const std::size_t ui = static_cast<std::size_t>(nodeIdx);
            if (visitedNodes[ui] != 0u) return;
            visitedNodes[ui] = 1u;
            const JsonVal& node = nodes->arr[ui];
            const Mat4 world = parentWorld * gltfNodeLocalMatrix(node);
            const int meshIdx = node.integer("mesh", -1);
            const int skinIdx = node.integer("skin", -1);
            if (skinIdx >= 0 && primarySkinIdx < 0) {
                primarySkinIdx = skinIdx;
                assetOut.armatureTransform = parentWorld;
            }
            if (meshIdx >= 0) {
                emitMeshForNode(meshIdx, node.str("name", ""), world, skinIdx);
            }
            if (const JsonVal* children = node.get("children"); children != nullptr && children->kind == JsonVal::Kind::Array) {
                for (const JsonVal& ch : children->arr) {
                    if (ch.kind == JsonVal::Kind::Number) {
                        self(self, static_cast<int>(ch.nVal), world, depth + 1);
                    }
                }
            }
        };

        for (int rn : rootNodes) {
            traverseNode(traverseNode, rn, Mat4::identity(), 0);
        }
    } else {
        for (std::size_t m = 0; m < meshes->arr.size(); ++m) {
            emitMeshForNode(static_cast<int>(m), "", Mat4::identity(), -1);
        }
    }

    if (assetOut.submeshes.empty()) {
        return Result<GlbRiggedAsset>::err(ErrorCode::IoFailure, "glTF contained no renderable triangle primitives");
    }

    // Parse glTF skins -> Skeleton3D
    std::unordered_map<int, std::uint32_t> nodeToJoint;
    const JsonVal* skins = root.get("skins");
    if (skins != nullptr && skins->kind == JsonVal::Kind::Array && !skins->arr.empty() &&
        nodes != nullptr && nodes->kind == JsonVal::Kind::Array) {
        const int useSkin = (primarySkinIdx >= 0 && static_cast<std::size_t>(primarySkinIdx) < skins->arr.size())
                                ? primarySkinIdx : 0;
        const JsonVal& skinJson = skins->arr[static_cast<std::size_t>(useSkin)];
        if (const JsonVal* jArr = skinJson.get("joints"); jArr != nullptr && jArr->kind == JsonVal::Kind::Array) {
            AccessorSlice ibmAcc{};
            const bool hasIbm = getAccessor(skinJson.integer("inverseBindMatrices", -1), ibmAcc) && ibmAcc.numComps == 16u;

            const std::size_t jCount = std::min<std::size_t>(jArr->arr.size(), kMaxSkinBones);
            assetOut.skeleton.joints.resize(jCount);
            std::vector<int> jointNodeIndices(jCount, -1);

            for (std::size_t j = 0; j < jCount; ++j) {
                const int nodeIdx = (jArr->arr[j].kind == JsonVal::Kind::Number) ? static_cast<int>(jArr->arr[j].nVal) : -1;
                jointNodeIndices[j] = nodeIdx;
                if (nodeIdx >= 0) {
                    nodeToJoint[nodeIdx] = static_cast<std::uint32_t>(j);
                }
            }

            for (std::size_t j = 0; j < jCount; ++j) {
                Joint3D& joint = assetOut.skeleton.joints[j];
                const int nodeIdx = jointNodeIndices[j];
                if (nodeIdx >= 0 && static_cast<std::size_t>(nodeIdx) < nodes->arr.size()) {
                    const JsonVal& node = nodes->arr[static_cast<std::size_t>(nodeIdx)];
                    joint.name = node.str("name", ("Joint_" + std::to_string(j)).c_str());
                    if (auto pit = nodeParentMap.find(nodeIdx); pit != nodeParentMap.end()) {
                        if (auto jit = nodeToJoint.find(pit->second); jit != nodeToJoint.end()) {
                            joint.parentIndex = static_cast<std::int32_t>(jit->second);
                        }
                    }
                    if (const auto* ta = node.get("translation"); ta != nullptr && ta->kind == JsonVal::Kind::Array && ta->arr.size() == 3) {
                        joint.restTranslation = {static_cast<float>(ta->arr[0].nVal), static_cast<float>(ta->arr[1].nVal), static_cast<float>(ta->arr[2].nVal)};
                    }
                    if (const auto* ra = node.get("rotation"); ra != nullptr && ra->kind == JsonVal::Kind::Array && ra->arr.size() == 4) {
                        joint.restRotation = Quat{static_cast<float>(ra->arr[0].nVal), static_cast<float>(ra->arr[1].nVal),
                                                  static_cast<float>(ra->arr[2].nVal), static_cast<float>(ra->arr[3].nVal)}.normalized();
                    }
                    if (const auto* sa = node.get("scale"); sa != nullptr && sa->kind == JsonVal::Kind::Array && sa->arr.size() == 3) {
                        joint.restScale = {static_cast<float>(sa->arr[0].nVal), static_cast<float>(sa->arr[1].nVal), static_cast<float>(sa->arr[2].nVal)};
                    }
                }
                if (hasIbm && j < ibmAcc.count) {
                    const std::uint8_t* mp = ibmAcc.base + j * ibmAcc.stride;
                    const std::size_t csz = gltfComponentBytes(ibmAcc.compType);
                    for (std::size_t k = 0; k < 16u; ++k) {
                        joint.inverseBindMatrix.m[k] = readAccessorScalarAsFloat(mp + csz * k, ibmAcc.compType, ibmAcc.normalized);
                    }
                }
            }
        }
    }

    // Parse glTF animations -> std::vector<AnimationClip3D>
    const JsonVal* anims = root.get("animations");
    if (anims != nullptr && anims->kind == JsonVal::Kind::Array && !nodeToJoint.empty()) {
        for (std::size_t ai = 0; ai < anims->arr.size(); ++ai) {
            const JsonVal& animJson = anims->arr[ai];
            const JsonVal* samplers = animJson.get("samplers");
            const JsonVal* channels = animJson.get("channels");
            if (samplers == nullptr || channels == nullptr ||
                samplers->kind != JsonVal::Kind::Array || channels->kind != JsonVal::Kind::Array) {
                continue;
            }

            AnimationClip3D clip;
            clip.name = animJson.str("name", ("Anim_" + std::to_string(ai)).c_str());

            for (const JsonVal& chJson : channels->arr) {
                const int sampIdx = chJson.integer("sampler", -1);
                const JsonVal* target = chJson.get("target");
                if (target == nullptr || sampIdx < 0 || static_cast<std::size_t>(sampIdx) >= samplers->arr.size()) {
                    continue;
                }
                const int targetNode = target->integer("node", -1);
                auto jit = nodeToJoint.find(targetNode);
                if (jit == nodeToJoint.end()) {
                    continue;
                }
                const std::string pathStr = target->str("path", "");
                AnimationChannel3D::Path path{};
                if (pathStr == "translation") path = AnimationChannel3D::Path::Translation;
                else if (pathStr == "rotation") path = AnimationChannel3D::Path::Rotation;
                else if (pathStr == "scale") path = AnimationChannel3D::Path::Scale;
                else continue;

                const JsonVal& sampJson = samplers->arr[static_cast<std::size_t>(sampIdx)];
                AccessorSlice inAcc{}, outAcc{};
                if (!getAccessor(sampJson.integer("input", -1), inAcc) || inAcc.numComps != 1u ||
                    !getAccessor(sampJson.integer("output", -1), outAcc) || outAcc.numComps < 3u) {
                    continue;
                }

                AnimationChannel3D ch;
                ch.jointIndex = jit->second;
                ch.path = path;
                const std::string interpStr = sampJson.str("interpolation", "LINEAR");
                if (interpStr == "STEP") ch.interpolation = AnimationChannel3D::Interpolation::Step;
                else if (interpStr == "CUBICSPLINE") ch.interpolation = AnimationChannel3D::Interpolation::CubicSpline;
                else ch.interpolation = AnimationChannel3D::Interpolation::Linear;

                ch.times.resize(inAcc.count);
                for (std::size_t k = 0; k < inAcc.count; ++k) {
                    ch.times[k] = readAccessorScalarAsFloat(inAcc.base + k * inAcc.stride, inAcc.compType, inAcc.normalized);
                    clip.durationSeconds = std::max(clip.durationSeconds, ch.times[k]);
                }

                ch.values.resize(outAcc.count);
                const std::size_t csz = gltfComponentBytes(outAcc.compType);
                for (std::size_t k = 0; k < outAcc.count; ++k) {
                    const std::uint8_t* vp = outAcc.base + k * outAcc.stride;
                    Vec4 v{};
                    v.x = readAccessorScalarAsFloat(vp, outAcc.compType, outAcc.normalized);
                    v.y = readAccessorScalarAsFloat(vp + csz, outAcc.compType, outAcc.normalized);
                    v.z = readAccessorScalarAsFloat(vp + csz * 2u, outAcc.compType, outAcc.normalized);
                    v.w = (outAcc.numComps >= 4u)
                              ? readAccessorScalarAsFloat(vp + csz * 3u, outAcc.compType, outAcc.normalized)
                              : 0.0f;
                    ch.values[k] = v;
                }

                clip.channels.push_back(std::move(ch));
            }

            if (!clip.channels.empty()) {
                assetOut.animations.push_back(std::move(clip));
            }
        }
    }

    return Result<GlbRiggedAsset>::ok(std::move(assetOut));
}

} // namespace

Result<GlbRiggedAsset> MeshBuilder::loadGltfFromMemory(const std::uint8_t* bytes,
                                                       std::size_t sizeBytes,
                                                       const std::string& baseDir,
                                                       bool bakeNodeTransforms) {
    if (bytes == nullptr || sizeBytes < 2u || sizeBytes > 128u * 1024u * 1024u) {
        return Result<GlbRiggedAsset>::err(ErrorCode::InvalidArgument, "Invalid glTF buffer");
    }
    if (sizeBytes >= 20u && readU32LE(bytes) == 0x46546C67u) {
        const std::uint32_t version = readU32LE(bytes + 4u);
        const std::uint32_t totalLen = readU32LE(bytes + 8u);
        if (version != 2u || totalLen > sizeBytes) {
            return Result<GlbRiggedAsset>::err(ErrorCode::IoFailure, "Unsupported glTF version or truncated GLB");
        }
        const std::uint8_t* jsonBytes = nullptr;
        std::uint32_t jsonLen = 0u;
        const std::uint8_t* binBytes = nullptr;
        std::uint32_t binLen = 0u;
        std::size_t offset = 12u;
        while (offset + 8u <= totalLen) {
            const std::uint32_t chunkLen = readU32LE(bytes + offset);
            const std::uint32_t chunkType = readU32LE(bytes + offset + 4u);
            offset += 8u;
            if (offset + chunkLen > totalLen) {
                return Result<GlbRiggedAsset>::err(ErrorCode::IoFailure, "Truncated GLB chunk");
            }
            if (chunkType == 0x4E4F534Au && jsonBytes == nullptr) {
                jsonBytes = bytes + offset;
                jsonLen = chunkLen;
            } else if (chunkType == 0x004E4942u && binBytes == nullptr) {
                binBytes = bytes + offset;
                binLen = chunkLen;
            }
            offset += chunkLen;
        }
        if (jsonBytes == nullptr || jsonLen == 0u) {
            return Result<GlbRiggedAsset>::err(ErrorCode::IoFailure, "GLB missing JSON chunk");
        }
        return parseGltfJsonDocument(reinterpret_cast<const char*>(jsonBytes), jsonLen, {},
                                     binBytes, binLen, baseDir, bakeNodeTransforms);
    }
    return parseGltfJsonDocument(reinterpret_cast<const char*>(bytes), sizeBytes, {},
                                 nullptr, 0u, baseDir, bakeNodeTransforms);
}

Result<GlbRiggedAsset> MeshBuilder::loadGltfFile(const std::string& path,
                                                 bool bakeNodeTransforms) {
    auto fileRes = AssetVFS::readFile(path, 128u * 1024u * 1024u);
    if (!fileRes) {
        return Result<GlbRiggedAsset>::err(fileRes.error());
    }
    const std::string baseDir = std::filesystem::path(path).parent_path().generic_string();
    const auto& bytes = fileRes.value();
    return loadGltfFromMemory(bytes.data(), bytes.size(), baseDir, bakeNodeTransforms);
}

Result<GlbRiggedAsset> MeshBuilder::loadGlbRiggedFromMemory(const std::uint8_t* bytes,
                                                          std::size_t sizeBytes) {
    if (bytes == nullptr || sizeBytes < 20u || sizeBytes > 128u * 1024u * 1024u) {
        return Result<GlbRiggedAsset>::err(ErrorCode::InvalidArgument, "Invalid GLB buffer");
    }
    if (readU32LE(bytes) != 0x46546C67u) {
        return Result<GlbRiggedAsset>::err(ErrorCode::IoFailure, "Not a valid glTF 2.0 binary header");
    }
    return loadGltfFromMemory(bytes, sizeBytes, {}, true);
}

Result<GlbRiggedAsset> MeshBuilder::loadGlbRiggedFile(const std::string& path) {
    auto fileRes = AssetVFS::readFile(path, 128u * 1024u * 1024u);
    if (!fileRes) {
        return Result<GlbRiggedAsset>::err(fileRes.error());
    }
    const auto& bytes = fileRes.value();
    if (bytes.size() < 20u || readU32LE(bytes.data()) != 0x46546C67u) {
        return Result<GlbRiggedAsset>::err(ErrorCode::IoFailure, "Not a valid glTF 2.0 binary header");
    }
    const std::string baseDir = std::filesystem::path(path).parent_path().generic_string();
    return loadGltfFromMemory(bytes.data(), bytes.size(), baseDir, true);
}

Result<std::vector<GlbSubMesh>> MeshBuilder::loadGlbFromMemory(const std::uint8_t* bytes,
                                                               std::size_t sizeBytes) {
    auto res = loadGlbRiggedFromMemory(bytes, sizeBytes);
    if (!res) {
        return Result<std::vector<GlbSubMesh>>::err(res.error());
    }
    return Result<std::vector<GlbSubMesh>>::ok(std::move(res.value().submeshes));
}

Result<std::vector<GlbSubMesh>> MeshBuilder::loadGlbFile(const std::string& path) {
    auto res = loadGlbRiggedFile(path);
    if (!res) {
        return Result<std::vector<GlbSubMesh>>::err(res.error());
    }
    return Result<std::vector<GlbSubMesh>>::ok(std::move(res.value().submeshes));
}

} // namespace Matrix
