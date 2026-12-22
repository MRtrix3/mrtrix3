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

#include <limits>

#include "app.h"
#include "progressbar.h"
#include "header.h"
#include "raw.h"
#include "image_io/variable_scaling.h"

namespace MR
{
  namespace ImageIO
  {

    namespace {
      template <typename ValueType>
        void rescale (float32* to, const uint8_t* from, const size_t count, const bool is_big_endian, const float offset, const float scale)
        {
          for (size_t i = 0; i < count; i++)
            to[i] = offset + scale * Raw::fetch<ValueType> (from, i, is_big_endian);
        }
    }



    void VariableScaling::load (const Header& header, size_t)
    {
      if (files.empty())
        throw Exception ("no files specified in header for image \"" + header.name() + "\"");

      assert (header.datatype().is_floating_point() && header.datatype().bits() == 32 && header.datatype().is_byte_order_native());
      assert (files.size() == scale_factors.size());
      assert (header.intensity_offset() == 0 && header.intensity_scale() == 1.0);

      size_t voxels_per_segment = segsize / files.size();

      const size_t bytes_per_voxel = stored_datatype.bytes();
      const bool is_big_endian = stored_datatype.is_big_endian();
      void (*rescale_func) (float32*, const uint8_t*, const size_t, const bool, const float, const float) = nullptr;
      switch (stored_datatype() & DataType::Type) {
        case DataType::UInt8:  rescale_func = stored_datatype.is_signed() ? rescale<int8_t>  : rescale<uint8_t>;  break;
        case DataType::UInt16: rescale_func = stored_datatype.is_signed() ? rescale<int16_t> : rescale<uint16_t>; break;
        default: throw Exception ("unsupported data type for variable-scaling image \"" + header.name() + "\"");
      }

      DEBUG ("loading variable-scaling DICOM image \"" + header.name() + "\"...");
      addresses.resize (1);
      addresses[0].reset (new uint8_t [segsize * sizeof(float32)]);
      if (!addresses[0])
        throw Exception ("failed to allocate memory for image \"" + header.name() + "\"");

      ProgressBar progress ("rescaling DICOM images", files.size());
      float32* data = reinterpret_cast<float32*> (addresses[0].get());
      for (size_t n = 0; n < files.size(); n++) {
        const float offset = scale_factors[n].offset;
        const float scale = scale_factors[n].scale;
        File::MMap file (files[n], false, false, bytes_per_voxel * voxels_per_segment);
        rescale_func (data, file.address(), voxels_per_segment, is_big_endian, offset, scale);

        data += voxels_per_segment;
        ++progress;
      }

    }

  }
}


