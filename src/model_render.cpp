#include "model_engine.h"
#include "model_impl.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

// Software rasteriser for the 3D preview. Rendering into a BGRA buffer (instead
// of owning a D3D11 swapchain) keeps the model on the same Direct2D canvas as
// every other document type: same chrome, same menus, same screenshots, same
// accessibility tree, no extra child window to fight for z-order.

namespace WinPreview {
namespace {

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
    return (l > 1e-12f) ? V3{ v.x / l, v.y / l, v.z / l } : V3{ 0, 0, 1 };
}

struct Mat4 {
    float m[16] = {};
};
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
inline void Transform(const Mat4& m, V3 p, float& x, float& y, float& z, float& w) {
    x = m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12];
    y = m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13];
    z = m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14];
    w = m.m[3] * p.x + m.m[7] * p.y + m.m[11] * p.z + m.m[15];
}
inline V3 Rotate(const Mat4& m, V3 n) {
    return { m.m[0] * n.x + m.m[4] * n.y + m.m[8] * n.z,
             m.m[1] * n.x + m.m[5] * n.y + m.m[9] * n.z,
             m.m[2] * n.x + m.m[6] * n.y + m.m[10] * n.z };
}

Mat4 Perspective(float fovY, float aspect, float zn, float zf) {
    // Right-handed look-at puts visible geometry at negative view z, so clip w
    // must be -z_view; the Direct3D convention (+z forward) renders nothing.
    Mat4 r;
    float f = 1.0f / std::tan(fovY * 0.5f);
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = -(zf + zn) / (zf - zn);
    r.m[11] = -1.0f;
    r.m[14] = -(2.0f * zf * zn) / (zf - zn);
    return r;
}
Mat4 LookAt(V3 eye, V3 center, V3 up) {
    V3 f = Normalize(center - eye);
    V3 s = Normalize(Cross(f, up));
    V3 u = Cross(s, f);
    Mat4 r;
    r.m[0] = s.x;  r.m[4] = s.y;  r.m[8] = s.z;   r.m[12] = -Dot(s, eye);
    r.m[1] = u.x;  r.m[5] = u.y;  r.m[9] = u.z;   r.m[13] = -Dot(u, eye);
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[14] = Dot(f, eye);
    r.m[15] = 1.0f;
    return r;
}

inline uint32_t Pack(float r, float g, float b, float a = 1.0f) {
    r = std::clamp(r, 0.0f, 1.0f);
    g = std::clamp(g, 0.0f, 1.0f);
    b = std::clamp(b, 0.0f, 1.0f);
    a = std::clamp(a, 0.0f, 1.0f);
    uint32_t A = (uint32_t)(a * 255.0f + 0.5f);
    uint32_t R = (uint32_t)(r * 255.0f + 0.5f);
    uint32_t G = (uint32_t)(g * 255.0f + 0.5f);
    uint32_t B = (uint32_t)(b * 255.0f + 0.5f);
    if (A != 255) {  // premultiplied
        R = R * A / 255;
        G = G * A / 255;
        B = B * A / 255;
    }
    return (A << 24) | (R << 16) | (G << 8) | B;
}

struct ScreenVert {
    float sx = 0, sy = 0;
    float invW = -1.0f;   // <= 0 means behind the camera
    V3 n;
    float r = 1, g = 1, b = 1;
};

bool ProjectPoint(const Mat4& vp, int w, int h, V3 p, float& sx, float& sy, float& invW) {
    float x, y, z, wclip;
    Transform(vp, p, x, y, z, wclip);
    if (wclip <= 1e-5f) return false;
    invW = 1.0f / wclip;
    float ndcX = x * invW;
    float ndcY = y * invW;
    sx = (ndcX * 0.5f + 0.5f) * (float)w;
    sy = (1.0f - (ndcY * 0.5f + 0.5f)) * (float)h;
    return true;
}

inline float NiceStep(float extent) {
    if (!(extent > 0.0f)) extent = 1.0f;
    float raw = extent / 8.0f;
    float mag = std::pow(10.0f, std::floor(std::log10(raw)));
    float norm = raw / mag;
    float pick = (norm < 1.5f) ? 1.0f : (norm < 3.5f) ? 2.0f : (norm < 7.5f) ? 5.0f : 10.0f;
    return pick * mag;
}

} // namespace

bool ModelEngine::Render(const ModelCamera& cam, const ModelRenderOptions& opts,
                         std::vector<uint32_t>& bgra) const {
    if (!m_loaded || !m_impl || opts.width <= 0 || opts.height <= 0) return false;

    const int w = opts.width;
    const int h = opts.height;
    const int ss = std::clamp(opts.supersample, 1, 3);
    const int rw = w * ss;
    const int rh = h * ss;
    if ((int64_t)rw * rh > 24'000'000) return false;

    bgra.assign((size_t)w * h, 0u);
    std::vector<uint32_t> color((size_t)rw * rh);
    std::vector<float> depth((size_t)rw * rh, 0.0f);

    // ---- background -------------------------------------------------------
    // The studio gradient only depends on the buffer size, and it is a third of
    // a 720p frame's pixels. Cache it per worker thread and memcpy.
    if (opts.studioBackground) {
        static thread_local std::vector<uint32_t> s_bg;
        static thread_local int s_bgW = 0, s_bgH = 0;
        if (s_bgW != rw || s_bgH != rh) {
            s_bg.resize((size_t)rw * rh);
            for (int y = 0; y < rh; ++y) {
                float t = (float)y / (float)(rh - 1 ? rh - 1 : 1);
                float r = 0.145f - 0.055f * t;
                float g = 0.152f - 0.058f * t;
                float b = 0.176f - 0.066f * t;
                for (int x = 0; x < rw; ++x) {
                    float dx = (x - rw * 0.5f) / (float)rw;
                    float dy = (y - rh * 0.42f) / (float)rh;
                    float vig = 1.0f - 0.55f * std::min(1.0f, (dx * dx + dy * dy) * 1.7f);
                    s_bg[(size_t)y * rw + x] = Pack(r * vig, g * vig, b * vig, 1.0f);
                }
            }
            s_bgW = rw;
            s_bgH = rh;
        }
        std::memcpy(color.data(), s_bg.data(), (size_t)rw * rh * sizeof(uint32_t));
    }

    // ---- camera -----------------------------------------------------------
    const ModelInfo& info = m_info;
    float extent = (std::max)({ info.maxX - info.minX, info.maxY - info.minY, info.maxZ - info.minZ });
    if (!(extent > 1e-6f)) extent = 1.0f;

    float cp = std::cos(cam.pitch), sp = std::sin(cam.pitch);
    V3 target{ cam.targetX, cam.targetY, cam.targetZ };
    V3 eye{ target.x + cam.distance * cp * std::sin(cam.yaw),
            target.y + cam.distance * sp,
            target.z + cam.distance * cp * std::cos(cam.yaw) };
    Mat4 view = LookAt(eye, target, { 0, 1, 0 });
    Mat4 proj = Perspective(45.0f * 3.14159265f / 180.0f, (float)rw / (float)rh,
                            cam.distance * 0.01f, cam.distance * 200.0f + extent * 4.0f);
    Mat4 vp = Mul(proj, view);

    // View-space studio lights: they follow the camera, which reads as a
    // consistent product shot no matter how the model is turned.
    const V3 L1 = Normalize({ -0.45f, 0.62f, 0.72f });
    const V3 L2 = Normalize({ 0.78f, -0.10f, 0.58f });
    const V3 L3 = Normalize({ 0.10f, 0.45f, -0.86f });

    const auto& verts = m_impl->verts;
    const auto& idx = m_impl->idx;
    const auto& faceN = m_impl->faceN;

    std::vector<ScreenVert> sv(verts.size());
    for (size_t i = 0; i < verts.size(); ++i) {
        const ModelVertex& v = verts[i];
        ScreenVert& s = sv[i];
        float invW = 0;
        if (!ProjectPoint(vp, rw, rh, { v.px, v.py, v.pz }, s.sx, s.sy, invW)) {
            s.invW = -1.0f;
            continue;
        }
        s.invW = invW;
        s.n = Normalize(Rotate(view, { v.nx, v.ny, v.nz }));
        s.r = v.r; s.g = v.g; s.b = v.b;
    }

    // ---- triangles --------------------------------------------------------
    // pow() per pixel was the whole frame budget; x^48 and x^24 are five and
    // four multiplies, and the rim term is a cube.
    auto shade = [&](V3 n, V3 albedo, V3 viewDir) -> V3 {
        float d1 = (std::max)(0.0f, Dot(n, L1));
        float d2 = (std::max)(0.0f, Dot(n, L2));
        float d3 = (std::max)(0.0f, Dot(n, L3));
        float facing = 1.0f - std::fabs(n.z);
        float rim = 0.10f * facing * facing * facing;
        float ambient = 0.16f + 0.05f * (std::max)(0.0f, -n.z);

        float h1 = (std::max)(0.0f, Dot(n, Normalize(L1 + viewDir)));
        float h2 = (std::max)(0.0f, Dot(n, Normalize(L3 + viewDir)));
        float s1 = h1 * h1; s1 *= s1; s1 *= s1; s1 *= s1; s1 *= h1 * h1 * h1;  // ^11
        float s2 = h2 * h2; s2 *= s2; s2 *= s2;                                // ^8
        float spec = s1 * 0.30f + s2 * 0.12f;

        float light = ambient + d1 * 0.78f + d2 * 0.24f + d3 * 0.10f + rim;
        V3 out{ albedo.x * light + spec * 0.98f,
                albedo.y * light + spec * 0.99f,
                albedo.z * light + spec * 1.06f };
        out.x = std::clamp(out.x, 0.0f, 1.0f);
        out.y = std::clamp(out.y, 0.0f, 1.0f);
        out.z = std::clamp(out.z, 0.0f, 1.0f);
        return out;
    };

    if (!idx.empty()) {
        for (size_t t = 0; t + 2 < idx.size(); t += 3) {
            const ScreenVert& a = sv[idx[t]];
            const ScreenVert& b = sv[idx[t + 1]];
            const ScreenVert& c = sv[idx[t + 2]];
            if (a.invW <= 0 || b.invW <= 0 || c.invW <= 0) continue;

            float minX = (std::min)({ a.sx, b.sx, c.sx });
            float maxX = (std::max)({ a.sx, b.sx, c.sx });
            float minY = (std::min)({ a.sy, b.sy, c.sy });
            float maxY = (std::max)({ a.sy, b.sy, c.sy });
            if (maxX < 0 || maxY < 0 || minX >= rw || minY >= rh) continue;

            float area = (b.sx - a.sx) * (c.sy - a.sy) - (b.sy - a.sy) * (c.sx - a.sx);
            if (std::fabs(area) < 1e-6f) continue;
            float invArea = 1.0f / area;
            auto edge = [](const ScreenVert& u, const ScreenVert& v, float px, float py) {
                return (v.sx - u.sx) * (py - u.sy) - (v.sy - u.sy) * (px - u.sx);
            };

            int x0 = (int)(std::max)(0.0f, std::floor(minX));
            int x1 = (int)(std::min)((float)rw - 1, std::ceil(maxX));
            int y0 = (int)(std::max)(0.0f, std::floor(minY));
            int y1 = (int)(std::min)((float)rh - 1, std::ceil(maxY));

            // Face normal, flipped toward the camera for two-sided shading.
            V3 fn = Normalize(Rotate(view, { faceN[t], faceN[t + 1], faceN[t + 2] }));
            // The camera sits at the origin in view space, so the view direction
            // is the normalized negative centroid, not a rotated model offset.
            float cxv, cyv, czv, cw;
            Transform(view,
                      { (verts[idx[t]].px + verts[idx[t + 1]].px + verts[idx[t + 2]].px) / 3.0f,
                        (verts[idx[t]].py + verts[idx[t + 1]].py + verts[idx[t + 2]].py) / 3.0f,
                        (verts[idx[t]].pz + verts[idx[t + 1]].pz + verts[idx[t + 2]].pz) / 3.0f },
                      cxv, cyv, czv, cw);
            V3 centroidView = Normalize({ -cxv, -cyv, -czv });

            const bool smooth = opts.smoothShading;
            V3 flatLit = shade(Dot(fn, centroidView) < 0.0f ? fn * -1.0f : fn,
                               { a.r, a.g, a.b }, centroidView);
            uint32_t flatColor = Pack(flatLit.x * opts.exposure, flatLit.y * opts.exposure,
                                      flatLit.z * opts.exposure, 1.0f);
            for (int y = y0; y <= y1; ++y) {
                float py = (float)y + 0.5f;
                for (int x = x0; x <= x1; ++x) {
                    float px = (float)x + 0.5f;
                    // Weights for A, B and C from the edge opposite each vertex.
                    float w0 = edge(b, c, px, py) * invArea;
                    float w1 = edge(c, a, px, py) * invArea;
                    float w2 = 1.0f - w0 - w1;
                    if (w0 < 0 || w1 < 0 || w2 < 0) continue;

                    float iw = w0 * a.invW + w1 * b.invW + w2 * c.invW;
                    size_t o = (size_t)y * rw + x;
                    if (iw <= depth[o]) continue;
                    depth[o] = iw;

                    if (!smooth) {
                        color[o] = flatColor;
                        continue;
                    }
                    V3 n = Normalize(a.n * (w0 * a.invW) + b.n * (w1 * b.invW) + c.n * (w2 * c.invW));
                    if (Dot(n, centroidView) < 0.0f) n = n * -1.0f;
                    V3 albedo{ a.r * w0 + b.r * w1 + c.r * w2,
                               a.g * w0 + b.g * w1 + c.g * w2,
                               a.b * w0 + b.b * w1 + c.b * w2 };
                    V3 lit = shade(n, albedo, centroidView);
                    color[o] = Pack(lit.x * opts.exposure, lit.y * opts.exposure,
                                    lit.z * opts.exposure, 1.0f);
                }
            }
        }
    } else {
        // Point cloud: 2x2 splats so a scan is visible without a mesh.
        for (size_t i = 0; i < verts.size(); ++i) {
            const ScreenVert& s = sv[i];
            if (s.invW <= 0) continue;
            int cx = (int)s.sx, cy = (int)s.sy;
            for (int dy = 0; dy <= 1; ++dy)
                for (int dx = 0; dx <= 1; ++dx) {
                    int x = cx + dx, y = cy + dy;
                    if (x < 0 || y < 0 || x >= rw || y >= rh) continue;
                    size_t o = (size_t)y * rw + x;
                    if (s.invW <= depth[o]) continue;
                    depth[o] = s.invW;
                    V3 n = s.n;
                    if (Dot(n, Normalize(V3{ s.sx, s.sy, 1.0f })) < 0) n = n * -1.0f;
                    V3 lit = shade(n, V3{ s.r, s.g, s.b }, { 0, 0, -1 });
                    color[o] = Pack(lit.x, lit.y, lit.z, 1.0f);
                }
        }
    }

    // ---- ground grid ------------------------------------------------------
    if (opts.grid) {
        float step = NiceStep(extent);
        const float planeY = info.minY - extent * 0.002f;
        const float cx = (info.minX + info.maxX) * 0.5f;
        const float cz = (info.minZ + info.maxZ) * 0.5f;
        const int lines = 8;
        const float span = step * lines;

        auto drawLine = [&](V3 p0, V3 p1, float bright) {
            float x0, y0, iw0, x1, y1, iw1;
            if (!ProjectPoint(vp, rw, rh, p0, x0, y0, iw0)) return;
            if (!ProjectPoint(vp, rw, rh, p1, x1, y1, iw1)) return;
            float dx = x1 - x0, dy = y1 - y0;
            float len = std::sqrt(dx * dx + dy * dy);
            if (len < 1.0f || len > (float)(rw + rh) * 4.0f) return;
            int steps = (int)len;
            for (int i = 0; i <= steps; ++i) {
                float t = (float)i / (float)steps;
                int x = (int)(x0 + dx * t);
                int y = (int)(y0 + dy * t);
                if (x < 0 || y < 0 || x >= rw || y >= rh) continue;
                float iw = iw0 + (iw1 - iw0) * t;
                float& d = depth[(size_t)y * rw + x];
                if (iw * 0.9995f < d) continue;  // behind geometry, or hidden
                if (d == 0.0f) {
                    d = iw * 0.5f;  // grid does not block later geometry writes
                }
                uint32_t bg = color[(size_t)y * rw + x];
                float br = 0.70f * bright, bgg = 0.76f * bright, bb = 0.86f * bright;
                float alpha = 0.085f * bright;
                float r = ((bg >> 16) & 0xFF) / 255.0f;
                float g = ((bg >> 8) & 0xFF) / 255.0f;
                float b = (bg & 0xFF) / 255.0f;
                color[(size_t)y * rw + x] = Pack(r * (1 - alpha) + br * alpha,
                                                 g * (1 - alpha) + bgg * alpha,
                                                 b * (1 - alpha) + bb * alpha, 1.0f);
            }
        };

        for (int i = -lines; i <= lines; ++i) {
            float offset = (float)i * step;
            float bright = (i % 8 == 0) ? 1.6f : 1.0f;
            drawLine({ cx + offset, planeY, cz - span }, { cx + offset, planeY, cz + span }, bright);
            drawLine({ cx - span, planeY, cz + offset }, { cx + span, planeY, cz + offset }, bright);
        }
    }

    // ---- wireframe --------------------------------------------------------
    if (opts.wireframe && !idx.empty()) {
        // A 40k-triangle sphere drawn edge-by-edge is a solid sheet; thin it out
        // so the wireframe reads as structure rather than a fill.
        const float densityAlpha = (idx.size() / 3 > 30000) ? 0.16f
                                  : (idx.size() / 3 > 8000) ? 0.28f : 0.55f;
        auto edge = [&](const ScreenVert& a, const ScreenVert& b) {
            if (a.invW <= 0 || b.invW <= 0) return;
            float dx = b.sx - a.sx, dy = b.sy - a.sy;
            float len = std::sqrt(dx * dx + dy * dy);
            if (len < 1.0f || len > (float)(rw + rh) * 4.0f) return;
            int steps = (int)len;
            for (int i = 0; i <= steps; ++i) {
                float t = (float)i / (float)steps;
                int x = (int)(a.sx + dx * t);
                int y = (int)(a.sy + dy * t);
                if (x < 0 || y < 0 || x >= rw || y >= rh) continue;
                float iw = a.invW + (b.invW - a.invW) * t;
                float& d = depth[(size_t)y * rw + x];
                if (iw < d * 0.999f) continue;
                uint32_t bg = color[(size_t)y * rw + x];
                float r = ((bg >> 16) & 0xFF) / 255.0f;
                float g = ((bg >> 8) & 0xFF) / 255.0f;
                float b2 = (bg & 0xFF) / 255.0f;
                float alpha = densityAlpha;
                color[(size_t)y * rw + x] = Pack(r * (1 - alpha) + 0.02f * alpha,
                                                 g * (1 - alpha) + 0.05f * alpha,
                                                 b2 * (1 - alpha) + 0.10f * alpha, 1.0f);
            }
        };
        for (size_t t = 0; t + 2 < idx.size(); t += 3) {
            edge(sv[idx[t]], sv[idx[t + 1]]);
            edge(sv[idx[t + 1]], sv[idx[t + 2]]);
            edge(sv[idx[t + 2]], sv[idx[t]]);
        }
    }

    // ---- resolve ----------------------------------------------------------
    if (ss == 1) {
        bgra.swap(color);
    } else {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                uint32_t r = 0, g = 0, b = 0, a = 0;
                for (int sy = 0; sy < ss; ++sy)
                    for (int sx = 0; sx < ss; ++sx) {
                        uint32_t c = color[(size_t)(y * ss + sy) * rw + (x * ss + sx)];
                        a += (c >> 24) & 0xFF;
                        r += (c >> 16) & 0xFF;
                        g += (c >> 8) & 0xFF;
                        b += c & 0xFF;
                    }
                uint32_t n = (uint32_t)(ss * ss);
                bgra[(size_t)y * w + x] = ((a / n) << 24) | ((r / n) << 16) |
                                          ((g / n) << 8) | (b / n);
            }
    }
    return true;
}

} // namespace WinPreview
