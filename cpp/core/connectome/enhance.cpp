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

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <vector>

namespace MR::Connectome::Enhance {

void PassThrough::operator()(in_column_type in, out_column_type out) const { out = in; }

void NBS::operator()(in_column_type in, const value_type T, out_column_type out) const {
  assert(in.size() == out.size() && static_cast<uint64_t>(in.size()) == Mat2Vec(num_nodes).vec_size());
  std::vector<node_t> parent(num_nodes);
  std::iota(parent.begin(), parent.end(), static_cast<node_t>(0));
  std::vector<size_t> edge_count(num_nodes, 0);
  auto root = [&](node_t node) {
    while (parent[node] != node) {
      parent[node] = parent[parent[node]];
      node = parent[node];
    }
    return node;
  };

  // In Mat2Vec order, every active edge joins its endpoints and contributes one
  // to the extent of their component. A diagonal edge contributes one too.
  out.setZero();
  Eigen::Index index = 0;
  for (node_t row = 0; row != num_nodes; ++row) {
    node_t a = root(row);
    for (node_t col = row; col != num_nodes; ++col, ++index) {
      if (std::isfinite(in[index]) && in[index] >= T) {
        out[index] = 1;
        node_t b = root(col);
        if (a != b) {
          if (edge_count[a] < edge_count[b])
            std::swap(a, b);
          parent[b] = a;
          edge_count[a] += edge_count[b];
        }
        ++edge_count[a];
      }
    }
  }

  // All active edges in a row belong to the component containing that node.
  index = 0;
  for (node_t row = 0; row != num_nodes; ++row) {
    const Eigen::Index length = static_cast<Eigen::Index>(num_nodes - row);
    out.segment(index, length) *= static_cast<value_type>(edge_count[root(row)]);
    index += length;
  }
}

} // namespace MR::Connectome::Enhance
