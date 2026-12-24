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

#include "filter/smooth.h"
#include <gtest/gtest.h>

namespace {
using namespace MR;

Image<float> make_volume(int frames) {
  Header h;
  h.ndim() = frames > 1 ? 4 : 3;
  h.datatype() = DataType::Float32;
  h.transform().setIdentity();
  for (size_t d = 0; d < h.ndim(); ++d) {
    h.size(d) = d == 3 ? frames : 5;
    h.spacing(d) = 1.;
    h.stride(d) = d + 1;
  }
  if (frames > 1) {
    // Interleaved frames, reversed x axis, and more than one band of rows.
    h.size(1) = 11;
    h.stride(0) = -3;
    h.stride(1) = 2;
    h.stride(2) = 4;
    h.stride(3) = 1;
  }
  return Image<float>::scratch(h);
}

TEST(Smooth, PermutingSpatialAxesPreservesMaskedMean) {
  auto image = make_volume(1);
  Filter::Smooth filter(image);
  filter.set_extent({3});
  std::array<size_t, 3> axes{0, 1, 2};
  do {
    for (auto l = Loop()(image); l; ++l) {
      const auto x = image.index(axes[0]), y = image.index(axes[1]), z = image.index(axes[2]);
      image.value() = (x < 3 && y < 2 && z < 4) ? NaN : 25 * x + 5 * y + z;
    }
    filter(image);
    for (size_t d = 0; d < 3; ++d)
      image.index(d) = 2;
    // Full 3x3x3 Gaussian sum divided by the sum of finite neighbours' weights.
    EXPECT_FLOAT_EQ(image.value(), 65.58608479451115f);
  } while (std::next_permutation(axes.begin(), axes.end()));
}

TEST(Smooth, IndependentFramesAndZeroBoundary) {
  auto input = make_volume(3);
  auto output = make_volume(3);
  for (auto l = Loop()(input); l; ++l) {
    if (input.index(3) == 0)
      input.value() = 7;
    else if (input.index(3) == 1)
      input.value() = input.index(1) == 2 ? std::numeric_limits<float>::infinity() : 13;
    else
      input.value() = NaN;
  }
  Filter::Smooth filter(input);
  filter.set_zero_boundary(true);
  filter(input, output);
  for (auto l = Loop()(input, output); l; ++l) {
    bool edge = false;
    for (size_t d = 0; d < 3; ++d)
      edge |= output.index(d) == 0 || output.index(d) == output.size(d) - 1;
    if (edge)
      EXPECT_EQ(float(output.value()), 0.f);
    else if (output.index(3) == 2)
      EXPECT_TRUE(std::isnan(float(output.value())));
    else
      EXPECT_NEAR(float(output.value()), output.index(3) == 0 ? 7.f : 13.f, 1e-5);
    if (input.index(3) == 1 && input.index(1) == 2)
      EXPECT_TRUE(std::isinf(float(input.value())));
  }
  filter(input, input);
  for (auto l = Loop()(input, output); l; ++l) {
    if (std::isnan(float(output.value())))
      EXPECT_TRUE(std::isnan(float(input.value())));
    else
      EXPECT_EQ(float(input.value()), float(output.value()));
  }
}

TEST(Smooth, FiniteOutputWithLastAxisDisabled) {
  auto input = make_volume(1);
  auto output = make_volume(1);
  for (auto l = Loop()(input); l; ++l)
    input.value() = input.index(0) + 5 * input.index(1) + 25 * input.index(2);
  Filter::Smooth filter(input, {1., 1., 0.});
  filter.set_extent({3});
  filter(input, output);
  const double w = std::exp(-0.5);
  for (int z = 0; z < 5; ++z) {
    output.index(0) = 0;
    output.index(1) = 0;
    output.index(2) = z;
    EXPECT_FLOAT_EQ(float(output.value()), float(25 * z + 6 * w / (1 + w)));
  }
  for (auto l = Loop()(input); l; ++l)
    EXPECT_EQ(float(input.value()), input.index(0) + 5 * input.index(1) + 25 * input.index(2));
  filter(input, input);
  for (auto l = Loop()(input, output); l; ++l)
    EXPECT_EQ(float(input.value()), float(output.value()));
}

TEST(Smooth, DisabledAxisDoesNotMixSlicesOrZeroTheirFaces) {
  auto image = make_volume(1);
  for (auto l = Loop()(image); l; ++l)
    image.value() = image.index(0) == 2 ? NaN : image.index(2) + 1;
  Filter::Smooth filter(image, {1., 1., 0.});
  filter.set_zero_boundary(true);
  filter(image);
  for (int z = 0; z < 5; ++z) {
    image.index(0) = 2;
    image.index(1) = 2;
    image.index(2) = z;
    EXPECT_FLOAT_EQ(float(image.value()), float(z + 1));
  }
}
} // namespace
