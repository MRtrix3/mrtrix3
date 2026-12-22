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

#ifndef __image_handler_variable_scaling_h__
#define __image_handler_variable_scaling_h__

#include "datatype.h"
#include "types.h"
#include "image_io/base.h"
#include "file/mmap.h"

namespace MR
{
  namespace ImageIO
  {

    // Loads integer data stored in segments (one per file entry) with differing
    // intensity scaling, converting to 32-bit floating-point. The data type in
    // which the segments are stored (8- or 16-bit integer, signed or unsigned,
    // either byte order) is given separately, since the header must declare the
    // floating-point type of the image as loaded.
    class VariableScaling : public Base
    { NOMEMALIGN
      public:
        VariableScaling (const Header& header, const DataType stored_datatype) :
          Base (header),
          stored_datatype (stored_datatype) { }

        VariableScaling (VariableScaling&&) noexcept = default;
        VariableScaling& operator=(VariableScaling&&) = delete;

        class ScaleFactor { NOMEMALIGN
          public:
            default_type offset, scale;
        };

        vector<ScaleFactor> scale_factors;

      protected:
        const DataType stored_datatype;

        virtual void load (const Header&, size_t);
        virtual void unload (const Header&) { }
    };

  }
}

#endif


