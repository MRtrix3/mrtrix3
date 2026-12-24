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

#include "algo/threaded_loop.h"
#include "image.h"
#include <algorithm>
#include <atomic>
#include <type_traits>

namespace MR::Filter::detail {

template <class ImageType> bool all_finite(ImageType &input, size_t dimensions) {
  std::atomic<bool> finite{true};
  auto axes = Stride::order(input, 0, dimensions);
  using T = typename ImageType::value_type;
  // A dense frame can be scanned without starting another group of workers.
  // Check strides because a frame may be interleaved with other volumes.
  if constexpr (std::is_same_v<ImageType, Image<T>>) {
    if (input.is_direct_io()) {
      auto origin = input;
      ssize_t count = 1;
      for (auto d : axes) {
        if (MR::abs(input.stride(d)) != count) {
          count = 0;
          break;
        }
        origin.index(d) = input.stride(d) < 0 ? input.size(d) - 1 : 0;
        count *= input.size(d);
      }
      if (count)
        return std::all_of(origin.address(), origin.address() + count, [](T v) { return std::isfinite(v); });
    }
  }
  const auto first = axes.front();
  axes.erase(axes.begin());
  ThreadedLoop(input, axes, 1)
      .run(
          [&](auto &image) {
            if (!finite.load(std::memory_order_relaxed))
              return;
            for (auto i = Loop(first)(image); i; ++i) {
              if (!std::isfinite(static_cast<T>(image.value()))) {
                finite.store(false, std::memory_order_relaxed);
                break;
              }
            }
          },
          input);
  return finite.load();
}

// Carry both convolutions through all spatial axes before dividing. A band of
// rows owns its output and reads a halo in y. Only the z kernel's support is
// kept in the ring, even when the input has many volumes.
class WeightedSmooth {
  struct Sample {
    double sum, weight;
    void add(const Sample &other, double factor) {
      sum += other.sum * factor;
      weight += other.weight * factor;
    }
  };
  struct Kernel {
    ssize_t radius;
    std::vector<double> coeff;
    Kernel(double sigma, double spacing, uint32_t extent)
        : radius(sigma > 0 ? (extent ? (extent - 1) / 2 : std::ceil(2 * sigma / spacing)) : 0),
          coeff(2 * radius + 1, 1.) {
      for (ssize_t i = 1; i <= radius; ++i)
        coeff[radius - i] = coeff[radius + i] = std::exp(-0.5 * std::pow(i * spacing / sigma, 2));
    }
    bool boundary(ssize_t i, ssize_t size) const { return radius && (i == 0 || i == size - 1); }
  };
  const Kernel x, y, z;
  const bool zero;

public:
  template <class ImageType>
  WeightedSmooth(const ImageType &in,
                 const std::vector<default_type> &sigma,
                 const std::vector<uint32_t> &extent,
                 bool zero_boundary)
      : x(sigma[0], in.spacing(0), extent[0]),
        y(sigma[1], in.spacing(1), extent[1]),
        z(sigma[2], in.spacing(2), extent[2]),
        zero(zero_boundary) {}

  template <class T, class Input, class Output> void run(Input &input, Output &output) const {
    const ssize_t nx = input.size(0), ny = input.size(1), nz = input.size(2);
    // Snapshot one frame before overwriting it. The two views may alias.
    std::unique_ptr<T[]> source(new T[static_cast<size_t>(nx) * ny * nz]);
    ThreadedLoop(input, 0, 3, 2)
        .run([&](auto &in) { source[(in.index(2) * ny + in.index(1)) * nx + in.index(0)] = in.value(); }, input);
    constexpr ssize_t rows = 8;
    auto loop = ThreadedLoop(output, 1, 2, 0);
    loop.run_outer([&, out = output](const Iterator &pos) mutable {
      const ssize_t lo = pos.index(1);
      if (lo % rows)
        return;
      const ssize_t hi = std::min(ny, lo + rows);
      const ssize_t begin = std::max<ssize_t>(0, lo - y.radius), end = std::min(ny, hi + y.radius);
      const ssize_t depth = std::min(nz, 2 * z.radius + 1), plane = nx * (hi - lo);
      std::vector<Sample> row(nx + 2 * x.radius), horizontal(nx * (end - begin)), ring(depth * plane), result(plane);
      auto slice = [&](ssize_t k) { return ring.data() + (k % depth) * plane; };
      ssize_t next = 0;
      for (ssize_t k = 0; k < nz; ++k) {
        for (; next <= std::min(nz - 1, k + z.radius); ++next) {
          for (ssize_t j = begin; j < end; ++j) {
            const auto *src = source.get() + (next * ny + j) * nx;
            for (ssize_t i = 0; i < nx; ++i)
              row[x.radius + i] = std::isfinite(src[i]) ? Sample{static_cast<double>(src[i]), 1.} : Sample{};
            auto *dst = horizontal.data() + (j - begin) * nx;
            std::fill_n(dst, nx, Sample{});
            for (ssize_t u = 0; u <= 2 * x.radius; ++u)
              for (ssize_t i = 0; i < nx; ++i)
                dst[i].add(row[i + u], x.coeff[u]);
          }
          for (ssize_t j = lo; j < hi; ++j) {
            auto *dst = slice(next) + (j - lo) * nx;
            std::fill_n(dst, nx, Sample{});
            for (ssize_t v = std::max(begin, j - y.radius); v < std::min(end, j + y.radius + 1); ++v) {
              const auto *src = horizontal.data() + (v - begin) * nx;
              for (ssize_t i = 0; i < nx; ++i)
                dst[i].add(src[i], y.coeff[v - j + y.radius]);
            }
          }
        }
        std::fill(result.begin(), result.end(), Sample{});
        for (ssize_t w = std::max<ssize_t>(0, k - z.radius); w < std::min(nz, k + z.radius + 1); ++w) {
          const auto *src = slice(w);
          for (ssize_t i = 0; i < plane; ++i)
            result[i].add(src[i], z.coeff[w - k + z.radius]);
        }
        out.index(2) = k;
        for (ssize_t j = lo; j < hi; ++j) {
          out.index(1) = j;
          for (ssize_t i = 0; i < nx; ++i) {
            out.index(0) = i;
            const auto &a = result[(j - lo) * nx + i];
            if (zero && (x.boundary(i, nx) || y.boundary(j, ny) || z.boundary(k, nz)))
              out.value() = 0;
            else
              out.value() = a.weight > 0 ? a.sum / a.weight : std::numeric_limits<double>::quiet_NaN();
          }
        }
      }
    });
    check_app_exit_code();
  }
};
} // namespace MR::Filter::detail
