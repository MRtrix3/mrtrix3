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

#include <Eigen/Geometry>
#include <unsupported/Eigen/MatrixFunctions>
#include <algorithm>
#include <array>
#include <random>
#include "command.h"
#include "math/math.h"
#include "math/average_space.h"
#include "image.h"
#include "file/nifti_utils.h"
#include "transform.h"
#include "file/key_value.h"


using namespace MR;
using namespace App;

const char* operations[] = {
  "invert",
  "half",
  "rigid",
  "header",
  "average",
  "interpolate",
  "decompose",
  "align_vertices_rigid",
  "align_vertices_rigid_scale",
  NULL
};

void usage ()
{
  AUTHOR = "Max Pietsch (maximilian.pietsch@kcl.ac.uk)";

  SYNOPSIS = "Perform calculations on linear transformation matrices";

  ARGUMENTS
  + Argument ("inputs", "the input(s) for the specified operation").allow_multiple()
  + Argument ("operation", "the operation to perform, one of: " + join(operations, ", ") + " (see description section for details).").type_choice (operations)
  + Argument ("output", "the output transformation matrix.").type_file_out ();

  OPTIONS
  + Option ("candidates", "for the header operation: "
                          "export all transformations that place the first image onto the voxel grid of the second, "
                          "with the properties of each, to a text file")
    + Argument ("path").type_file_out();

  EXAMPLES
  + Example ("Invert a transformation",
             "transformcalc matrix_in.txt invert matrix_out.txt",
             "")

  + Example ("Calculate the matrix square root of the input transformation (halfway transformation)",
             "transformcalc matrix_in.txt half matrix_out.txt",
             "")

  + Example ("Calculate the rigid component of an affine input transformation",
             "transformcalc affine_in.txt rigid rigid_out.txt",
             "")

  + Example ("Calculate the transformation matrix from an original image and an image with modified header",
             "transformcalc original.mif modified.mif header output.txt",
             "The output is the transformation that, if applied using \"mrtransform original.mif -linear output.txt result.mif\", "
             "places the original image onto exactly the voxel grid of the modified image: "
             "the same voxel positions in scanner space, with the same numbers of voxels along the spatial axes. "
             "The two images may differ in the order and direction in which their spatial axes are stored "
             "(e.g. due to file format, image strides, or the realignment of image axes upon loading), "
             "and the modified image may additionally have had its axes permuted or reversed (e.g. using mrconvert -axes); "
             "the result does not depend on any of these. "
             "The images must however have the same numbers of voxels along their spatial axes (in any order) "
             "and along any further axes. "
             "Several transformations generally satisfy this requirement, "
             "as any voxel grid coincides with its mirror images about its mid-planes; "
             "the transformation under which the image data of the two images correspond is selected. "
             "If the image data do not correspond under exactly one of these transformations "
             "(e.g. if the image data were modified, or are uniform or symmetric), "
             "a warning is issued, and the selection is based on header information only, "
             "preferring a transformation that is rigid, does not involve a reflection, "
             "and involves the smallest rotation and then the smallest translation. "
             "The chosen correspondence between image axes is recorded in the output file: "
             "for each spatial axis of the modified image, the corresponding axis of the original image (\"axes\"; "
             "as for option -axes of mrconvert, with axes ordered as reported by mrinfo), "
             "and whether that axis is reversed (\"flips\"). "
             "All compatible transformations, with their properties, can be exported using the -candidates option.")

  + Example ("Calculate the average affine matrix of a set of input matrices",
             "transformcalc input1.txt ... inputN.txt average matrix_out.txt",
             "")

  + Example ("Create interpolated transformation matrix between two inputs",
             "transformcalc input1.txt input2.txt interpolate matrix_out.txt",
             "Based on matrix decomposition with linear interpolation of "
             "translation, rotation and stretch described in: "
             "Shoemake, K., Hill, M., & Duff, T. (1992). Matrix Animation and Polar Decomposition. "
             "Matrix, 92, 258-264. doi:10.1.1.56.1336")

  + Example ("Decompose transformation matrix M into translation, rotation and stretch and shear (M = T * R * S)",
             "transformcalc matrix_in.txt decompose matrixes_out.txt",
             "The output is a key-value text file containing: "
             "scaling: vector of 3 scaling factors in x, y, z direction; "
             "shear: list of shear factors for xy, xz, yz axes; "
             "angles: list of Euler angles about static x, y, z axes in radians in the range [0:pi]x[-pi:pi]x[-pi:pi]; "
             "angle_axis: angle in radians and rotation axis; "
             "translation : translation vector along x, y, z axes in mm; "
             "R: composed roation matrix (R = rot_x * rot_y * rot_z); "
             "S: composed scaling and shear matrix")

  + Example ("Calculate transformation that aligns two images based on sets of corresponding landmarks",
             "transformcalc input moving.txt fixed.txt align_vertices_rigid rigid.txt",
             "Similary, 'align_vertices_rigid_scale' produces an affine matrix (rigid and global scale). "
             "Vertex coordinates are in scanner space, corresponding vertices must be stored in the same row "
             "of moving.txt and fixed.txt. Requires 3 or more vertices in each file. "
             "Algorithm: Kabsch 'A solution for the best rotation to relate two sets of vectors' DOI:10.1107/S0567739476001873");

}

// For the header operation:
//   one correspondence between the voxel grids of two images,
//   i.e. a signed permutation of the spatial axes under which the two grids coincide in scanner space
class GridCorrespondence { MEMALIGN(GridCorrespondence)
  public:
    // Spatial axis j of the second image corresponds to spatial axis axes[j] of the first image,
    //   traversed in the opposite direction if flips[j]
    std::array<size_t, 3> axes;
    std::array<bool, 3> flips;
    // Transformation that, applied to the header of the first image, places it onto the voxel grid of the second
    transform_type transform;
    default_type determinant, rotation, translation;
    bool rigid, data_match;

    // Plausibility based on header information only:
    //   rigid before non-rigid, no reflection before reflection, then smallest rotation, then smallest translation
    bool more_plausible (const GridCorrespondence& that) const {
      if (rigid != that.rigid)
        return rigid;
      if ((determinant > 0.0) != (that.determinant > 0.0))
        return determinant > 0.0;
      if (abs (rotation - that.rotation) > rotation_tolerance)
        return rotation < that.rotation;
      return translation < that.translation;
    }
    bool equally_plausible (const GridCorrespondence& that) const {
      return rigid == that.rigid && (determinant > 0.0) == (that.determinant > 0.0)
          && abs (rotation - that.rotation) <= rotation_tolerance;
    }

    std::string axes_string() const {
      return str(axes[0]) + "," + str(axes[1]) + "," + str(axes[2]);
    }
    std::string flips_string() const {
      return str(int(flips[0])) + "," + str(int(flips[1])) + "," + str(int(flips[2]));
    }

    static constexpr default_type rotation_tolerance = 1e-6;
};
constexpr default_type GridCorrespondence::rotation_tolerance;



// All correspondences under which the voxel grids of two images coincide
vector<GridCorrespondence> grid_correspondences (const Header& first, const Header& second)
{
  vector<GridCorrespondence> result;
  if (first.ndim() != second.ndim())
    return result;
  for (size_t axis = 3; axis < first.ndim(); ++axis) {
    if (first.size (axis) != second.size (axis))
      return result;
  }
  const transform_type first_voxel2scanner = Transform (first).voxel2scanner;
  const transform_type second_scanner2voxel = Transform (second).scanner2voxel;
  std::array<size_t, 3> axes ({0, 1, 2});
  do {
    if (first.size (axes[0]) != second.size (0) || first.size (axes[1]) != second.size (1) || first.size (axes[2]) != second.size (2))
      continue;
    for (size_t flip_bits = 0; flip_bits != 8; ++flip_bits) {
      GridCorrespondence C;
      C.axes = axes;
      // Map from voxel indices of the second image to voxel indices of the first image
      transform_type second2first;
      second2first.matrix().setZero();
      for (size_t axis = 0; axis != 3; ++axis) {
        C.flips[axis] = flip_bits & (1u << axis);
        second2first (axes[axis], axis) = C.flips[axis] ? -1.0 : 1.0;
        second2first (axes[axis], 3) = C.flips[axis] ? default_type (second.size (axis) - 1) : 0.0;
      }
      C.transform = first_voxel2scanner * second2first * second_scanner2voxel;
      const Eigen::Matrix3d M = C.transform.linear();
      C.determinant = M.determinant();
      Eigen::JacobiSVD<Eigen::Matrix3d> svd (M, Eigen::ComputeFullU | Eigen::ComputeFullV);
      C.rigid = (svd.singularValues().array() - 1.0).abs().maxCoeff() < 1e-3;
      // Rotational component, excluding any reflection
      Eigen::Matrix3d R = svd.matrixU() * svd.matrixV().transpose();
      if (R.determinant() < 0.0)
        R = -R;
      C.rotation = std::acos (std::max (-1.0, std::min (1.0, 0.5 * (R.trace() - 1.0))));
      C.translation = C.transform.translation().norm();
      C.data_match = false;
      result.push_back (C);
    }
  } while (std::next_permutation (axes.begin(), axes.end()));
  return result;
}



// Determine, for each correspondence, whether the image data of the two images are equal under it,
//   at all voxels or at a fixed pseudo-random sample of voxels
void match_image_data (Header& first, Header& second, vector<GridCorrespondence>& candidates)
{
  auto in_first = first.get_image<cdouble>();
  auto in_second = second.get_image<cdouble>();
  size_t num_voxels = 1;
  for (size_t axis = 0; axis != second.ndim(); ++axis)
    num_voxels *= second.size (axis);
  const size_t max_samples = 10000;
  const size_t num_samples = std::min (num_voxels, max_samples);
  std::mt19937 rng (1);
  std::uniform_int_distribution<size_t> uniform (0, num_voxels - 1);
  vector<size_t> samples (num_samples);
  for (size_t n = 0; n != num_samples; ++n)
    samples[n] = num_voxels <= max_samples ? n : uniform (rng);

  auto equal = [] (const default_type a, const default_type b) {
    if (std::isnan (a) || std::isnan (b))
      return std::isnan (a) && std::isnan (b);
    return a == b || abs (a - b) <= 1e-6 * std::max (abs (a), abs (b));
  };

  for (auto& C : candidates) {
    C.data_match = true;
    for (const auto sample : samples) {
      size_t remainder = sample;
      for (size_t axis = 0; axis != second.ndim(); ++axis) {
        const ssize_t index = remainder % second.size (axis);
        remainder /= second.size (axis);
        in_second.index (axis) = index;
        if (axis < 3)
          in_first.index (C.axes[axis]) = C.flips[axis] ? second.size (axis) - 1 - index : index;
        else
          in_first.index (axis) = index;
      }
      const cdouble a = in_first.value(), b = in_second.value();
      if (!equal (a.real(), b.real()) || !equal (a.imag(), b.imag())) {
        C.data_match = false;
        break;
      }
    }
  }
}



// Write all correspondences, with their properties, to a text file
void save_grid_correspondences (const vector<GridCorrespondence>& candidates, const std::string& path)
{
  File::OFStream out (path);
  out << "# " << App::command_history_string << "\n";
  Eigen::IOFormat fmt (Eigen::FullPrecision, Eigen::DontAlignCols, " ", "\n", "", "", "", "\n");
  for (size_t n = 0; n != candidates.size(); ++n) {
    const auto& C = candidates[n];
    out << "# candidate " << n+1 << " of " << candidates.size() << (n ? "" : " (selected)") << ": "
        << "axes: " << C.axes_string() << "; flips: " << C.flips_string() << "; "
        << "determinant: " << C.determinant << "; rotation (excluding any reflection): " << C.rotation * 180.0 / Math::pi << " degrees; "
        << "rigid: " << (C.rigid ? "yes" : "no") << "; image data match: " << (C.data_match ? "yes" : "no") << "\n";
    out << C.transform.matrix().format (fmt) << "0 0 0 1\n";
  }
}

template <typename T> int sgn(T val) {
    return (T(0) < val) - (val < T(0));
}

transform_type align_corresponding_vertices (const Eigen::MatrixXd &src_vertices, const Eigen::MatrixXd &trg_vertices, bool scale) {
  //  this function aligns two sets of vertices which must have corresponding vertices stored in the same row
  //
  //  scale == false --> Kabsch
  //  minimise (src_vertices.row(i) - M * trg_vertices.row(i) + t).squaredNorm();
  //
  //  scale == true
  //  nonrigid version of Kabsch algorithm that also includes scale (not shear)
  //
  assert(src_vertices.rows() == trg_vertices.rows());
  const size_t n = trg_vertices.rows();
  if (n < 3)
    throw Exception ("vertex alignment requires at least 3 points");

  assert(src_vertices.cols() == trg_vertices.cols());
  assert(src_vertices.cols() == 3 && "align_corresponding_vertices implemented only for 3D data");

  Eigen::VectorXd trg_centre = trg_vertices.colwise().mean();
  Eigen::VectorXd src_centre = src_vertices.colwise().mean();
  Eigen::MatrixXd trg_centred = trg_vertices.rowwise() - trg_centre.transpose();
  Eigen::MatrixXd src_centred = src_vertices.rowwise() - src_centre.transpose();
  Eigen::MatrixXd cov = (src_centred.adjoint() * trg_centred) / default_type (n - 1);

  Eigen::JacobiSVD<Eigen::Matrix3d> svd (cov, Eigen::ComputeFullU | Eigen::ComputeFullV);

  // rotation matrix
  Eigen::Matrix3d R = svd.matrixV() * svd.matrixU().transpose();

  // calculate determinant of V*U^T to disambiguate rotation sign
  default_type f_det = R.determinant();
  Eigen::Vector3d e(1, 1, (f_det < 0)? -1 : 1);

  // recompute the rotation if the determinant was negative
  if (f_det < 0)
    R.noalias() = svd.matrixV() * e.asDiagonal() * svd.matrixU().transpose();

  // renormalize the rotation, R needs to be Matrix3d
  R = Eigen::Quaterniond(R).normalized().toRotationMatrix();

  if (scale) {
    default_type fsq_t = 0.0;
    default_type fsq_s = 0.0;
    for (size_t i = 0; i < n; ++ i) {
      fsq_t += trg_centred.row(i).squaredNorm();
      fsq_s += src_centred.row(i).squaredNorm();
    }
    // calculate and apply the scale
    default_type fscale = sqrt(fsq_t / fsq_s); // Umeyama: svd.singularValues().dot(e) / fsq;
    DEBUG("scaling: "+str(fscale));
    R *= fscale;
  }

  transform_type T1 = transform_type::Identity();
  transform_type T2 = transform_type::Identity();
  transform_type T3 = transform_type::Identity();
  T1.translation() = trg_centre;
  T2.linear() = R;
  T3.translation() = -src_centre;
  return T1 * T2 * T3;
}

void run ()
{
  const size_t num_inputs = argument.size() - 2;
  const int op = argument[num_inputs];
  const std::string& output_path = argument.back();
  if (op != 3 && get_options ("candidates").size())
    throw Exception ("option -candidates applies only to the header operation");

  switch (op) {
    case 0: { // invert
      if (num_inputs != 1)
        throw Exception ("invert requires 1 input");
      transform_type input = load_transform (argument[0]);
      save_transform (input.inverse(), output_path);
      break;
    }
    case 1: { // half
      if (num_inputs != 1)
        throw Exception ("half requires 1 input");
      Eigen::Transform<default_type, 3, Eigen::Projective> input = load_transform (argument[0]);
      transform_type output;
      Eigen::Matrix<default_type, 4, 4> half = input.matrix().sqrt();
      output.matrix() = half.topLeftCorner(3,4);
      save_transform (output, output_path);
      break;
    }
    case 2: { // rigid
      if (num_inputs != 1)
        throw Exception ("rigid requires 1 input");
      transform_type input = load_transform (argument[0]);
      transform_type output (input);
      output.linear() = input.rotation();
      save_transform (output, output_path);
      break;
    }
    case 3: { // header
      if (num_inputs != 2)
        throw Exception ("header requires 2 inputs");
      // The sought transformation places the first image onto exactly the voxel grid of the second;
      //   since the voxel grids are compared as sets of positions in scanner space,
      //   the result does not depend on how either image indexes its voxels
      //   (strides, file format, realignment of image axes upon loading)
      Header first_header = Header::open (argument[0]);
      Header second_header = Header::open (argument[1]);
      if (first_header.ndim() < 3 || second_header.ndim() < 3)
        throw Exception ("header operation requires images with at least three dimensions");
      vector<GridCorrespondence> candidates = grid_correspondences (first_header, second_header);
      if (candidates.empty())
        throw Exception ("Images \"" + first_header.name() + "\" and \"" + second_header.name() + "\" "
                         "do not have the same numbers of voxels along their spatial axes (in any order) and along any further axes; "
                         "no transformation can place one image onto the voxel grid of the other");
      // Each voxel grid coincides with its mirror images about its mid-planes (and, where image sizes are equal,
      //   with versions with exchanged axes); the image data identify the correspondence that is actually present
      match_image_data (first_header, second_header, candidates);
      std::sort (candidates.begin(), candidates.end(), [] (const GridCorrespondence& a, const GridCorrespondence& b) {
        if (a.data_match != b.data_match)
          return a.data_match;
        return a.more_plausible (b);
      });
      const size_t num_matches = std::count_if (candidates.begin(), candidates.end(),
                                                [] (const GridCorrespondence& C) { return C.data_match; });
      const GridCorrespondence& selected = candidates[0];
      if (num_matches != 1) {
        const std::string criteria = "transformation selected by preferring one that is rigid, then one that does not involve a reflection, "
                                     "then the smallest rotation (selected: " + str(selected.rotation * 180.0 / Math::pi, 3) + " degrees), "
                                     "then the smallest translation";
        if (num_matches) {
          WARN ("Image data of \"" + first_header.name() + "\" and \"" + second_header.name() + "\" "
                "correspond under " + str(num_matches) + " different transformations between their voxel grids "
                "(e.g. due to uniform or symmetric image content); " + criteria + " among these");
        } else {
          WARN ("Image data of \"" + second_header.name() + "\" do not correspond to those of \"" + first_header.name() + "\" "
                "under any of the " + str(candidates.size()) + " transformations between their voxel grids "
                "(i.e. it is not a copy of that image with modified header); " + criteria + " among these");
        }
        const size_t pool = num_matches ? num_matches : candidates.size();
        if (pool > 1 && candidates[1].equally_plausible (selected)) {
          WARN ("Multiple transformations are equally plausible on the basis of header information "
                "(e.g. rotations by +/-90 degrees); selection on the basis of the smaller translation may be arbitrary; "
                "use option -candidates to export all compatible transformations");
        }
      }
      INFO ("Spatial axes of \"" + second_header.name() + "\" correspond to axes " + selected.axes_string()
            + " of \"" + first_header.name() + "\", reversed: " + selected.flips_string());
      KeyValues keyvals;
      keyvals["axes"] = selected.axes_string();
      keyvals["flips"] = selected.flips_string();
      save_transform (selected.transform, output_path, keyvals);
      auto opt = get_options ("candidates");
      if (opt.size())
        save_grid_correspondences (candidates, opt[0][0]);
      break;
    }
    case 4: { // average
      if (num_inputs < 2)
        throw Exception ("average requires at least 2 inputs");
      transform_type transform_out;
      Eigen::Transform<default_type, 3, Eigen::Projective> Tin;
      Eigen::MatrixXd Min;
      vector<Eigen::MatrixXd> matrices;
      for (size_t i = 0; i < num_inputs; i++) {
        DEBUG(str(argument[i]));
        Tin = load_transform (argument[i]);
        matrices.push_back(Tin.matrix());
      }

      Eigen::MatrixXd average_matrix;
      Math::matrix_average ( matrices, average_matrix);
      transform_out.matrix() = average_matrix.topLeftCorner(3,4);
      save_transform (transform_out, output_path);
      break;
    }
    case 5: { // interpolate
      if (num_inputs != 3)
        throw Exception ("interpolation requires 3 inputs");
      transform_type transform1 = load_transform (argument[0]);
      transform_type transform2 = load_transform (argument[1]);
      default_type t = parse_floats(argument[2])[0];

      transform_type transform_out;

      if (t < 0.0 || t > 1.0)
        throw Exception ("t has to be in the interval [0,1]");

      Eigen::MatrixXd M1 = transform1.linear();
      Eigen::MatrixXd M2 = transform2.linear();
      if (sgn(M1.determinant()) != sgn(M2.determinant()))
        WARN("transformation determinants have different signs");

      Eigen::Matrix3d R1 = transform1.rotation();
      Eigen::Matrix3d R2 = transform2.rotation();
      Eigen::Quaterniond Q1(R1);
      Eigen::Quaterniond Q2(R2);
      Eigen::Quaterniond Qout;

      // stretch (shear becomes roation and stretch)
      Eigen::MatrixXd S1 = R1.transpose() * M1;
      Eigen::MatrixXd S2 = R2.transpose() * M2;
      if (!M1.isApprox(R1*S1))
        WARN ("M1 matrix decomposition might have failed");
      if (!M2.isApprox(R2*S2))
        WARN ("M2 matrix decomposition might have failed");

      transform_out.translation() = ((1.0 - t) * transform1.translation() + t * transform2.translation());
      Qout = Q1.slerp(t, Q2);
      transform_out.linear() = Qout * ((1 - t) * S1 + t * S2);
      INFO("\n"+str(transform_out.matrix().format(
        Eigen::IOFormat(Eigen::FullPrecision, 0, ", ", ",\n", "[", "]", "[", "]"))));
      save_transform (transform_out, output_path);
      break;
    }
    case 6: { // decompose
      if (num_inputs != 1)
        throw Exception ("decomposition requires 1 input");
      transform_type transform = load_transform (argument[0]);

      Eigen::MatrixXd M = transform.linear();
      Eigen::Matrix3d R = transform.rotation();
      Eigen::MatrixXd S = R.transpose() * M;
      if (!M.isApprox(R*S))
        WARN ("matrix decomposition might have failed");

      // eulerAngles() deprecated in 5.0.0, but canonicalEulerAngles() absent in 3.x
#if EIGEN_MAJOR_VERSION >= 5
      Eigen::Vector3d euler_angles = R.canonicalEulerAngles(0, 1, 2);
#else
      Eigen::Vector3d euler_angles = R.eulerAngles(0, 1, 2);
#endif
      assert (R.isApprox((Eigen::AngleAxisd(euler_angles[0], Eigen::Vector3d::UnitX())
              * Eigen::AngleAxisd(euler_angles[1], Eigen::Vector3d::UnitY())
              * Eigen::AngleAxisd(euler_angles[2], Eigen::Vector3d::UnitZ())).matrix()));

      Eigen::RowVector4d angle_axis;
      {
        auto AA = Eigen::AngleAxis<default_type> (R);
        angle_axis(0) = AA.angle();
        angle_axis.block<1,3>(0,1) = AA.axis();
      }


      File::OFStream out (output_path);
      out << "# " << App::command_history_string << "\n";
      Eigen::IOFormat fmt(Eigen::FullPrecision, Eigen::DontAlignCols, " ", "\n", "", "", "", "\n");
      out << "scaling: "     << Eigen::RowVector3d(S(0,0), S(1,1), S(2,2)).format(fmt);
      out << "shear: "       << Eigen::RowVector3d(S(0,1), S(0,2), S(1,2)).format(fmt);
      out << "angles: "      << euler_angles.transpose().format(fmt);
      out << "angle_axis: "   << angle_axis.format(fmt);
      out << "translation: " << transform.translation().transpose().format(fmt);
      out << "R: " << R.row(0).format(fmt);
      out << "R: " << R.row(1).format(fmt);
      out << "R: " << R.row(2).format(fmt);
      out << "S: " << S.row(0).format(fmt);
      out << "S: " << S.row(1).format(fmt);
      out << "S: " << S.row(2).format(fmt);
      out << "jacobian_det: " << str(transform.linear().topLeftCorner<3,3>().determinant()) << "\n";

      break;
    }
    case 7: case 8: { // align_vertices_rigid and align_vertices_rigid_scale
      if (num_inputs != 2)
        throw Exception ("align_vertices_rigid requires 2 inputs");
      const Eigen::MatrixXd target_vertices = load_matrix (argument[0]);
      const Eigen::MatrixXd moving_vertices = load_matrix (argument[1]);
      const transform_type T = align_corresponding_vertices (moving_vertices, target_vertices, op==8);
      save_transform (T, output_path);
      break;
    }
    default: assert (0);
  }


}
