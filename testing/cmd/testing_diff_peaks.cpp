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

#include "command.h"
#include "diff.h"
#include "progressbar.h"
#include "datatype.h"

#include "image.h"
#include "image_diff.h"
#include "algo/threaded_loop.h"


using namespace MR;
using namespace App;

void usage ()
{
  AUTHOR = "Robert E. Smith (robert.smith@florey.edu.au)";

  SYNOPSIS = "Compare two peak images for differences, within specified tolerance";

  DESCRIPTION
  + "Peak orientations are compared using the absolute dot product of their unit vectors. "
    "A peak of zero norm denotes the absence of a peak, and matches only another peak of zero norm. "
    "A peak containing any non-finite value (e.g. NaN to denote the absence of a peak) "
    "matches only a peak with identical values."

  + "Peak amplitudes (vector norms) are compared only if the -amplitude option is specified.";

  ARGUMENTS
  + Argument ("peaks1", "a peaks image.").type_image_in ()
  + Argument ("peaks2", "another peaks image.").type_image_in ()
  + Argument ("tolerance", "the maximal acceptable difference between unity and the absolute dot product of corresponding unit vectors").type_float (0.0);

  OPTIONS
  + Option ("amplitude", "additionally compare peak amplitudes, using the specified fractional tolerance")
    + Argument ("tolerance").type_float (0.0);
}


void run ()
{
  auto in1 = Image<double>::open (argument[0]);
  auto in2 = Image<double>::open (argument[1]);
  check_headers (in1, in2);
  if (in1.ndim() != 4)
    throw Exception ("images \"" + in1.name() + "\" and \"" + in2.name() + "\" are not 4D");
  if (in1.size(3) % 3)
    throw Exception ("images \"" + in1.name() + "\" and \"" + in2.name() + "\" do not contain XYZ peak directions");

  const default_type tol = argument[2];
  auto opt = get_options ("amplitude");
  const bool test_amplitude = opt.size();
  const default_type amplitude_tol = test_amplitude ? default_type (opt[0][0]) : 0.0;

  ThreadedLoop (in1, 0, 3)
  .run ([&tol, &test_amplitude, &amplitude_tol] (decltype(in1)& a, decltype(in2)& b)
  {
    for (size_t i = 0; i != size_t(a.size(3)); i += 3) {
      Eigen::Vector3d veca, vecb;
      for (size_t axis = 0; axis != 3; ++axis) {
        a.index(3) = b.index(3) = i + axis;
        veca[axis] = a.value();
        vecb[axis] = b.value();
      }
      if (!Diff::match_direction (veca, vecb, tol, Diff::direction_symmetry_t::ANTIPODAL))
        throw Exception ("images \"" + a.name() + "\" and \"" + b.name() + "\" do not match within specified precision of " + str(tol)
                         + " ( [" + str(veca.transpose().cast<float>()) + "] vs [" + str(vecb.transpose().cast<float>()) + "])");
      // Directions matching guarantees that either both or neither vectors are finite
      if (test_amplitude && veca.allFinite() && !Diff::match_frac (veca.norm(), vecb.norm(), amplitude_tol))
        throw Exception ("images \"" + a.name() + "\" and \"" + b.name() + "\" do not match peak amplitude within fractional precision of " + str(amplitude_tol)
                         + " ( [" + str(veca.transpose().cast<float>()) + "] vs [" + str(vecb.transpose().cast<float>()) + "])");
    }
  }, in1, in2);

  CONSOLE ("data checked OK");
}
