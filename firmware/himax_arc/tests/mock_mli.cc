// Host stand-in for the prebuilt ARC MLI 1.x library (libmli.a).
//
// Purpose: let the vendor ARC variants of the TFLite Micro kernels (the code
// that runs on the board: Prepare, tensor conversion, XY scratch allocation and
// slicing) be compiled and executed on the development PC.
//
// What this is NOT: the MLI library. The kernels below implement the published
// MLI 1.x calling convention with plain double-precision arithmetic. They are a
// model of the library written for this test, so results obtained with them are
// evidence about the vendor glue code only, never about libmli numerics or
// about the ARC core.
//
// Limits (checked, the process aborts with a message when one is exceeded):
//   - feature maps are HWC rank 3, convolution weights are [N,H,W,C],
//     depthwise weights are [1,H,W,C] with channel multiplier 1;
//   - weight and bias slices cover every channel (no interleaved slices).
//
// Scratch banks: the vendor kernels copy tensor slices into two fixed banks
// (XY memory on the board). When the test registers their host addresses, an
// access that would run past the end of a bank is refused and counted.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "mli_api.h"  // vendor header, reached through the test include path

#include "firmware/himax_arc/tests/mock_mli.h"

namespace {

mock_mli::Counters g_counters = {};

struct Bank {
  const char* base;
  uint32_t size;
};
Bank g_bank[2] = {{nullptr, 0}, {nullptr, 0}};

// True when `bytes` at `data` stay inside the scratch bank `data` points into
// (or `data` is not in a bank). Otherwise the access is recorded and refused.
bool InsideBank(const void* data, uint32_t bytes) {
  const char* p = static_cast<const char*>(data);
  for (int i = 0; i < 2; ++i) {
    const Bank& b = g_bank[i];
    if (b.base == nullptr || p < b.base || p >= b.base + b.size) continue;
    const uint32_t room = b.size - static_cast<uint32_t>(p - b.base);
    if (bytes <= room) return true;
    if (g_counters.bank_overruns++ == 0) {
      g_counters.first_overrun_request = bytes;
      g_counters.first_overrun_room = room;
      g_counters.first_overrun_conv2d = g_counters.conv2d;
      g_counters.first_overrun_depthwise = g_counters.depthwise;
    }
    return false;
  }
  return true;
}

[[noreturn]] void Die(const char* what) {
  std::fprintf(stderr, "mock_mli: %s\n", what);
  std::abort();
}

void Require(bool ok, const char* what) {
  if (!ok) Die(what);
}

uint32_t ElementSize(const mli_tensor* t) {
  switch (t->el_type) {
    case MLI_EL_FX_8:
    case MLI_EL_ASYM_I8: return 1;
    case MLI_EL_FX_16: return 2;
    case MLI_EL_ASYM_I32: return 4;
    default: return 0;
  }
}

// Distance in elements between neighbours along each dimension.
void Strides(const mli_tensor* t, int32_t* stride) {
  Require(t->rank >= 1 && t->rank <= MLI_MAX_RANK, "bad tensor rank");
  if (t->mem_stride[0] != 0) {
    for (uint32_t i = 0; i < t->rank; ++i) stride[i] = t->mem_stride[i];
    return;
  }
  int32_t s = 1;
  for (int i = static_cast<int>(t->rank) - 1; i >= 0; --i) {
    stride[i] = s;
    s *= static_cast<int32_t>(t->shape[i]);
  }
}

void SetContiguous(mli_tensor* t) {
  int32_t s = 1;
  for (int i = static_cast<int>(t->rank) - 1; i >= 0; --i) {
    t->mem_stride[i] = s;
    s *= static_cast<int32_t>(t->shape[i]);
  }
}

uint32_t Count(const mli_tensor* t, uint32_t start) {
  uint32_t n = 1;
  for (uint32_t i = start; i < t->rank; ++i) n *= t->shape[i];
  return n;
}

// Bytes from the first to the last element of a (possibly strided) tensor.
uint32_t Extent(const mli_tensor* t) {
  int32_t stride[MLI_MAX_RANK];
  Strides(t, stride);
  uint32_t last = 0;
  for (uint32_t i = 0; i < t->rank; ++i) {
    if (t->shape[i] == 0) return 0;
    last += (t->shape[i] - 1) * static_cast<uint32_t>(stride[i]);
  }
  return (last + 1) * ElementSize(t);
}

double Scale(const mli_tensor* t) {
  return std::ldexp(static_cast<double>(t->el_params.asym.scale.i32),
                    -t->el_params.asym.scale_frac_bits);
}

double ChannelScale(const mli_tensor* t, uint32_t channel) {
  Require(t->el_params.asym.dim >= 0, "per-channel scale expected");
  return std::ldexp(static_cast<double>(t->el_params.asym.scale.pi32[channel]),
                    -t->el_params.asym.scale_frac_bits);
}

struct Range {
  int lo;
  int hi;
};

Range Activation(mli_relu_type type, const mli_tensor* out) {
  const int zp = out->el_params.asym.zero_point.i16;
  const double scale = Scale(out);
  Range r = {-128, 127};
  if (type == MLI_RELU_GEN) {
    r.lo = zp;
  } else if (type == MLI_RELU_6) {
    r.lo = zp;
    r.hi = zp + static_cast<int>(std::lround(6.0 / scale));
  } else if (type == MLI_RELU_1) {
    r.lo = zp - static_cast<int>(std::lround(1.0 / scale));
    r.hi = zp + static_cast<int>(std::lround(1.0 / scale));
  } else {
    Require(type == MLI_RELU_NONE, "unknown ReLU type");
  }
  if (r.lo < -128) r.lo = -128;
  if (r.hi > 127) r.hi = 127;
  return r;
}

int8_t Requantise(int64_t acc, double multiplier, int zero_point, Range range) {
  long v = std::lround(static_cast<double>(acc) * multiplier) + zero_point;
  if (v < range.lo) v = range.lo;
  if (v > range.hi) v = range.hi;
  return static_cast<int8_t>(v);
}

void CheckIo(const mli_tensor* in, const mli_tensor* weights, const mli_tensor* bias,
             const mli_tensor* out) {
  Require(in != nullptr && weights != nullptr && bias != nullptr && out != nullptr, "null tensor");
  Require(in->data != nullptr && weights->data != nullptr && bias->data != nullptr &&
              out->data != nullptr, "null tensor data");
  Require(in->el_type == MLI_EL_ASYM_I8 && weights->el_type == MLI_EL_ASYM_I8 &&
              bias->el_type == MLI_EL_ASYM_I32, "element types are not sa8/sa8/sa32");
  Require(in->el_params.asym.dim < 0 && out->el_params.asym.dim < 0, "per-tensor io scale expected");
}

// One routine for both layouts: depthwise == true reads weights as [1,H,W,C].
mli_status Convolve(const mli_tensor* in, const mli_tensor* weights, const mli_tensor* bias,
                    const mli_conv2d_cfg* cfg, mli_tensor* out, bool depthwise) {
  CheckIo(in, weights, bias, out);
  Require(cfg != nullptr, "null convolution config");
  Require(in->rank == 3 && weights->rank == 4 && bias->rank == 1, "unexpected tensor ranks");
  const int in_h = in->shape[0], in_w = in->shape[1], in_c = in->shape[2];
  const int k_h = weights->shape[1], k_w = weights->shape[2];
  const int out_c = depthwise ? weights->shape[3] : weights->shape[0];
  Require(depthwise ? (weights->shape[0] == 1 && out_c == in_c)
                    : static_cast<int>(weights->shape[3]) == in_c,
          "weight shape does not match the input channels");
  Require(static_cast<int>(bias->shape[0]) == out_c, "bias size");
  Require(cfg->stride_height >= 1 && cfg->stride_width >= 1, "stride");
  const int rows = in_h + cfg->padding_top + cfg->padding_bottom - k_h;
  const int cols = in_w + cfg->padding_left + cfg->padding_right - k_w;
  Require(rows >= 0 && cols >= 0, "kernel larger than the padded input");
  const int out_h = rows / cfg->stride_height + 1;
  const int out_w = cols / cfg->stride_width + 1;
  const uint32_t out_bytes = static_cast<uint32_t>(out_h) * out_w * out_c;
  Require(out->capacity >= out_bytes, "output slice does not fit its buffer");
  if (!InsideBank(in->data, Extent(in)) || !InsideBank(out->data, out_bytes)) {
    return MLI_STATUS_NOT_ENGH_MEM;
  }
  Require(in->capacity == 0 || in->capacity >= static_cast<uint32_t>(in_h) * in_w * in_c,
          "input slice larger than its buffer");

  int32_t is[MLI_MAX_RANK], ws[MLI_MAX_RANK];
  Strides(in, is);
  Strides(weights, ws);
  const int8_t* in_data = static_cast<const int8_t*>(in->data);
  const int8_t* w_data = static_cast<const int8_t*>(weights->data);
  const int32_t* b_data = static_cast<const int32_t*>(bias->data);
  int8_t* out_data = static_cast<int8_t*>(out->data);
  const int in_zp = in->el_params.asym.zero_point.i16;
  const int out_zp = out->el_params.asym.zero_point.i16;
  const double in_scale = Scale(in), out_scale = Scale(out);
  const Range range = Activation(cfg->relu.type, out);

  for (int oc = 0; oc < out_c; ++oc) {
    const double multiplier = in_scale * ChannelScale(weights, oc) / out_scale;
    for (int oy = 0; oy < out_h; ++oy) {
      for (int ox = 0; ox < out_w; ++ox) {
        int64_t acc = b_data[oc];
        for (int ky = 0; ky < k_h; ++ky) {
          const int iy = oy * cfg->stride_height + ky - cfg->padding_top;
          if (iy < 0 || iy >= in_h) continue;
          for (int kx = 0; kx < k_w; ++kx) {
            const int ix = ox * cfg->stride_width + kx - cfg->padding_left;
            if (ix < 0 || ix >= in_w) continue;
            if (depthwise) {
              acc += (in_data[iy * is[0] + ix * is[1] + oc * is[2]] - in_zp) *
                     w_data[ky * ws[1] + kx * ws[2] + oc * ws[3]];
            } else {
              for (int ic = 0; ic < in_c; ++ic) {
                acc += (in_data[iy * is[0] + ix * is[1] + ic * is[2]] - in_zp) *
                       w_data[oc * ws[0] + ky * ws[1] + kx * ws[2] + ic * ws[3]];
              }
            }
          }
        }
        out_data[(oy * out_w + ox) * out_c + oc] = Requantise(acc, multiplier, out_zp, range);
      }
    }
  }
  out->rank = 3;
  out->shape[0] = out_h;
  out->shape[1] = out_w;
  out->shape[2] = out_c;
  out->el_type = MLI_EL_ASYM_I8;
  SetContiguous(out);
  return MLI_STATUS_OK;
}

}  // namespace

namespace mock_mli {
const Counters& counters() { return g_counters; }
void ResetCounters() { g_counters = Counters(); }
void SetScratchBanks(const void* bank_a, uint32_t size_a, const void* bank_b, uint32_t size_b) {
  g_bank[0].base = static_cast<const char*>(bank_a);
  g_bank[0].size = size_a;
  g_bank[1].base = static_cast<const char*>(bank_b);
  g_bank[1].size = size_b;
}
}  // namespace mock_mli

extern "C" {

uint32_t mli_hlp_count_elem_num(const mli_tensor* in, uint32_t start_dim) {
  if (in == nullptr || in->rank == 0 || in->rank > MLI_MAX_RANK || start_dim >= in->rank) return 0;
  return Count(in, start_dim);
}

uint32_t mli_hlp_tensor_element_size(const mli_tensor* in) {
  return in == nullptr ? 0 : ElementSize(in);
}

mli_status mli_hlp_create_subtensor(const mli_tensor* in, const mli_sub_tensor_cfg* cfg,
                                    mli_tensor* out) {
  Require(in != nullptr && cfg != nullptr && out != nullptr, "create_subtensor: null argument");
  Require(cfg->sub_tensor_rank >= 1 && cfg->sub_tensor_rank <= in->rank, "create_subtensor: rank");
  int32_t stride[MLI_MAX_RANK];
  Strides(in, stride);
  uint32_t offset = 0;
  for (uint32_t i = 0; i < in->rank; ++i) {
    Require(cfg->offset[i] + cfg->size[i] <= in->shape[i], "create_subtensor: outside the tensor");
    offset += cfg->offset[i] * static_cast<uint32_t>(stride[i]);
  }
  const uint32_t bytes = offset * ElementSize(in);
  mli_tensor result = *in;
  result.data = in->data == nullptr ? nullptr : static_cast<char*>(in->data) + bytes;
  result.capacity = in->capacity >= bytes ? in->capacity - bytes : 0;
  result.rank = cfg->sub_tensor_rank;
  const uint32_t first = in->rank - cfg->sub_tensor_rank;
  for (uint32_t k = 0; k < MLI_MAX_RANK; ++k) {
    result.shape[k] = k < result.rank ? cfg->size[first + k] : 0;
    result.mem_stride[k] = k < result.rank ? stride[first + k] : 0;
  }
  *out = result;
  ++g_counters.subtensors;
  return MLI_STATUS_OK;
}

mli_status mli_mov_cfg_for_copy(mli_mov_cfg_t* cfg) {
  Require(cfg != nullptr, "mov_cfg_for_copy: null");
  std::memset(cfg, 0, sizeof(*cfg));
  for (int i = 0; i < MLI_MAX_RANK; ++i) {
    cfg->sub_sample_step[i] = 1;
    cfg->perm_dim[i] = static_cast<uint8_t>(i);
  }
  return MLI_STATUS_OK;
}

// Plain copy (the only configuration the kernels use): destination gets the
// source's shape and element parameters and holds the elements contiguously.
mli_status mli_mov_tensor_sync(const mli_tensor* src, const mli_mov_cfg_t* cfg, mli_tensor* dst) {
  Require(src != nullptr && cfg != nullptr && dst != nullptr, "mov: null argument");
  for (int i = 0; i < MLI_MAX_RANK; ++i) {
    Require(cfg->offset[i] == 0 && cfg->size[i] == 0 && cfg->sub_sample_step[i] == 1 &&
                cfg->dst_offset[i] == 0 && cfg->dst_mem_stride[i] == 0 && cfg->perm_dim[i] == i &&
                cfg->padding_pre[i] == 0 && cfg->padding_post[i] == 0,
            "mov: only the plain copy configuration is modelled");
  }
  ++g_counters.moves;
  if (src == dst) return MLI_STATUS_OK;
  Require(src->data != nullptr && dst->data != nullptr, "mov: null data");
  const uint32_t size = ElementSize(src);
  const uint32_t count = Count(src, 0);
  Require(dst->capacity >= count * size, "mov: destination too small");
  if (!InsideBank(dst->data, count * size) || !InsideBank(src->data, Extent(src))) {
    return MLI_STATUS_NOT_ENGH_MEM;
  }
  int32_t stride[MLI_MAX_RANK];
  Strides(src, stride);
  uint32_t index[MLI_MAX_RANK] = {0, 0, 0, 0};
  char* to = static_cast<char*>(dst->data);
  const char* from = static_cast<const char*>(src->data);
  for (uint32_t n = 0; n < count; ++n) {
    uint32_t at = 0;
    for (uint32_t i = 0; i < src->rank; ++i) at += index[i] * static_cast<uint32_t>(stride[i]);
    std::memmove(to + n * size, from + at * size, size);
    for (int i = static_cast<int>(src->rank) - 1; i >= 0; --i) {
      if (++index[i] < src->shape[i]) break;
      index[i] = 0;
    }
  }
  void* data = dst->data;
  const uint32_t capacity = dst->capacity;
  *dst = *src;
  dst->data = data;
  dst->capacity = capacity;
  SetContiguous(dst);
  g_counters.moved_bytes += count * size;
  return MLI_STATUS_OK;
}

mli_status mli_krn_conv2d_nhwc_sa8_sa8_sa32(const mli_tensor* in, const mli_tensor* weights,
                                           const mli_tensor* bias, const mli_conv2d_cfg* cfg,
                                           mli_tensor* out) {
  ++g_counters.conv2d;
  return Convolve(in, weights, bias, cfg, out, false);
}

mli_status mli_krn_depthwise_conv2d_hwcn_sa8_sa8_sa32(const mli_tensor* in,
                                                     const mli_tensor* weights,
                                                     const mli_tensor* bias,
                                                     const mli_conv2d_cfg* cfg, mli_tensor* out) {
  ++g_counters.depthwise;
  return Convolve(in, weights, bias, cfg, out, true);
}

mli_status mli_krn_fully_connected_sa8_sa8_sa32(const mli_tensor* in, const mli_tensor* weights,
                                               const mli_tensor* bias, mli_tensor* out) {
  ++g_counters.fully_connected;
  CheckIo(in, weights, bias, out);
  Require(weights->rank == 2 && bias->rank == 1, "fully connected: ranks");
  const uint32_t inputs = Count(in, 0);
  const uint32_t outputs = weights->shape[0];
  Require(weights->shape[1] == inputs && bias->shape[0] == outputs, "fully connected: shapes");
  Require(out->capacity >= outputs, "fully connected: output does not fit its buffer");
  int32_t is[MLI_MAX_RANK], ws[MLI_MAX_RANK];
  Strides(in, is);
  Strides(weights, ws);
  Require(is[in->rank - 1] == 1, "fully connected: input is not contiguous");
  const int8_t* in_data = static_cast<const int8_t*>(in->data);
  const int8_t* w_data = static_cast<const int8_t*>(weights->data);
  const int32_t* b_data = static_cast<const int32_t*>(bias->data);
  int8_t* out_data = static_cast<int8_t*>(out->data);
  const int in_zp = in->el_params.asym.zero_point.i16;
  const int out_zp = out->el_params.asym.zero_point.i16;
  const Range range = {-128, 127};
  // Per-tensor weight scale: the vendor kernel passes dim < 0 for this layer.
  const double w_scale = weights->el_params.asym.dim < 0 ? Scale(weights) : ChannelScale(weights, 0);
  const double multiplier = Scale(in) * w_scale / Scale(out);
  for (uint32_t o = 0; o < outputs; ++o) {
    int64_t acc = b_data[o];
    for (uint32_t i = 0; i < inputs; ++i) acc += (in_data[i] - in_zp) * w_data[o * ws[0] + i * ws[1]];
    out_data[o] = Requantise(acc, multiplier, out_zp, range);
  }
  out->rank = 1;
  out->shape[0] = outputs;
  out->el_type = MLI_EL_ASYM_I8;
  SetContiguous(out);
  return MLI_STATUS_OK;
}

// Referenced by a header that the three kernels include. The Birdhouse model
// has no pooling operator, so reaching either one is a test failure.
mli_status mli_krn_avepool_hwc_sa8(const mli_tensor*, const mli_pool_cfg*, mli_tensor*) {
  Die("average pooling is not modelled");
}

mli_status mli_krn_maxpool_hwc_sa8(const mli_tensor*, const mli_pool_cfg*, mli_tensor*) {
  Die("max pooling is not modelled");
}

}  // extern "C"
