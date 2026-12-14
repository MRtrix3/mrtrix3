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

#include "connectome/enhance.h"
#include "connectome/mat2vec.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <limits>

namespace {

using MR::Connectome::Mat2Vec;
using MR::Connectome::node_t;
using MR::Connectome::Enhance::NBS;
using MR::Math::Stats::matrix_type;
using MR::Math::Stats::value_type;

TEST(ConnectomeNBS, EdgeCountsIncludeSelfLoopsAndThresholdTies) {
  // Mat2Vec order: 00, 01, 02, 03, 11, 12, 13, 22, 23, 33.
  const value_type nan = std::numeric_limits<value_type>::quiet_NaN();
  const value_type inf = std::numeric_limits<value_type>::infinity();
  const matrix_type in = (matrix_type(10, 1) << 2, 2, nan, -inf, 2, 0, inf, 0, 3, 2).finished();
  const matrix_type expected = (matrix_type(10, 1) << 3, 3, 0, 0, 3, 0, 0, 0, 2, 2).finished();
  matrix_type out(10, 1);
  NBS enhance(4, 2);
  enhance(in.col(0), out.col(0));
  EXPECT_TRUE((out.array() == expected.array()).all());

  // Only the 2--3 edge remains above the next representable threshold.
  enhance(in.col(0), std::nextafter(static_cast<value_type>(2), inf), out.col(0));
  EXPECT_EQ(out(8, 0), 1);
  EXPECT_EQ(out.sum(), 1);
}

TEST(ConnectomeNBS, NegativeThresholdCountsCyclesByEdges) {
  // A triangle with two self-loops has five edges in the same component.
  const matrix_type in = (matrix_type(6, 1) << 0, -1, -1, 0, -1, -2).finished();
  const matrix_type expected = (matrix_type(6, 1) << 5, 5, 5, 5, 5, 0).finished();
  matrix_type out(6, 1);
  NBS enhance(3);
  enhance.set_threshold(-1);
  enhance(in.col(0), out.col(0));
  EXPECT_TRUE((out.array() == expected.array()).all());

  enhance(in.col(0), static_cast<value_type>(1), out.col(0));
  EXPECT_TRUE(out.isZero());
}

TEST(ConnectomeNBS, DegenerateZeroAndSingleNodeConnectomes) {
  {
    const matrix_type in(0, 1);
    matrix_type out(0, 1);
    NBS enhance(0, 1.0);
    enhance(in.col(0), out.col(0));
    EXPECT_EQ(out.size(), 0);
  }
  {
    matrix_type in(1, 1);
    const matrix_type &read_only = in;
    matrix_type out(1, 1);
    NBS enhance(1, 1.5);

    in(0, 0) = 1.5;
    enhance(read_only.col(0), out.col(0));
    EXPECT_EQ(out(0, 0), 1);

    in(0, 0) = 1.0;
    enhance(read_only.col(0), out.col(0));
    EXPECT_EQ(out(0, 0), 0);

    in(0, 0) = std::numeric_limits<value_type>::quiet_NaN();
    enhance(read_only.col(0), out.col(0));
    EXPECT_EQ(out(0, 0), 0);
  }
}

TEST(ConnectomeNBS, ExhaustiveFourNodeGraphsMatchEdgeComponents) {
  constexpr node_t nodes = 4;
  constexpr Eigen::Index edges = 10;
  NBS enhance(nodes);
  const Mat2Vec packed(nodes);
  std::array<uint32_t, 10> endpoints{};
  for (node_t a = 0; a != nodes; ++a) {
    for (node_t b = a; b != nodes; ++b)
      endpoints[packed(a, b)] = (1U << a) | (1U << b);
  }

  matrix_type input(edges, 1);
  matrix_type actual(edges, 1);
  const value_type inf = std::numeric_limits<value_type>::infinity();
  const value_type nan = std::numeric_limits<value_type>::quiet_NaN();

  for (const value_type threshold :
       {static_cast<value_type>(-1.0), static_cast<value_type>(0.0), static_cast<value_type>(1.0)}) {
    const std::array<value_type, 4> inactive{std::nextafter(threshold, -inf), -inf, inf, nan};
    for (uint32_t mask = 0; mask != (1U << 10U); ++mask) {
      for (Eigen::Index i = 0; i != edges; ++i) {
        const bool is_active = (mask & (1U << static_cast<uint32_t>(i))) != 0U;
        input(i, 0) = is_active ? ((i % 2 != 0) ? threshold : std::nextafter(threshold, inf))
                                : inactive[static_cast<size_t>(i) % inactive.size()];
      }
      const matrix_type &read_only = input;
      enhance(read_only.col(0), threshold, actual.col(0));

      for (size_t seed = 0; seed != endpoints.size(); ++seed) {
        value_type expected_count = 0;
        if ((mask & (1U << static_cast<uint32_t>(seed))) != 0U) {
          uint32_t reached = endpoints[seed];
          uint32_t before = 0;
          do {
            before = reached;
            for (size_t i = 0; i != endpoints.size(); ++i) {
              if ((mask & (1U << static_cast<uint32_t>(i))) != 0U && (reached & endpoints[i]) != 0U)
                reached |= endpoints[i];
            }
          } while (reached != before);
          for (size_t i = 0; i != endpoints.size(); ++i) {
            if ((mask & (1U << static_cast<uint32_t>(i))) != 0U && (reached & endpoints[i]) != 0U)
              expected_count += 1;
          }
        }
        ASSERT_EQ(actual(static_cast<Eigen::Index>(seed), 0), expected_count);
      }
    }
  }
}

} // namespace
