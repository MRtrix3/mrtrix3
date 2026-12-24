/* Copyright (c) 2008-2026 the MRtrix3 contributors.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * Covered Software is provided under this License on an "as is"
 * basis, without warranty of any kind, either expressed, implied, or
 * statutory, including, without limitation, warranties that the
 * Covered Software is free of defects, merchantable, fit for a
 * particular purpose or non-infringing.
 * See the Mozilla Public License v. 2.0 for more details.
 *
 * For more details, see http://www.mrtrix.org/.
 */

#pragma once

#include "adapter/gaussian1D.h"
#include "algo/copy.h"
#include "algo/threaded_copy.h"
#include "filter/base.h"
#include "filter/smooth_weighted.h"
#include "image.h"
#include "memory.h"

namespace MR::Filter {
/** \addtogroup Filters
@{ */

/*! Smooth images using a Gaussian kernel.
 * Non-finite samples are excluded from the full spatial kernel. With no
 * finite samples in support, the output is NaN unless forced to zero.
 * Each volume is smoothed independently.
 *
 * Typical usage:
 * \code
 * auto input = Image<float>::open (argument[0]);
 * Filter::Smooth smooth_filter (input);
 * smooth_filter.set_stdev (2.0);
 * auto output = Image::create<float> (argument[1], smooth_filter);
 * smooth_filter (input, output);
 *
 * \endcode
 */

class Smooth : public Base {

public:
  template <class HeaderType>
  Smooth(const HeaderType &in) : Base(in), extent(3, 0), stdev(3, 0.0), stride_order(Stride::order(in)) {
    for (int i = 0; i < 3; i++)
      stdev[i] = in.spacing(i);
    datatype() = DataType::Float32;
  }

  template <class HeaderType>
  Smooth(const HeaderType &in, const std::vector<default_type> &stdev_in)
      : Base(in), extent(3, 0), stdev(3, 0.0), stride_order(Stride::order(in)) {
    set_stdev(stdev_in);
    datatype() = DataType::Float32;
  }

  //! Set the extent of smoothing kernel in voxels.
  //! This can be set as a single value to be used for the first 3 dimensions
  //! or separate values, one for each dimension. (Default: 4 standard deviations)
  void set_extent(const std::vector<uint32_t> &new_extent) {
    if (new_extent.size() != 1 && new_extent.size() != 3)
      throw Exception("Please supply a single kernel extent value, or three values (one for each spatial dimension)");
    for (size_t i = 0; i < new_extent.size(); ++i) {
      if (!(new_extent[i] & uint32_t(1)))
        throw Exception("expected odd number for extent");
    }
    if (new_extent.size() == 1)
      for (size_t i = 0; i < 3; i++)
        extent[i] = new_extent[0];
    else
      extent = new_extent;
  }

  void set_stdev(default_type stdev_in) { set_stdev(std::vector<default_type>(3, stdev_in)); }

  //! ensure the image boundary remains zero. Used to constrain displacement fields during image registration
  void set_zero_boundary(bool do_zero_boundary) { zero_boundary = do_zero_boundary; }

  //! Set the standard deviation of the Gaussian defined in mm.
  //! This must be set as a single value to be used for the first 3 dimensions
  //! or separate values, one for each dimension. (Default: 1 voxel)
  void set_stdev(const std::vector<default_type> &std_dev) {
    for (size_t i = 0; i < std_dev.size(); ++i)
      if (stdev[i] < 0.0)
        throw Exception("the Gaussian stdev values cannot be negative");
    if (std_dev.size() == 1) {
      for (unsigned int i = 0; i < 3; i++)
        stdev[i] = std_dev[0];
    } else {
      if (std_dev.size() != 3)
        throw Exception(
            "Please supply a single standard deviation value, or three values (one for each spatial dimension)");
      for (unsigned int i = 0; i < 3; i++)
        stdev[i] = std_dev[i];
    }
  }

  //! Smooth the input image. Both input and output images can be the same image
  template <class InputImageType, class OutputImageType, typename ValueType = float>
  void operator()(InputImageType &input, OutputImageType &output) {
    dispatch<ValueType>(
        input, output, [&](auto &in, auto &out, size_t dims) { smooth_copy<ValueType>(in, out, dims); });
  }

  //! Smooth the image in place
  template <class ImageType> void operator()(ImageType &in_and_output) {
    dispatch<typename ImageType::value_type>(
        in_and_output, in_and_output, [&](auto &in, auto &, size_t dims) { smooth_in_place(in, dims); });
  }

private:
  template <class T, class Input, class Output, class Finite>
  void dispatch(Input &input, Output &output, Finite finite) {
    const size_t dims = input.ndim();
    bool active = false;
    for (size_t d = 0; d < 3; ++d)
      active |= stdev[d] > 0 && extent[d] != 1;
    if (!active || detail::all_finite(input, dims)) {
      finite(input, output, dims);
      return;
    }
    detail::WeightedSmooth weighted(input, stdev, extent, zero_boundary);
    if (dims == 3) {
      weighted.run<T>(input, output);
      return;
    }
    // Keep the old arithmetic on finite frames of mixed 4D inputs.
    auto in = input;
    auto out = output;
    for (auto frame = Loop(3, dims)(in, out); frame; ++frame) {
      if (detail::all_finite(in, 3))
        finite(in, out, 3);
      else
        weighted.run<T>(in, out);
    }
  }

  template <class ValueType, class InputImageType, class OutputImageType>
  void smooth_copy(InputImageType &input, OutputImageType &output, size_t dims) {
    Header header(input);
    header.ndim() = dims;
    std::shared_ptr<Image<ValueType>> in(std::make_shared<Image<ValueType>>(Image<ValueType>::scratch(header)));

    std::shared_ptr<Image<ValueType>> out;

    std::unique_ptr<ProgressBar> progress;
    if (!message.empty()) {
      size_t axes_to_smooth = 0;
      for (std::vector<default_type>::const_iterator i = stdev.begin(); i != stdev.end(); ++i)
        if (*i)
          ++axes_to_smooth;
      progress.reset(new ProgressBar(message, axes_to_smooth + 1));
    }

    threaded_copy(input, *in, 0, dims);
    if (progress)
      ++(*progress);

    size_t end = 3;
    while (end && !(stdev[end - 1] > 0))
      --end;
    for (size_t dim = 0; dim < end; dim++) {
      if (stdev[dim] > 0) {
        Adapter::Gaussian1D<Image<ValueType>> gaussian(*in, stdev[dim], dim, extent[dim], zero_boundary);
        // The source is already private, even when input and output alias.
        // Avoid a final scratch image and copy when no conversion is needed.
        if constexpr (std::is_same_v<OutputImageType, Image<ValueType>>) {
          if (dim + 1 == end && output.is_direct_io()) {
            threaded_copy(gaussian, output, 0, dims, 2);
            if (progress)
              ++(*progress);
            return;
          }
        }
        DEBUG("creating scratch image for smoothing image along dimension " + str(dim));
        out = std::make_shared<Image<ValueType>>(Image<ValueType>::scratch(header));
        threaded_copy(gaussian, *out, 0, dims, 2);
        in = out;
        if (progress)
          ++(*progress);
      }
    }
    threaded_copy(*in, output, 0, dims);
  }

  template <class ImageType> void smooth_in_place(ImageType &in_and_output, size_t dims) {
    std::unique_ptr<ProgressBar> progress;
    if (!message.empty()) {
      size_t axes_to_smooth = 0;
      for (std::vector<default_type>::const_iterator i = stdev.begin(); i != stdev.end(); ++i)
        if (*i)
          ++axes_to_smooth;
      progress.reset(new ProgressBar(message, axes_to_smooth + 1));
    }

    for (size_t dim = 0; dim < 3; dim++) {
      if (stdev[dim] > 0) {
        std::vector<size_t> axes(dims, dim);
        size_t axdim = 1;
        for (size_t i = 0; i < stride_order.size(); ++i) {
          if (stride_order[i] == dim || stride_order[i] >= dims)
            continue;
          axes[axdim++] = stride_order[i];
        }
        DEBUG("smoothing dimension " + str(dim) + " in place with stride order: " + str(axes));
        SmoothFunctor1D<ImageType> smooth(in_and_output, stdev[dim], dim, extent[dim], zero_boundary);
        ThreadedLoop(in_and_output, axes, std::min<size_t>(2, axes.size())).run(smooth, in_and_output);
        if (progress)
          ++(*progress);
      }
    }
  }

protected:
  std::vector<uint32_t> extent;
  std::vector<default_type> stdev;
  const std::vector<size_t> stride_order;
  bool zero_boundary = false;

  template <class ImageType> class SmoothFunctor1D {
  public:
    SmoothFunctor1D(ImageType &image,
                    default_type stdev_in = 1.0,
                    size_t axis_in = 0,
                    size_t extent = 0,
                    bool zero_boundary_in = false)
        : stdev(stdev_in),
          axis(axis_in),
          zero_boundary(zero_boundary_in),
          spacing(image.spacing(axis_in)),
          buffer_size(image.size(axis_in)) {
      buffer.resize(buffer_size);
      if (!extent)
        radius = std::ceil(2 * stdev / spacing);
      else if (extent == 1)
        radius = 0;
      else
        radius = (extent - 1) / 2;
      compute_kernel();
    }

    using value_type = typename ImageType::value_type;

    void compute_kernel() {
      if ((radius < 1) || stdev <= 0.0)
        return;
      kernel.resize(2 * radius + 1);
      default_type norm_factor = 0.0;
      for (ssize_t c = 0; c < kernel.size(); ++c) {
        kernel[c] = exp(-((c - radius) * (c - radius) * spacing * spacing) / (2 * stdev * stdev));
        norm_factor += kernel[c];
      }
      for (ssize_t c = 0; c < kernel.size(); c++) {
        kernel[c] /= norm_factor;
      }
    }

    // SmoothFunctor1D operator():
    // the inner loop axis has to be the dimension the smoothing is applied to and
    // the loop has to start with image.index (smooth_axis) == 0
    void operator()(ImageType &image) {
      if (!kernel.size())
        return;

      const ssize_t pos = image.index(axis);

      // fill buffer for current image line if necessary
      if (pos == 0) {
        for (ssize_t k = 0; k < buffer_size; ++k) {
          image.index(axis) = k;
          buffer(k) = image.value();
        }
        image.index(axis) = pos;
      }

      if (zero_boundary)
        if (pos == 0 || pos == image.size(axis) - 1) {
          image.value() = 0.0;
          return;
        }

      const ssize_t from = (pos < radius) ? 0 : pos - radius;
      const ssize_t to = (pos + radius) >= image.size(axis) ? image.size(axis) - 1 : pos + radius;

      ssize_t c = (pos < radius) ? radius - pos : 0;
      ssize_t kernel_size = to - from + 1;

      value_type result = kernel.segment(c, kernel_size).dot(buffer.segment(from, kernel_size));

      if (!std::isfinite(result)) {
        result = 0.0;
        value_type av_weights = 0.0;
        for (ssize_t k = from; k <= to; ++k, ++c) {
          value_type neighbour_value = buffer(k);
          if (std::isfinite(neighbour_value)) {
            av_weights += kernel[c];
            result += neighbour_value * kernel[c];
          }
        }
        result /= av_weights;
      } else if (kernel_size != kernel.size()) {
        result /= kernel.segment(c, kernel_size).sum();
      }
      image.value() = result;
    }

  private:
    const default_type stdev;
    ssize_t radius;
    size_t axis;
    Eigen::VectorXd kernel;
    const bool zero_boundary;
    const default_type spacing;
    ssize_t buffer_size;
    Eigen::VectorXd buffer;
  };
};
//! @}
} // namespace MR::Filter
