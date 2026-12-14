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

#include "dwi/tractography/seeding/basic.h"
#include "dwi/tractography/rng.h"
#include "dwi/tractography/mapping/voxel.h"
#include "adapter/subset.h"


namespace MR
{
  namespace DWI
  {
    namespace Tractography
    {
      namespace Seeding
      {



        namespace
        {

          // Upper bound on the number of positions drawn within a single voxel
          //   before concluding that no position within it can pass the check below
          constexpr size_t max_within_voxel_attempts = 1000;

          // Draw a random seed position within a voxel, returned in scanner space at
          //   single precision (as it will be stored as a streamline vertex in a .tck file).
          // The position is accepted only if mapping it back onto the voxel grid of the
          //   seed image as it was read from file (i.e. prior to any cropping) ascribes it
          //   to the same voxel. This uses the same arithmetic as Mapping::TrackMapperBase
          //   (i.e. tckmap): the header transform is inverted at double precision, cast to
          //   single precision and applied to the single-precision vertex, and the result
          //   is rounded to the nearest integer. Without this check, a position drawn very
          //   close to a voxel face can, through floating-point rounding, be ascribed to the
          //   adjacent voxel.
          //
          // voxel:                   voxel index within the (possibly cropped) seed image
          // voxel2scanner:           voxel-to-scanner transform of that (possibly cropped) image
          // uncropped_scanner2voxel: scanner-to-voxel transform of the image as read from file
          // crop_offset:             voxel index offset from the cropped to the uncropped image
          Eigen::Vector3f random_within_voxel (const Eigen::Vector3i& voxel,
                                               const Mask::transform_type& voxel2scanner,
                                               const Mask::transform_type& uncropped_scanner2voxel,
                                               const Eigen::Vector3i& crop_offset)
          {
            std::uniform_real_distribution<float> uniform;
            const Eigen::Vector3i target (voxel + crop_offset);
            for (size_t attempt = 0; attempt != max_within_voxel_attempts; ++attempt) {
              Eigen::Vector3f p { voxel[0]+uniform(rng)-0.5f, voxel[1]+uniform(rng)-0.5f, voxel[2]+uniform(rng)-0.5f };
              p = voxel2scanner * p;
              if (Mapping::round (Eigen::Vector3f (uncropped_scanner2voxel * p)) == target)
                return p;
            }
            throw Exception ("Unable to generate a seed point that maps back to voxel ["
                             + str(target[0]) + "," + str(target[1]) + "," + str(target[2])
                             + "] of seed image; check validity of its header transform");
          }

        }



        bool Sphere::get_seed (Eigen::Vector3f& p) const
        {
          std::uniform_real_distribution<float> uniform;
          do {
            p = { 2.0f*uniform(rng)-1.0f, 2.0f*uniform(rng)-1.0f, 2.0f*uniform(rng)-1.0f };
          } while (p.squaredNorm() > 1.0f);
          p = pos + rad*p;
          return true;
        }





        bool SeedMask::get_seed (Eigen::Vector3f& p) const
        {
         auto seed = mask;
          do {
            seed.index(0) = std::uniform_int_distribution<int>(0, mask.size(0)-1)(rng);
            seed.index(1) = std::uniform_int_distribution<int>(0, mask.size(1)-1)(rng);
            seed.index(2) = std::uniform_int_distribution<int>(0, mask.size(2)-1)(rng);
          } while (!seed.value());
          p = random_within_voxel ({ int(seed.index(0)), int(seed.index(1)), int(seed.index(2)) },
                                   *mask.voxel2scanner, *mask.uncropped_scanner2voxel, mask.crop_offset);
          return true;
        }






        bool Random_per_voxel::get_seed (Eigen::Vector3f& p) const
        {

          std::lock_guard<std::mutex> lock (mutex);

          if (expired)
            return false;

          if (mask.index(2) < 0 || ++inc == num) {
            inc = 0;

            do {
              if (++mask.index(2) == mask.size(2)) {
                mask.index(2) = 0;
                if (++mask.index(1) == mask.size(1)) {
                  mask.index(1) = 0;
                  ++mask.index(0);
                }
              }
            } while (mask.index(0) != mask.size(0) && !mask.value());

            if (mask.index(0) == mask.size(0)) {
              expired = true;
              return false;
            }
          }

          p = random_within_voxel ({ int(mask.index(0)), int(mask.index(1)), int(mask.index(2)) },
                                   *mask.voxel2scanner, *mask.uncropped_scanner2voxel, mask.crop_offset);
          return true;
        }








        bool Grid_per_voxel::get_seed (Eigen::Vector3f& p) const
        {

          std::lock_guard<std::mutex> lock (mutex);

          if (expired)
            return false;

          if (++pos[2] >= os) {
            pos[2] = 0;
            if (++pos[1] >= os) {
              pos[1] = 0;
              if (++pos[0] >= os) {
                pos[0] = 0;

                do {
                  if (++mask.index(2) == mask.size(2)) {
                    mask.index(2) = 0;
                    if (++mask.index(1) == mask.size(1)) {
                      mask.index(1) = 0;
                      ++mask.index(0);
                    }
                  }
                } while (mask.index(0) != mask.size(0) && !mask.value());
                if (mask.index(0) == mask.size(0)) {
                  expired = true;
                  return false;
                }
              }
            }
          }

          p = { mask.index(0)+offset+(pos[0]*step), mask.index(1)+offset+(pos[1]*step), mask.index(2)+offset+(pos[2]*step) };
          p = (*mask.voxel2scanner) * p;
          return true;

        }


        Rejection::Rejection (const std::string& in) :
          Base (in, "rejection sampling", MAX_TRACKING_SEED_ATTEMPTS_RANDOM),
#ifdef REJECTION_SAMPLING_USE_INTERPOLATION
          interp (in),
#endif
          max (0.0)
        {
          auto vox = Image<float>::open (in);
          if (!(vox.ndim() == 3 || (vox.ndim() == 4 && vox.size(3) == 1)))
            throw Exception ("Seed image must be a 3D image");
          vector<size_t> bottom (3, std::numeric_limits<size_t>::max());
          vector<size_t> top    (3, 0);

          for (auto i = Loop (0,3) (vox); i; ++i) {
            const float value = vox.value();
            if (value) {
              if (value < 0.0)
                throw Exception ("Cannot have negative values in an image used for rejection sampling!");
              max = std::max (max, value);
              volume += value;
              if (size_t(vox.index(0)) < bottom[0]) bottom[0] = vox.index(0);
              if (size_t(vox.index(0)) > top[0])    top[0]    = vox.index(0);
              if (size_t(vox.index(1)) < bottom[1]) bottom[1] = vox.index(1);
              if (size_t(vox.index(1)) > top[1])    top[1]    = vox.index(1);
              if (size_t(vox.index(2)) < bottom[2]) bottom[2] = vox.index(2);
              if (size_t(vox.index(2)) > top[2])    top[2]    = vox.index(2);
            }
          }

          if (!max)
            throw Exception ("Cannot use image " + in + " for rejection sampling - image is empty");

          if (bottom[0]) --bottom[0];
          if (bottom[1]) --bottom[1];
          if (bottom[2]) --bottom[2];

          top[0] = std::min (size_t (vox.size(0)-bottom[0]), top[0]+2-bottom[0]);
          top[1] = std::min (size_t (vox.size(1)-bottom[1]), top[1]+2-bottom[1]);
          top[2] = std::min (size_t (vox.size(2)-bottom[2]), top[2]+2-bottom[2]);

          auto sub = Adapter::make<Adapter::Subset> (vox, bottom, top);
          Header header = sub;
          header.ndim() = 3;

          auto buf = Image<float>::scratch (header);
          volume *= buf.spacing(0) * buf.spacing(1) * buf.spacing(2);

          copy (sub, buf, 0, 3);
#ifdef REJECTION_SAMPLING_USE_INTERPOLATION
          interp = Interp::Linear<Image<float>> (buf);
#else
          image = buf;
          voxel2scanner = Transform (image).voxel2scanner.cast<float>();
          uncropped_scanner2voxel = Transform (vox).scanner2voxel.cast<float>();
          crop_offset = { int(bottom[0]), int(bottom[1]), int(bottom[2]) };
#endif
        }



        bool Rejection::get_seed (Eigen::Vector3f& p) const
        {
          std::uniform_real_distribution<float> uniform;
#ifdef REJECTION_SAMPLING_USE_INTERPOLATION
          auto seed = interp;
          float selector;
          Eigen::Vector3f pos;
          do {
            pos = {
              uniform (rng) * (interp.size(0)-1),
              uniform (rng) * (interp.size(1)-1),
              uniform (rng) * (interp.size(2)-1)
            };
            seed.voxel (pos);
            selector = rng->Uniform() * max;
          } while (seed.value() < selector);
          p = interp.voxel2scanner * pos;
#else
          auto seed = image;
          float selector;
          do {
            seed.index(0) = std::uniform_int_distribution<int> (0, image.size(0)-1) (rng);
            seed.index(1) = std::uniform_int_distribution<int> (0, image.size(1)-1) (rng);
            seed.index(2) = std::uniform_int_distribution<int> (0, image.size(2)-1) (rng);
            selector = uniform (rng) * max;
          } while (seed.value() < selector);
          p = random_within_voxel ({ int(seed.index(0)), int(seed.index(1)), int(seed.index(2)) },
                                   voxel2scanner, uncropped_scanner2voxel, crop_offset);
#endif
          return true;
        }




      }
    }
  }
}


