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
#include "image.h"
#include "image_helpers.h"
#include "transform.h"
#include "types.h"

using namespace MR;
using namespace App;


void usage ()
{
  AUTHOR = "Robert E. Smith (robert.smith@florey.edu.au)";

  SYNOPSIS = "Determine the centre of mass / centre of gravity of an image";

  DESCRIPTION
  + "Voxels containing non-finite values (NaN or infinity) are excluded from the calculation.";

  ARGUMENTS
  + Argument ("input", "the input image").type_image_in();

  OPTIONS
  + Option ("mask", "only include voxels within a mask in the calculation")
    + Argument ("image").type_image_in()

  + Option ("voxelspace", "report image centre of mass in voxel space rather than scanner space");

}


typedef float value_type;


void run ()
{
  Image<value_type> image = Image<value_type>::open (argument[0]);
  if (image.ndim() > 3)
    throw Exception ("Command does not accept images with more than 3 dimensions");

  Image<bool> mask;
  auto opt = get_options ("mask");
  if (opt.size()) {
    mask = Image<bool>::open (opt[0][0]);
    check_dimensions (image, mask);
    if (!voxel_grids_match_in_scanner_space (image, mask))
      WARN ("Voxel grids of input image \"" + image.name() + "\" and mask image \"" + mask.name() + "\" do not match; "
            "mask will be applied based on voxel correspondence, not scanner-space position");
  }

  Eigen::Vector3d com (0.0, 0.0, 0.0);
  default_type mass = 0.0;
  if (mask.valid()) {
    for (auto l = Loop(image) (image, mask); l; ++l) {
      const value_type value = image.value();
      if (mask.value() && std::isfinite (value)) {
        com += Eigen::Vector3d (image.index(0), image.index(1), image.index(2)) * value;
        mass += value;
      }
    }
  } else {
    for (auto l = Loop(image) (image); l; ++l) {
      const value_type value = image.value();
      if (std::isfinite (value)) {
        com += Eigen::Vector3d (image.index(0), image.index(1), image.index(2)) * value;
        mass += value;
      }
    }
  }

  if (mass == 0.0)
    throw Exception ("Unable to determine centre of mass of image \"" + image.name() + "\": "
                     "sum of image intensities" + std::string (mask.valid() ? " within mask" : "") + " is zero");

  com /= mass;
  if (!get_options ("voxelspace").size())
    com = Transform(image).voxel2scanner * com;

  std::cout << com.transpose() << "\n";
}
