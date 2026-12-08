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

  + "A direction tolerance t permits an angle of up to acos(1-t) between directions; "
    "for small angles, t is approximately half the square of the angle in radians "
    "(e.g. 1e-6 corresponds to approximately 0.08 degrees)."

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
  if (in1.ndim() != 4 || in2.ndim() != 4)
    throw Exception ("images \"" + in1.name() + "\" and \"" + in2.name() + "\" are not both 4D");

  auto opt = get_options ("amplitude");
  check_images_directions (in1, in2, 3, default_type (argument[2]),
                           Diff::direction_symmetry_t::ANTIPODAL,
                           opt.size() ? Diff::vector_magnitude_t::MATCH : Diff::vector_magnitude_t::IGNORE,
                           opt.size() ? default_type (opt[0][0]) : 0.0);

  CONSOLE ("data checked OK");
}
