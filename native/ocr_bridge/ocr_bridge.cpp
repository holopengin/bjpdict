// Minimal C ABI bridge from Blood to the shared PP-OCRv6 and kana-size
// ncnn cores. Handles are uint64_t; buffers are caller-owned with capacity,
// so Blood never has to read a raw pointer or free native allocations.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "ppocr_ncnn_core.h"
#include "kana_size_core.h"

extern "C" {

float bj_atan2f(float y, float x) { return std::atan2(y, x); }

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
    return (uint64_t)(uintptr_t)ppocr_ncnn::det_create(ps.c_str(), bs.c_str());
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

} // extern "C"
