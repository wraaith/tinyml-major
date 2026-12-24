/* Copyright 2019 The TensorFlow Authors. All Rights Reserved.

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

    http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
==============================================================================*/
#ifndef TENSORFLOW_LITE_KERNELS_INTERNAL_REFERENCE_INTEGER_OPS_CONV_H_
#define TENSORFLOW_LITE_KERNELS_INTERNAL_REFERENCE_INTEGER_OPS_CONV_H_

#include <algorithm>
#include <cstring>

#include "edge-impulse-sdk/tensorflow/lite/kernels/internal/common.h"

namespace tflite {
namespace reference_integer_ops {

#if defined(__ARM_ARCH_7EM__) && defined(__ARM_FEATURE_DSP)
static inline int32_t ei_conv_sxtab16(int32_t a, int32_t b) {
  int32_t r;
  __asm__("sxtab16 %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
  return r;
}
static inline int32_t ei_conv_sxtab16_ror8(int32_t a, int32_t b) {
  int32_t r;
  __asm__("sxtab16 %0, %1, %2, ror #8" : "=r"(r) : "r"(a), "r"(b));
  return r;
}
static inline int32_t ei_conv_sxtb16(int32_t a) {
  int32_t r;
  __asm__("sxtb16 %0, %1" : "=r"(r) : "r"(a));
  return r;
}
static inline int32_t ei_conv_sxtb16_ror8(int32_t a) {
  int32_t r;
  __asm__("sxtb16 %0, %1, ror #8" : "=r"(r) : "r"(a));
  return r;
}
static inline int32_t ei_conv_smlad(int32_t a, int32_t b, int32_t acc) {
  int32_t r;
  __asm__("smlad %0, %1, %2, %3" : "=r"(r) : "r"(a), "r"(b), "r"(acc));
  return r;
}
static inline int32_t ei_conv_load4(const int8_t* p) {
  int32_t v;
  std::memcpy(&v, p, 4);
  return v;
}
#endif

// Fixed-point per-channel-quantization convolution reference kernel.
// Optimized with -O3 and zero-scratch Cortex-M4F __SMLAD SIMD (bit-exact INT8 output).
#if defined(__GNUC__)
__attribute__((optimize("O3")))
#endif
inline void ConvPerChannel(
    const ConvParams& params, const int32_t* output_multiplier,
    const int32_t* output_shift, const RuntimeShape& input_shape,
    const int8_t* input_data, const RuntimeShape& filter_shape,
    const int8_t* filter_data, const RuntimeShape& bias_shape,
    const int32_t* bias_data, const RuntimeShape& output_shape,
    int8_t* output_data) {
  // Get parameters.
  const int32_t input_offset = params.input_offset;  // r = s(q - Z)
  const int stride_width = params.stride_width;
  const int stride_height = params.stride_height;
  const int dilation_width_factor = params.dilation_width_factor;
  const int dilation_height_factor = params.dilation_height_factor;
  const int pad_width = params.padding_values.width;
  const int pad_height = params.padding_values.height;
  const int32_t output_offset = params.output_offset;

  // Set min and max value of the output.
  const int32_t output_activation_min = params.quantized_activation_min;
  const int32_t output_activation_max = params.quantized_activation_max;

  // Consistency check.
  TFLITE_DCHECK_LE(output_activation_min, output_activation_max);
  TFLITE_DCHECK_EQ(input_shape.DimensionsCount(), 4);
  TFLITE_DCHECK_EQ(filter_shape.DimensionsCount(), 4);
  TFLITE_DCHECK_EQ(output_shape.DimensionsCount(), 4);
  const int batches = MatchingDim(input_shape, 0, output_shape, 0);
  const int input_depth = input_shape.Dims(3);
  const int output_depth = MatchingDim(filter_shape, 0, output_shape, 3);
  if (bias_data) {
    TFLITE_DCHECK_EQ(bias_shape.FlatSize(), output_depth);
  }

  // Check dimensions of the tensors.
  const int input_height = input_shape.Dims(1);
  const int input_width = input_shape.Dims(2);
  const int filter_height = filter_shape.Dims(1);
  const int filter_width = filter_shape.Dims(2);
  const int filter_input_depth = filter_shape.Dims(3);
  const int groups = input_depth / filter_input_depth;
  TFLITE_DCHECK_EQ(input_depth % filter_input_depth, 0);
  const int filters_per_group = output_depth / groups;
  const int output_height = output_shape.Dims(1);
  const int output_width = output_shape.Dims(2);

#if defined(__ARM_ARCH_7EM__) && defined(__ARM_FEATURE_DSP)
  if (input_offset >= -32640 && input_offset <= 32640) {
    const uint16_t off16 = static_cast<uint16_t>(static_cast<int16_t>(input_offset));
    const int32_t offset_pair = static_cast<int32_t>((static_cast<uint32_t>(off16) << 16) | off16);
    const int in_row_stride = input_width * input_depth;
    const int in_batch_stride = input_height * in_row_stride;

    // Fast path for 1x1 pointwise convolutions (dominant cost in MobileNetV2).
    // Processes 2 output pixels x 2 output channels simultaneously to halve Flash
    // weight reads (nRF52840 has no Flash data cache) with zero register spills.
    if (filter_height == 1 && filter_width == 1 &&
        pad_height == 0 && pad_width == 0 && groups == 1) {
      const int in_x_step = stride_width * input_depth;
      for (int batch = 0; batch < batches; ++batch) {
        const int8_t* in_batch = input_data + batch * in_batch_stride;
        for (int out_y = 0; out_y < output_height; ++out_y) {
          const int8_t* in_row = in_batch + (out_y * stride_height) * in_row_stride;
          int8_t* out_row = output_data + (batch * output_height + out_y) * output_width * output_depth;
          int out_x = 0;
          for (; out_x + 2 <= output_width; out_x += 2) {
            const int8_t* in_p0 = in_row + out_x * in_x_step;
            const int8_t* in_p1 = in_p0 + in_x_step;
            int8_t* out_p0 = out_row + out_x * output_depth;
            int8_t* out_p1 = out_p0 + output_depth;
            int out_c = 0;
            for (; out_c + 2 <= output_depth; out_c += 2) {
              const int8_t* f0 = filter_data + (out_c + 0) * input_depth;
              const int8_t* f1 = filter_data + (out_c + 1) * input_depth;
              const int32_t b0 = bias_data ? bias_data[out_c + 0] : 0;
              const int32_t b1 = bias_data ? bias_data[out_c + 1] : 0;
              int32_t a00 = b0, a01 = b1;
              int32_t a10 = b0, a11 = b1;
              int ic = 0;
              for (; ic + 4 <= input_depth; ic += 4) {
                int32_t x0 = ei_conv_load4(in_p0 + ic);
                int32_t x0_02 = ei_conv_sxtab16(offset_pair, x0);
                int32_t x0_13 = ei_conv_sxtab16_ror8(offset_pair, x0);

                int32_t x1 = ei_conv_load4(in_p1 + ic);
                int32_t x1_02 = ei_conv_sxtab16(offset_pair, x1);
                int32_t x1_13 = ei_conv_sxtab16_ror8(offset_pair, x1);

                int32_t w0 = ei_conv_load4(f0 + ic);
                int32_t w0_02 = ei_conv_sxtb16(w0);
                int32_t w0_13 = ei_conv_sxtb16_ror8(w0);
                a00 = ei_conv_smlad(x0_02, w0_02, a00);
                a00 = ei_conv_smlad(x0_13, w0_13, a00);
                a10 = ei_conv_smlad(x1_02, w0_02, a10);
                a10 = ei_conv_smlad(x1_13, w0_13, a10);

                int32_t w1 = ei_conv_load4(f1 + ic);
                int32_t w1_02 = ei_conv_sxtb16(w1);
                int32_t w1_13 = ei_conv_sxtb16_ror8(w1);
                a01 = ei_conv_smlad(x0_02, w1_02, a01);
                a01 = ei_conv_smlad(x0_13, w1_13, a01);
                a11 = ei_conv_smlad(x1_02, w1_02, a11);
                a11 = ei_conv_smlad(x1_13, w1_13, a11);
              }
              for (; ic < input_depth; ++ic) {
                int32_t iv0 = static_cast<int32_t>(in_p0[ic]) + input_offset;
                int32_t iv1 = static_cast<int32_t>(in_p1[ic]) + input_offset;
                int32_t fv0 = static_cast<int32_t>(f0[ic]);
                int32_t fv1 = static_cast<int32_t>(f1[ic]);
                a00 += fv0 * iv0; a10 += fv0 * iv1;
                a01 += fv1 * iv0; a11 += fv1 * iv1;
              }
              const int32_t m0 = output_multiplier[out_c + 0];
              const int32_t s0 = output_shift[out_c + 0];
              const int32_t m1 = output_multiplier[out_c + 1];
              const int32_t s1 = output_shift[out_c + 1];
              int32_t v;
              v = MultiplyByQuantizedMultiplier(a00, m0, s0) + output_offset;
              out_p0[out_c + 0] = static_cast<int8_t>(v < output_activation_min ? output_activation_min : (v > output_activation_max ? output_activation_max : v));
              v = MultiplyByQuantizedMultiplier(a10, m0, s0) + output_offset;
              out_p1[out_c + 0] = static_cast<int8_t>(v < output_activation_min ? output_activation_min : (v > output_activation_max ? output_activation_max : v));
              v = MultiplyByQuantizedMultiplier(a01, m1, s1) + output_offset;
              out_p0[out_c + 1] = static_cast<int8_t>(v < output_activation_min ? output_activation_min : (v > output_activation_max ? output_activation_max : v));
              v = MultiplyByQuantizedMultiplier(a11, m1, s1) + output_offset;
              out_p1[out_c + 1] = static_cast<int8_t>(v < output_activation_min ? output_activation_min : (v > output_activation_max ? output_activation_max : v));
            }
            for (; out_c < output_depth; ++out_c) {
              const int8_t* f0 = filter_data + out_c * input_depth;
              int32_t a0 = bias_data ? bias_data[out_c] : 0;
              int32_t a1 = a0;
              int ic = 0;
              for (; ic + 4 <= input_depth; ic += 4) {
                int32_t w0 = ei_conv_load4(f0 + ic);
                int32_t w0_02 = ei_conv_sxtb16(w0);
                int32_t w0_13 = ei_conv_sxtb16_ror8(w0);
                int32_t x0 = ei_conv_load4(in_p0 + ic);
                int32_t x1 = ei_conv_load4(in_p1 + ic);
                a0 = ei_conv_smlad(ei_conv_sxtab16(offset_pair, x0), w0_02, a0);
                a0 = ei_conv_smlad(ei_conv_sxtab16_ror8(offset_pair, x0), w0_13, a0);
                a1 = ei_conv_smlad(ei_conv_sxtab16(offset_pair, x1), w0_02, a1);
                a1 = ei_conv_smlad(ei_conv_sxtab16_ror8(offset_pair, x1), w0_13, a1);
              }
              for (; ic < input_depth; ++ic) {
                int32_t fv = static_cast<int32_t>(f0[ic]);
                a0 += fv * (static_cast<int32_t>(in_p0[ic]) + input_offset);
                a1 += fv * (static_cast<int32_t>(in_p1[ic]) + input_offset);
              }
              const int32_t m0 = output_multiplier[out_c];
              const int32_t s0 = output_shift[out_c];
              int32_t v;
              v = MultiplyByQuantizedMultiplier(a0, m0, s0) + output_offset;
              out_p0[out_c] = static_cast<int8_t>(v < output_activation_min ? output_activation_min : (v > output_activation_max ? output_activation_max : v));
              v = MultiplyByQuantizedMultiplier(a1, m0, s0) + output_offset;
              out_p1[out_c] = static_cast<int8_t>(v < output_activation_min ? output_activation_min : (v > output_activation_max ? output_activation_max : v));
            }
          }
          for (; out_x < output_width; ++out_x) {
            const int8_t* in_pix = in_row + out_x * in_x_step;
            int8_t* out_ptr = out_row + out_x * output_depth;
            int out_c = 0;
            for (; out_c + 2 <= output_depth; out_c += 2) {
              const int8_t* f0 = filter_data + (out_c + 0) * input_depth;
              const int8_t* f1 = filter_data + (out_c + 1) * input_depth;
              int32_t a0 = bias_data ? bias_data[out_c + 0] : 0;
              int32_t a1 = bias_data ? bias_data[out_c + 1] : 0;
              int ic = 0;
              for (; ic + 4 <= input_depth; ic += 4) {
                int32_t in4 = ei_conv_load4(in_pix + ic);
                int32_t in02 = ei_conv_sxtab16(offset_pair, in4);
                int32_t in13 = ei_conv_sxtab16_ror8(offset_pair, in4);
                int32_t w0 = ei_conv_load4(f0 + ic);
                a0 = ei_conv_smlad(in02, ei_conv_sxtb16(w0), a0);
                a0 = ei_conv_smlad(in13, ei_conv_sxtb16_ror8(w0), a0);
                int32_t w1 = ei_conv_load4(f1 + ic);
                a1 = ei_conv_smlad(in02, ei_conv_sxtb16(w1), a1);
                a1 = ei_conv_smlad(in13, ei_conv_sxtb16_ror8(w1), a1);
              }
              for (; ic < input_depth; ++ic) {
                int32_t iv = static_cast<int32_t>(in_pix[ic]) + input_offset;
                a0 += static_cast<int32_t>(f0[ic]) * iv;
                a1 += static_cast<int32_t>(f1[ic]) * iv;
              }
              int32_t v;
              v = MultiplyByQuantizedMultiplier(a0, output_multiplier[out_c + 0], output_shift[out_c + 0]) + output_offset;
              out_ptr[out_c + 0] = static_cast<int8_t>(v < output_activation_min ? output_activation_min : (v > output_activation_max ? output_activation_max : v));
              v = MultiplyByQuantizedMultiplier(a1, output_multiplier[out_c + 1], output_shift[out_c + 1]) + output_offset;
              out_ptr[out_c + 1] = static_cast<int8_t>(v < output_activation_min ? output_activation_min : (v > output_activation_max ? output_activation_max : v));
            }
            for (; out_c < output_depth; ++out_c) {
              const int8_t* f0 = filter_data + out_c * input_depth;
              int32_t acc = bias_data ? bias_data[out_c] : 0;
              int ic = 0;
              for (; ic + 4 <= input_depth; ic += 4) {
                int32_t in4 = ei_conv_load4(in_pix + ic);
                int32_t v0 = ei_conv_load4(f0 + ic);
                acc = ei_conv_smlad(ei_conv_sxtab16(offset_pair, in4), ei_conv_sxtb16(v0), acc);
                acc = ei_conv_smlad(ei_conv_sxtab16_ror8(offset_pair, in4), ei_conv_sxtb16_ror8(v0), acc);
              }
              for (; ic < input_depth; ++ic) {
                acc += static_cast<int32_t>(f0[ic]) * (static_cast<int32_t>(in_pix[ic]) + input_offset);
              }
              int32_t v = MultiplyByQuantizedMultiplier(acc, output_multiplier[out_c], output_shift[out_c]) + output_offset;
              out_ptr[out_c] = static_cast<int8_t>(v < output_activation_min ? output_activation_min : (v > output_activation_max ? output_activation_max : v));
            }
          }
        }
      }
      return;
    }

    // General HxW convolution with hoisted pointers and 4-channel __SMLAD inner loop.
    const int fil_x_stride = filter_input_depth;
    const int fil_y_stride = filter_width * fil_x_stride;
    const int fil_out_stride = filter_height * fil_y_stride;
    int8_t* out_ptr = output_data;
    for (int batch = 0; batch < batches; ++batch) {
      const int8_t* in_batch = input_data + batch * in_batch_stride;
      for (int out_y = 0; out_y < output_height; ++out_y) {
        const int in_y_origin = (out_y * stride_height) - pad_height;
        for (int out_x = 0; out_x < output_width; ++out_x) {
          const int in_x_origin = (out_x * stride_width) - pad_width;
          for (int out_channel = 0; out_channel < output_depth; ++out_channel) {
            const int group = (groups == 1) ? 0 : (out_channel / filters_per_group);
            const int group_offset = group * filter_input_depth;
            const int8_t* fil_out = filter_data + out_channel * fil_out_stride;
            int32_t acc = bias_data ? bias_data[out_channel] : 0;
            for (int filter_y = 0; filter_y < filter_height; ++filter_y) {
              const int in_y = in_y_origin + dilation_height_factor * filter_y;
              if (static_cast<unsigned>(in_y) >= static_cast<unsigned>(input_height)) {
                continue;
              }
              const int8_t* in_row = in_batch + in_y * in_row_stride + group_offset;
              const int8_t* fil_row = fil_out + filter_y * fil_y_stride;
              for (int filter_x = 0; filter_x < filter_width; ++filter_x) {
                const int in_x = in_x_origin + dilation_width_factor * filter_x;
                if (static_cast<unsigned>(in_x) >= static_cast<unsigned>(input_width)) {
                  continue;
                }
                const int8_t* in_pix = in_row + in_x * input_depth;
                const int8_t* fil_pix = fil_row + filter_x * fil_x_stride;
                int ic = 0;
                for (; ic + 4 <= filter_input_depth; ic += 4) {
                  int32_t in4 = ei_conv_load4(in_pix + ic);
                  int32_t v0 = ei_conv_load4(fil_pix + ic);
                  acc = ei_conv_smlad(ei_conv_sxtab16(offset_pair, in4), ei_conv_sxtb16(v0), acc);
                  acc = ei_conv_smlad(ei_conv_sxtab16_ror8(offset_pair, in4), ei_conv_sxtb16_ror8(v0), acc);
                }
                for (; ic < filter_input_depth; ++ic) {
                  acc += static_cast<int32_t>(fil_pix[ic]) *
                         (static_cast<int32_t>(in_pix[ic]) + input_offset);
                }
              }
            }
            acc = MultiplyByQuantizedMultiplier(
                acc, output_multiplier[out_channel], output_shift[out_channel]);
            acc += output_offset;
            if (acc < output_activation_min) acc = output_activation_min;
            else if (acc > output_activation_max) acc = output_activation_max;
            *out_ptr++ = static_cast<int8_t>(acc);
          }
        }
      }
    }
    return;
  }
#endif

  for (int batch = 0; batch < batches; ++batch) {
    for (int out_y = 0; out_y < output_height; ++out_y) {
      const int in_y_origin = (out_y * stride_height) - pad_height;
      for (int out_x = 0; out_x < output_width; ++out_x) {
        const int in_x_origin = (out_x * stride_width) - pad_width;
        for (int out_channel = 0; out_channel < output_depth; ++out_channel) {
          auto group = out_channel / filters_per_group;
          int32_t acc = 0;
          for (int filter_y = 0; filter_y < filter_height; ++filter_y) {
            const int in_y = in_y_origin + dilation_height_factor * filter_y;
            for (int filter_x = 0; filter_x < filter_width; ++filter_x) {
              const int in_x = in_x_origin + dilation_width_factor * filter_x;

              // Zero padding by omitting the areas outside the image.
              const bool is_point_inside_image =
                  (in_x >= 0) && (in_x < input_width) && (in_y >= 0) &&
                  (in_y < input_height);

              if (!is_point_inside_image) {
                continue;
              }

              for (int in_channel = 0; in_channel < filter_input_depth;
                   ++in_channel) {
                int32_t input_val =
                    input_data[Offset(input_shape, batch, in_y, in_x,
                                      in_channel + group * filter_input_depth)];
                int32_t filter_val = filter_data[Offset(
                    filter_shape, out_channel, filter_y, filter_x, in_channel)];
                // Accumulate with 32 bits accumulator.
                // In the nudging process during model quantization, we force
                // real value of 0.0 be represented by a quantized value. This
                // guarantees that the input_offset is a int8_t, even though
                // it is represented using int32_t. int32_t += int8_t *
                // (int8_t - int8_t) so the highest value we can get from each
                // accumulation is [-127, 127] * ([-128, 127] -
                // [-128, 127]), which is [-32512, 32512]. log2(32512)
                // = 14.98, which means we can accumulate at least 2^16
                // multiplications without overflow. The accumulator is
                // applied to a filter so the accumulation logic will hold as
                // long as the filter size (filter_y * filter_x * in_channel)
                // does not exceed 2^16, which is the case in all the models
                // we have seen so far.
                // TODO(b/174275578): Add a check to make sure the
                // accumulator depth is smaller than 2^16.
                acc += filter_val * (input_val + input_offset);
              }
            }
          }

          if (bias_data) {
            acc += bias_data[out_channel];
          }
          acc = MultiplyByQuantizedMultiplier(
              acc, output_multiplier[out_channel], output_shift[out_channel]);
          acc += output_offset;
          acc = std::max(acc, output_activation_min);
          acc = std::min(acc, output_activation_max);
          output_data[Offset(output_shape, batch, out_y, out_x, out_channel)] =
              static_cast<int8_t>(acc);
        }
      }
    }
  }
}


// Fixed-point per-channel-quantization convolution reference kernel.
// 16-bit data and 8-bit filter
template <typename AccumScalar>
inline void ConvPerChannel(
    const ConvParams& params, const int32_t* output_multiplier,
    const int32_t* output_shift, const RuntimeShape& input_shape,
    const int16_t* input_data, const RuntimeShape& filter_shape,
    const int8_t* filter_data, const RuntimeShape& bias_shape,
    const AccumScalar* bias_data, const RuntimeShape& output_shape,
    int16_t* output_data) {
  // Get parameters.
  const int stride_width = params.stride_width;
  const int stride_height = params.stride_height;
  const int dilation_width_factor = params.dilation_width_factor;
  const int dilation_height_factor = params.dilation_height_factor;
  const int pad_width = params.padding_values.width;
  const int pad_height = params.padding_values.height;

  // Set min and max value of the output.
  const int32_t output_activation_min = params.quantized_activation_min;
  const int32_t output_activation_max = params.quantized_activation_max;

  // Consistency check.
  TFLITE_DCHECK_LE(output_activation_min, output_activation_max);
  TFLITE_DCHECK_EQ(input_shape.DimensionsCount(), 4);
  TFLITE_DCHECK_EQ(filter_shape.DimensionsCount(), 4);
  TFLITE_DCHECK_EQ(output_shape.DimensionsCount(), 4);
  const int batches = MatchingDim(input_shape, 0, output_shape, 0);
  const int input_depth = input_shape.Dims(3);
  const int output_depth = MatchingDim(filter_shape, 0, output_shape, 3);
  if (bias_data) {
    TFLITE_DCHECK_EQ(bias_shape.FlatSize(), output_depth);
  }

  // Check dimensions of the tensors.
  const int input_height = input_shape.Dims(1);
  const int input_width = input_shape.Dims(2);
  const int filter_height = filter_shape.Dims(1);
  const int filter_width = filter_shape.Dims(2);
  const int filter_input_depth = filter_shape.Dims(3);
  const int groups = input_depth / filter_input_depth;
  TFLITE_DCHECK_EQ(input_depth % filter_input_depth, 0);
  const int filters_per_group = output_depth / groups;
  const int output_height = output_shape.Dims(1);
  const int output_width = output_shape.Dims(2);
  for (int batch = 0; batch < batches; ++batch) {
    for (int out_y = 0; out_y < output_height; ++out_y) {
      const int in_y_origin = (out_y * stride_height) - pad_height;
      for (int out_x = 0; out_x < output_width; ++out_x) {
        const int in_x_origin = (out_x * stride_width) - pad_width;
        for (int out_channel = 0; out_channel < output_depth; ++out_channel) {
          auto group = out_channel / filters_per_group;
          AccumScalar acc = 0;
          for (int filter_y = 0; filter_y < filter_height; ++filter_y) {
            const int in_y = in_y_origin + dilation_height_factor * filter_y;
            for (int filter_x = 0; filter_x < filter_width; ++filter_x) {
              const int in_x = in_x_origin + dilation_width_factor * filter_x;

              // Zero padding by omitting the areas outside the image.
              const bool is_point_inside_image =
                  (in_x >= 0) && (in_x < input_width) && (in_y >= 0) &&
                  (in_y < input_height);

              if (!is_point_inside_image) {
                continue;
              }

              for (int in_channel = 0; in_channel < filter_input_depth;
                   ++in_channel) {
                int32_t input_val =
                    input_data[Offset(input_shape, batch, in_y, in_x,
                                      in_channel + group * filter_input_depth)];
                int32_t filter_val = filter_data[Offset(
                    filter_shape, out_channel, filter_y, filter_x, in_channel)];
                // Accumulate with 64 bits accumulator.
                // int64_t += int8_t * int16_t so the highest value we can
                // get from each accumulation is [-127, 127] * ([-32768,
                // 32767] -
                // [-32768, 32767]), which is [-8322945, 8322945].
                // log2(8322945) = 22.99.
                acc += filter_val * input_val;
              }
            }
          }
          if (bias_data) {
            acc += bias_data[out_channel];
          }
          int32_t scaled_acc = MultiplyByQuantizedMultiplier(
              acc, output_multiplier[out_channel], output_shift[out_channel]);
          scaled_acc = std::max(scaled_acc, output_activation_min);
          scaled_acc = std::min(scaled_acc, output_activation_max);
          output_data[Offset(output_shape, batch, out_y, out_x, out_channel)] =
              static_cast<int16_t>(scaled_acc);
        }
      }
    }
  }
}

}  // namespace reference_integer_ops
}  // namespace tflite

#endif  // TENSORFLOW_LITE_KERNELS_INTERNAL_REFERENCE_INTEGER_OPS_CONV_H_
