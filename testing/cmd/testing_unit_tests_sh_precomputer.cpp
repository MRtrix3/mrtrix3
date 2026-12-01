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

#include <cmath>
#include <limits>
#include <sstream>

#include "command.h"
#include "math/SH.h"


using namespace MR;
using namespace App;


void usage ()
{
  AUTHOR = "J-Donald Tournier (jdtournier@gmail.com)";

  SYNOPSIS = "Test the accuracy of the spherical harmonic precomputer";

  REQUIRES_AT_LEAST_ONE_ARGUMENT = false;
}

using value_type = float;
using coefs_type = Eigen::Matrix<value_type,Eigen::Dynamic,1>;
using dir_type = Eigen::Matrix<value_type,3,1>;



void run ()
{
  using namespace Math::SH;

  const int lmax = 8;

  coefs_type coefs = coefs_type::Random (NforL (lmax));
  PrecomputedAL<value_type> precomputer (lmax);

  for (size_t n = 0; n < 10000; ++n) {
    dir_type direction = dir_type::Random().normalized();
    if (std::abs (value (coefs, direction, lmax) - precomputer.value (coefs, direction)) > 1e-3)
      throw Exception ("difference exceeds tolerance");
  }

  // Directions at and adjacent to the poles, including those whose z component
  //   exceeds unity in magnitude through finite floating-point precision,
  //   and those whose x & y components square to subnormal values;
  //   at either pole, only m=0 terms contribute, with Y(l,0) = sqrt((2l+1)/(4pi))
  value_type pole_value = 0.0;
  for (int l = 0; l <= lmax; l += 2)
    pole_value += std::sqrt ((2*l+1) / (4.0*Math::pi)) * coefs[index (l,0)];

  const value_type eps = std::numeric_limits<value_type>::epsilon();
  const value_type tiny = 1e-20;
  const vector<dir_type> pole_directions { dir_type (0.0, 0.0, 1.0),
                                           dir_type (0.0, 0.0, -1.0),
                                           dir_type (0.0, 0.0, 1.0 + eps),
                                           dir_type (0.0, 0.0, -1.0 - eps),
                                           dir_type (tiny, 0.0, 1.0),
                                           dir_type (0.0, -tiny, -1.0),
                                           dir_type (tiny, tiny, 1.0 + eps) };
  coefs_type delta_vec;
  for (const auto& direction : pole_directions) {
    const std::string dir_str = "[ " + str(direction[0]) + " " + str(direction[1]) + " " + str(direction[2]) + " ]";
    const value_type from_value = value (coefs, direction, lmax);
    const value_type from_precomputer = precomputer.value (coefs, direction);
    const value_type from_delta = delta (delta_vec, direction, lmax).dot (coefs);
    if (!std::isfinite (from_value) || !std::isfinite (from_precomputer) || !std::isfinite (from_delta))
      throw Exception ("non-finite amplitude for direction " + dir_str);
    if (std::abs (from_value - pole_value) > 1e-3 ||
        std::abs (from_precomputer - pole_value) > 1e-3 ||
        std::abs (from_delta - pole_value) > 1e-3)
      throw Exception ("amplitude at direction " + dir_str + " differs from analytic value at pole"
                       " (value(): " + str(from_value) + "; precomputer: " + str(from_precomputer) +
                       "; delta(): " + str(from_delta) + "; expected: " + str(pole_value) + ")");
  }

}

