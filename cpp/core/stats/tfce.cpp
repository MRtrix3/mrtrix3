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

#include "stats/tfce.h"

namespace MR::Stats::TFCE {

using namespace App;
const OptionGroup Options(const default_type default_dh, const default_type default_e, const default_type default_h) {
  // clang-format off
  OptionGroup result =
      OptionGroup("Options for controlling TFCE behaviour")

      + Option("tfce_dh", "the height increment used in the tfce integration"
                          " (default: " + str(default_dh, 2) + ")")
        + Argument("value").type_float(1e-6)

      + Option("tfce_e", "tfce extent exponent"
                         " (default: " + str(default_e, 2) + ")")
        + Argument("value").type_float(0.0)

      + Option("tfce_h", "tfce height exponent"
                         " (default: " + str(default_h, 2) + ")")
        + Argument("value").type_float(0.0);
  // clang-format on
  return result;
}

void Wrapper::operator()(in_column_type in, out_column_type out) const {
  out.setZero();
  const value_type max_input_value = in.maxCoeff();
  for (value_type h = dH; (h - dH) < max_input_value; h += dH) {
    matrix_type temp(in.size(), 1);
    (*enhancer)(in, h, temp.col(0));
    const value_type h_multiplier = std::pow(h, H);
    for (Eigen::Index index = 0; index != in.size(); ++index)
      out[index] += (std::pow(temp(index, 0), E) * h_multiplier);
  }
  // Scale by the integration step size, so that the discrete sum
  //   approximates the continuous TFCE integral (#3447)
  out *= dH;
}

} // namespace MR::Stats::TFCE
