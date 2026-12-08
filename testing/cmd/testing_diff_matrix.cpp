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

#include <fstream>

#include "command.h"
#include "diff.h"
#include "types.h"

#include <Eigen/Dense>
#include "math/math.h"

using namespace MR;
using namespace App;

void usage ()
{
  AUTHOR = "Robert E. Smith (robert.smith@florey.edu.au)";

  SYNOPSIS = "Compare two matrices for differences, optionally with a specified tolerance";

  ARGUMENTS
  + Argument ("matrix1", "a matrix file.").type_file_in()
  + Argument ("matrix2", "another matrix file.").type_file_in();

  OPTIONS
  + Option ("abs", "specify an absolute tolerance")
    + Argument ("tolerance").type_float (0.0)
  + Option ("frac", "specify a fractional tolerance")
    + Argument ("tolerance").type_float (0.0);
}



enum class tolerance_t { ABSOLUTE, FRACTIONAL };



template <typename ValueType>
void compare (const Eigen::Matrix<ValueType, Eigen::Dynamic, Eigen::Dynamic>& in1,
              const Eigen::Matrix<ValueType, Eigen::Dynamic, Eigen::Dynamic>& in2,
              const tolerance_t tolerance_type,
              const default_type tolerance)
{
  const std::string names = "matrices \"" + Path::basename (argument[0]) + "\" and \"" + Path::basename (argument[1]) + "\"";

  if (in1.rows() != in2.rows() || in1.cols() != in2.cols())
    throw Exception (names + " do not have matching sizes"
                     " (" + str(in1.rows()) + "x" + str(in1.cols()) + " vs " + str(in2.rows()) + "x" + str(in2.cols()) + ")");

  for (ssize_t col = 0; col != in1.cols(); ++col) {
    for (ssize_t row = 0; row != in1.rows(); ++row) {
      const bool match = tolerance_type == tolerance_t::FRACTIONAL ?
                         Diff::match_frac (in1(row, col), in2(row, col), tolerance) :
                         Diff::match_abs (in1(row, col), in2(row, col), tolerance);
      if (!match)
        throw Exception (names + " do not match within "
                         + (tolerance_type == tolerance_t::FRACTIONAL ? "fractional" : "absolute")
                         + " precision of " + str(tolerance)
                         + " ((" + str(row) + ", " + str(col) + "): " + str(in1(row, col)) + " vs " + str(in2(row, col)) + ")");
    }
  }
}



void run ()
{
  auto opt_abs = get_options ("abs");
  auto opt_frac = get_options ("frac");
  if (opt_abs.size() && opt_frac.size())
    throw Exception ("options -abs and -frac are mutually exclusive");
  const tolerance_t tolerance_type = opt_frac.size() ? tolerance_t::FRACTIONAL : tolerance_t::ABSOLUTE;
  const default_type tolerance = opt_frac.size() ? default_type (opt_frac[0][0]) :
                                 (opt_abs.size() ? default_type (opt_abs[0][0]) : 0.0);

  Eigen::MatrixXd in1, in2;
  bool is_complex = false;
  try {
    in1 = load_matrix<double> (argument[0]);
    in2 = load_matrix<double> (argument[1]);
  } catch (Exception&) {
    is_complex = true;
  }

  if (is_complex)
    compare (load_matrix<cdouble> (argument[0]), load_matrix<cdouble> (argument[1]), tolerance_type, tolerance);
  else
    compare (in1, in2, tolerance_type, tolerance);

  CONSOLE ("data checked OK");
}

