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

#include <filesystem>
#include <memory>
#include <optional>

#include "app.h"
#include "command.h"
#include "dwi/directions/predefined.h"
#include "dwi/directions/validate.h"
#include "enum.h"
#include "file/matrix.h"
#include "file/nifti_utils.h"
#include "file/ofstream.h"
#include "filter/reslice.h"
#include "image.h"
#include "image_helpers.h"
#include "interp/cubic.h"
#include "math/SH.h"
#include "math/average_space.h"
#include "math/sphere.h"
#include "registration/linear.h"
#include "registration/metric/demons.h"
#include "registration/metric/difference_robust.h"
#include "registration/metric/local_cross_correlation.h"
#include "registration/metric/mean_squared.h"
#include "registration/multi_contrast.h"
#include "registration/nonlinear.h"
#include "registration/transform/affine.h"
#include "registration/transform/rigid.h"
#include "registration/warp/validate.h"
#include "transform.h"

using namespace MR;
using namespace App;

enum class transformation_t {
  RIGID,
  AFFINE,
  NONLINEAR,
  RIGID_AFFINE,
  RIGID_NONLINEAR,
  AFFINE_NONLINEAR,
  RIGID_AFFINE_NONLINEAR
};
constexpr transformation_t default_transformation_type = transformation_t::AFFINE_NONLINEAR;

// clang-format off
const OptionGroup multiContrastOptions =
  OptionGroup ("Multi-contrast options")
  + Option ("mc_weights", "relative weight of images used for multi-contrast registration."
                          " Default: 1.0 (equal weighting)")
    + Argument ("weights").type_sequence_float();


void usage() {

  AUTHOR = "David Raffelt (david.raffelt@florey.edu.au)"
           " and Max Pietsch (maximilian.pietsch@kcl.ac.uk)";

  SYNOPSIS = "Register two images together"
             " using a symmetric rigid, affine or non-linear transformation model";

  DESCRIPTION
    + "By default this application will perform an affine, followed by non-linear registration."

    + "FOD registration (with apodised point spread reorientation) will be performed by default"
      " if the number of volumes in the 4th dimension equals the number of coefficients"
      " in an antipodally symmetric spherical harmonic series"
      " (e.g. 6, 15, 28 etc)."
      " The -no_reorientation option can be used to force reorientation off if required."

    // TODO link to 5D warp file format documentation
    + "Non-linear registration computes warps to map from both image1->image2 and image2->image1."
      " Similar to Avants (2008) Med Image Anal. 12(1): 26-41,"
      " registration is performed by matching both the image1 and image2 in a 'midway space'."
      " Warps can be saved as two deformation fields that map directly between image1->image2 and image2->image1,"
      " or if using -nl_warp_full as a single 5D file that stores all 4 warps image1->mid->image2, and image2->mid->image1."
      " The 5D warp format stores x,y,z deformations in the 4th dimension,"
      " and uses the 5th dimension to index the 4 warps."
      " The affine transforms estimated (to midway space) are also stored as comments in the image header."
      " The 5D warp file can be used to reinitialise subsequent registrations,"
      " in addition to transforming images to midway space"
      " (e.g. for intra-subject alignment in a 2-time-point longitudinal analysis).";

  REFERENCES
  + "* If FOD registration is being performed:\n"
    "Raffelt, D.; Tournier, J.-D.; Fripp, J; Crozier, S.; Connelly, A. & Salvado, O. " // Internal
    "Symmetric diffeomorphic registration of fibre orientation distributions. "
    "NeuroImage, 2011, 56(3), 1171-1180"

  + "Raffelt, D.; Tournier, J.-D.; Crozier, S.; Connelly, A. & Salvado, O. " // Internal
    "Reorientation of fiber orientation distributions using apodized point spread functions. "
    "Magnetic Resonance in Medicine, 2012, 67, 844-855";


  ARGUMENTS
    + Argument ("image1 image2", "input image 1 ('moving') and input image 2 ('template')").type_image_in()
    + Argument ("contrast1 contrast2",
        "optional list of additional input images used as additional contrasts."
        " Can be used multiple times."
        " contrastX and imageX must share the same coordinate system.").type_image_in().optional().allow_multiple();

  OPTIONS
  + Option ("type", std::string("the registration type.") +
                    " Valid choices are: "
                    + MR::Enum::join<transformation_t>()
                    + " (default: " + MR::Enum::lowercase_name(default_transformation_type) + ")")
    + Argument ("choice").type_choice<transformation_t>()

  + Option ("transformed", "image1 after registration transformed and regridded to the space of image2."
                           " Note that -transformed needs to be repeated for each contrast"
                           " if multi-contrast registration is used.").allow_multiple()
    + Argument ("image").type_image_out ()

  + Option ("transformed_midway", "image1 and image2 after registration transformed and regridded to the midway space."
                                  " Note that -transformed_midway needs to be repeated for each contrast"
                                  " if multi-contrast registration is used.").allow_multiple()
    + Argument ("image1_transformed").type_image_out ()
    + Argument ("image2_transformed").type_image_out ()

  + Option ("mask1", "a mask to define the region of image1 to use for optimisation.")
    + Argument ("filename").type_image_in ()

  + Option ("mask2", "a mask to define the region of image2 to use for optimisation.")
    + Argument ("filename").type_image_in ()

  + Option("nan", "use NaN as out of bounds value. (Default: 0.0)")

  + Option("diagnostics_stats", "write per-iteration statistics of the registration optimisation"
                                " to a tab-delimited text file."
                                " For a non-linear -type this reports the non-linear stage only;"
                                " for rigid, affine or rigid_affine it reports every linear stage.")
    + Argument("path").type_file_out()

  + Registration::rigid_options
  + Registration::affine_options
  + Registration::adv_init_options
  + Registration::lin_stage_options
  + Registration::nonlinear_options
  + Registration::fod_options
  + multiContrastOptions
  + DataType::options();
}
// clang-format on

using value_type = double;

void run() {
  std::vector<Header> input1, input2;
  const size_t n_images = argument.size() / 2;
  { // parse arguments and load input headers
    if (n_images * 2 != argument.size()) {
      std::string err;
      for (const auto &a : argument)
        err += " " + str(a);
      throw Exception("unexpected number of input images. arguments:" + err);
    }

    for (auto i = 0; i < argument.size(); ++i) {
      const std::filesystem::path input_path{argument[i]};
      if (i % 2 == 0)
        input1.push_back(Header::open(input_path));
      else
        input2.push_back(Header::open(input_path));
    }
  }

  assert(input1.size() == n_images);
  if (input1.size() != input2.size())
    throw Exception("require same number of input images for image 1 and image 2");

  for (size_t i = 0; i < n_images; i++) {
    if (input1[i].ndim() != input2[i].ndim())
      throw Exception("input images " + input1[i].path().string() + " and " + input2[i].path().string() +
                      " do not have the same number of dimensions");
    check_3D_nonunity(input1[i]);
    check_3D_nonunity(input2[i]);
  }

  const transformation_t registration_type = get_option_choice<transformation_t>("type", default_transformation_type);
  bool do_rigid = false;
  bool do_affine = false;
  bool do_nonlinear = false;
  switch (registration_type) {
  case transformation_t::RIGID:
    do_rigid = true;
    break;
  case transformation_t::AFFINE:
    do_affine = true;
    break;
  case transformation_t::NONLINEAR:
    do_nonlinear = true;
    break;
  case transformation_t::RIGID_AFFINE:
    do_rigid = true;
    do_affine = true;
    break;
  case transformation_t::RIGID_NONLINEAR:
    do_rigid = true;
    do_nonlinear = true;
    break;
  case transformation_t::AFFINE_NONLINEAR:
    do_affine = true;
    do_nonlinear = true;
    break;
  case transformation_t::RIGID_AFFINE_NONLINEAR:
    do_rigid = true;
    do_affine = true;
    do_nonlinear = true;
    break;
  default:
    break;
  }

  // reorientation_forbidden required for output of transformed images because do_reorientation might change
  const bool reorientation_forbidden(!get_options("noreorientation").empty());
  // do_reorientation == false --> registration without reorientation.
  // will be set to false if registration of all input SH images has lmax==0
  bool do_reorientation = !reorientation_forbidden;

  Eigen::MatrixXd directions_cartesian;
  auto opt = get_options("directions");
  if (!opt.empty()) {
    const Eigen::MatrixXd directions = File::Matrix::load_matrix(opt[0][0]);
    DWI::Directions::validate(directions, opt[0][0], false);
    directions_cartesian = Math::Sphere::as_cartesian(directions).transpose();
  }

  // check header transformations for equality
  Eigen::MatrixXd trafo = MR::Transform(input1[0]).scanner2voxel.linear();
  for (size_t i = 1; i < n_images; i++) {
    if (!trafo.isApprox(MR::Transform(input1[i]).scanner2voxel.linear(), 1e-5))
      WARN("Multi contrast image has different header transformation from first image. Ignoring transformation of " +
           input1[i].path().string());
  }
  trafo = MR::Transform(input2[0]).scanner2voxel.linear();
  for (size_t i = 1; i < n_images; i++) {
    if (!trafo.isApprox(MR::Transform(input2[i]).scanner2voxel.linear(), 1e-5))
      WARN("Multi contrast image has different header transformation from first image. Ignoring transformation of " +
           input2[i].path().string());
  }

  // multi-contrast settings
  std::vector<Registration::MultiContrastSetting> mc_params(n_images);
  for (auto &mc : mc_params) {
    mc.do_reorientation = do_reorientation;
  }
  // set parameters for each contrast
  for (size_t i = 0; i < n_images; i++) {
    // compare input1 and input2 for consistency
    if (i > 0)
      check_dimensions(input1[i], input1[i - 1], 0, 3);
    if (i > 0)
      check_dimensions(input2[i], input2[i - 1], 0, 3);
    if ((input1[i].ndim() != 3) and (input1[i].ndim() != 4))
      throw Exception("image dimensionality other than 3 or 4 are not supported. image " + input1[i].path().string() +
                      " is " + str(input1[i].ndim()) + " dimensional");

    const size_t nvols1 = input1[i].ndim() == 3 ? 1 : input1[i].size(3);
    const size_t nvols2 = input2[i].ndim() == 3 ? 1 : input2[i].size(3);
    if (nvols1 != nvols2)
      throw Exception("input images do not have the same number of volumes: " + input2[i].path().string() + " and " +
                      input1[i].path().string());

    // set do_reorientation and image_lmax
    if (nvols1 == 1) { // 3D or one volume
      mc_params[i].do_reorientation = false;
      mc_params[i].image_lmax = 0;
      CONSOLE("3D input pair " + input1[i].path().string() + ", " + input2[i].path().string());
    } else { // more than one volume
      if (do_reorientation && nvols1 > 1 && SH::NforL(SH::LforN(nvols1)) == nvols1) {
        CONSOLE("SH image input pair " + input1[i].path().string() + ", " + input2[i].path().string());
        mc_params[i].do_reorientation = true;
        mc_params[i].image_lmax = Math::SH::LforN(nvols1);
        if (!directions_cartesian.cols())
          directions_cartesian =
              Math::Sphere::spherical2cartesian(DWI::Directions::electrostatic_repulsion_60()).transpose();
      } else {
        CONSOLE("4D scalar input pair " + input1[i].path().string() + ", " + input2[i].path().string());
        mc_params[i].do_reorientation = false;
        mc_params[i].image_lmax = 0;
      }
    }
    // set lmax to image_lmax and set image_nvols
    mc_params[i].lmax = mc_params[i].image_lmax;
    mc_params[i].image_nvols = input1[i].ndim() < 4 ? 1 : input1[i].size(3);
  }

  ssize_t max_mc_image_lmax =
      std::max_element(mc_params.begin(),
                       mc_params.end(),
                       [](const Registration::MultiContrastSetting &x, const Registration::MultiContrastSetting &y) {
                         return x.lmax < y.lmax;
                       })
          ->lmax;

  do_reorientation = std::any_of(mc_params.begin(), mc_params.end(), [](Registration::MultiContrastSetting const &i) {
    return i.do_reorientation;
  });
  if (do_reorientation)
    CONSOLE("performing FOD registration");
  if (!do_reorientation and directions_cartesian.cols())
    WARN("-directions option ignored since no FOD reorientation is being performed");

  INFO("maximum input lmax: " + str(max_mc_image_lmax));

  opt = get_options("transformed");
  std::vector<std::filesystem::path> im1_transformed_paths;
  if (!opt.empty()) {
    if (opt.size() > n_images)
      throw Exception("number of -transformed images exceeds number of contrasts");
    if (opt.size() != n_images)
      WARN("number of -transformed images lower than number of contrasts");
    for (size_t c = 0; c < opt.size(); c++) {
      const std::filesystem::path output_path{opt[c][0]};
      Registration::check_image_output(output_path, input2[c]);
      im1_transformed_paths.push_back(output_path);
      INFO(input1[c].path().string() + ", transformed to space of image2, will be written to " +
           im1_transformed_paths[c].string());
    }
  }

  std::vector<std::filesystem::path> input1_midway_transformed_paths;
  std::vector<std::filesystem::path> input2_midway_transformed_paths;
  opt = get_options("transformed_midway");
  if (!opt.empty()) {
    if (opt.size() > n_images)
      throw Exception("number of -transformed_midway images exceeds number of contrasts");
    if (opt.size() != n_images)
      WARN("number of -transformed_midway images lower than number of contrasts");
    for (size_t c = 0; c < opt.size(); c++) {
      const std::filesystem::path first_output_path{opt[c][0]};
      const std::filesystem::path second_output_path{opt[c][1]};
      Registration::check_image_output(first_output_path, input2[c]);
      input1_midway_transformed_paths.push_back(first_output_path);
      INFO(input1[c].path().string() + ", transformed to midway space, will be written to " +
           input1_midway_transformed_paths[c].string());
      Registration::check_image_output(second_output_path, input1[c]);
      input2_midway_transformed_paths.push_back(second_output_path);
      INFO(input2[c].path().string() + ", transformed to midway space, will be written to " +
           input2_midway_transformed_paths[c].string());
    }
  }

  opt = get_options("mask1");
  Image<value_type> im1_mask;
  if (!opt.empty()) {
    im1_mask = Image<value_type>::open(opt[0][0]);
    check_dimensions(input1[0], im1_mask, 0, 3);
  }

  opt = get_options("mask2");
  Image<value_type> im2_mask;
  if (!opt.empty()) {
    im2_mask = Image<value_type>::open(opt[0][0]);
    check_dimensions(input2[0], im2_mask, 0, 3);
  }

  // Out of bounds value
  value_type out_of_bounds_value = 0.0;
  opt = get_options("nan");
  if (!opt.empty())
    out_of_bounds_value = std::numeric_limits<value_type>::quiet_NaN();

  // ****** RIGID REGISTRATION OPTIONS *******
  Registration::Linear rigid_registration;
  auto rigid_filepath = get_optional<std::filesystem::path>("rigid");
  if (rigid_filepath.has_value() && !do_rigid)
    throw Exception("rigid transformation output requested when no rigid registration is requested");

  auto rigid_1tomid_filepath = get_optional<std::filesystem::path>("rigid_1tomidway");
  if (rigid_1tomid_filepath.has_value() && !do_rigid)
    throw Exception("midway rigid transformation output requested when no rigid registration is requested");

  auto rigid_2tomid_filepath = get_optional<std::filesystem::path>("rigid_2tomidway");
  if (rigid_2tomid_filepath.has_value() && !do_rigid)
    throw Exception("midway rigid transformation output requested when no rigid registration is requested");

  Registration::Transform::Rigid rigid;
  opt = get_options("rigid_init_matrix");
  bool init_rigid_matrix_set = false;
  if (!opt.empty()) {
    init_rigid_matrix_set = true;
    Eigen::Vector3d centre;
    transform_type rigid_transform = File::Matrix::load_transform(opt[0][0], centre);
    rigid.set_transform(rigid_transform);
    if (!std::isfinite(centre(0))) {
      rigid_registration.set_init_translation_type(Registration::Transform::Init::set_centre_mass);
    } else {
      rigid.set_centre_without_transform_update(centre);
      rigid_registration.set_init_translation_type(Registration::Transform::Init::none);
    }
  }

  opt = get_options("rigid_init_translation");
  if (!opt.empty()) {
    if (init_rigid_matrix_set)
      throw Exception("options -rigid_init_matrix and -rigid_init_translation are mutually exclusive");
    Registration::set_init_translation_model_from_option(
        rigid_registration, MR::Enum::from_name<Registration::init_translation_t>(opt[0][0]));
  }

  opt = get_options("rigid_init_rotation");
  if (!opt.empty())
    Registration::set_init_rotation_model_from_option(rigid_registration,
                                                      MR::Enum::from_name<Registration::init_rotation_t>(opt[0][0]));

  opt = get_options("rigid_scale");
  if (!opt.empty()) {
    if (!do_rigid)
      throw Exception("the rigid multi-resolution scale factors were input when no rigid registration is requested");
    rigid_registration.set_scale_factor(parse_floats(opt[0][0]));
  }

  opt = get_options("rigid_loop_density");
  if (!opt.empty()) {
    if (!do_rigid)
      throw Exception("the rigid sparsity factor was input when no rigid registration is requested");
    rigid_registration.set_loop_density(parse_floats(opt[0][0]));
  }

  opt = get_options("rigid_niter");
  if (!opt.empty()) {
    if (!do_rigid)
      throw Exception("the number of rigid iterations have been input when no rigid registration is requested");
    rigid_registration.set_max_iter(parse_ints<uint32_t>(opt[0][0]));
  }

  const Registration::LinearMetricType rigid_metric =
      get_option_choice<Registration::LinearMetricType>("rigid_metric", Registration::Diff);

  if (rigid_metric == Registration::NCC)
    throw Exception("TODO: cross correlation metric not yet implemented");

  opt = get_options("rigid_metric.diff.estimator");
  Registration::LinearRobustMetricEstimatorType rigid_estimator = Registration::None;
  if (!opt.empty()) {
    if (rigid_metric != Registration::Diff)
      throw Exception("rigid_metric.diff.estimator set but cost function is not diff.");
    rigid_estimator = MR::Enum::from_name<Registration::LinearRobustMetricEstimatorType>(opt[0][0]);
  }

  opt = get_options("rigid_lmax");
  std::vector<uint32_t> rigid_lmax;
  if (!opt.empty()) {
    if (!do_rigid)
      throw Exception("the -rigid_lmax option has been set when no rigid registration is requested");
    if (max_mc_image_lmax == 0)
      throw Exception("-rigid_lmax option is not valid if no input image is FOD image");
    rigid_lmax = parse_ints<uint32_t>(opt[0][0]);
    for (size_t i = 0; i < rigid_lmax.size(); ++i)
      if (rigid_lmax[i] > max_mc_image_lmax) {
        WARN("the requested -rigid_lmax exceeds the lmax of the input images, setting it to " + str(max_mc_image_lmax));
        rigid_lmax[i] = max_mc_image_lmax;
      }
    rigid_registration.set_lmax(rigid_lmax);
  }

  std::ofstream linear_logstream;
  opt = get_options("rigid_log");
  if (!opt.empty()) {
    if (!do_rigid)
      throw Exception("the -rigid_log option has been set when no rigid registration is requested");
    linear_logstream.open(static_cast<std::filesystem::path>(opt[0][0]));
    rigid_registration.set_log_stream(linear_logstream.rdbuf());
  }

  // ****** AFFINE REGISTRATION OPTIONS *******
  Registration::Linear affine_registration;
  auto affine_filepath = get_optional<std::filesystem::path>("affine");
  if (affine_filepath.has_value() && !do_affine)
    throw Exception("affine transformation output requested when no affine registration is requested");

  auto affine_1tomid_filepath = get_optional<std::filesystem::path>("affine_1tomidway");
  if (affine_1tomid_filepath.has_value() && !do_affine)
    throw Exception("midway affine transformation output requested when no affine registration is requested");

  auto affine_2tomid_filepath = get_optional<std::filesystem::path>("affine_2tomidway");
  if (affine_2tomid_filepath.has_value() && !do_affine)
    throw Exception("midway affine transformation output requested when no affine registration is requested");

  Registration::Transform::Affine affine;
  opt = get_options("affine_init_matrix");
  bool init_affine_matrix_set = false;
  if (!opt.empty()) {
    if (init_rigid_matrix_set)
      throw Exception("you cannot initialise registrations with both rigid and affine transformations");
    if (do_rigid)
      throw Exception("you cannot initialise with -affine_init_matrix since a rigid registration is being performed");

    init_affine_matrix_set = true;
    Eigen::Vector3d centre;
    transform_type affine_transform = File::Matrix::load_transform(opt[0][0], centre);
    affine.set_transform(affine_transform);
    if (!std::isfinite(centre(0))) {
      affine_registration.set_init_translation_type(Registration::Transform::Init::set_centre_mass);
    } else {
      affine.set_centre_without_transform_update(centre);
      affine_registration.set_init_translation_type(Registration::Transform::Init::none);
    }
  }

  opt = get_options("affine_init_translation");
  if (!opt.empty()) {
    if (init_affine_matrix_set)
      throw Exception("options -affine_init_matrix and -affine_init_translation are mutually exclusive");
    Registration::set_init_translation_model_from_option(
        affine_registration, MR::Enum::from_name<Registration::init_translation_t>(opt[0][0]));
  }

  opt = get_options("affine_init_rotation");
  if (!opt.empty()) {
    if (init_affine_matrix_set)
      throw Exception("options -affine_init_matrix and -affine_init_rotation are mutually exclusive");
    Registration::set_init_rotation_model_from_option(affine_registration,
                                                      MR::Enum::from_name<Registration::init_rotation_t>(opt[0][0]));
  }

  opt = get_options("affine_scale");
  if (!opt.empty()) {
    if (!do_affine)
      throw Exception("the affine multi-resolution scale factors were input when no affine registration is requested");
    affine_registration.set_scale_factor(parse_floats(opt[0][0]));
  }

  opt = get_options("affine_loop_density");
  if (!opt.empty()) {
    if (!do_affine)
      throw Exception("the affine sparsity factor was input when no affine registration is requested");
    affine_registration.set_loop_density(parse_floats(opt[0][0]));
  }

  const Registration::LinearMetricType affine_metric =
      get_option_choice<Registration::LinearMetricType>("affine_metric", Registration::Diff);

  if (affine_metric == Registration::NCC)
    throw Exception("TODO cross correlation metric not yet implemented");

  opt = get_options("affine_metric.diff.estimator");
  Registration::LinearRobustMetricEstimatorType affine_estimator = Registration::None;
  if (!opt.empty()) {
    if (affine_metric != Registration::Diff)
      throw Exception("affine_metric.diff.estimator set but cost function is not diff.");
    affine_estimator = MR::Enum::from_name<Registration::LinearRobustMetricEstimatorType>(opt[0][0]);
  }

  opt = get_options("affine_niter");
  if (!opt.empty()) {
    if (!do_affine)
      throw Exception("the number of affine iterations have been input when no affine registration is requested");
    affine_registration.set_max_iter(parse_ints<uint32_t>(opt[0][0]));
  }

  opt = get_options("affine_lmax");
  std::vector<uint32_t> affine_lmax;
  if (!opt.empty()) {
    if (!do_affine)
      throw Exception("the -affine_lmax option has been set when no affine registration is requested");
    if (max_mc_image_lmax == 0)
      throw Exception("-affine_lmax option is not valid if no input image is FOD image");
    affine_lmax = parse_ints<uint32_t>(opt[0][0]);
    for (size_t i = 0; i < affine_lmax.size(); ++i)
      if (affine_lmax[i] > max_mc_image_lmax) {
        WARN("the requested -affine_lmax exceeds the lmax of the input images, setting it to " +
             str(max_mc_image_lmax));
        affine_lmax[i] = max_mc_image_lmax;
      }
    affine_registration.set_lmax(affine_lmax);
  }

  opt = get_options("affine_log");
  if (!opt.empty()) {
    if (!do_affine)
      throw Exception("the -affine_log option has been set when no rigid registration is requested");
    linear_logstream.open(static_cast<std::filesystem::path>(opt[0][0]));
    affine_registration.set_log_stream(linear_logstream.rdbuf());
  }

  // ****** LINEAR INITIALISATION AND STAGE OPTIONS *******
  if (!do_rigid and !do_affine) {
    for (auto &s : Registration::adv_init_options) {
      if (!get_options(s.id).empty()) {
        std::stringstream msg;
        msg << "cannot use option -" << s.id << " when no linear registration is requested";
        throw Exception(msg.str());
      }
    }
    for (auto &s : Registration::lin_stage_options) {
      if (!get_options(s.id).empty()) {
        std::stringstream msg;
        msg << "cannot use option -" << s.id << " when no linear registration is requested";
        throw Exception(msg.str());
      }
    }
  }

  if (do_rigid)
    Registration::parse_general_options(rigid_registration);
  if (do_affine)
    Registration::parse_general_options(affine_registration);

  // ****** NON-LINEAR REGISTRATION OPTIONS *******
  Registration::NonLinear nl_registration;
  opt = get_options("nl_warp");
  std::optional<std::filesystem::path> warp1_filepath;
  std::optional<std::filesystem::path> warp2_filepath;
  if (!opt.empty()) {
    if (!do_nonlinear)
      throw Exception("Non-linear warp output requested when no non-linear registration is requested");
    warp1_filepath.emplace(opt[0][0]);
    warp2_filepath.emplace(opt[0][1]);
  }

  auto warp_full_path = get_optional<std::filesystem::path>("nl_warp_full");
  if (warp_full_path.has_value()) {
    if (!do_nonlinear)
      throw Exception("Non-linear warp output requested when no non-linear registration is requested");
    if (!Path::is_mrtrix_image(warp_full_path.value()) && //
        !(Path::has_suffix(warp_full_path.value(), {".nii", ".nii.gz"}) &&
          File::Config::get_bool("NIfTIAutoSaveJSON", false))) {
      throw Exception("nl_warp_full output requires .mif/.mih or NIfTI file format"
                      " with NIfTIAutoSaveJSON config option set.");
    }
  }

  opt = get_options("nl_init");
  const bool nonlinear_init = !opt.empty();
  if (nonlinear_init) {
    const std::filesystem::path nl_init_path{opt[0][0]};
    if (!do_nonlinear)
      throw Exception(
          "the non linear initialisation option -nl_init cannot be used when no non-linear registration is requested");

    if (!Path::is_mrtrix_image(nl_init_path) &&                                         //
        !(Path::has_suffix(std::filesystem::path(nl_init_path), {".nii", ".nii.gz"}) && //
          File::Config::get_bool("NIfTIAutoLoadJSON", false) &&                         //
          std::filesystem::exists(File::NIfTI::get_json_path(std::filesystem::path(opt[0][0]))))) {
      WARN("nl_init input requires warp_full in original .mif/.mih file format"
           " or in NIfTI file format with associated JSON."
           " Converting to other file formats may remove linear transformations stored in the image header.");
    }

    Header H_warps = Header::open(opt[0][0]);
    auto warp_format = Registration::Warp::validate_header(H_warps);
    if (warp_format != Registration::Warp::WarpFormat::Full)
      throw Exception("Warp image for non-linear initialisation"
                      " must be of the full warp format"
                      " rather than a simple displacement / deformation field.");
    Image<default_type> input_warps = H_warps.get_image<default_type>();
    Registration::Warp::debug_validate_image(input_warps);

    nl_registration.initialise(input_warps);

    if (do_affine) {
      WARN("no affine registration will be performed when initialising with non-linear warps");
      do_affine = false;
    }
    if (do_rigid) {
      WARN("no rigid registration will be performed when initialising with non-linear warps");
      do_rigid = false;
    }
    if (init_affine_matrix_set)
      WARN("-affine_init has no effect since the non-linear init warp"
           " also contains the linear transform in the image header");
    if (init_rigid_matrix_set)
      WARN("-rigid_init has no effect since the non-linear init warp"
           " also contains the linear transform in the image header");
  }

  opt = get_options("nl_scale");
  if (!opt.empty()) {
    if (!do_nonlinear)
      throw Exception("the non-linear multi-resolution scale factors were input"
                      " when no non-linear registration is requested");
    std::vector<default_type> scale_factors = parse_floats(opt[0][0]);
    if (nonlinear_init) {
      WARN("-nl_scale option ignored since only the full resolution"
           " will be performed when initialising with non-linear warp");
    } else {
      nl_registration.set_scale_factor(scale_factors);
    }
  }

  opt = get_options("nl_niter");
  if (!opt.empty()) {
    if (!do_nonlinear)
      throw Exception("the number of non-linear iterations have been input"
                      " when no non-linear registration is requested");
    std::vector<uint32_t> iterations_per_level = parse_ints<uint32_t>(opt[0][0]);
    if (nonlinear_init && iterations_per_level.size() > 1)
      throw Exception("when initialising the non-linear registration"
                      " the max number of iterations can only be defined"
                      " for a single level");
    nl_registration.set_max_iter(iterations_per_level);
  }

  opt = get_options("nl_update_smooth");
  if (!opt.empty()) {
    if (!do_nonlinear)
      throw Exception("the warp update field smoothing parameter was input"
                      " when no non-linear registration is requested");
    nl_registration.set_update_smoothing(opt[0][0]);
  }

  opt = get_options("nl_disp_smooth");
  if (!opt.empty()) {
    if (!do_nonlinear)
      throw Exception("the displacement field smoothing parameter was input"
                      " when no non-linear registration is requested");
    nl_registration.set_disp_smoothing(opt[0][0]);
  }

  opt = get_options("nl_grad_step");
  if (!opt.empty()) {
    if (!do_nonlinear)
      throw Exception("the initial gradient step size was input"
                      " when no non-linear registration is requested");
    nl_registration.set_init_grad_step(opt[0][0]);
  }

  opt = get_options("nl_lmax");
  std::vector<uint32_t> nl_lmax;
  if (!opt.empty()) {
    if (!do_nonlinear)
      throw Exception("the -nl_lmax option has been set when no non-linear registration is requested");
    if (max_mc_image_lmax == 0)
      throw Exception("-nl_lmax option is not valid if no input image is FOD image");
    nl_lmax = parse_ints<uint32_t>(opt[0][0]);
    nl_registration.set_lmax(nl_lmax);
    for (size_t i = 0; i < (nl_lmax).size(); ++i)
      if ((nl_lmax)[i] > max_mc_image_lmax)
        throw Exception("the requested -nl_lmax exceeds the lmax of the input images");
  }

  opt = get_options("nl_diagnostics_dir");
  if (!opt.empty()) {
    if (!do_nonlinear)
      throw Exception("the -nl_diagnostics_dir option was specified"
                      " when no non-linear registration is requested");
    const std::filesystem::path diag_dir{opt[0][0]};
    std::filesystem::create_directories(diag_dir);
    nl_registration.set_diagnostics_image_dir(diag_dir);
  }

  std::unique_ptr<File::OFStream> linear_diagnostics_stats_stream;
  opt = get_options("diagnostics_stats");
  if (!opt.empty()) {
    const std::filesystem::path diagnostics_stats_path{opt[0][0]};
    if (do_nonlinear) {
      // the non-linear diagnostics facility owns its own row schema and file handle;
      //   a composite *_nonlinear -type therefore still reports on the non-linear stage only
      nl_registration.set_diagnostics_stats(diagnostics_stats_path);
    } else if (do_rigid || do_affine) {
      linear_diagnostics_stats_stream = std::make_unique<File::OFStream>(diagnostics_stats_path);
      // write the header exactly once, regardless of how many of rigid/affine
      //   subsequently share this stream (-type rigid_affine points both at it)
      Registration::Linear::write_diagnostics_header(*linear_diagnostics_stats_stream);
      if (do_rigid)
        rigid_registration.set_diagnostics_stats(linear_diagnostics_stats_stream->rdbuf(), "rigid");
      if (do_affine)
        affine_registration.set_diagnostics_stats(linear_diagnostics_stats_stream->rdbuf(), "affine");
    } else {
      throw Exception("the -diagnostics_stats option cannot be used when no registration is requested");
    }
  }

  // ******  MC options  *******
  // TODO: set tissue specific lmax?

  opt = get_options("mc_weights");
  if (!opt.empty()) {
    std::vector<default_type> mc_weights = parse_floats(opt[0][0]);
    if (mc_weights.size() == 1)
      mc_weights.resize(n_images, mc_weights[0]);
    else if (mc_weights.size() != n_images)
      throw Exception("number of mc_weights does not match number of contrasts");
    for (const default_type &w : mc_weights)
      if (w < 0.0)
        throw Exception("mc_weights must be non-negative");

    if (do_nonlinear) {
      default_type sm = 0.0;
      std::for_each(mc_weights.begin(), mc_weights.end(), [&](default_type n) { sm += n; });
      if (MR::abs(sm - n_images) > 1.e-6)
        WARN("mc_weights do not sum to the number of contrasts;"
             " this changes the regularisation of the nonlinear registration.");
    }

    for (size_t idx = 0; idx < n_images; idx++)
      mc_params[idx].weight = mc_weights[idx];
  }

  {
    ssize_t max_requested_lmax = 0;
    if (max_mc_image_lmax != 0) {
      if (do_rigid)
        max_requested_lmax = std::max(max_requested_lmax, rigid_registration.get_lmax());
      if (do_affine)
        max_requested_lmax = std::max(max_requested_lmax, affine_registration.get_lmax());
      if (do_nonlinear)
        max_requested_lmax = std::max(max_requested_lmax, nl_registration.get_lmax());
      INFO("maximum used lmax: " + str(max_requested_lmax));
    }

    for (size_t idx = 0; idx < n_images; ++idx) {
      mc_params[idx].lmax = std::min(mc_params[idx].image_lmax, max_requested_lmax);
      if (input1[idx].ndim() == 3)
        mc_params[idx].nvols = 1;
      else if (mc_params[idx].do_reorientation) {
        mc_params[idx].nvols = Math::SH::NforL(mc_params[idx].lmax);
      } else
        mc_params[idx].nvols = input1[idx].size(3);
    }
    mc_params[0].start = 0;
    for (size_t idx = 1; idx < n_images; ++idx)
      mc_params[idx].start = mc_params[idx - 1].start + mc_params[idx - 1].nvols;

    for (const auto &mc : mc_params)
      DEBUG(str(mc));
  }

  if (mc_params.size() > 1) {
    if (do_rigid)
      rigid_registration.set_mc_parameters(mc_params);
    if (do_affine)
      affine_registration.set_mc_parameters(mc_params);
    if (do_nonlinear)
      nl_registration.set_mc_parameters(mc_params);
  }

  // ****** PARSING DONE, PRELOAD THE DATA *******
  // only load the volumes we actually need for the highest lmax requested
  // load multiple tissue types into the same 4D image
  // drop last axis if input is 4D with one volume for speed reasons
  Image<value_type> images1, images2;
  INFO("preloading input1...");
  Registration::preload_data(input1, images1, mc_params);
  INFO("preloading input2...");
  Registration::preload_data(input2, images2, mc_params);
  INFO("preloading input images done");

  // ****** RUN RIGID REGISTRATION *******
  if (do_rigid) {
    CONSOLE("running rigid registration");

    if (images2.ndim() == 4) {
      if (do_reorientation)
        rigid_registration.set_directions(directions_cartesian);
      // if (rigid_metric == Registration::NCC) // TODO
      if (rigid_metric == Registration::Diff) {
        if (rigid_estimator == Registration::None) {
          Registration::Metric::MeanSquared4D<Image<value_type>, Image<value_type>> metric;
          rigid_registration.run_masked(metric, rigid, images1, images2, im1_mask, im2_mask);
        } else if (rigid_estimator == Registration::L1) {
          Registration::Metric::L1 estimator;
          Registration::Metric::DifferenceRobust4D<Image<value_type>, Image<value_type>, Registration::Metric::L1>
              metric(images1, images2, estimator);
          rigid_registration.run_masked(metric, rigid, images1, images2, im1_mask, im2_mask);
        } else if (rigid_estimator == Registration::L2) {
          Registration::Metric::L2 estimator;
          Registration::Metric::DifferenceRobust4D<Image<value_type>, Image<value_type>, Registration::Metric::L2>
              metric(images1, images2, estimator);
          rigid_registration.run_masked(metric, rigid, images1, images2, im1_mask, im2_mask);
        } else if (rigid_estimator == Registration::LP) {
          Registration::Metric::LP estimator;
          Registration::Metric::DifferenceRobust4D<Image<value_type>, Image<value_type>, Registration::Metric::LP>
              metric(images1, images2, estimator);
          rigid_registration.run_masked(metric, rigid, images1, images2, im1_mask, im2_mask);
        } else
          throw Exception("FIXME: estimator selection");
      } else
        throw Exception("FIXME: metric selection");
    } else { // 3D
      if (rigid_metric == Registration::NCC) {
        Registration::Metric::LocalCrossCorrelation metric;
        std::vector<size_t> extent(3, 3);
        rigid_registration.set_extent(extent);
        rigid_registration.run_masked(metric, rigid, images1, images2, im1_mask, im2_mask);
      } else if (rigid_metric == Registration::Diff) {
        if (rigid_estimator == Registration::None) {
          Registration::Metric::MeanSquared metric;
          rigid_registration.run_masked(metric, rigid, images1, images2, im1_mask, im2_mask);
        } else if (rigid_estimator == Registration::L1) {
          Registration::Metric::L1 estimator;
          Registration::Metric::DifferenceRobust<Registration::Metric::L1> metric(estimator);
          rigid_registration.run_masked(metric, rigid, images1, images2, im1_mask, im2_mask);
        } else if (rigid_estimator == Registration::L2) {
          Registration::Metric::L2 estimator;
          Registration::Metric::DifferenceRobust<Registration::Metric::L2> metric(estimator);
          rigid_registration.run_masked(metric, rigid, images1, images2, im1_mask, im2_mask);
        } else if (rigid_estimator == Registration::LP) {
          Registration::Metric::LP estimator;
          Registration::Metric::DifferenceRobust<Registration::Metric::LP> metric(estimator);
          rigid_registration.run_masked(metric, rigid, images1, images2, im1_mask, im2_mask);
        } else
          throw Exception("FIXME: estimator selection");
      } else
        throw Exception("FIXME: metric selection");
    }

    if (rigid_1tomid_filepath.has_value())
      File::Matrix::save_transform(rigid.get_transform_half(), rigid.get_centre(), rigid_1tomid_filepath.value());

    if (rigid_2tomid_filepath.has_value())
      File::Matrix::save_transform(
          rigid.get_transform_half_inverse(), rigid.get_centre(), rigid_2tomid_filepath.value());

    if (rigid_filepath.has_value())
      File::Matrix::save_transform(rigid.get_transform(), rigid.get_centre(), rigid_filepath.value());
  }

  // ****** RUN AFFINE REGISTRATION *******
  if (do_affine) {
    CONSOLE("running affine registration");

    if (do_rigid) {
      affine.set_centre(rigid.get_centre());
      affine.set_transform(rigid.get_transform());
      affine_registration.set_init_translation_type(Registration::Transform::Init::none);
    }

    if (images2.ndim() == 4) {
      if (do_reorientation)
        affine_registration.set_directions(directions_cartesian);
      // if (affine_metric == Registration::NCC) // TODO
      if (affine_metric == Registration::Diff) {
        if (affine_estimator == Registration::None) {
          Registration::Metric::MeanSquared4D<Image<value_type>, Image<value_type>> metric;
          affine_registration.run_masked(metric, affine, images1, images2, im1_mask, im2_mask);
        } else if (affine_estimator == Registration::L1) {
          Registration::Metric::L1 estimator;
          Registration::Metric::DifferenceRobust4D<Image<value_type>, Image<value_type>, Registration::Metric::L1>
              metric(images1, images2, estimator);
          affine_registration.run_masked(metric, affine, images1, images2, im1_mask, im2_mask);
        } else if (affine_estimator == Registration::L2) {
          Registration::Metric::L2 estimator;
          Registration::Metric::DifferenceRobust4D<Image<value_type>, Image<value_type>, Registration::Metric::L2>
              metric(images1, images2, estimator);
          affine_registration.run_masked(metric, affine, images1, images2, im1_mask, im2_mask);
        } else if (affine_estimator == Registration::LP) {
          Registration::Metric::LP estimator;
          Registration::Metric::DifferenceRobust4D<Image<value_type>, Image<value_type>, Registration::Metric::LP>
              metric(images1, images2, estimator);
          affine_registration.run_masked(metric, affine, images1, images2, im1_mask, im2_mask);
        } else
          throw Exception("FIXME: estimator selection");
      } else
        throw Exception("FIXME: metric selection");
    } else { // 3D
      if (affine_metric == Registration::NCC) {
        Registration::Metric::LocalCrossCorrelation metric;
        std::vector<size_t> extent(3, 3);
        affine_registration.set_extent(extent);
        affine_registration.run_masked(metric, affine, images1, images2, im1_mask, im2_mask);
      } else if (affine_metric == Registration::Diff) {
        if (affine_estimator == Registration::None) {
          Registration::Metric::MeanSquared metric;
          affine_registration.run_masked(metric, affine, images1, images2, im1_mask, im2_mask);
        } else if (affine_estimator == Registration::L1) {
          Registration::Metric::L1 estimator;
          Registration::Metric::DifferenceRobust<Registration::Metric::L1> metric(estimator);
          affine_registration.run_masked(metric, affine, images1, images2, im1_mask, im2_mask);
        } else if (affine_estimator == Registration::L2) {
          Registration::Metric::L2 estimator;
          Registration::Metric::DifferenceRobust<Registration::Metric::L2> metric(estimator);
          affine_registration.run_masked(metric, affine, images1, images2, im1_mask, im2_mask);
        } else if (affine_estimator == Registration::LP) {
          Registration::Metric::LP estimator;
          Registration::Metric::DifferenceRobust<Registration::Metric::LP> metric(estimator);
          affine_registration.run_masked(metric, affine, images1, images2, im1_mask, im2_mask);
        } else
          throw Exception("FIXME: estimator selection");
      } else
        throw Exception("FIXME: metric selection");
    }
    if (affine_1tomid_filepath.has_value())
      File::Matrix::save_transform(affine.get_transform_half(), affine.get_centre(), affine_1tomid_filepath.value());

    if (affine_2tomid_filepath.has_value())
      File::Matrix::save_transform(
          affine.get_transform_half_inverse(), affine.get_centre(), affine_2tomid_filepath.value());

    if (affine_filepath.has_value())
      File::Matrix::save_transform(affine.get_transform(), affine.get_centre(), affine_filepath.value());
  }

  // ****** RUN NON-LINEAR REGISTRATION *******
  if (do_nonlinear) {
    CONSOLE("running non-linear registration");

    if (do_reorientation)
      nl_registration.set_aPSF_directions(directions_cartesian);

    if (do_affine || init_affine_matrix_set) {
      nl_registration.run(affine, images1, images2, im1_mask, im2_mask);
    } else if (do_rigid || init_rigid_matrix_set) {
      nl_registration.run(rigid, images1, images2, im1_mask, im2_mask);
    } else {
      Registration::Transform::Affine identity_transform;
      nl_registration.run(identity_transform, images1, images2, im1_mask, im2_mask);
    }
    if (warp_full_path.has_value()) {
      // TODO add affine parameters to comments too?
      Header output_header = nl_registration.get_output_warps_header();
      nl_registration.write_params_to_header(output_header);
      nl_registration.write_linear_to_header(output_header);
      output_header.datatype() = DataType::from_command_line(DataType::Float32);
      auto output_warps = Image<float>::create(warp_full_path.value(), output_header);
      nl_registration.get_output_warps(output_warps);
    }

    if (warp1_filepath.has_value()) {
      Header output_header(images2);
      output_header.ndim() = 4;
      output_header.size(3) = 3;
      nl_registration.write_params_to_header(output_header);
      output_header.datatype() = DataType::from_command_line(DataType::Float32);
      auto warp1 = Image<default_type>::create(warp1_filepath.value(), output_header, DirectIO(3));
      Registration::Warp::compute_full_deformation(nl_registration.get_im2_to_mid_linear().inverse(),
                                                   *(nl_registration.get_mid_to_im2()),
                                                   *(nl_registration.get_im1_to_mid()),
                                                   nl_registration.get_im1_to_mid_linear(),
                                                   warp1);
    }

    if (warp2_filepath.has_value()) {
      Header output_header(images1);
      output_header.ndim() = 4;
      output_header.size(3) = 3;
      nl_registration.write_params_to_header(output_header);
      output_header.datatype() = DataType::from_command_line(DataType::Float32);
      auto warp2 = Image<default_type>::create(warp2_filepath.value(), output_header, DirectIO(3));
      Registration::Warp::compute_full_deformation(nl_registration.get_im1_to_mid_linear().inverse(),
                                                   *(nl_registration.get_mid_to_im1()),
                                                   *(nl_registration.get_im2_to_mid()),
                                                   nl_registration.get_im2_to_mid_linear(),
                                                   warp2);
    }
  }

  if (!im1_transformed_paths.empty()) {
    CONSOLE("Writing input images1 transformed to space of images2...");

    Image<default_type> deform_field;
    if (do_nonlinear) {
      Header deform_header(input2[0]);
      deform_header.ndim() = 4;
      deform_header.size(3) = 3;
      deform_field = Image<default_type>::scratch(deform_header);
      Registration::Warp::compute_full_deformation(nl_registration.get_im2_to_mid_linear().inverse(),
                                                   *(nl_registration.get_mid_to_im2()),
                                                   *(nl_registration.get_im1_to_mid()),
                                                   nl_registration.get_im1_to_mid_linear(),
                                                   deform_field);
    }

    for (size_t idx = 0; idx < im1_transformed_paths.size(); idx++) {
      CONSOLE("... " + im1_transformed_paths[idx].string());
      {
        // LogLevelLatch log_level (0);
        Image<value_type> im1_image = Image<value_type>::open(input1[idx].path());

        Header transformed_header(input2[idx]);
        transformed_header.datatype() = DataType::from_command_line(DataType::Float32);
        Image<value_type> im1_transformed = Image<value_type>::create(im1_transformed_paths[idx], transformed_header);

        const size_t nvols = im1_image.ndim() == 3 ? 1 : im1_image.size(3);
        const bool reorient_output = !reorientation_forbidden && (nvols > 1) && SH::NforL(SH::LforN(nvols)) == nvols;

        if (do_nonlinear) {
          Filter::warp<Interp::Cubic>(im1_image, im1_transformed, deform_field, out_of_bounds_value);
          if (reorient_output)
            Registration::Transform::reorient_warp(
                "reorienting FODs",
                im1_transformed,
                deform_field,
                Math::Sphere::spherical2cartesian(DWI::Directions::electrostatic_repulsion_300()).transpose());
        } else if (do_affine) {
          Filter::reslice<Interp::Cubic>(
              im1_image, im1_transformed, affine.get_transform(), Adapter::AutoOverSample, out_of_bounds_value);
          if (reorient_output)
            Registration::Transform::reorient(
                "reorienting FODs",
                im1_transformed,
                im1_transformed,
                affine.get_transform(),
                Math::Sphere::spherical2cartesian(DWI::Directions::electrostatic_repulsion_300()).transpose());
        } else { // rigid
          Filter::reslice<Interp::Cubic>(
              im1_image, im1_transformed, rigid.get_transform(), Adapter::AutoOverSample, out_of_bounds_value);
          if (reorient_output)
            Registration::Transform::reorient(
                "reorienting FODs",
                im1_transformed,
                im1_transformed,
                rigid.get_transform(),
                Math::Sphere::spherical2cartesian(DWI::Directions::electrostatic_repulsion_300()).transpose());
        }
      }
    }
  }

  if (!input1_midway_transformed_paths.empty() and !input2_midway_transformed_paths.empty()) {
    Header midway_header;
    Image<default_type> im1_deform_field, im2_deform_field;

    if (do_nonlinear)
      midway_header = Header(*nl_registration.get_im1_to_mid());
    else if (do_affine)
      midway_header = compute_minimum_average_header(
          input1[0], input2[0], affine.get_transform_half_inverse(), affine.get_transform_half());
    else // rigid
      midway_header = compute_minimum_average_header(
          input1[0], input2[0], rigid.get_transform_half_inverse(), rigid.get_transform_half());
    midway_header.datatype() = DataType::from_command_line(DataType::Float32);

    // process input1 then input2 to reduce memory consumption
    CONSOLE("Writing input1 transformed to midway...");
    if (do_nonlinear) {
      im1_deform_field = Image<default_type>::scratch(*(nl_registration.get_im1_to_mid()));
      Registration::Warp::compose_linear_deformation(
          nl_registration.get_im1_to_mid_linear(), *(nl_registration.get_im1_to_mid()), im1_deform_field);
    }

    for (size_t idx = 0; idx < input1_midway_transformed_paths.size(); idx++) {
      CONSOLE("... " + input1_midway_transformed_paths[idx].string());
      {
        // LogLevelLatch log_level (0);
        Image<value_type> im1_image = Image<value_type>::open(input1[idx].path());
        midway_header.ndim() = im1_image.ndim();
        if (midway_header.ndim() == 4)
          midway_header.size(3) = im1_image.size(3);

        const size_t nvols = im1_image.ndim() == 3 ? 1 : im1_image.size(3);
        const bool reorient_output = !reorientation_forbidden && (nvols > 1) && SH::NforL(SH::LforN(nvols)) == nvols;

        if (do_nonlinear) {
          auto im1_midway = Image<default_type>::create(input1_midway_transformed_paths[idx], midway_header);
          Filter::warp<Interp::Cubic>(im1_image, im1_midway, im1_deform_field, out_of_bounds_value);
          if (reorient_output)
            Registration::Transform::reorient_warp(
                "reorienting ODFs",
                im1_midway,
                im1_deform_field,
                Math::Sphere::spherical2cartesian(DWI::Directions::electrostatic_repulsion_300()).transpose());
        } else if (do_affine) {
          auto im1_midway = Image<default_type>::create(input1_midway_transformed_paths[idx], midway_header);
          Filter::reslice<Interp::Cubic>(
              im1_image, im1_midway, affine.get_transform_half(), Adapter::AutoOverSample, out_of_bounds_value);
          if (reorient_output)
            Registration::Transform::reorient(
                "reorienting ODFs",
                im1_midway,
                im1_midway,
                affine.get_transform_half(),
                Math::Sphere::spherical2cartesian(DWI::Directions::electrostatic_repulsion_300()).transpose());
        } else { // rigid
          auto im1_midway = Image<default_type>::create(input1_midway_transformed_paths[idx], midway_header);
          Filter::reslice<Interp::Cubic>(
              im1_image, im1_midway, rigid.get_transform_half(), Adapter::AutoOverSample, out_of_bounds_value);
          if (reorient_output)
            Registration::Transform::reorient(
                "reorienting ODFs",
                im1_midway,
                im1_midway,
                rigid.get_transform_half(),
                Math::Sphere::spherical2cartesian(DWI::Directions::electrostatic_repulsion_300()).transpose());
        }
      }
    }

    CONSOLE("Writing input2 transformed to midway...");
    if (do_nonlinear) {
      im2_deform_field = Image<default_type>::scratch(*(nl_registration.get_im2_to_mid()));
      Registration::Warp::compose_linear_deformation(
          nl_registration.get_im2_to_mid_linear(), *(nl_registration.get_im2_to_mid()), im2_deform_field);
    }

    for (size_t idx = 0; idx < input2_midway_transformed_paths.size(); idx++) {
      CONSOLE("... " + input2_midway_transformed_paths[idx].string());
      {
        // LogLevelLatch log_level (0);
        Image<value_type> im2_image = Image<value_type>::open(input2[idx].path());
        midway_header.ndim() = im2_image.ndim();
        if (midway_header.ndim() == 4)
          midway_header.size(3) = im2_image.size(3);

        const size_t nvols = im2_image.ndim() == 3 ? 1 : im2_image.size(3);
        const bool reorient_output = !reorientation_forbidden && (nvols > 1) && Math::SH::feasible_N(nvols);

        if (do_nonlinear) {
          auto im2_midway = Image<default_type>::create(input2_midway_transformed_paths[idx], midway_header);
          Filter::warp<Interp::Cubic>(im2_image, im2_midway, im2_deform_field, out_of_bounds_value);
          if (reorient_output)
            Registration::Transform::reorient_warp(
                "reorienting ODFs",
                im2_midway,
                im2_deform_field,
                Math::Sphere::spherical2cartesian(DWI::Directions::electrostatic_repulsion_300()).transpose());
        } else if (do_affine) {
          auto im2_midway = Image<default_type>::create(input2_midway_transformed_paths[idx], midway_header);
          Filter::reslice<Interp::Cubic>(
              im2_image, im2_midway, affine.get_transform_half_inverse(), Adapter::AutoOverSample, out_of_bounds_value);
          if (reorient_output)
            Registration::Transform::reorient(
                "reorienting ODFs",
                im2_midway,
                im2_midway,
                affine.get_transform_half_inverse(),
                Math::Sphere::spherical2cartesian(DWI::Directions::electrostatic_repulsion_300()).transpose());
        } else { // rigid
          auto im2_midway = Image<default_type>::create(input2_midway_transformed_paths[idx], midway_header);
          Filter::reslice<Interp::Cubic>(
              im2_image, im2_midway, rigid.get_transform_half_inverse(), Adapter::AutoOverSample, out_of_bounds_value);
          if (reorient_output)
            Registration::Transform::reorient(
                "reorienting ODFs",
                im2_midway,
                im2_midway,
                rigid.get_transform_half_inverse(),
                Math::Sphere::spherical2cartesian(DWI::Directions::electrostatic_repulsion_300()).transpose());
        }
      }
    }
  }

  if (!get_options("affine_log").empty() or !get_options("rigid_log").empty())
    linear_logstream.close();
}
