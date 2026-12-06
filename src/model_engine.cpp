#include "model_engine.h"
#include "model_impl.h"
#include "archive_engine.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace WinPreview {
namespace {

// ---------------------------------------------------------------- math ------
struct V3 {
    float x = 0, y = 0, z = 0;
};
inline V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline V3 operator*(V3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
inline float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 Cross(V3 a, V3 b) {
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
inline V3 Normalize(V3 v) {
    float l = std::sqrt(Dot(v, v));
    return (l > 1e-12f) ? V3{ v.x / l, v.y / l, v.z / l } : V3{ 0, 1, 0 };
}

struct Mat4 {
    float m[16] = {};
};
inline Mat4 Identity() {
    Mat4 r;
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}
inline Mat4 Mul(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.m[k * 4 + row] * b.m[c * 4 + k];
            r.m[c * 4 + row] = s;
        }
    return r;
}
inline V3 TransformPoint(const Mat4& m, V3 p, float& w) {
    float x = m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12];
    float y = m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13];
    float z = m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14];
    w = m.m[3] * p.x + m.m[7] * p.y + m.m[11] * p.z + m.m[15];
    return { x, y, z };
}
Mat4 Perspective(float fovY, float aspect, float zn, float zf) {
    Mat4 r;
    float f = 1.0f / std::tan(fovY * 0.5f);
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = zf / (zf - zn);
    r.m[11] = 1.0f;
    r.m[14] = -(zf * zn) / (zf - zn);
    return r;
}
Mat4 LookAt(V3 eye, V3 center, V3 up) {
    V3 f = Normalize(center - eye);
    V3 s = Normalize(Cross(f, up));
    V3 u = Cross(s, f);
    Mat4 r = Identity();
    r.m[0] = s.x;  r.m[4] = s.y;  r.m[8] = s.z;   r.m[12] = -Dot(s, eye);
    r.m[1] = u.x;  r.m[5] = u.y;  r.m[9] = u.z;   r.m[13] = -Dot(u, eye);
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[14] = Dot(f, eye);
    return r;
}

// ------------------------------------------------------------- utilities ----
bool ReadWholeFile(const std::wstring& path, std::string& out, size_t limitBytes) {
    std::error_code ec;
    std::filesystem::path p(path);
    uintmax_t size = std::filesystem::file_size(p, ec);
    if (ec || size == 0 || size > limitBytes) return false;
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    out.resize((size_t)size);
    in.read(out.data(), (std::streamsize)size);
    return in.gcount() == (std::streamsize)size;
}

inline bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// Parses the next float and advances p past it.
bool NextFloat(const char*& p, const char* end, float& out) {
    while (p < end && IsSpace(*p)) ++p;
    if (p >= end) return false;
    char* q = nullptr;
    double v = std::strtod(p, &q);
    if (q == p) return false;
    out = (float)v;
    p = q;
    return true;
}

bool NextInt(const char*& p, const char* end, long& out) {
    while (p < end && IsSpace(*p)) ++p;
    if (p >= end) return false;
    char* q = nullptr;
    long v = std::strtol(p, &q, 10);
    if (q == p) return false;
    out = v;
    p = q;
    return true;
}

std::string LowerAscii(const std::string& s) {
    std::string r = s;
    for (char& c : r) c = (char)tolower((unsigned char)c);
    return r;
}

// ---------------------------------------------------------------- builder ---
struct Builder {
    std::vector<ModelVertex> verts;
    std::vector<uint32_t> idx;
    std::vector<float> faceN;       // three floats per triangle, flat shading
    bool anyColor = false;
    bool hadNormals = false;

    void Reserve(size_t v, size_t t) {
        verts.reserve(v);
        idx.reserve(t * 3);
    }

    uint32_t AddVertex(const ModelVertex& v) {
        verts.push_back(v);
        return (uint32_t)(verts.size() - 1);
    }

    void AddTriangle(uint32_t a, uint32_t b, uint32_t c, V3 /*color*/) {
        idx.push_back(a);
        idx.push_back(b);
        idx.push_back(c);
        V3 n = ComputeFaceNormal(a, b, c);
        faceN.push_back(n.x);
        faceN.push_back(n.y);
        faceN.push_back(n.z);
    }

    V3 ComputeFaceNormal(uint32_t a, uint32_t b, uint32_t c) const {
        const ModelVertex& va = verts[a];
        const ModelVertex& vb = verts[b];
        const ModelVertex& vc = verts[c];
        V3 p0{ va.px, va.py, va.pz }, p1{ vb.px, vb.py, vb.pz }, p2{ vc.px, vc.py, vc.pz };
        return Normalize(Cross(p1 - p0, p2 - p0));
    }

    // STL and some exporters duplicate every vertex per triangle; welding by
    // position is what makes smooth shading and normal averaging meaningful.
    void Weld(float epsilon) {
        if (verts.empty()) return;
        struct Key {
            int32_t x, y, z;
            bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; }
        };
        struct KeyHash {
            size_t operator()(const Key& k) const {
                size_t h = (size_t)(uint32_t)k.x * 73856093u;
                h ^= (size_t)(uint32_t)k.y * 19349663u;
                h ^= (size_t)(uint32_t)k.z * 83492791u;
                return h;
            }
        };
        const float inv = 1.0f / (epsilon > 0 ? epsilon : 1e-5f);
        std::unordered_map<Key, uint32_t, KeyHash> map;
        map.reserve(verts.size());
        std::vector<ModelVertex> outVerts;
        outVerts.reserve(verts.size());
        std::vector<uint32_t> remap(verts.size());
        for (size_t i = 0; i < verts.size(); ++i) {
            const ModelVertex& v = verts[i];
            Key k{ (int32_t)std::lround(v.px * inv), (int32_t)std::lround(v.py * inv),
                   (int32_t)std::lround(v.pz * inv) };
            auto it = map.find(k);
            if (it == map.end()) {
                map.emplace(k, (uint32_t)outVerts.size());
                remap[i] = (uint32_t)outVerts.size();
                outVerts.push_back(v);
            } else {
                remap[i] = it->second;
                ModelVertex& dst = outVerts[it->second];
                dst.nx += v.nx; dst.ny += v.ny; dst.nz += v.nz;
                dst.r = (std::max)(dst.r, v.r);
                dst.g = (std::max)(dst.g, v.g);
                dst.b = (std::max)(dst.b, v.b);
            }
        }
        verts.swap(outVerts);
        for (uint32_t& i : idx) i = remap[i];
    }

    void ComputeVertexNormals() {
        for (ModelVertex& v : verts) { v.nx = 0; v.ny = 0; v.nz = 0; }
        for (size_t t = 0; t < idx.size(); t += 3) {
            V3 n = ComputeFaceNormal(idx[t], idx[t + 1], idx[t + 2]);
            for (int k = 0; k < 3; ++k) {
                ModelVertex& v = verts[idx[t + k]];
                v.nx += n.x; v.ny += n.y; v.nz += n.z;
            }
        }
        for (ModelVertex& v : verts) {
            V3 n = Normalize({ v.nx, v.ny, v.nz });
            v.nx = n.x; v.ny = n.y; v.nz = n.z;
        }
    }

    void Finalize(ModelInfo& info) {
        info.triangles = idx.size() / 3;
        info.vertices = verts.size();
        info.hasVertexColors = anyColor;
        info.hasNormals = hadNormals;
        if (!verts.empty()) {
            info.minX = info.minY = info.minZ = 1e30f;
            info.maxX = info.maxY = info.maxZ = -1e30f;
            for (const ModelVertex& v : verts) {
                info.minX = (std::min)(info.minX, v.px); info.maxX = (std::max)(info.maxX, v.px);
                info.minY = (std::min)(info.minY, v.py); info.maxY = (std::max)(info.maxY, v.py);
                info.minZ = (std::min)(info.minZ, v.pz); info.maxZ = (std::max)(info.maxZ, v.pz);
            }
        }
        if (info.triangles == 0) info.isPointCloud = true;
    }
};

// --------------------------------------------------------------- parsers ----
constexpr size_t kMaxVertices = 6'000'000;
constexpr size_t kMaxTriangles = 4'000'000;

bool ParseObj(const std::string& data, Builder& b, ModelInfo& info) {
    std::vector<V3> pos, nrm;
    const char* p = data.c_str();
    const char* end = p + data.size();
    std::string pendingMtl;
    std::unordered_map<std::string, V3> materials;
    V3 currentColor{ 0.82f, 0.84f, 0.88f };

    while (p < end) {
        const char* lineStart = p;
        const char* lineEnd = p;
        while (lineEnd < end && *lineEnd != '\n') ++lineEnd;
        p = (lineEnd < end) ? lineEnd + 1 : end;
        while (lineStart < lineEnd && IsSpace(*lineStart)) ++lineStart;
        if (lineStart >= lineEnd || *lineStart == '#') continue;

        const char* q = lineStart;
        // read the keyword
        const char* kwStart = q;
        while (q < lineEnd && !IsSpace(*q)) ++q;
        std::string kw(kwStart, q);
        if (kw == "v") {
            float x, y, z;
            if (NextFloat(q, lineEnd, x) && NextFloat(q, lineEnd, y) && NextFloat(q, lineEnd, z))
                pos.push_back({ x, y, z });
        } else if (kw == "vn") {
            float x, y, z;
            if (NextFloat(q, lineEnd, x) && NextFloat(q, lineEnd, y) && NextFloat(q, lineEnd, z))
                nrm.push_back(Normalize({ x, y, z }));
        } else if (kw == "usemtl") {
            std::string name;
            while (q < lineEnd && IsSpace(*q)) ++q;
            name.assign(q, lineEnd);
            auto it = materials.find(name);
            if (it != materials.end()) currentColor = it->second;
        } else if (kw == "f") {
            struct Ref { long v = 0, n = 0; };
            std::vector<Ref> refs;
            while (q < lineEnd) {
                while (q < lineEnd && IsSpace(*q)) ++q;
                if (q >= lineEnd) break;
                char* e = nullptr;
                long vi = std::strtol(q, &e, 10);
                if (e == q) break;
                Ref r;
                r.v = (vi > 0) ? vi - 1 : (long)pos.size() + vi;
                q = e;
                if (q < lineEnd && *q == '/') {
                    ++q;
                    if (q < lineEnd && *q != '/') {
                        std::strtol(q, &e, 10);
                        q = e;
                    }
                    if (q < lineEnd && *q == '/') {
                        ++q;
                        long ni = std::strtol(q, &e, 10);
                        if (e != q) r.n = (ni > 0) ? ni - 1 : (long)nrm.size() + ni;
                        q = e;
                    }
                }
                if (r.v >= 0 && (size_t)r.v < pos.size()) refs.push_back(r);
                if (refs.size() > 64) break;
            }
            if (refs.size() >= 3) {
                if (b.verts.size() + refs.size() > kMaxVertices) return false;
                uint32_t base = (uint32_t)b.verts.size();
                for (const Ref& r : refs) {
                    ModelVertex v;
                    v.px = pos[r.v].x; v.py = pos[r.v].y; v.pz = pos[r.v].z;
                    if (r.n >= 0 && (size_t)r.n < nrm.size()) {
                        v.nx = nrm[r.n].x; v.ny = nrm[r.n].y; v.nz = nrm[r.n].z;
                        b.hadNormals = true;
                    }
                    v.r = currentColor.x; v.g = currentColor.y; v.b = currentColor.z;
                    b.AddVertex(v);
                }
                for (size_t i = 1; i + 1 < refs.size(); ++i)
                    b.AddTriangle(base, base + (uint32_t)i, base + (uint32_t)i + 1, currentColor);
            }
        } else if (kw == "mtllib") {
            while (q < lineEnd && IsSpace(*q)) ++q;
            pendingMtl.assign(q, lineEnd);
        }
    }

    (void)pendingMtl;  // sibling .mtl colours are a later refinement
    if (b.verts.empty()) return false;
    if (!b.hadNormals) b.ComputeVertexNormals();
    b.Finalize(info);
    return true;
}

bool ParseStl(const std::string& data, Builder& b, ModelInfo& info) {
    const uint8_t* bytes = (const uint8_t*)data.data();
    const size_t size = data.size();
    bool binary = false;
    if (size >= 84) {
        uint32_t count = 0;
        std::memcpy(&count, bytes + 80, 4);
        if ((size_t)count * 50 + 84 == size) binary = true;
    }
    // A binary file can start with "solid" too; the size check is authoritative.
    if (!binary) {
        if (size < 5 || LowerAscii(std::string((const char*)bytes, 5)) != "solid") {
            return false;
        }
    }

    if (binary) {
        uint32_t count = 0;
        std::memcpy(&count, bytes + 80, 4);
        if (count == 0 || count > kMaxTriangles) return false;
        b.Reserve(count * 3, count);
        V3 color{ 0.80f, 0.82f, 0.86f };
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* rec = bytes + 84 + (size_t)i * 50;
            float n[3];
            std::memcpy(n, rec, 12);
            uint32_t a = (uint32_t)b.verts.size();
            for (int k = 0; k < 3; ++k) {
                ModelVertex v;
                std::memcpy(&v.px, rec + 12 + k * 12, 4);
                std::memcpy(&v.py, rec + 16 + k * 12, 4);
                std::memcpy(&v.pz, rec + 20 + k * 12, 4);
                v.nx = n[0]; v.ny = n[1]; v.nz = n[2];
                v.r = color.x; v.g = color.y; v.b = color.z;
                b.AddVertex(v);
            }
            b.AddTriangle(a, a + 1, a + 2, color);
            const float* fn = &b.faceN[b.faceN.size() - 3];
            for (int k = 0; k < 3; ++k) {
                ModelVertex& v = b.verts[a + k];
                if (v.nx == 0 && v.ny == 0 && v.nz == 0) {
                    v.nx = fn[0]; v.ny = fn[1]; v.nz = fn[2];
                }
            }
            b.hadNormals = true;
        }
        info.formatDetail = L"binary";
    } else {
        const char* p = data.c_str();
        const char* end = p + data.size();
        V3 color{ 0.80f, 0.82f, 0.86f };
        while (p < end) {
            const char* ls = p;
            const char* le = p;
            while (le < end && *le != '\n') ++le;
            p = (le < end) ? le + 1 : end;
            while (ls < le && IsSpace(*ls)) ++ls;
            if (ls >= le) continue;
            if (le - ls >= 6 && std::memcmp(ls, "vertex", 6) == 0) {
                const char* q = ls + 6;
                float x, y, z;
                if (NextFloat(q, le, x) && NextFloat(q, le, y) && NextFloat(q, le, z)) {
                    ModelVertex v;
                    v.px = x; v.py = y; v.pz = z;
                    v.r = color.x; v.g = color.y; v.b = color.z;
                    b.AddVertex(v);
                    if (b.verts.size() % 3 == 0 && b.verts.size() >= 3) {
                        b.AddTriangle((uint32_t)b.verts.size() - 3, (uint32_t)b.verts.size() - 2,
                                      (uint32_t)b.verts.size() - 1, color);
                    }
                }
                if (b.idx.size() / 3 > kMaxTriangles) return false;
            }
        }
        if (b.idx.empty()) return false;
        for (size_t t = 0; t < b.idx.size(); t += 3) {
            const float* fn = &b.faceN[(t / 3) * 3];
            for (int k = 0; k < 3; ++k) {
                ModelVertex& v = b.verts[b.idx[t + k]];
                v.nx = fn[0]; v.ny = fn[1]; v.nz = fn[2];
            }
        }
        b.hadNormals = true;
        info.formatDetail = L"ascii";
    }

    // Duplicated per-triangle vertices: weld so the smooth-shading mode has real
    // vertex normals instead of 90% seams.
    float extent = (std::max)({ info.maxX - info.minX, info.maxY - info.minY, info.maxZ - info.minZ });
    b.Weld((std::max)(1e-6f, extent * 1e-5f));
    b.ComputeVertexNormals();
    b.Finalize(info);
    return info.triangles > 0;
}

bool ParsePly(const std::string& data, Builder& b, ModelInfo& info) {
    const char* p = data.c_str();
    const char* end = p + data.size();
    bool ascii = false, binaryLE = false;
    size_t vertexCount = 0, faceCount = 0;
    struct Prop { std::string name; std::string type; bool isList = false; std::string countType; };
    std::vector<Prop> vprops, fprops;
    std::vector<std::string> otherElements;

    bool inVertex = false, inFace = false;
    while (p < end) {
        const char* le = p;
        while (le < end && *le != '\n') ++le;
        std::string line(p, le);
        p = (le < end) ? le + 1 : end;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("format ", 0) == 0) {
            if (line.find("ascii") != std::string::npos) ascii = true;
            else if (line.find("binary_little_endian") != std::string::npos) binaryLE = true;
            else return false;
        } else if (line.rfind("element ", 0) == 0) {
            long n = 0;
            char name[64] = {};
            if (sscanf(line.c_str(), "element %63s %ld", name, &n) == 2) {
                inVertex = (strcmp(name, "vertex") == 0);
                inFace = (strcmp(name, "face") == 0);
                if (inVertex) vertexCount = (size_t)n;
                else if (inFace) faceCount = (size_t)n;
                else otherElements.push_back(name);
            }
        } else if (line.rfind("property ", 0) == 0) {
            Prop prop;
            char a[32] = {}, c[32] = {}, d[64] = {};
            if (sscanf(line.c_str(), "property list %31s %31s %63s", a, c, d) == 3) {
                prop.isList = true;
                prop.countType = a;
                prop.type = c;
                prop.name = d;
            } else if (sscanf(line.c_str(), "property %31s %63s", a, d) == 2) {
                prop.type = a;
                prop.name = d;
            } else {
                continue;
            }
            if (inVertex) vprops.push_back(prop);
            else if (inFace) fprops.push_back(prop);
        } else if (line == "end_header") {
            break;
        }
    }
    if (!ascii && !binaryLE) return false;
    if (vertexCount == 0 || vertexCount > kMaxVertices) return false;
    if (!otherElements.empty() && binaryLE) return false;  // cannot skip safely

    if (ascii) {
        // Skip remaining unknown element data by line count is not reliable;
        // the supported layouts put vertex and face first, which is universal.
        for (size_t i = 0; i < vertexCount; ++i) {
            const char* le = p;
            while (le < end && *le != '\n') ++le;
            ModelVertex v;
            const char* q = p;
            bool ok = NextFloat(q, le, v.px) && NextFloat(q, le, v.py) && NextFloat(q, le, v.pz);
            // Optional normals and colours in the property order.
            for (const Prop& prop : vprops) {
                if (prop.name == "x" || prop.name == "y" || prop.name == "z") continue;
                float val = 0;
                if (!NextFloat(q, le, val)) break;
                if (prop.name == "nx") { v.nx = val; b.hadNormals = true; }
                else if (prop.name == "ny") v.ny = val;
                else if (prop.name == "nz") v.nz = val;
                else if (prop.name == "red") { v.r = val / 255.0f; b.anyColor = true; }
                else if (prop.name == "green") v.g = val / 255.0f;
                else if (prop.name == "blue") v.b = val / 255.0f;
            }
            if (ok) b.AddVertex(v);
            p = (le < end) ? le + 1 : end;
        }
        for (size_t i = 0; i < faceCount; ++i) {
            const char* le = p;
            while (le < end && *le != '\n') ++le;
            long n = 0;
            const char* q = p;
            if (NextInt(q, le, n) && n >= 3) {
                long first = 0;
                if (!NextInt(q, le, first)) { p = (le < end) ? le + 1 : end; continue; }
                long prev = 0;
                if (!NextInt(q, le, prev)) { p = (le < end) ? le + 1 : end; continue; }
                for (long k = 2; k < n; ++k) {
                    long cur = 0;
                    if (!NextInt(q, le, cur)) break;
                    b.AddTriangle((uint32_t)first, (uint32_t)prev, (uint32_t)cur, { 0.8f, 0.82f, 0.86f });
                    prev = cur;
                }
            }
            p = (le < end) ? le + 1 : end;
        }
        info.formatDetail = L"ascii";
    } else {
        const uint8_t* q = (const uint8_t*)p;
        size_t remaining = (size_t)(end - p);
        auto typeSize = [](const std::string& t) -> size_t {
            if (t == "char" || t == "uchar" || t == "int8" || t == "uint8") return 1;
            if (t == "short" || t == "ushort" || t == "int16" || t == "uint16") return 2;
            if (t == "int" || t == "uint" || t == "int32" || t == "uint32" || t == "float" || t == "float32") return 4;
            if (t == "double" || t == "float64") return 8;
            return 0;
        };
        size_t vstride = 0;
        for (const Prop& prop : vprops) {
            if (prop.isList) return false;
            vstride += typeSize(prop.type);
        }
        if (vstride == 0 || vertexCount * vstride > remaining) return false;

        for (size_t i = 0; i < vertexCount; ++i) {
            const uint8_t* rec = q + i * vstride;
            ModelVertex v;
            size_t off = 0;
            for (const Prop& prop : vprops) {
                float val = 0;
                size_t sz = typeSize(prop.type);
                if (prop.type == "float" || prop.type == "float32") { float f; std::memcpy(&f, rec + off, 4); val = f; }
                else if (prop.type == "double" || prop.type == "float64") { double d; std::memcpy(&d, rec + off, 8); val = (float)d; }
                else if (sz == 1) val = rec[off];
                else if (sz == 2) { uint16_t s; std::memcpy(&s, rec + off, 2); val = (float)s; }
                else if (sz == 4) { uint32_t u; std::memcpy(&u, rec + off, 4); val = (float)u; }
                off += sz;
                if (prop.name == "x") v.px = val;
                else if (prop.name == "y") v.py = val;
                else if (prop.name == "z") v.pz = val;
                else if (prop.name == "nx") { v.nx = val; b.hadNormals = true; }
                else if (prop.name == "ny") v.ny = val;
                else if (prop.name == "nz") v.nz = val;
                else if (prop.name == "red") { v.r = val / 255.0f; b.anyColor = true; }
                else if (prop.name == "green") v.g = val / 255.0f;
                else if (prop.name == "blue") v.b = val / 255.0f;
            }
            b.AddVertex(v);
        }
        const uint8_t* fp = q + vertexCount * vstride;
        size_t fbytes = (size_t)(end - (const char*)fp);
        const uint8_t* cursor = fp;
        for (size_t i = 0; i < faceCount; ++i) {
            if ((size_t)(cursor - fp) >= fbytes) break;
            long n = 0;
            size_t csz = typeSize(fprops.empty() ? "uchar" : fprops[0].countType);
            if (csz == 1) n = *cursor++;
            else if (csz == 2) { uint16_t s; std::memcpy(&s, cursor, 2); cursor += 2; n = s; }
            else if (csz == 4) { uint32_t u; std::memcpy(&u, cursor, 4); cursor += 4; n = (long)u; }
            else break;
            if (n < 3 || n > 4096) break;
            std::vector<uint32_t> face((size_t)n);
            size_t isz = typeSize(fprops.empty() ? "int" : fprops[0].type);
            for (long k = 0; k < n; ++k) {
                uint32_t v = 0;
                if (isz == 2) { uint16_t s; std::memcpy(&s, cursor, 2); cursor += 2; v = s; }
                else if (isz == 4) { std::memcpy(&v, cursor, 4); cursor += 4; }
                else { v = *cursor++; }
                face[(size_t)k] = v;
            }
            for (long k = 1; k + 1 < n; ++k)
                b.AddTriangle(face[0], face[(size_t)k], face[(size_t)k + 1], { 0.8f, 0.82f, 0.86f });
            if (b.idx.size() / 3 > kMaxTriangles) return false;
        }
        info.formatDetail = L"binary";
    }

    if (b.verts.empty()) return false;
    if (!b.hadNormals) b.ComputeVertexNormals();
    b.Finalize(info);
    return true;
}

bool ParseOff(const std::string& data, Builder& b, ModelInfo& info) {
    const char* p = data.c_str();
    const char* end = p + data.size();
    while (p < end && IsSpace(*p)) ++p;
    if (p >= end) return false;
    const char* kw = p;
    while (p < end && !IsSpace(*p)) ++p;
    std::string magic(kw, p);
    if (magic != "OFF" && magic != "COFF" && magic != "NOFF" && magic != "4OFF" && magic != "STOFF") return false;
    const bool colors = magic == "COFF" || magic == "4OFF";
    const bool normals = magic == "NOFF";
    // "OFF6 8 6" style headers put the counts on the magic token.
    long counts[3] = {};
    if (magic.size() > 3) {
        const char* q = magic.c_str() + 3;
        for (int i = 0; i < 3; ++i) {
            char* e = nullptr;
            counts[i] = std::strtol(q, &e, 10);
            if (e == q) return false;
            q = e;
        }
    }
    for (int i = 0; i < 3; ++i) {
        if (counts[i] == 0) {
            long v = 0;
            if (!NextInt(p, end, v)) return false;
            counts[i] = v;
        }
    }
    const long nv = counts[0], nf = counts[1];
    if (nv <= 0 || nv > (long)kMaxVertices || nf < 0 || nf > (long)kMaxTriangles) return false;
    for (long i = 0; i < nv; ++i) {
        ModelVertex v;
        if (!NextFloat(p, end, v.px) || !NextFloat(p, end, v.py) || !NextFloat(p, end, v.pz)) return false;
        if (normals) {
            if (!NextFloat(p, end, v.nx) || !NextFloat(p, end, v.ny) || !NextFloat(p, end, v.nz)) return false;
            b.hadNormals = true;
        }
        if (colors) {
            if (!NextFloat(p, end, v.r) || !NextFloat(p, end, v.g) || !NextFloat(p, end, v.b)) return false;
            b.anyColor = true;
        }
        b.AddVertex(v);
    }
    for (long i = 0; i < nf; ++i) {
        long n = 0;
        if (!NextInt(p, end, n) || n < 3) return false;
        long first = 0, prev = 0;
        if (!NextInt(p, end, first) || !NextInt(p, end, prev)) return false;
        for (long k = 2; k < n; ++k) {
            long cur = 0;
            if (!NextInt(p, end, cur)) return false;
            if (first >= 0 && first < nv && prev >= 0 && prev < nv && cur >= 0 && cur < nv)
                b.AddTriangle((uint32_t)first, (uint32_t)prev, (uint32_t)cur, { 0.8f, 0.82f, 0.86f });
            prev = cur;
        }
    }
    if (b.verts.empty()) return false;
    if (!b.hadNormals) b.ComputeVertexNormals();
    b.Finalize(info);
    return true;
}

bool ParseAmf(const std::string& data, Builder& b, ModelInfo& info) {
    std::vector<V3> verts;
    std::vector<uint32_t> tris;
    const std::string& d = data;
    size_t pos = 0;
    while ((pos = d.find("<vertex", pos)) != std::string::npos) {
        size_t endTag = d.find("</vertex>", pos);
        if (endTag == std::string::npos) break;
        std::string block = d.substr(pos, endTag - pos);
        auto tagFloat = [&](const char* tag, float& out) {
            std::string open = std::string("<") + tag + ">";
            size_t s = block.find(open);
            if (s == std::string::npos) return false;
            size_t e = block.find("</", s);
            if (e == std::string::npos) return false;
            out = (float)std::atof(block.substr(s + open.size(), e - s - open.size()).c_str());
            return true;
        };
        V3 v;
        if (tagFloat("x", v.x) && tagFloat("y", v.y) && tagFloat("z", v.z)) verts.push_back(v);
        pos = endTag + 9;
        if (verts.size() > kMaxVertices) return false;
    }
    pos = 0;
    while ((pos = d.find("<triangle", pos)) != std::string::npos) {
        size_t endTag = d.find("</triangle>", pos);
        if (endTag == std::string::npos) break;
        std::string block = d.substr(pos, endTag - pos);
        auto tagInt = [&](const char* tag, long& out) {
            std::string open = std::string("<") + tag + ">";
            size_t s = block.find(open);
            if (s == std::string::npos) return false;
            out = std::strtol(block.c_str() + s + open.size(), nullptr, 10);
            return true;
        };
        long a, c, e;
        if (tagInt("v1", a) && tagInt("v2", c) && tagInt("v3", e) && a >= 0 && c >= 0 && e >= 0 &&
            (size_t)a < verts.size() && (size_t)c < verts.size() && (size_t)e < verts.size()) {
            tris.push_back((uint32_t)a);
            tris.push_back((uint32_t)c);
            tris.push_back((uint32_t)e);
        }
        pos = endTag + 11;
        if (tris.size() / 3 > kMaxTriangles) return false;
    }
    if (verts.empty() || tris.empty()) return false;
    for (const V3& v : verts) {
        ModelVertex mv;
        mv.px = v.x; mv.py = v.y; mv.pz = v.z;
        b.AddVertex(mv);
    }
    for (size_t i = 0; i + 2 < tris.size(); i += 3)
        b.AddTriangle(tris[i], tris[i + 1], tris[i + 2], { 0.8f, 0.82f, 0.86f });
    b.ComputeVertexNormals();
    b.Finalize(info);
    return true;
}

bool Parse3ds(const std::string& data, Builder& b, ModelInfo& info) {
    const uint8_t* base = (const uint8_t*)data.data();
    const size_t size = data.size();
    std::vector<V3> verts;
    std::vector<uint32_t> tris;

    std::function<void(size_t, size_t, int)> walk = [&](size_t off, size_t limit, int depth) {
        while (off + 6 <= limit) {
            uint16_t id = 0, len = 0;
            std::memcpy(&id, base + off, 2);
            std::memcpy(&len, base + off + 2, 2);
            if (len < 6 || off + len > limit) return;
            const uint8_t* c = base + off;
            if (id == 0x4110) {  // vertices
                uint16_t count = 0;
                std::memcpy(&count, c + 6, 2);
                const uint8_t* vp = c + 8;
                for (uint16_t i = 0; i < count && (size_t)(vp - c) + 12 <= len; ++i, vp += 12) {
                    V3 v;
                    std::memcpy(&v.x, vp, 4);
                    std::memcpy(&v.y, vp + 4, 4);
                    std::memcpy(&v.z, vp + 8, 4);
                    verts.push_back(v);
                }
            } else if (id == 0x4120) {  // faces
                uint16_t count = 0;
                std::memcpy(&count, c + 6, 2);
                const uint8_t* fp = c + 8;
                uint32_t localBase = (uint32_t)verts.size();
                (void)localBase;
                for (uint16_t i = 0; i < count && (size_t)(fp - c) + 8 <= len; ++i, fp += 8) {
                    uint16_t a, bb, cc;
                    std::memcpy(&a, fp, 2);
                    std::memcpy(&bb, fp + 2, 2);
                    std::memcpy(&cc, fp + 4, 2);
                    tris.push_back(a);
                    tris.push_back(bb);
                    tris.push_back(cc);
                }
            } else if (id == 0x4000 || id == 0x3D3D || id == 0x4D4D || id == 0x4100) {
                if (depth < 8) walk(off + 6, off + len, depth + 1);
            }
            off += len;
        }
    };
    walk(0, size, 0);
    if (verts.empty() || tris.empty()) return false;
    for (const V3& v : verts) {
        ModelVertex mv;
        mv.px = v.x; mv.py = v.y; mv.pz = v.z;
        b.AddVertex(mv);
    }
    for (size_t i = 0; i + 2 < tris.size(); i += 3) {
        if (tris[i] < verts.size() && tris[i + 1] < verts.size() && tris[i + 2] < verts.size())
            b.AddTriangle(tris[i], tris[i + 1], tris[i + 2], { 0.8f, 0.82f, 0.86f });
    }
    b.ComputeVertexNormals();
    b.Finalize(info);
    return true;
}

bool Parse3mf(const std::wstring& path, Builder& b, ModelInfo& info) {
    ArchiveEngine archive;
    std::string xml;
    std::wstring error;
    if (!archive.ReadEntry(path, L"3D/3dmodel.model", 64u * 1024u * 1024u, xml, error)) {
        if (!archive.ReadEntry(path, L"3dmodel.model", 64u * 1024u * 1024u, xml, error)) return false;
    }
    std::vector<V3> verts;
    std::vector<uint32_t> tris;
    size_t pos = 0;
    while ((pos = xml.find("<vertex", pos)) != std::string::npos) {
        size_t close = xml.find('>', pos);
        if (close == std::string::npos) break;
        std::string tag = xml.substr(pos, close - pos);
        auto attr = [&](const char* name, float& out) {
            std::string key = std::string(name) + "=\"";
            size_t s = tag.find(key);
            if (s == std::string::npos) return false;
            out = (float)std::atof(tag.c_str() + s + key.size());
            return true;
        };
        V3 v;
        if (attr("x", v.x) && attr("y", v.y) && attr("z", v.z)) verts.push_back(v);
        pos = close;
        if (verts.size() > kMaxVertices) return false;
    }
    pos = 0;
    while ((pos = xml.find("<triangle", pos)) != std::string::npos) {
        size_t close = xml.find('>', pos);
        if (close == std::string::npos) break;
        std::string tag = xml.substr(pos, close - pos);
        auto attr = [&](const char* name, long& out) {
            std::string key = std::string(name) + "=\"";
            size_t s = tag.find(key);
            if (s == std::string::npos) return false;
            out = std::strtol(tag.c_str() + s + key.size(), nullptr, 10);
            return true;
        };
        long a, c, e;
        if (attr("v1", a) && attr("v2", c) && attr("v3", e)) {
            tris.push_back((uint32_t)a);
            tris.push_back((uint32_t)c);
            tris.push_back((uint32_t)e);
        }
        pos = close;
    }
    if (verts.empty() || tris.empty()) return false;
    for (const V3& v : verts) {
        ModelVertex mv;
        mv.px = v.x; mv.py = v.y; mv.pz = v.z;
        b.AddVertex(mv);
    }
    for (size_t i = 0; i + 2 < tris.size(); i += 3) {
        if (tris[i] < verts.size() && tris[i + 1] < verts.size() && tris[i + 2] < verts.size())
            b.AddTriangle(tris[i], tris[i + 1], tris[i + 2], { 0.8f, 0.82f, 0.86f });
    }
    b.ComputeVertexNormals();
    b.Finalize(info);
    return true;
}

// --------------------------------------------------------------- Draco ------
// glTF's KHR_draco_mesh_compression stores geometry in a Draco stream. The
// decoder lives in draco_bridge.dll (built from upstream 1.5.7); loading it on
// demand keeps the dependency out of the main binary and its ABI.
struct DracoApi {
    HMODULE dll = nullptr;
    int (*decode)(const uint8_t*, size_t, int32_t, int32_t, float**, float**, uint32_t**,
                  int32_t*, int32_t*, const char**) = nullptr;
    void (*freeBuffer)(void*) = nullptr;
    bool tried = false;
    bool ready() const { return dll && decode && freeBuffer; }
};

static DracoApi& Draco() {
    static DracoApi api;
    if (api.tried) return api;
    api.tried = true;
    WCHAR exePath[MAX_PATH] = {};
    if (!GetModuleFileNameW(NULL, exePath, MAX_PATH)) return api;
    std::wstring dir(exePath);
    size_t slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) dir = dir.substr(0, slash);
    std::wstring dllPath = dir + L"\\draco_bridge.dll";
    api.dll = LoadLibraryExW(dllPath.c_str(), NULL,
                             LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!api.dll) api.dll = LoadLibraryW(L"draco_bridge.dll");
    if (!api.dll) return api;
    api.decode = (decltype(api.decode))GetProcAddress(api.dll, "wp_draco_decode");
    api.freeBuffer = (decltype(api.freeBuffer))GetProcAddress(api.dll, "wp_draco_free");
    return api;
}

// ------------------------------------------------------------- glTF / GLB ---
struct JVal {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    bool b = false;
    double num = 0;
    std::string str;
    std::vector<JVal> arr;
    std::vector<std::pair<std::string, JVal>> obj;

    const JVal* Get(const char* key) const {
        if (type != Obj) return nullptr;
        for (const auto& kv : obj)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
    double N(const char* key, double fallback = 0) const {
        const JVal* v = Get(key);
        return (v && v->type == Num) ? v->num : fallback;
    }
};

class JsonParser {
public:
    JsonParser(const char* b, size_t n) : m_p(b), m_end(b + n) {}
    bool Parse(JVal& out) {
        Skip();
        if (!Value(out)) return false;
        Skip();
        return true;
    }

private:
    const char* m_p;
    const char* m_end;

    void Skip() {
        while (m_p < m_end && IsSpace(*m_p)) ++m_p;
    }
    bool Value(JVal& v) {
        Skip();
        if (m_p >= m_end) return false;
        char c = *m_p;
        if (c == '{') return Object(v);
        if (c == '[') return Array(v);
        if (c == '"') { v.type = JVal::Str; return String(v.str); }
        if (c == 't' || c == 'f') {
            if (m_end - m_p >= 4 && !std::strncmp(m_p, "true", 4)) { v.type = JVal::Bool; v.b = true; m_p += 4; return true; }
            if (m_end - m_p >= 5 && !std::strncmp(m_p, "false", 5)) { v.type = JVal::Bool; v.b = false; m_p += 5; return true; }
            return false;
        }
        if (c == 'n' && m_end - m_p >= 4 && !std::strncmp(m_p, "null", 4)) { v.type = JVal::Null; m_p += 4; return true; }
        char* q = nullptr;
        double d = std::strtod(m_p, &q);
        if (q == m_p) return false;
        v.type = JVal::Num;
        v.num = d;
        m_p = q;
        return true;
    }
    bool String(std::string& out) {
        if (*m_p != '"') return false;
        ++m_p;
        out.clear();
        while (m_p < m_end && *m_p != '"') {
            if (*m_p == '\\' && m_p + 1 < m_end) {
                ++m_p;
                switch (*m_p) {
                    case 'n': out.push_back('\n'); break;
                    case 't': out.push_back('\t'); break;
                    case 'r': out.push_back('\r'); break;
                    default: out.push_back(*m_p); break;
                }
                ++m_p;
                continue;
            }
            out.push_back(*m_p++);
        }
        if (m_p < m_end && *m_p == '"') ++m_p;
        return true;
    }
    bool Array(JVal& v) {
        v.type = JVal::Arr;
        ++m_p;
        Skip();
        if (m_p < m_end && *m_p == ']') { ++m_p; return true; }
        while (m_p < m_end) {
            JVal item;
            if (!Value(item)) return false;
            v.arr.push_back(std::move(item));
            Skip();
            if (m_p < m_end && *m_p == ',') { ++m_p; continue; }
            if (m_p < m_end && *m_p == ']') { ++m_p; return true; }
            return false;
        }
        return false;
    }
    bool Object(JVal& v) {
        v.type = JVal::Obj;
        ++m_p;
        Skip();
        if (m_p < m_end && *m_p == '}') { ++m_p; return true; }
        while (m_p < m_end) {
            Skip();
            std::string key;
            if (!String(key)) return false;
            Skip();
            if (m_p >= m_end || *m_p != ':') return false;
            ++m_p;
            JVal val;
            if (!Value(val)) return false;
            v.obj.emplace_back(std::move(key), std::move(val));
            Skip();
            if (m_p < m_end && *m_p == ',') { ++m_p; continue; }
            if (m_p < m_end && *m_p == '}') { ++m_p; return true; }
            return false;
        }
        return false;
    }
};

bool Base64Decode(const std::string& in, std::string& out) {
    static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int vals[256];
    for (int i = 0; i < 256; ++i) vals[i] = -1;
    for (int i = 0; i < 64; ++i) vals[(unsigned char)table[i]] = i;
    int acc = 0, bits = 0;
    out.clear();
    for (char ch : in) {
        if (ch == '=') break;
        int v = vals[(unsigned char)ch];
        if (v < 0) continue;
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((char)((acc >> bits) & 0xFF));
        }
    }
    return !out.empty();
}

bool ParseGltf(const std::string& json, const std::string& bin, const std::wstring& baseDir,
               Builder& b, ModelInfo& info) {
    JVal root;
    JsonParser parser(json.data(), json.size());
    if (!parser.Parse(root) || root.type != JVal::Obj) return false;

    std::vector<std::string> buffers;
    if (const JVal* arr = root.Get("buffers")) {
        for (const JVal& buf : arr->arr) {
            std::string uri = buf.Get("uri") ? buf.Get("uri")->str : "";
            std::string payload;
            if (uri.empty()) {
                payload = bin;  // GLB embedded buffer
            } else if (uri.rfind("data:", 0) == 0) {
                size_t comma = uri.find(',');
                if (comma != std::string::npos) Base64Decode(uri.substr(comma + 1), payload);
            } else {
                std::filesystem::path p(baseDir);
                p /= std::filesystem::path(std::wstring(uri.begin(), uri.end()));
                std::string fileData;
                if (!ReadWholeFile(p.wstring(), fileData, 512ull * 1024 * 1024)) return false;
                payload = std::move(fileData);
            }
            buffers.push_back(std::move(payload));
        }
    }

    auto accessorData = [&](int index, size_t& count, size_t& comps, int& compType,
                            const uint8_t*& data, size_t& stride) -> bool {
        const JVal* accessors = root.Get("accessors");
        const JVal* views = root.Get("bufferViews");
        if (!accessors || !views || index < 0 || (size_t)index >= accessors->arr.size()) return false;
        const JVal& acc = accessors->arr[(size_t)index];
        int view = (int)acc.N("bufferView", -1);
        if (view < 0 || (size_t)view >= views->arr.size()) return false;
        const JVal& bv = views->arr[(size_t)view];
        int bufferIdx = (int)bv.N("buffer", 0);
        if (bufferIdx < 0 || (size_t)bufferIdx >= buffers.size()) return false;
        count = (size_t)acc.N("count", 0);
        std::string type = acc.Get("type") ? acc.Get("type")->str : "SCALAR";
        comps = (type == "VEC3") ? 3 : (type == "VEC2") ? 2 : (type == "VEC4") ? 4 : 1;
        compType = (int)acc.N("componentType", 5126);
        size_t compSize = (compType == 5126) ? 4 : (compType == 5123) ? 2 : (compType == 5121) ? 1 : 4;
        size_t offset = (size_t)bv.N("byteOffset", 0) + (size_t)acc.N("byteOffset", 0);
        stride = (size_t)bv.N("byteStride", comps * compSize);
        if (offset + count * (stride ? stride : comps * compSize) > buffers[(size_t)bufferIdx].size()) return false;
        data = (const uint8_t*)buffers[(size_t)bufferIdx].data() + offset;
        return true;
    };

    const JVal* meshes = root.Get("meshes");
    if (!meshes) return false;

    for (const JVal& mesh : meshes->arr) {
        const JVal* prims = mesh.Get("primitives");
        if (!prims) continue;
        for (const JVal& prim : prims->arr) {
            const JVal* attrs = prim.Get("attributes");
            if (!attrs) continue;

            // --- KHR_draco_mesh_compression ---------------------------------
            const JVal* ext = prim.Get("extensions");
            const JVal* draco = ext ? ext->Get("KHR_draco_mesh_compression") : nullptr;
            if (draco) {
                const JVal* dattrs = draco->Get("attributes");
                const JVal* views = root.Get("bufferViews");
                int bvIndex = (int)draco->N("bufferView", -1);
                if (!dattrs || !views || bvIndex < 0 || (size_t)bvIndex >= views->arr.size()) {
                    continue;
                }
                const JVal& bv = views->arr[(size_t)bvIndex];
                int bufferIdx = (int)bv.N("buffer", 0);
                if (bufferIdx < 0 || (size_t)bufferIdx >= buffers.size()) continue;
                size_t bvOffset = (size_t)bv.N("byteOffset", 0);
                size_t bvLength = (size_t)bv.N("byteLength", 0);
                if (bvLength == 0 || bvOffset + bvLength > buffers[(size_t)bufferIdx].size()) continue;
                if (!Draco().ready()) continue;   // no decoder: primitive is skipped

                int32_t posId = (int32_t)dattrs->N("POSITION", -1);
                int32_t nrmId = (int32_t)dattrs->N("NORMAL", -1);
                float* positions = nullptr;
                float* normals = nullptr;
                uint32_t* indices = nullptr;
                int32_t indexCount = 0;
                int32_t vertexCount = 0;
                const char* error = "";
                int rc = Draco().decode(
                    (const uint8_t*)buffers[(size_t)bufferIdx].data() + bvOffset, bvLength,
                    posId, nrmId, &positions, &normals, &indices, &indexCount, &vertexCount,
                    &error);
                if (rc != 0 || !positions || vertexCount <= 0) {
                    if (positions) Draco().freeBuffer(positions);
                    if (normals) Draco().freeBuffer(normals);
                    if (indices) Draco().freeBuffer(indices);
                    continue;
                }

                uint32_t base = (uint32_t)b.verts.size();
                b.verts.reserve(b.verts.size() + (size_t)vertexCount);
                for (int32_t i = 0; i < vertexCount; ++i) {
                    ModelVertex v;
                    v.px = positions[i * 3 + 0];
                    v.py = positions[i * 3 + 1];
                    v.pz = positions[i * 3 + 2];
                    if (normals) {
                        v.nx = normals[i * 3 + 0];
                        v.ny = normals[i * 3 + 1];
                        v.nz = normals[i * 3 + 2];
                        b.hadNormals = true;
                    }
                    b.AddVertex(v);
                }
                for (int32_t i = 0; i + 2 < indexCount; i += 3) {
                    uint32_t a = indices[i], c = indices[i + 1], e = indices[i + 2];
                    if (a < (uint32_t)vertexCount && c < (uint32_t)vertexCount &&
                        e < (uint32_t)vertexCount) {
                        b.AddTriangle(base + a, base + c, base + e, { 0.62f, 0.66f, 0.72f });
                    }
                }
                Draco().freeBuffer(positions);
                if (normals) Draco().freeBuffer(normals);
                Draco().freeBuffer(indices);
                if (b.idx.size() / 3 > kMaxTriangles) return false;
                continue;
            }

            const JVal* posAcc = attrs->Get("POSITION");
            if (!posAcc) continue;
            size_t vcount = 0, comps = 0, stride = 0;
            int compType = 0;
            const uint8_t* posData = nullptr;
            if (!accessorData((int)posAcc->num, vcount, comps, compType, posData, stride)) continue;
            if (comps != 3 || vcount == 0 || vcount > kMaxVertices) continue;

            uint32_t base = (uint32_t)b.verts.size();
            for (size_t i = 0; i < vcount; ++i) {
                ModelVertex v;
                if (compType == 5126) {
                    float xyz[3];
                    std::memcpy(xyz, posData + i * stride, 12);
                    v.px = xyz[0]; v.py = xyz[1]; v.pz = xyz[2];
                } else {
                    continue;
                }
                b.AddVertex(v);
            }
            if (const JVal* nrmAcc = attrs->Get("NORMAL")) {
                size_t ncount = 0, ncomps = 0, nstride = 0;
                int nType = 0;
                const uint8_t* nd = nullptr;
                if (accessorData((int)nrmAcc->num, ncount, ncomps, nType, nd, nstride) && nType == 5126 &&
                    ncomps == 3 && ncount == vcount) {
                    for (size_t i = 0; i < vcount; ++i) {
                        float xyz[3];
                        std::memcpy(xyz, nd + i * nstride, 12);
                        ModelVertex& v = b.verts[base + i];
                        v.nx = xyz[0]; v.ny = xyz[1]; v.nz = xyz[2];
                    }
                    b.hadNormals = true;
                }
            }
            if (const JVal* colAcc = attrs->Get("COLOR_0")) {
                size_t ccount = 0, ccomps = 0, cstride = 0;
                int cType = 0;
                const uint8_t* cd = nullptr;
                if (accessorData((int)colAcc->num, ccount, ccomps, cType, cd, cstride) && ccount == vcount) {
                    for (size_t i = 0; i < vcount; ++i) {
                        ModelVertex& v = b.verts[base + i];
                        if (cType == 5126) {
                            float c[4] = { 1, 1, 1, 1 };
                            std::memcpy(c, cd + i * cstride, (std::min)(ccomps, (size_t)4) * 4);
                            v.r = c[0]; v.g = c[1]; v.b = c[2];
                        } else if (cType == 5123) {
                            uint16_t c[4] = { 65535, 65535, 65535, 65535 };
                            std::memcpy(c, cd + i * cstride, (std::min)(ccomps, (size_t)4) * 2);
                            v.r = c[0] / 65535.0f; v.g = c[1] / 65535.0f; v.b = c[2] / 65535.0f;
                        }
                        b.anyColor = true;
                    }
                }
            }

            if (const JVal* idxAcc = prim.Get("indices")) {
                size_t icount = 0, icomps = 0, istride = 0;
                int iType = 0;
                const uint8_t* id = nullptr;
                if (accessorData((int)idxAcc->num, icount, icomps, iType, id, istride)) {
                    for (size_t i = 0; i + 2 < icount; i += 3) {
                        uint32_t a = 0, c = 0, e = 0;
                        if (iType == 5123) {
                            uint16_t t[3];
                            std::memcpy(t, id + i * istride, 6);
                            a = t[0]; c = t[1]; e = t[2];
                        } else {
                            std::memcpy(&a, id + i * istride, 4);
                            std::memcpy(&c, id + (i + 1) * istride, 4);
                            std::memcpy(&e, id + (i + 2) * istride, 4);
                        }
                        if (a < vcount && c < vcount && e < vcount)
                            b.AddTriangle(base + a, base + c, base + e, { 0.8f, 0.82f, 0.86f });
                    }
                }
            } else {
                for (size_t i = 0; i + 2 < vcount; i += 3)
                    b.AddTriangle(base + (uint32_t)i, base + (uint32_t)(i + 1), base + (uint32_t)(i + 2),
                                  { 0.8f, 0.82f, 0.86f });
            }
            if (b.idx.size() / 3 > kMaxTriangles) return false;
        }
    }

    if (b.verts.empty()) return false;
    if (!b.hadNormals) b.ComputeVertexNormals();
    b.Finalize(info);
    return true;
}

bool ParseGlb(const std::string& data, const std::wstring& baseDir, Builder& b, ModelInfo& info) {
    if (data.size() < 20 || std::memcmp(data.data(), "glTF", 4) != 0) return false;
    uint32_t total = 0;
    std::memcpy(&total, data.data() + 8, 4);
    size_t offset = 12;
    std::string json, bin;
    while (offset + 8 <= data.size()) {
        uint32_t len = 0, type = 0;
        std::memcpy(&len, data.data() + offset, 4);
        std::memcpy(&type, data.data() + offset + 4, 4);
        offset += 8;
        if (offset + len > data.size()) break;
        if (type == 0x4E4F534A) json.assign(data.data() + offset, len);
        else if (type == 0x004E4942) bin.assign(data.data() + offset, len);
        offset += len;
    }
    if (json.empty()) return false;
    info.formatDetail = L"GLB";
    return ParseGltf(json, bin, baseDir, b, info);
}

} // namespace

ModelEngine::~ModelEngine() { Close(); }

void ModelEngine::Close() {
    delete m_impl;
    m_impl = nullptr;
    m_loaded = false;
    m_info = ModelInfo{};
}

bool ModelEngine::Open(const std::wstring& path) {
    Close();
    std::error_code ec;
    std::filesystem::path p(path);
    std::wstring ext = p.extension().wstring();
    for (wchar_t& c : ext) c = (wchar_t)towlower(c);

    Builder b;
    ModelInfo info;
    bool ok = false;

    auto loadText = [&](std::string& out, size_t limit) {
        return ReadWholeFile(path, out, limit);
    };

    if (ext == L".obj") {
        std::string data;
        if (!loadText(data, 512ull * 1024 * 1024)) return false;
        info.formatName = L"OBJ";
        ok = ParseObj(data, b, info);
    } else if (ext == L".stl") {
        std::string data;
        if (!loadText(data, 512ull * 1024 * 1024)) return false;
        info.formatName = L"STL";
        ok = ParseStl(data, b, info);
    } else if (ext == L".ply") {
        std::string data;
        if (!loadText(data, 512ull * 1024 * 1024)) return false;
        info.formatName = L"PLY";
        ok = ParsePly(data, b, info);
    } else if (ext == L".off" || ext == L".coff" || ext == L".noff") {
        std::string data;
        if (!loadText(data, 512ull * 1024 * 1024)) return false;
        info.formatName = L"OFF";
        ok = ParseOff(data, b, info);
    } else if (ext == L".amf") {
        std::string data;
        if (!loadText(data, 512ull * 1024 * 1024)) return false;
        info.formatName = L"AMF";
        ok = ParseAmf(data, b, info);
    } else if (ext == L".3ds") {
        std::string data;
        if (!loadText(data, 512ull * 1024 * 1024)) return false;
        info.formatName = L"3DS";
        ok = Parse3ds(data, b, info);
    } else if (ext == L".3mf") {
        info.formatName = L"3MF";
        ok = Parse3mf(path, b, info);
    } else if (ext == L".glb") {
        std::string data;
        if (!loadText(data, 512ull * 1024 * 1024)) return false;
        info.formatName = L"glTF";
        ok = ParseGlb(data, p.parent_path().wstring(), b, info);
    } else if (ext == L".gltf") {
        std::string data;
        if (!loadText(data, 256ull * 1024 * 1024)) return false;
        info.formatName = L"glTF";
        info.formatDetail = L"JSON";
        ok = ParseGltf(data, {}, p.parent_path().wstring(), b, info);
    }
    if (!ok) return false;

    m_impl = new Impl();
    m_impl->verts = std::move(b.verts);
    m_impl->idx = std::move(b.idx);
    m_impl->faceN = std::move(b.faceN);
    m_info = info;
    m_loaded = true;
    return true;
}

void ModelEngine::FitCamera(ModelCamera& cam) const {
    if (!m_loaded) return;
    const ModelInfo& i = m_info;
    cam.targetX = (i.minX + i.maxX) * 0.5f;
    cam.targetY = (i.minY + i.maxY) * 0.5f;
    cam.targetZ = (i.minZ + i.maxZ) * 0.5f;
    float dx = i.maxX - i.minX, dy = i.maxY - i.minY, dz = i.maxZ - i.minZ;
    float radius = 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(radius > 1e-6f)) radius = 1.0f;
    cam.yaw = 0.6f;
    cam.pitch = 0.42f;
    // 1.35 leaves a margin for the bounding sphere's silhouette (a cube's
    // corners sit inside the sphere, but a long thin part does not).
    cam.distance = radius / std::tan(22.5f * 3.14159265f / 180.0f) * 1.35f;
}

void ModelEngine::ClampCamera(ModelCamera& cam) const {
    float dx = m_info.maxX - m_info.minX, dy = m_info.maxY - m_info.minY, dz = m_info.maxZ - m_info.minZ;
    float radius = 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(radius > 1e-6f)) radius = 1.0f;
    cam.pitch = std::clamp(cam.pitch, -1.45f, 1.45f);
    cam.distance = std::clamp(cam.distance, radius * 0.05f, radius * 25.0f);
}

void ModelEngine::Orbit(ModelCamera& cam, float dxPixels, float dyPixels) const {
    cam.yaw -= dxPixels * 0.008f;
    cam.pitch += dyPixels * 0.008f;
    ClampCamera(cam);
}

void ModelEngine::Pan(ModelCamera& cam, float dxPixels, float dyPixels) const {
    float cy = std::cos(cam.yaw), sy = std::sin(cam.yaw);
    V3 right{ cy, 0.0f, -sy };
    V3 up{ 0.0f, 1.0f, 0.0f };
    float scale = cam.distance * 0.0016f;
    cam.targetX -= right.x * dxPixels * scale;
    cam.targetZ -= right.z * dxPixels * scale;
    cam.targetY += up.y * dyPixels * scale;
    ClampCamera(cam);
}

void ModelEngine::Zoom(ModelCamera& cam, float wheelSteps) const {
    cam.distance *= std::pow(0.86f, wheelSteps);
    ClampCamera(cam);
}

// --------------------------------------------------------------- format list --
bool IsModelExtension(const std::wstring& e) {
    static const wchar_t* kList[] = {
        L".obj", L".stl", L".ply", L".off", L".coff", L".noff",
        L".amf", L".3ds", L".3mf", L".glb", L".gltf"
    };
    for (const wchar_t* s : kList)
        if (e == s) return true;
    return false;
}

const wchar_t* ModelExtensionList() {
    return L"obj stl ply off coff noff amf 3ds 3mf glb gltf";
}

bool IsModelExtensionKnownUnsupported(const std::wstring& e) {
    static const wchar_t* kList[] = {
        L".fbx", L".dae", L".usd", L".usdz", L".blend", L".step", L".stp",
        L".iges", L".igs", L".skp", L".c4d", L".max", L".ma", L".mb",
        L".x3d", L".wrl", L".vrm", L".b3d", L".lwo", L".lws", L".md2", L".md3"
    };
    for (const wchar_t* s : kList)
        if (e == s) return true;
    return false;
}

} // namespace WinPreview
