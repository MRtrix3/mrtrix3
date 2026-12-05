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

#include "surface/filter/vertex_transform.h"

#include <array>

#include "axes.h"
#include "exception.h"
#include "transform.h"


namespace MR
{
  namespace Surface
  {
    namespace Filter
    {



      namespace
      {

        //! Sense of each FreeSurfer conformed (LIA) voxel axis, indexed by the scanner (RAS) axis to which it corresponds
        const std::array<default_type, 3> FREESURFER_VOXEL_POLARITY { { -1.0, 1.0, -1.0 } };

        //! Transformation from FreeSurfer "surface RAS" space to scanner space for an image
        /*! FreeSurfer surface vertices are stored in "surface RAS" (tkregister) space,
         *  defined by the "vox2ras-tkr" matrix (Torig) of the conformed volume from which the
         *  surfaces were generated. That matrix depends only on the image dimensions and voxel
         *  sizes: its axes are those of an LIA volume with no obliquity, and its origin lies
         *  at voxel index (width/2, height/2, depth/2). FreeSurfer's mapping from surface RAS
         *  to scanner space is Norig * inv(Torig), where Norig is the volume's voxel-to-scanner
         *  transform. For a conformed volume, Norig differs from Torig only in its translation
         *  (FreeSurfer's c_ras), but any obliquity of the reference image is also accounted for.
         *
         *  Note the use of size/2 rather than (size-1)/2: the origin of surface RAS space is
         *  displaced by half a voxel from the centre of the bounding box of voxel centres, in
         *  the direction in which FreeSurfer's own voxel indices increase along each axis.
         *  That displacement consequently depends on the sense of FreeSurfer's voxel axes,
         *  and cannot be evaluated using the axis directions of an arbitrarily reoriented
         *  copy of the image. Those directions are however fixed by the FreeSurfer conformed
         *  volume convention, under which voxel indices increase toward Left, Inferior and
         *  Anterior respectively (FREESURFER_VOXEL_POLARITY).
         *
         *  The correspondence between those fixed FreeSurfer voxel axes and the voxel axes of
         *  the image as loaded is however not fixed: it depends on whether and how the image
         *  was realigned on load (e.g. config file option RealignTransform), and on the axis
         *  order of the image as stored. It is therefore determined from the image's voxel
         *  grid in scanner space: for each scanner axis, the image axis closest to it and
         *  whether that image axis points in the positive or negative direction. That
         *  depends only on the scanner-space geometry; it does not depend on the stored
         *  transform, axis order or data strides of the image.
         */
        transform_type freesurfer_tkr2scanner (const Header& H)
        {
          const MR::Transform transform (H);
          const Axes::Shuffle shuffle = Axes::get_shuffle_to_make_RAS (H.transform());
          // inv(Torig), expressed with respect to the voxel axes of the image as loaded:
          //   FreeSurfer voxel index f = tkr / (polarity * spacing) + size/2;
          //   image voxel index is f where the two axes share the same sense, (size-1) - f otherwise
          transform_type tkr2voxel;
          tkr2voxel.matrix().setZero();
          for (size_t scanner_axis = 0; scanner_axis != 3; ++scanner_axis) {
            const size_t image_axis = shuffle.permutations[scanner_axis];
            const default_type polarity = FREESURFER_VOXEL_POLARITY[scanner_axis];
            const default_type size = H.size (image_axis);
            const bool same_sense = (polarity < 0.0) == shuffle.flips[image_axis];
            const default_type scale = 1.0 / (polarity * H.spacing (image_axis));
            tkr2voxel (image_axis, scanner_axis) = same_sense ? scale : -scale;
            tkr2voxel (image_axis, 3) = same_sense ? 0.5 * size : 0.5 * size - 1.0;
          }
          return transform.voxel2scanner * tkr2voxel;
        }

      }



      void VertexTransform::operator() (const Mesh& in, Mesh& out) const
      {
        VertexList vertices, normals;
        const size_t V = in.num_vertices();
        vertices.reserve (V);
        if (in.have_normals())
          normals.reserve (V);
        switch (mode) {

          case transform_t::UNDEFINED:
            throw Exception ("Error: VertexTransform must have the transform type set");

          case transform_t::FIRST2REAL:
            for (size_t i = 0; i != V; ++i) {
              Vertex v = in.vert(i);
              v[0] = ((header.size(0)-1) * header.spacing(0)) - v[0];
              vertices.push_back (transform.image2scanner * v);
            }
            if (in.have_normals()) {
              for (size_t i = 0; i != V; ++i) {
                Vertex n = in.norm(i);
                n[0] = -n[0];
                normals.push_back (transform.image2scanner.rotation() * n);
              }
            }
            break;

          case transform_t::REAL2FIRST:
            for (size_t i = 0; i != V; ++i) {
              Vertex v = in.vert(i);
              v = transform.scanner2image * v;
              v[0] = ((header.size(0)-1) * header.spacing(0)) - v[0];
              vertices.push_back (std::move (v));
            }
            if (in.have_normals()) {
              for (size_t i = 0; i != V; ++i) {
                Vertex n = transform.scanner2image.rotation() * in.norm(i);
                n[0] = -n[0];
                normals.push_back (std::move (n));
              }
            }
            break;

          case transform_t::VOXEL2REAL:
            for (size_t i = 0; i != V; ++i)
              vertices.push_back (transform.voxel2scanner * in.vert(i));
            if (in.have_normals()) {
              for (size_t i = 0; i != V; ++i)
                normals.push_back (transform.voxel2scanner.rotation() * in.norm(i));
            }
            break;

          case transform_t::REAL2VOXEL:
            for (size_t i = 0; i != V; ++i)
              vertices.push_back (transform.scanner2voxel * in.vert(i));
            if (in.have_normals()) {
              for (size_t i = 0; i != V; ++i)
                normals.push_back (transform.scanner2voxel.rotation() * in.norm(i));
            }
            break;

          case transform_t::FS2REAL:
            const transform_type tkr2scanner = freesurfer_tkr2scanner (header);
            for (size_t i = 0; i != V; ++i)
              vertices.push_back (tkr2scanner * in.vert(i));
            if (in.have_normals()) {
              for (size_t i = 0; i != V; ++i)
                normals.push_back (tkr2scanner.rotation() * in.norm(i));
            }
            break;

        }

        out.load (vertices, normals, in.get_triangles(), in.get_quads());
      }



    }
  }
}


