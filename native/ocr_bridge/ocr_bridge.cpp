// Minimal C ABI bridge from Blood to the shared PP-OCRv6 and kana-size
// ncnn cores. Handles are uint64_t; buffers are caller-owned with capacity,
// so Blood never has to read a raw pointer or free native allocations.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "ncnn/cpu.h"
#include "ncnn/option.h"
#include "ppocr_ncnn_core.h"
#include "kana_size_core.h"

namespace {

constexpr int REC_TARGET_H = 48;

inline int64_t clamp_i64(int64_t v, int64_t lo, int64_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline uint8_t clamp_u8(float v) {
    float c = v < 0.0f ? 0.0f : (v > 255.0f ? 255.0f : v);
    return (uint8_t)std::round(c);
}

inline float triangle(float x) {
    float a = std::fabs(x);
    return a < 1.0f ? 1.0f - a : 0.0f;
}

inline float clamp_f(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

// Bit-for-bit port of ocr_image.blood's resize_triangle (image crate
// vertical/horizontal separable Triangle resize).
std::vector<uint8_t> resize_triangle_rgba(const uint8_t* src, int sw, int sh, int nw, int nh) {
    if (nw <= 0 || nh <= 0) return {};
    std::vector<uint8_t> out((size_t)nw * (size_t)nh * 4u, 0u);
    if (sw <= 0 || sh <= 0) return out;
    if (nw == sw && nh == sh) {
        std::memcpy(out.data(), src, (size_t)sw * (size_t)sh * 4u);
        return out;
    }
    std::vector<float> mid((size_t)sw * (size_t)nh * 4u, 0.0f);
    const float ratio_y = (float)sh / (float)nh;
    const float sratio_y = ratio_y < 1.0f ? 1.0f : ratio_y;
    const float support_y = 1.0f * sratio_y;
    std::vector<float> ws;
    ws.reserve(16);
    for (int outy = 0; outy < nh; outy++) {
        const float inputy = ((float)outy + 0.5f) * ratio_y;
        const int64_t left = clamp_i64((int64_t)std::floor(inputy - support_y), 0, (int64_t)sh - 1);
        const int64_t right = clamp_i64((int64_t)std::ceil(inputy + support_y), left + 1, (int64_t)sh);
        const float inputy_adj = inputy - 0.5f;
        ws.clear();
        float sum = 0.0f;
        for (int64_t ii = left; ii < right; ii++) {
            const float w = triangle(((float)ii - inputy_adj) / sratio_y);
            ws.push_back(w);
            sum += w;
        }
        for (float& w : ws) w /= sum;
        for (int x = 0; x < sw; x++) {
            float t0 = 0.0f, t1 = 0.0f, t2 = 0.0f, t3 = 0.0f;
            for (size_t k = 0; k < ws.size(); k++) {
                const size_t sy = (size_t)(left + (int64_t)k);
                const size_t p = (sy * (size_t)sw + (size_t)x) * 4u;
                const float w = ws[k];
                t0 += (float)src[p] * w;
                t1 += (float)src[p + 1u] * w;
                t2 += (float)src[p + 2u] * w;
                t3 += (float)src[p + 3u] * w;
            }
            const size_t base = ((size_t)outy * (size_t)sw + (size_t)x) * 4u;
            mid[base] = t0;
            mid[base + 1u] = t1;
            mid[base + 2u] = t2;
            mid[base + 3u] = t3;
        }
    }
    const float ratio_x = (float)sw / (float)nw;
    const float sratio_x = ratio_x < 1.0f ? 1.0f : ratio_x;
    const float support_x = 1.0f * sratio_x;
    for (int outx = 0; outx < nw; outx++) {
        const float inputx = ((float)outx + 0.5f) * ratio_x;
        const int64_t left = clamp_i64((int64_t)std::floor(inputx - support_x), 0, (int64_t)sw - 1);
        const int64_t right = clamp_i64((int64_t)std::ceil(inputx + support_x), left + 1, (int64_t)sw);
        const float inputx_adj = inputx - 0.5f;
        ws.clear();
        float sum = 0.0f;
        for (int64_t ii = left; ii < right; ii++) {
            const float w = triangle(((float)ii - inputx_adj) / sratio_x);
            ws.push_back(w);
            sum += w;
        }
        for (float& w : ws) w /= sum;
        for (int y = 0; y < nh; y++) {
            float t0 = 0.0f, t1 = 0.0f, t2 = 0.0f, t3 = 0.0f;
            for (size_t k = 0; k < ws.size(); k++) {
                const size_t sx = (size_t)(left + (int64_t)k);
                const size_t p = ((size_t)y * (size_t)sw + sx) * 4u;
                const float w = ws[k];
                t0 += mid[p] * w;
                t1 += mid[p + 1u] * w;
                t2 += mid[p + 2u] * w;
                t3 += mid[p + 3u] * w;
            }
            const size_t dst = ((size_t)y * (size_t)nw + (size_t)outx) * 4u;
            out[dst] = clamp_u8(t0);
            out[dst + 1u] = clamp_u8(t1);
            out[dst + 2u] = clamp_u8(t2);
            out[dst + 3u] = clamp_u8(t3);
        }
    }
    return out;
}

// Port of ocr_image.blood's sample_bilinear, returning false outside the
// source bounds so the caller leaves the gray letterbox padding in place.
bool sample_bilinear_rgba(const uint8_t* src, int sw, int sh, float sx, float sy, uint8_t out[4]) {
    if (sw <= 0 || sh <= 0) return false;
    const float sw_f = (float)sw;
    const float sh_f = (float)sh;
    if (sx < -0.5f || sy < -0.5f || sx > sw_f - 0.5f || sy > sh_f - 0.5f) return false;
    const float x0f = clamp_f(std::floor(sx), 0.0f, sw_f - 1.0f);
    const float y0f = clamp_f(std::floor(sy), 0.0f, sh_f - 1.0f);
    const float x1f = std::min(x0f + 1.0f, sw_f - 1.0f);
    const float y1f = std::min(y0f + 1.0f, sh_f - 1.0f);
    const float fx = clamp_f(sx - x0f, 0.0f, 1.0f);
    const float fy = clamp_f(sy - y0f, 0.0f, 1.0f);
    const size_t x0 = (size_t)x0f;
    const size_t y0 = (size_t)y0f;
    const size_t x1 = (size_t)x1f;
    const size_t y1 = (size_t)y1f;
    const size_t p00 = (y0 * (size_t)sw + x0) * 4u;
    const size_t p10 = (y0 * (size_t)sw + x1) * 4u;
    const size_t p01 = (y1 * (size_t)sw + x0) * 4u;
    const size_t p11 = (y1 * (size_t)sw + x1) * 4u;
    for (int c = 0; c < 4; c++) {
        const float v00 = (float)src[p00 + c];
        const float v10 = (float)src[p10 + c];
        const float v01 = (float)src[p01 + c];
        const float v11 = (float)src[p11 + c];
        const float top = v00 * (1.0f - fx) + v10 * fx;
        const float bot = v01 * (1.0f - fx) + v11 * fx;
        const float v = top * (1.0f - fy) + bot * fy;
        out[c] = clamp_u8(v);
    }
    return true;
}

inline float det_norm_value(int channel, int v) {
    const float f = (float)v / 255.0f;
    return (f - (channel == 0 ? 0.485f : channel == 1 ? 0.456f : 0.406f))
        / (channel == 0 ? 0.229f : channel == 1 ? 0.224f : 0.225f);
}

int host_threads() {
#ifdef __ANDROID__
    return 1;
#else
    unsigned hw = std::thread::hardware_concurrency();
    if (hw == 0) return 1;
    return hw >= 6 ? 6 : (int)hw;
#endif
}

} // namespace

extern "C" {

float bj_atan2f(float y, float x) { return std::atan2(y, x); }

int bj_ocr_default_rec_threads() {
    // Recognition boxes run in parallel via std.tasks; one ncnn thread per
    // line avoids oversubscribing the cores while preserving determinism.
    return 1;
}

uint64_t bj_ppocr_rec_create(const char* param, size_t param_len, const char* bin, size_t bin_len,
                             int target_w, int threads) {
    std::string ps(param, param_len), bs(bin, bin_len);
    return (uint64_t)(uintptr_t)ppocr_ncnn::rec_create(ps.c_str(), bs.c_str(), target_w, threads);
}
void bj_ppocr_rec_destroy(uint64_t handle) {
    if (handle) ppocr_ncnn::rec_destroy((ppocr_ncnn::RecNet*)(uintptr_t)handle);
}
int bj_ppocr_rec_top_k() { return ppocr_ncnn::rec_top_k(); }

long long bj_ppocr_rec_infer(uint64_t handle, const float* data, size_t data_floats,
                             int w, int h, float* out, size_t out_cap) {
    if (!handle) return -1;
    std::vector<float> tmp;
    if (!ppocr_ncnn::rec_infer((ppocr_ncnn::RecNet*)(uintptr_t)handle, data, data_floats, w, h, tmp)) return -1;
    if (tmp.size() > out_cap) return -1;
    if (!tmp.empty()) memcpy(out, tmp.data(), tmp.size() * sizeof(float));
    return (long long)tmp.size();
}
long long bj_ppocr_rec_infer_topk(uint64_t handle, const float* data, size_t data_floats,
                                  int w, int h, float* out, size_t out_cap) {
    if (!handle) return -1;
    std::vector<float> tmp;
    if (!ppocr_ncnn::rec_infer_topk((ppocr_ncnn::RecNet*)(uintptr_t)handle, data, data_floats, w, h, tmp)) return -1;
    if (tmp.size() > out_cap) return -1;
    if (!tmp.empty()) memcpy(out, tmp.data(), tmp.size() * sizeof(float));
    return (long long)tmp.size();
}

uint64_t bj_ppocr_det_create(const char* param, size_t param_len, const char* bin, size_t bin_len) {
    std::string ps(param, param_len), bs(bin, bin_len);
#ifdef __ANDROID__
    return (uint64_t)(uintptr_t)ppocr_ncnn::det_create(ps.c_str(), bs.c_str());
#else
    ppocr_ncnn::DetNet* det = new ppocr_ncnn::DetNet();
    ncnn::Option opt;
    const int threads = host_threads();
    opt.num_threads = threads;
    opt.use_fp16_packed = true;
    opt.use_fp16_storage = true;
    opt.use_fp16_arithmetic = true;
    opt.use_packing_layout = true;
    det->net.opt = opt;
    ncnn::set_cpu_powersave(0);
    if (det->net.load_param(ps.c_str()) != 0 || det->net.load_model(bs.c_str()) != 0) {
        delete det;
        return 0u;
    }
    return (uint64_t)(uintptr_t)det;
#endif
}
void bj_ppocr_det_destroy(uint64_t handle) {
    if (handle) ppocr_ncnn::det_destroy((ppocr_ncnn::DetNet*)(uintptr_t)handle);
}
long long bj_ppocr_det_infer(uint64_t handle, const float* data, size_t data_floats,
                             int w, int h, float* out, size_t out_cap) {
    if (!handle) return -1;
    std::vector<float> tmp;
    if (!ppocr_ncnn::det_infer((ppocr_ncnn::DetNet*)(uintptr_t)handle, data, data_floats, w, h, tmp)) return -1;
    if (tmp.size() > out_cap) return -1;
    if (!tmp.empty()) memcpy(out, tmp.data(), tmp.size() * sizeof(float));
    return (long long)tmp.size();
}

uint64_t bj_kana_create(const char* param, size_t param_len, const char* bin, size_t bin_len) {
    std::string ps(param, param_len), bs(bin, bin_len);
    return (uint64_t)(uintptr_t)kana_size::create(ps.c_str(), bs.c_str());
}
void bj_kana_destroy(uint64_t handle) {
    if (handle) kana_size::destroy((kana_size::Model*)(uintptr_t)handle);
}
long long bj_kana_logits(uint64_t handle, const int* win, size_t win_len, const int* bases,
                         size_t bases_len, int n, float* out, size_t out_cap) {
    (void)win_len; (void)bases_len;
    if (!handle || n < 0) return -1;
    std::vector<float> tmp;
    if (!kana_size::logits((kana_size::Model*)(uintptr_t)handle, win, bases, n, tmp)) return -1;
    if (tmp.size() > out_cap) return -1;
    if (!tmp.empty()) memcpy(out, tmp.data(), tmp.size() * sizeof(float));
    return (long long)tmp.size();
}


long long bj_ocr_det_infer_rgba(uint64_t handle, const uint8_t* rgba, size_t rgba_len,
                                int sw, int sh, int resize_w, int resize_h, int model_size,
                                float left, float top, float* out, size_t out_cap) {
    if (!handle || !rgba || sw <= 0 || sh <= 0 || resize_w <= 0 || resize_h <= 0 || model_size <= 0) return -1;
    if (rgba_len < (size_t)sw * (size_t)sh * 4u) return -1;
    if ((size_t)model_size * (size_t)model_size > out_cap) return -1;
    std::vector<uint8_t> resized = resize_triangle_rgba(rgba, sw, sh, resize_w, resize_h);
    const int ms = model_size;
    static thread_local ncnn::Mat in;
    if (in.w != ms || in.h != ms || in.c != 3 || in.dims != 3) {
        in.create(ms, ms, 3);
    }
    float* __restrict pr = in.channel(0);
    float* __restrict pg = in.channel(1);
    float* __restrict pb = in.channel(2);
    const uint8_t* rp = resized.data();
    const float rx_edge = (float)resize_w - 0.5f;
    const float ry_edge = (float)resize_h - 0.5f;
    const int px_start = (int)std::floor(left);
    const int px_end = (int)std::ceil(left + (float)resize_w);
    const int py_start = (int)std::floor(top);
    const int py_end = (int)std::ceil(top + (float)resize_h);
    for (int y = 0; y < ms; y++) {
        float* r = pr + (size_t)y * (size_t)ms;
        float* g = pg + (size_t)y * (size_t)ms;
        float* b = pb + (size_t)y * (size_t)ms;
        for (int x = 0; x < ms; x++) {
            uint8_t pix[4] = {128u, 128u, 128u, 255u};
            const float sx = (float)x - left;
            const float sy = (float)y - top;
            if (x >= px_start && x < px_end && y >= py_start && y < py_end
                && sx >= -0.5f && sy >= -0.5f && sx <= rx_edge && sy <= ry_edge) {
                sample_bilinear_rgba(rp, resize_w, resize_h, sx, sy, pix);
            }
            r[x] = det_norm_value(0, pix[0]);
            g[x] = det_norm_value(1, pix[1]);
            b[x] = det_norm_value(2, pix[2]);
        }
    }
    static thread_local std::vector<float> tmp;
    if (!ppocr_ncnn::det_run((ppocr_ncnn::DetNet*)(uintptr_t)handle, in, tmp)) return -1;
    if (tmp.size() > out_cap) return -1;
    if (!tmp.empty()) std::memcpy(out, tmp.data(), tmp.size() * sizeof(float));
    return (long long)tmp.size();
}

long long bj_ocr_rec_build_input(const uint8_t* rgba, size_t rgba_len, int sw, int sh,
                                 int target_w, int model_w, float* out, size_t out_cap) {
    if (!rgba || sw <= 0 || sh <= 0 || target_w <= 0 || model_w <= 0) return -1;
    if (rgba_len < (size_t)sw * (size_t)sh * 4u) return -1;
    const size_t hw = (size_t)REC_TARGET_H * (size_t)model_w;
    if (3u * hw > out_cap) return -1;
    std::vector<uint8_t> resized = resize_triangle_rgba(rgba, sw, sh, target_w, REC_TARGET_H);
    std::memset(out, 0, 3u * hw * sizeof(float));
    const size_t cw = (size_t)target_w;
    const size_t mw = (size_t)model_w;
    for (int y = 0; y < REC_TARGET_H; y++) {
        for (int x = 0; x < target_w; x++) {
            const size_t px = ((size_t)y * cw + (size_t)x) * 4u;
            const float rr = (float)resized[px];
            const float gg = (float)resized[px + 1u];
            const float bb = (float)resized[px + 2u];
            const float gray = rr * 0.299f + gg * 0.587f + bb * 0.114f;
            const float v = gray / 127.5f - 1.0f;
            const size_t idx = (size_t)y * mw + (size_t)x;
            out[idx] = v;
            out[hw + idx] = v;
            out[2u * hw + idx] = v;
        }
    }
    return (long long)(3u * hw);
}


long long bj_ocr_crop_rgba(const uint8_t* src, size_t src_len, int sw, int sh,
                           int x, int y, int w, int h, uint8_t* out, size_t out_cap) {
    if (!src || !out || sw <= 0 || sh <= 0 || w < 0 || h < 0) return -1;
    if (src_len < (size_t)sw * (size_t)sh * 4u) return -1;
    const size_t need = (size_t)w * (size_t)h * 4u;
    if (need > out_cap) return -1;
    for (int yy = 0; yy < h; yy++) {
        const int sy = y + yy;
        uint8_t* row = out + (size_t)yy * (size_t)w * 4u;
        if (sy < 0 || sy >= sh) {
            std::memset(row, 0, (size_t)w * 4u);
            continue;
        }
        for (int xx = 0; xx < w; xx++) {
            const int sx = x + xx;
            uint8_t* dp = row + (size_t)xx * 4u;
            if (sx >= 0 && sx < sw) {
                const uint8_t* sp = src + ((size_t)sy * (size_t)sw + (size_t)sx) * 4u;
                dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = sp[3];
            } else {
                dp[0] = 0u; dp[1] = 0u; dp[2] = 0u; dp[3] = 0u;
            }
        }
    }
    return (long long)need;
}

long long bj_ocr_rotate270_rgba(const uint8_t* src, size_t src_len, int sw, int sh,
                                uint8_t* out, size_t out_cap) {
    if (!src || !out || sw < 0 || sh < 0) return -1;
    if (src_len < (size_t)sw * (size_t)sh * 4u) return -1;
    const size_t need = (size_t)sw * (size_t)sh * 4u;
    if (need > out_cap) return -1;
    const int nw = sh;
    for (int y = 0; y < sh; y++) {
        for (int x = 0; x < sw; x++) {
            const int dx = y;
            const int dy = sw - 1 - x;
            const size_t sp = ((size_t)y * (size_t)sw + (size_t)x) * 4u;
            const size_t dp = ((size_t)dy * (size_t)nw + (size_t)dx) * 4u;
            out[dp] = src[sp];
            out[dp + 1u] = src[sp + 1u];
            out[dp + 2u] = src[sp + 2u];
            out[dp + 3u] = src[sp + 3u];
        }
    }
    return (long long)need;
}

long long bj_ocr_luminance_rgba(const uint8_t* src, size_t src_len, int w, int h,
                                float* out, size_t out_cap) {
    if (!src || !out || w < 0 || h < 0) return -1;
    const size_t n = (size_t)w * (size_t)h;
    if (src_len < n * 4u) return -1;
    if (n > out_cap) return -1;
    for (size_t i = 0; i < n; i++) {
        const uint8_t* p = src + i * 4u;
        out[i] = ((float)p[0] + (float)p[1] + (float)p[2]) / 3.0f;
    }
    return (long long)n;
}


long long bj_ocr_warp_quad_rgba(const uint8_t* src, size_t src_len, int sw, int sh,
                                float ox, float oy, float xax, float xay,
                                float yax, float yay, float qw, float qh,
                                uint8_t* out, size_t out_cap) {
    if (!src || !out || sw <= 0 || sh <= 0) return -1;
    if (src_len < (size_t)sw * (size_t)sh * 4u) return -1;
    const float wf = std::max(std::round(qw), 4.0f);
    const float hf = std::max(std::round(qh), 4.0f);
    const int w = (int)wf;
    const int h = (int)hf;
    if (w <= 0 || h <= 0) return -1;
    const size_t need = (size_t)w * (size_t)h * 4u;
    if (need > out_cap) return -1;
    std::memset(out, 0, need);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const float dx = (float)x + 0.5f;
            const float dy = (float)y + 0.5f;
            const float lx = dx / (float)w * qw;
            const float ly = dy / (float)h * qh;
            const float sx = ox + lx * xax + ly * yax;
            const float sy = oy + lx * xay + ly * yay;
            uint8_t px[4];
            if (sample_bilinear_rgba(src, sw, sh, sx, sy, px)) {
                const size_t dp = ((size_t)y * (size_t)w + (size_t)x) * 4u;
                out[dp] = px[0];
                out[dp + 1u] = px[1];
                out[dp + 2u] = px[2];
                out[dp + 3u] = px[3];
            }
        }
    }
    return (long long)need;
}

} // extern "C"
