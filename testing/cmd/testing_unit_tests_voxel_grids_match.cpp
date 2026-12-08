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
#include "exception.h"
#include "header.h"
#include "image_helpers.h"

using namespace MR;
using namespace App;

void usage ()
{
  AUTHOR = "Robert E. Smith (robert.smith@florey.edu.au)";

  SYNOPSIS = "Verify that voxel_grids_match_in_scanner_space() measures FOV corner displacement in voxel units";

  REQUIRES_AT_LEAST_ONE_ARGUMENT = false;
}


vector<std::string> failures;
size_t num_tests = 0;


Header make_header (const ssize_t nx, const ssize_t ny, const ssize_t nz,
                    const default_type sx, const default_type sy, const default_type sz,
                    const Eigen::Matrix3d& R, const Eigen::Vector3d& t)
{
  Header H;
  H.ndim() = 3;
  H.size(0) = nx; H.size(1) = ny; H.size(2) = nz;
  H.spacing(0) = sx; H.spacing(1) = sy; H.spacing(2) = sz;
  H.transform().linear() = R;
  H.transform().translation() = t;
  return H;
}


// Express all lengths (voxel spacings and translations) in a different unit;
//   the outcome of the test must not depend on the unit of length
Header rescale (const Header& in, const default_type factor)
{
  Header H (in);
  for (size_t axis = 0; axis != 3; ++axis)
    H.spacing(axis) *= factor;
  H.transform().translation() *= factor;
  return H;
}


void check (const std::string& label, const Header& H1, const Header& H2, const default_type tol, const bool expected)
{
  for (const default_type factor : { 1.0, 10.0, 0.1 }) {
    const Header A (rescale (H1, factor));
    const Header B (rescale (H2, factor));
    ++num_tests;
    if (voxel_grids_match_in_scanner_space (A, B, tol) != expected)
      failures.push_back (label + " (lengths scaled by " + str(factor) + "): expected "
                          + (expected ? "match" : "mismatch"));
    ++num_tests;
    if (voxel_grids_match_in_scanner_space (B, A, tol) != expected)
      failures.push_back (label + " (lengths scaled by " + str(factor) + ", arguments swapped): expected "
                          + (expected ? "match" : "mismatch"));
  }
}


void run ()
{
  const Eigen::Matrix3d I = Eigen::Matrix3d::Identity();
  const Eigen::Matrix3d R_oblique = Eigen::AngleAxisd (0.25, Eigen::Vector3d (1.0, 0.3, 0.1).normalized()).toRotationMatrix();

  // Exact duplicate, and a half-voxel shift
  {
    const Header H = make_header (96, 96, 60, 2.0, 2.0, 2.0, R_oblique, Eigen::Vector3d (-100.0, -110.0, -40.0));
    check ("identical grids", H, H, 1.0e-6, true);
    Header H2 (H);
    H2.transform().translation() += H.transform().linear() * Eigen::Vector3d (1.0, 0.0, 0.0);
    check ("half-voxel shift", H, H2, 1.0e-3, false);
  }

  // Translation discrepancy of 0.75e-3 voxels (2mm isotropic) or 1.4e-3 voxels (0.5mm isotropic);
  //   a spurious mismatch / match respectively if displacement is erroneously multiplied by spacing in mm
  {
    const Header H = make_header (96, 96, 60, 2.0, 2.0, 2.0, R_oblique, Eigen::Vector3d (-100.0, -110.0, -40.0));
    Header H2 (H);
    H2.transform().translation()[0] += 1.5e-3;
    check ("2mm isotropic, translation 0.75e-3 voxels", H, H2, 1.0e-3, true);
  }
  {
    const Header H = make_header (128, 128, 128, 0.5, 0.5, 0.5, R_oblique, Eigen::Vector3d (-32.0, -30.0, -35.0));
    Header H2 (H);
    H2.transform().translation()[0] += 0.7e-3;
    check ("0.5mm isotropic, translation 1.4e-3 voxels", H, H2, 1.0e-3, false);
  }

  // Rotation about an axis that mixes image axes of unequal spacing:
  //   max FOV corner displacement 0.88e-3 voxels (~3.2e-3 if spacing is applied along scanner rather than image axes)
  {
    const Header H = make_header (96, 96, 20, 0.9, 0.9, 5.0, I, Eigen::Vector3d (-43.0, -43.0, -50.0));
    Header H2 (H);
    H2.transform().linear() = Eigen::AngleAxisd (6.0e-6, Eigen::Vector3d::UnitY()).toRotationMatrix();
    check ("anisotropic voxels, rotation about y of 6e-6 rad", H, H2, 1.0e-3, true);
    H2.transform().linear() = Eigen::AngleAxisd (2.0e-5, Eigen::Vector3d::UnitY()).toRotationMatrix();
    check ("anisotropic voxels, rotation about y of 2e-5 rad", H, H2, 1.0e-3, false);
  }

  // Voxel spacing discrepancy, FOV far from isocentre:
  //   corner displacement 0.48e-3 voxels; must not depend on the location of the FOV in scanner space
  for (const default_type offset : { -96.0, -500.0 }) {
    const Header H = make_header (96, 96, 60, 2.0, 2.0, 2.0, I, Eigen::Vector3d (offset, offset, offset));
    Header H2 (H);
    H2.spacing(0) *= 1.0 + 5.0e-6;
    check ("voxel spacing relative difference 5e-6, translation " + str(offset) + "mm", H, H2, 1.0e-3, true);
    H2.spacing(0) = H.spacing(0) * (1.0 + 2.0e-5);
    check ("voxel spacing relative difference 2e-5, translation " + str(offset) + "mm", H, H2, 1.0e-3, false);
  }

  if (failures.size()) {
    Exception e (str(failures.size()) + " of " + str(num_tests) + " tests failed:");
    for (const auto& s : failures)
      e.push_back (s);
    throw e;
  }

  CONSOLE ("All tests passed OK");
}
