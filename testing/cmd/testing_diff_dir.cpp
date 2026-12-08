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
#include "math/sphere.h"

using namespace MR;
using namespace App;

void usage ()
{
  AUTHOR = "David Raffelt (david.raffelt@florey.edu.au)";

  SYNOPSIS = "Compare two direction sets for differences, within specified tolerance";

  DESCRIPTION
  + "Each file may provide directions either as spherical coordinates (azimuth & inclination; two columns) "
    "or as Cartesian 3-vectors (three columns); "
    "corresponding rows are compared as directions, "
    "using the dot product of their unit vectors. "
    "A direction of zero norm matches only another direction of zero norm. "
    "A row containing any non-finite value matches only a row with identical values."

  + "A direction tolerance t permits an angle of up to acos(1-t) between directions; "
    "for small angles, t is approximately half the square of the angle in radians "
    "(e.g. 1e-6 corresponds to approximately 0.08 degrees).";

  ARGUMENTS
  + Argument ("dir1", "directions file").type_file_in ()
  + Argument ("dir2", "another directions file.").type_file_in ()
  + Argument ("tolerance", "the maximal acceptable difference between unity and the dot product of corresponding unit vectors").type_float (0.0);

  OPTIONS
  + Option ("antipodal", "consider a direction and its negation to be equivalent");
}



Eigen::MatrixXd load_directions (const std::string& path)
{
  const Eigen::MatrixXd data = load_matrix (path);
  if (data.cols() == 2)
    return Math::Sphere::spherical2cartesian (data);
  if (data.cols() == 3)
    return data;
  throw Exception ("directions file \"" + path + "\" contains " + str(data.cols()) + " columns; expected 2 (spherical) or 3 (Cartesian)");
}



void run ()
{
  const default_type tol = argument[2];
  const Diff::direction_symmetry_t symmetry = get_options ("antipodal").size() ?
                                              Diff::direction_symmetry_t::ANTIPODAL :
                                              Diff::direction_symmetry_t::NONE;

  const Eigen::MatrixXd dir1 = load_directions (argument[0]);
  const Eigen::MatrixXd dir2 = load_directions (argument[1]);

  if (dir1.rows() != dir2.rows())
    throw Exception ("number of directions is not the same (" + str(dir1.rows()) + " vs " + str(dir2.rows()) + ")");

  for (ssize_t row = 0; row != dir1.rows(); ++row) {
    if (!Diff::match_direction (dir1.row (row), dir2.row (row), tol, symmetry))
      throw Exception ("direction files \"" + str(argument[0]) + "\" and \"" + str(argument[1]) + "\" do not match within specified precision of " + str(tol)
          + " (row " + str(row) + ": [" + str(dir1.row (row)) + "] vs [" + str(dir2.row (row)) + "])");
  }

  CONSOLE ("directions checked OK");
}

