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
#ifndef TENSORFLOW_LITE_KERNELS_INTERNAL_REFERENCE_INTEGER_OPS_DEPTHWISE_CONV_H_
#define TENSORFLOW_LITE_KERNELS_INTERNAL_REFERENCE_INTEGER_OPS_DEPTHWISE_CONV_H_

#include <algorithm>

#include "edge-impulse-sdk/tensorflow/lite/kernels/internal/common.h"

namespace tflite {
namespace reference_integer_ops {
#if defined(__GNUC__)
__attribute__((optimize("O3")))
#endif
inline void DepthwiseConvPerChannel(
    const DepthwiseParams& params, const int32_t* output_multiplier,
    const int32_t* output_shift, const RuntimeShape& input_shape,
    const int8_t* input_data, const RuntimeShape& filter_shape,
    const int8_t* filter_data, const RuntimeShape& bias_shape,
    const int32_t* bias_data, const RuntimeShape& output_shape,
    int8_t* output_data) {
  // Get parameters.
  // TODO(b/141565753): Re-introduce ScopedProfilingLabel on Micro.
  const int stride_width = params.stride_width;
  const int stride_height = params.stride_height;
  const int dilation_width_factor = params.dilation_width_factor;
  const int dilation_height_factor = params.dilation_height_factor;
  const int pad_width = params.padding_values.width;
  const int pad_height = params.padding_values.height;
  const int depth_multiplier = params.depth_multiplier;
  const int32_t input_offset = params.input_offset;
  const int32_t output_offset = params.output_offset;
  const int32_t output_activation_min = params.quantized_activation_min;
  const int32_t output_activation_max = params.quantized_activation_max;

  // Check dimensions of the tensors.
  TFLITE_DCHECK_EQ(input_shape.DimensionsCount(), 4);
  TFLITE_DCHECK_EQ(filter_shape.DimensionsCount(), 4);
  TFLITE_DCHECK_EQ(output_shape.DimensionsCount(), 4);

  TFLITE_DCHECK_LE(output_activation_min, output_activation_max);
  const int batches = MatchingDim(input_shape, 0, output_shape, 0);
  const int output_depth = MatchingDim(filter_shape, 3, output_shape, 3);
  const int input_height = input_shape.Dims(1);
  const int input_width = input_shape.Dims(2);
  const int input_depth = input_shape.Dims(3);
  const int filter_height = filter_shape.Dims(1);
  const int filter_width = filter_shape.Dims(2);
  const int output_height = output_shape.Dims(1);
  const int output_width = output_shape.Dims(2);
  TFLITE_DCHECK_EQ(output_depth, input_depth * depth_multiplier);
  TFLITE_DCHECK_EQ(bias_shape.FlatSize(), output_depth);

  // Fast path for MobileNetV2 3x3 depthwise conv (depth_multiplier=1, dilation=1).
  if (depth_multiplier == 1 && filter_height == 3 && filter_width == 3 &&
      dilation_height_factor == 1 && dilation_width_factor == 1) {
    const int in_row_stride = input_width * input_depth;
    const int in_batch_stride = input_height * in_row_stride;
    const int8_t* f00 = filter_data + 0 * output_depth;
    const int8_t* f01 = filter_data + 1 * output_depth;
    const int8_t* f02 = filter_data + 2 * output_depth;
    const int8_t* f10 = filter_data + 3 * output_depth;
    const int8_t* f11 = filter_data + 4 * output_depth;
    const int8_t* f12 = filter_data + 5 * output_depth;
    const int8_t* f20 = filter_data + 6 * output_depth;
    const int8_t* f21 = filter_data + 7 * output_depth;
    const int8_t* f22 = filter_data + 8 * output_depth;
    int8_t* out_ptr = output_data;

    for (int batch = 0; batch < batches; ++batch) {
      const int8_t* in_batch = input_data + batch * in_batch_stride;
      for (int out_y = 0; out_y < output_height; ++out_y) {
        const int in_y_origin = (out_y * stride_height) - pad_height;
        const bool y_inside = (in_y_origin >= 0) && (in_y_origin + 2 < input_height);
        const int in_x_step = stride_width * input_depth;
        for (int out_x = 0; out_x < output_width; ) {
          const int in_x_origin = (out_x * stride_width) - pad_width;
          // 2-pixel interior fast path: load all 9 Flash filter weights once per 2 pixels!
          if (y_inside && (out_x + 1 < output_width) &&
              (in_x_origin >= 0) && (in_x_origin + stride_width + 2 < input_width)) {
            const int8_t* a_r0 = in_batch + in_y_origin * in_row_stride + in_x_origin * input_depth;
            const int8_t* a_r1 = a_r0 + in_row_stride;
            const int8_t* a_r2 = a_r1 + in_row_stride;
            const int8_t* b_r0 = a_r0 + in_x_step;
            const int8_t* b_r1 = a_r1 + in_x_step;
            const int8_t* b_r2 = a_r2 + in_x_step;
            int8_t* out_p0 = out_ptr;
            int8_t* out_p1 = out_ptr + output_depth;
            for (int c = 0; c < output_depth; ++c) {
              const int32_t bias = bias_data ? bias_data[c] : 0;
              const int32_t w00 = f00[c], w01 = f01[c], w02 = f02[c];
              const int32_t w10 = f10[c], w11 = f11[c], w12 = f12[c];
              const int32_t w20 = f20[c], w21 = f21[c], w22 = f22[c];
              int32_t acc0 = bias;
              acc0 += w00 * (static_cast<int32_t>(a_r0[c]) + input_offset);
              acc0 += w01 * (static_cast<int32_t>(a_r0[c + input_depth]) + input_offset);
              acc0 += w02 * (static_cast<int32_t>(a_r0[c + 2 * input_depth]) + input_offset);
              acc0 += w10 * (static_cast<int32_t>(a_r1[c]) + input_offset);
              acc0 += w11 * (static_cast<int32_t>(a_r1[c + input_depth]) + input_offset);
              acc0 += w12 * (static_cast<int32_t>(a_r1[c + 2 * input_depth]) + input_offset);
              acc0 += w20 * (static_cast<int32_t>(a_r2[c]) + input_offset);
              acc0 += w21 * (static_cast<int32_t>(a_r2[c + input_depth]) + input_offset);
              acc0 += w22 * (static_cast<int32_t>(a_r2[c + 2 * input_depth]) + input_offset);
              int32_t acc1 = bias;
              acc1 += w00 * (static_cast<int32_t>(b_r0[c]) + input_offset);
              acc1 += w01 * (static_cast<int32_t>(b_r0[c + input_depth]) + input_offset);
              acc1 += w02 * (static_cast<int32_t>(b_r0[c + 2 * input_depth]) + input_offset);
              acc1 += w10 * (static_cast<int32_t>(b_r1[c]) + input_offset);
              acc1 += w11 * (static_cast<int32_t>(b_r1[c + input_depth]) + input_offset);
              acc1 += w12 * (static_cast<int32_t>(b_r1[c + 2 * input_depth]) + input_offset);
              acc1 += w20 * (static_cast<int32_t>(b_r2[c]) + input_offset);
              acc1 += w21 * (static_cast<int32_t>(b_r2[c + input_depth]) + input_offset);
              acc1 += w22 * (static_cast<int32_t>(b_r2[c + 2 * input_depth]) + input_offset);
              const int32_t mul = output_multiplier[c];
              const int32_t sh = output_shift[c];
              int32_t v0 = MultiplyByQuantizedMultiplier(acc0, mul, sh) + output_offset;
              out_p0[c] = static_cast<int8_t>(v0 < output_activation_min ? output_activation_min : (v0 > output_activation_max ? output_activation_max : v0));
              int32_t v1 = MultiplyByQuantizedMultiplier(acc1, mul, sh) + output_offset;
              out_p1[c] = static_cast<int8_t>(v1 < output_activation_min ? output_activation_min : (v1 > output_activation_max ? output_activation_max : v1));
            }
            out_ptr += 2 * output_depth;
            out_x += 2;
            continue;
          }
          if (y_inside && (in_x_origin >= 0) && (in_x_origin + 2 < input_width)) {
            const int8_t* r0 = in_batch + in_y_origin * in_row_stride + in_x_origin * input_depth;
            const int8_t* r1 = r0 + in_row_stride;
            const int8_t* r2 = r1 + in_row_stride;
            const int8_t* p00 = r0;
            const int8_t* p01 = r0 + input_depth;
            const int8_t* p02 = r0 + 2 * input_depth;
            const int8_t* p10 = r1;
            const int8_t* p11 = r1 + input_depth;
            const int8_t* p12 = r1 + 2 * input_depth;
            const int8_t* p20 = r2;
            const int8_t* p21 = r2 + input_depth;
            const int8_t* p22 = r2 + 2 * input_depth;
            for (int c = 0; c < output_depth; ++c) {
              int32_t acc = bias_data ? bias_data[c] : 0;
              acc += static_cast<int32_t>(f00[c]) * (static_cast<int32_t>(p00[c]) + input_offset);
              acc += static_cast<int32_t>(f01[c]) * (static_cast<int32_t>(p01[c]) + input_offset);
              acc += static_cast<int32_t>(f02[c]) * (static_cast<int32_t>(p02[c]) + input_offset);
              acc += static_cast<int32_t>(f10[c]) * (static_cast<int32_t>(p10[c]) + input_offset);
              acc += static_cast<int32_t>(f11[c]) * (static_cast<int32_t>(p11[c]) + input_offset);
              acc += static_cast<int32_t>(f12[c]) * (static_cast<int32_t>(p12[c]) + input_offset);
              acc += static_cast<int32_t>(f20[c]) * (static_cast<int32_t>(p20[c]) + input_offset);
              acc += static_cast<int32_t>(f21[c]) * (static_cast<int32_t>(p21[c]) + input_offset);
              acc += static_cast<int32_t>(f22[c]) * (static_cast<int32_t>(p22[c]) + input_offset);
              acc = MultiplyByQuantizedMultiplier(acc, output_multiplier[c], output_shift[c]);
              acc += output_offset;
              if (acc < output_activation_min) acc = output_activation_min;
              else if (acc > output_activation_max) acc = output_activation_max;
              out_ptr[c] = static_cast<int8_t>(acc);
            }
          } else {
            // Border pixel with bounds checks
            const int8_t* rows[3];
            bool row_ok[3];
            for (int fy = 0; fy < 3; ++fy) {
              const int iy = in_y_origin + fy;
              row_ok[fy] = static_cast<unsigned>(iy) < static_cast<unsigned>(input_height);
              rows[fy] = row_ok[fy] ? (in_batch + iy * in_row_stride) : nullptr;
            }
            const bool col_ok[3] = {
              static_cast<unsigned>(in_x_origin + 0) < static_cast<unsigned>(input_width),
              static_cast<unsigned>(in_x_origin + 1) < static_cast<unsigned>(input_width),
              static_cast<unsigned>(in_x_origin + 2) < static_cast<unsigned>(input_width),
            };
            for (int c = 0; c < output_depth; ++c) {
              int32_t acc = bias_data ? bias_data[c] : 0;
              for (int fy = 0; fy < 3; ++fy) {
                if (!row_ok[fy]) continue;
                const int8_t* f_row = filter_data + fy * 3 * output_depth + c;
                const int8_t* i_row = rows[fy] + c;
                for (int fx = 0; fx < 3; ++fx) {
                  if (!col_ok[fx]) continue;
                  acc += static_cast<int32_t>(f_row[fx * output_depth]) *
                         (static_cast<int32_t>(i_row[(in_x_origin + fx) * input_depth]) + input_offset);
                }
              }
              acc = MultiplyByQuantizedMultiplier(acc, output_multiplier[c], output_shift[c]);
              acc += output_offset;
              if (acc < output_activation_min) acc = output_activation_min;
              else if (acc > output_activation_max) acc = output_activation_max;
              out_ptr[c] = static_cast<int8_t>(acc);
            }
          }
          out_ptr += output_depth;
          ++out_x;
        }
      }
    }
    return;
  }

  for (int batch = 0; batch < batches; ++batch) {
    for (int out_y = 0; out_y < output_height; ++out_y) {
      for (int out_x = 0; out_x < output_width; ++out_x) {
        for (int in_channel = 0; in_channel < input_depth; ++in_channel) {
          for (int m = 0; m < depth_multiplier; ++m) {
            const int output_channel = m + in_channel * depth_multiplier;
            const int in_x_origin = (out_x * stride_width) - pad_width;
            const int in_y_origin = (out_y * stride_height) - pad_height;
            int32_t acc = 0;
            for (int filter_y = 0; filter_y < filter_height; ++filter_y) {
              for (int filter_x = 0; filter_x < filter_width; ++filter_x) {
                const int in_x = in_x_origin + dilation_width_factor * filter_x;
                const int in_y =
                    in_y_origin + dilation_height_factor * filter_y;
                // Zero padding by omitting the areas outside the image.
                const bool is_point_inside_image =
                    (in_x >= 0) && (in_x < input_width) && (in_y >= 0) &&
                    (in_y < input_height);
                if (is_point_inside_image) {
                  int32_t input_val = input_data[Offset(
                      input_shape, batch, in_y, in_x, in_channel)];
                  int32_t filter_val = filter_data[Offset(
                      filter_shape, 0, filter_y, filter_x, output_channel)];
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
              acc += bias_data[output_channel];
            }
            acc = MultiplyByQuantizedMultiplier(
                acc, output_multiplier[output_channel],
                output_shift[output_channel]);
            acc += output_offset;
            acc = std::max(acc, output_activation_min);
            acc = std::min(acc, output_activation_max);
            output_data[Offset(output_shape, batch, out_y, out_x,
                               output_channel)] = static_cast<int8_t>(acc);
          }
        }
      }
    }
  }
}

inline void DepthwiseConvPerChannel(
    const DepthwiseParams& params, const int32_t* output_multiplier,
    const int32_t* output_shift, const RuntimeShape& input_shape,
    const int16_t* input_data, const RuntimeShape& filter_shape,
    const int8_t* filter_data, const RuntimeShape& bias_shape,
    const std::int64_t* bias_data, const RuntimeShape& output_shape,
    int16_t* output_data) {
  // Get parameters.
  const int stride_width = params.stride_width;
  const int stride_height = params.stride_height;
  const int dilation_width_factor = params.dilation_width_factor;
  const int dilation_height_factor = params.dilation_height_factor;
  const int pad_width = params.padding_values.width;
  const int pad_height = params.padding_values.height;
  const int depth_multiplier = params.depth_multiplier;
  const int32_t output_activation_min = params.quantized_activation_min;
  const int32_t output_activation_max = params.quantized_activation_max;

  // Check dimensions of the tensors.
  TFLITE_DCHECK_EQ(input_shape.DimensionsCount(), 4);
  TFLITE_DCHECK_EQ(filter_shape.DimensionsCount(), 4);
  TFLITE_DCHECK_EQ(output_shape.DimensionsCount(), 4);

  TFLITE_DCHECK_LE(output_activation_min, output_activation_max);
  const int batches = MatchingDim(input_shape, 0, output_shape, 0);
  const int output_depth = MatchingDim(filter_shape, 3, output_shape, 3);
  const int input_height = input_shape.Dims(1);
  const int input_width = input_shape.Dims(2);
  const int input_depth = input_shape.Dims(3);
  const int filter_height = filter_shape.Dims(1);
  const int filter_width = filter_shape.Dims(2);
  const int output_height = output_shape.Dims(1);
  const int output_width = output_shape.Dims(2);
  TFLITE_DCHECK_EQ(output_depth, input_depth * depth_multiplier);
  TFLITE_DCHECK_EQ(bias_shape.FlatSize(), output_depth);

  for (int batch = 0; batch < batches; ++batch) {
    for (int out_y = 0; out_y < output_height; ++out_y) {
      for (int out_x = 0; out_x < output_width; ++out_x) {
        for (int in_channel = 0; in_channel < input_depth; ++in_channel) {
          for (int m = 0; m < depth_multiplier; ++m) {
            const int output_channel = m + in_channel * depth_multiplier;
            const int in_x_origin = (out_x * stride_width) - pad_width;
            const int in_y_origin = (out_y * stride_height) - pad_height;
            std::int64_t acc = 0;
            for (int filter_y = 0; filter_y < filter_height; ++filter_y) {
              for (int filter_x = 0; filter_x < filter_width; ++filter_x) {
                const int in_x = in_x_origin + dilation_width_factor * filter_x;
                const int in_y =
                    in_y_origin + dilation_height_factor * filter_y;
                // Zero padding by omitting the areas outside the image.
                const bool is_point_inside_image =
                    (in_x >= 0) && (in_x < input_width) && (in_y >= 0) &&
                    (in_y < input_height);
                if (is_point_inside_image) {
                  int32_t input_val = input_data[Offset(
                      input_shape, batch, in_y, in_x, in_channel)];
                  int32_t filter_val = filter_data[Offset(
                      filter_shape, 0, filter_y, filter_x, output_channel)];
                  // Accumulate with 64 bits accumulator.
                  // We assume maximum of 2^16 accumulations as with the 8-bit
                  // case so actually the value in the accumulator should not
                  // exceed 40 bits
                  acc += static_cast<int64_t>(filter_val) *
                         static_cast<int64_t>(input_val);
                }
              }
            }
            if (bias_data) {
              acc += bias_data[output_channel];
            }
            int32_t scaled_acc = MultiplyByQuantizedMultiplier(
                acc, output_multiplier[output_channel],
                output_shift[output_channel]);
            scaled_acc = std::max(scaled_acc, output_activation_min);
            scaled_acc = std::min(scaled_acc, output_activation_max);
            output_data[Offset(output_shape, batch, out_y, out_x,
                               output_channel)] =
                static_cast<int16_t>(scaled_acc);
          }
        }
      }
    }
  }
}

inline void DepthwiseConvHybridPerChannel(
    const DepthwiseParams& params, float* scaling_factors_ptr,
    const RuntimeShape& input_shape, const int8_t* input_data,
    const RuntimeShape& filter_shape, const int8_t* filter_data,
    const RuntimeShape& bias_shape, const float* bias_data,
    const RuntimeShape& output_shape, float* output_data,
    const float* per_channel_scale, int32_t* input_offset) {
  const int stride_width = params.stride_width;
  const int stride_height = params.stride_height;
  const int dilation_width_factor = params.dilation_width_factor;
  const int dilation_height_factor = params.dilation_height_factor;
  const int pad_width = params.padding_values.width;
  const int pad_height = params.padding_values.height;
  const int depth_multiplier = params.depth_multiplier;
  const float output_activation_min = params.float_activation_min;
  const float output_activation_max = params.float_activation_max;
  // Check dimensions of the tensors.
  TFLITE_DCHECK_EQ(input_shape.DimensionsCount(), 4);
  TFLITE_DCHECK_EQ(filter_shape.DimensionsCount(), 4);
  TFLITE_DCHECK_EQ(output_shape.DimensionsCount(), 4);

  const int batches = MatchingDim(input_shape, 0, output_shape, 0);
  const int output_depth = MatchingDim(filter_shape, 3, output_shape, 3);
  const int input_height = input_shape.Dims(1);
  const int input_width = input_shape.Dims(2);
  const int input_depth = input_shape.Dims(3);
  const int filter_height = filter_shape.Dims(1);
  const int filter_width = filter_shape.Dims(2);
  const int output_height = output_shape.Dims(1);
  const int output_width = output_shape.Dims(2);
  const int bias_depth = bias_shape.FlatSize();
  TFLITE_DCHECK_EQ(output_depth, input_depth * depth_multiplier);
  TFLITE_DCHECK_EQ(bias_depth, output_depth);

  for (int batch = 0; batch < batches; ++batch) {
    for (int out_y = 0; out_y < output_height; ++out_y) {
      for (int out_x = 0; out_x < output_width; ++out_x) {
        for (int in_channel = 0; in_channel < input_depth; ++in_channel) {
          for (int m = 0; m < depth_multiplier; ++m) {
            const int output_channel = m + in_channel * depth_multiplier;
            const int in_x_origin = (out_x * stride_width) - pad_width;
            const int in_y_origin = (out_y * stride_height) - pad_height;
            int32_t acc = 0;
            for (int filter_y = 0; filter_y < filter_height; ++filter_y) {
              for (int filter_x = 0; filter_x < filter_width; ++filter_x) {
                const int in_x = in_x_origin + dilation_width_factor * filter_x;
                const int in_y =
                    in_y_origin + dilation_height_factor * filter_y;
                // Zero padding by omitting the areas outside the image.
                const bool is_point_inside_image =
                    (in_x >= 0) && (in_x < input_width) && (in_y >= 0) &&
                    (in_y < input_height);
                if (is_point_inside_image) {
                  int32_t input_val = input_data[Offset(
                      input_shape, batch, in_y, in_x, in_channel)];
                  int32_t filter_val = filter_data[Offset(
                      filter_shape, 0, filter_y, filter_x, output_channel)];
                  acc += filter_val * (input_val - input_offset[batch]);
                }
              }
            }
            float acc_float = static_cast<float>(acc);
            acc_float *=
                per_channel_scale[output_channel] * scaling_factors_ptr[batch];
            if (bias_data && output_channel < bias_depth) {
              acc_float += bias_data[output_channel];
            }
            output_data[Offset(output_shape, batch, out_y, out_x,
                               output_channel)] =
                ActivationFunctionWithMinMax(acc_float, output_activation_min,
                                             output_activation_max);
          }
        }
      }
    }
  }
}

}  // namespace reference_integer_ops
}  // namespace tflite

#endif  // TENSORFLOW_LITE_KERNELS_INTERNAL_REFERENCE_INTEGER_OPS_DEPTHWISE_CONV_H_
