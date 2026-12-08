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

#ifndef __diff_h__
#define __diff_h__

#include <cassert>
#include <cmath>

#include "types.h"
#include "math/math.h"

namespace MR
{

  //! Functions for testing whether two data elements match within some tolerance
  /*! All functions return true if the two elements are deemed to match.
   *
   * Non-finite values are never subject to a tolerance;
   * they must instead be present identically in both elements:
   * NaN matches only NaN, +Inf only +Inf, and -Inf only -Inf.
   * A tolerance is applied only where both values are finite. */
  namespace Diff
  {



    //! test whether two scalars match exactly, with NaN matching NaN
    inline bool match_exact (const default_type a, const default_type b)
    {
      return std::isnan (a) ? std::isnan (b) : (a == b);
    }



    //! test whether two scalars match within an absolute tolerance
    inline bool match_abs (const default_type a, const default_type b, const default_type tolerance)
    {
      if (!std::isfinite (a) || !std::isfinite (b))
        return match_exact (a, b);
      return abs (a - b) <= tolerance;
    }

    //! test whether two complex values match within an absolute tolerance
    /*! If both values are finite, the tolerance applies to the modulus of their difference;
     * otherwise the real and imaginary components must each match. */
    inline bool match_abs (const cdouble& a, const cdouble& b, const default_type tolerance)
    {
      if (!std::isfinite (a.real()) || !std::isfinite (a.imag()) || !std::isfinite (b.real()) || !std::isfinite (b.imag()))
        return match_abs (a.real(), b.real(), tolerance) && match_abs (a.imag(), b.imag(), tolerance);
      return abs (a - b) <= tolerance;
    }



    //! test whether two scalars match within a fractional tolerance
    /*! The absolute difference between the two values must not exceed
     * \a tolerance multiplied by the magnitude of their mean. */
    inline bool match_frac (const default_type a, const default_type b, const default_type tolerance)
    {
      if (!std::isfinite (a) || !std::isfinite (b))
        return match_exact (a, b);
      if (a == b)
        return true;
      return abs (a - b) <= tolerance * abs (0.5 * (a + b));
    }

    //! test whether two complex values match within a fractional tolerance
    /*! If both values are finite, the modulus of their difference must not exceed
     * \a tolerance multiplied by the modulus of their mean;
     * otherwise the real and imaginary components must each match. */
    inline bool match_frac (const cdouble& a, const cdouble& b, const default_type tolerance)
    {
      if (!std::isfinite (a.real()) || !std::isfinite (a.imag()) || !std::isfinite (b.real()) || !std::isfinite (b.imag()))
        return match_frac (a.real(), b.real(), tolerance) && match_frac (a.imag(), b.imag(), tolerance);
      if (a == b)
        return true;
      return abs (a - b) <= tolerance * abs (0.5 * (a + b));
    }



    //! test whether two positions match within a Euclidean distance
    /*! If any component of either position is non-finite,
     * corresponding components must instead each match within \a tolerance
     * (with non-finite values requiring an exact match). */
    template <class VectorType1, class VectorType2>
    inline bool match_position (const Eigen::MatrixBase<VectorType1>& a, const Eigen::MatrixBase<VectorType2>& b, const default_type tolerance)
    {
      assert (a.size() == b.size());
      // Finite only if every component of both positions is finite
      const default_type sq_distance = (a.template cast<default_type>() - b.template cast<default_type>()).squaredNorm();
      if (std::isfinite (sq_distance))
        return sq_distance <= Math::pow2 (tolerance);
      for (ssize_t i = 0; i != a.size(); ++i) {
        if (!match_abs (default_type (a[i]), default_type (b[i]), tolerance))
          return false;
      }
      return true;
    }



    //! whether a direction and its negation are to be considered equivalent
    enum class direction_symmetry_t { NONE, ANTIPODAL };

    //! whether the magnitudes of vectors encoding directions are to be compared
    /*! IGNORE where vectors are expected to be of unit norm, or where norm carries no meaning;
     *  MATCH where the norm encodes a quantity (e.g. peak amplitude). */
    enum class vector_magnitude_t { IGNORE, MATCH };

    //! test whether two direction vectors match
    /*! - If any component of either vector is non-finite,
     *    the vector does not encode a direction;
     *    the two vectors must then match exactly component-wise
     *    (with NaN matching NaN).
     *  - Identical vectors always match.
     *  - A vector of zero norm encodes the absence of a direction,
     *    and matches only another vector of zero norm.
     *  - Otherwise, the vector norms are disregarded,
     *    and the two directions match if one minus the dot product of the unit vectors
     *    (the absolute dot product if \a symmetry is ANTIPODAL)
     *    does not exceed \a tolerance.
     *
     * Vector norms are not compared;
     * where they are meaningful, compare them separately using match_frac(). */
    template <class VectorType1, class VectorType2>
    inline bool match_direction (const Eigen::MatrixBase<VectorType1>& a,
                                 const Eigen::MatrixBase<VectorType2>& b,
                                 const default_type tolerance,
                                 const direction_symmetry_t symmetry)
    {
      assert (a.size() == b.size());
      if (!a.allFinite() || !b.allFinite()) {
        for (ssize_t i = 0; i != a.size(); ++i) {
          if (!match_exact (default_type (a[i]), default_type (b[i])))
            return false;
        }
        return true;
      }
      // Rounding error in the dot product of identical non-unit vectors may otherwise exceed a zero tolerance
      if ((a.template cast<default_type>().array() == b.template cast<default_type>().array()).all())
        return true;
      const default_type norm_a = a.template cast<default_type>().norm();
      const default_type norm_b = b.template cast<default_type>().norm();
      if (norm_a == 0.0 || norm_b == 0.0)
        return norm_a == 0.0 && norm_b == 0.0;
      default_type dp = a.template cast<default_type>().dot (b.template cast<default_type>()) / (norm_a * norm_b);
      if (symmetry == direction_symmetry_t::ANTIPODAL)
        dp = abs (dp);
      return 1.0 - dp <= tolerance;
    }



  }
}

#endif
