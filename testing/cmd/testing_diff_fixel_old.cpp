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
#include "progressbar.h"
#include "datatype.h"


#include "diff.h"
#include "image.h"
#include "image_diff.h"
#include "fixel/legacy/image.h"
#include "fixel/legacy/fixel_metric.h"
#include "image_helpers.h"
#include "algo/threaded_loop.h"
using MR::Fixel::Legacy::FixelMetric;

using namespace MR;
using namespace App;

constexpr default_type DEFAULT_DIRECTION_TOLERANCE = 0.0;

void usage ()
{
  AUTHOR = "David Raffelt (david.raffelt@florey.edu.au) and Robert E. Smith (robert.smith@florey.edu.au)";

  SYNOPSIS = "Compare two fixel images for differences, within specified tolerance";

  DESCRIPTION
  + "The value and size of each fixel are compared within the absolute tolerance provided as the third argument. "
    "Fixel directions are compared separately, using the absolute dot product of their unit vectors "
    "(i.e. a direction and its negation are considered equivalent), "
    "with tolerance set using the -dirtol option."

  + "A direction tolerance t permits an angle of up to acos(1-t) between directions; "
    "for small angles, t is approximately half the square of the angle in radians "
    "(e.g. 1e-6 corresponds to approximately 0.08 degrees).";

  ARGUMENTS
  + Argument ("data1", "a fixel image.").type_image_in ()
  + Argument ("data2", "another fixel image.").type_image_in ()
  + Argument ("tolerance", "the absolute difference in fixel value and size to consider acceptable").type_float (0.0);

  OPTIONS
  + Option ("dirtol", "specify the maximal acceptable difference between unity and the absolute dot product "
                      "of corresponding fixel directions (default: " + str(DEFAULT_DIRECTION_TOLERANCE) + ")")
    + Argument ("tolerance").type_float (0.0);
}


void run ()
{
  Fixel::Legacy::Image<FixelMetric> buffer1 (argument[0]);
  Fixel::Legacy::Image<FixelMetric> buffer2 (argument[1]);
  check_headers (buffer1, buffer2);

  const default_type tol = argument[2];
  const default_type dir_tol = get_option_value ("dirtol", DEFAULT_DIRECTION_TOLERANCE);

  ThreadedLoop (buffer1)
    .run ([&tol, &dir_tol] (decltype(buffer1)& a, decltype(buffer2)& b) {
       if (a.value().size() != b.value().size())
         throw Exception ("the fixel images do not have corresponding fixels in all voxels");
       // For each fixel
       for (size_t fixel = 0; fixel != a.value().size(); ++fixel) {
         // Check value
         if (!Diff::match_abs (a.value()[fixel].value, b.value()[fixel].value, tol))
           throw Exception ("images \"" + a.name() + "\" and \"" + b.name() + "\" do not match fixel value within specified precision of " + str(tol)
               + " (" + str(a.value()[fixel].value) + " vs " + str(b.value()[fixel].value) + ")");
         // Check size
         if (!Diff::match_abs (a.value()[fixel].size, b.value()[fixel].size, tol))
           throw Exception ("images \"" + a.name() + "\" and \"" + b.name() + "\" do not match fixel size within specified precision of " + str(tol)
               + " (" + str(a.value()[fixel].size) + " vs " + str(b.value()[fixel].size) + ")");
         // Check direction
         //   (fixel directions are of unit norm: no comparison of vector magnitudes)
         if (!Diff::match_direction (a.value()[fixel].dir, b.value()[fixel].dir, dir_tol, Diff::direction_symmetry_t::ANTIPODAL))
           throw Exception ("images \"" + a.name() + "\" and \"" + b.name() + "\" do not match fixel direction within specified precision of " + str(dir_tol)
               + " ([" + str(a.value()[fixel].dir.transpose()) + "] vs [" + str(b.value()[fixel].dir.transpose()) + "])");
       }
     }, buffer1, buffer2);


  CONSOLE ("data checked OK");
}
