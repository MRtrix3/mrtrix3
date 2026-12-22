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

#include <algorithm>

#include "header.h"
#include "image_io/default.h"
#include "image_io/mosaic.h"
#include "image_io/null.h"
#include "image_io/variable_scaling.h"
#include "file/dicom/mapper.h"
#include "file/dicom/image.h"
#include "file/dicom/series.h"
#include "file/dicom/study.h"
#include "file/dicom/patient.h"
#include "file/dicom/tree.h"
#include "metadata/phase_encoding.h"

namespace MR {
  namespace File {
    namespace Dicom {


      std::unique_ptr<MR::ImageIO::Base> dicom_to_mapper (MR::Header& H, vector<std::shared_ptr<Series>>& series)
      {
        //ENVVAR name: MRTRIX_PRESERVE_PHILIPS_ISO
        //ENVVAR Do not remove the synthetic isotropically-weighted diffusion
        //ENVVAR image often added at the end of the series on Philips
        //ENVVAR scanners. By default, these images are removed from the series
        //ENVVAR to prevent errors in downstream processing. If this
        //ENVVAR environment variable is set, these images will be preserved in
        //ENVVAR the output.
        //ENVVAR
        //ENVVAR Note that it can be difficult to ascertain which volume is the
        //ENVVAR synthetic isotropically-weighed image, since its DW encoding
        //ENVVAR will normally have been modified from its initial value
        //ENVVAR (e.g. [ 0 0 0 1000 ] for a b=1000 acquisition) to b=0 due to
        //ENVVAR b-value scaling.
        bool preserve_philips_iso = ( getenv ("MRTRIX_PRESERVE_PHILIPS_ISO") != nullptr );



        assert (series.size() > 0);
        std::unique_ptr<MR::ImageIO::Base> io_handler;

        Patient* patient (series[0]->study->patient);
        std::string sbuf = ( patient->name.size() ? patient->name : "unnamed" );
        sbuf += " " + format_ID (patient->ID);
        if (series[0]->modality.size())
          sbuf += std::string (" [") + series[0]->modality + "]";
        if (series[0]->name.size())
          sbuf += std::string (" ") + series[0]->name;
        add_line (H.keyval()["comments"], sbuf);
        H.name() = sbuf;

        // build up sorted list of frames:
        vector<Frame*> frames;

        bool transfer_syntax_supported = true;

        // loop over series list:
        for (const auto& series_it : series) {
          try {
            series_it->read();
          }
          catch (Exception& E) {
            E.display();
            throw Exception ("error reading series " + str (series_it->number) + " of DICOM image \"" + H.name() + "\"");
          }

          std::sort (series_it->begin(), series_it->end(), compare_ptr_contents());

          // loop over images in each series:
          for (auto image_it : *series_it) {
            if (!image_it->transfer_syntax_supported)
              transfer_syntax_supported = false;

            // if multi-frame, loop over frames in image:
            if (image_it->frames.size()) {
              std::sort (image_it->frames.begin(), image_it->frames.end(), compare_ptr_contents());
              for (auto frame_it : image_it->frames)
                if (frame_it->image_type == series_it->image_type)
                  if (!frame_it->is_philips_iso() || preserve_philips_iso)
                    frames.push_back (frame_it.get());
            }
            // otherwise add image frame:
            else
              if (!image_it->is_philips_iso() || preserve_philips_iso)
                frames.push_back (image_it.get());
          }
        }

        if (!frames.size())
          throw Exception ("no DICOM frames found!");

        auto dim = Frame::count (frames);

        if (dim[0]*dim[1]*dim[2] < frames.size())
          throw Exception ("dimensions mismatch in DICOM series");

        if (dim[0]*dim[1]*dim[2] > frames.size())
          throw Exception ("missing image frames for DICOM image \"" + H.name() + "\"");

        if (dim[0] > 1) { // switch axes so slice dim is inner-most:
          vector<Frame*> list (frames);
          vector<Frame*>::iterator it = frames.begin();
          for (size_t k = 0; k < dim[2]; ++k)
            for (size_t i = 0; i < dim[0]; ++i)
              for (size_t j = 0; j < dim[1]; ++j)
                *(it++) = list[i+dim[0]*(j+dim[1]*k)];
        }

        default_type slice_separation = Frame::get_slice_separation (frames, dim[1]);
        default_type slice_direction = 1.0;

        if (series[0]->study->name.size())
          add_line (H.keyval()["comments"], std::string ("study: " + series[0]->study->name + " [ " + series[0]->image_type + " ]"));

        if (patient->DOB.size())
          add_line (H.keyval()["comments"], std::string ("DOB: " + format_date (patient->DOB)));

        if (series[0]->date.size()) {
          sbuf = "DOS: " + format_date (series[0]->date);
          if (series[0]->time.size())
            sbuf += " " + format_time (series[0]->time);
          add_line (H.keyval()["comments"], sbuf);
        }

        const Image& image (*(*series[0])[0]);
        const Frame& frame (*frames[0]);

        // If the value of the parameter changes for every volume,
        //   write the values as a comma-separated list to the header
        auto import_parameter = [&] (const std::string key,
                                     std::function<default_type(Frame*)> functor,
                                     const default_type multiplier) -> void
        {
          vector<std::string> values;
          for (const auto f : frames) {
            const default_type value = functor (f);
            if (!std::isfinite (value))
              return;
            const std::string value_string = str(multiplier * value, 6);
            if (values.empty() || value_string != values.back())
              values.push_back (value_string);
          }
          if (values.size())
            H.keyval()[key] = join(values, ",");
        };
        import_parameter ("EchoTime",
                          [] (Frame* f) -> default_type { return f->echo_time; },
                          0.001);
        import_parameter ("FlipAngle",
                          [] (Frame* f) -> default_type { return f->flip_angle; },
                          1.0);
        import_parameter ("InversionTime",
                          [] (Frame* f) -> default_type { return f->inversion_time; },
                          0.001);
        import_parameter ("PartialFourier",
                          [] (Frame* f) -> default_type { return f->partial_fourier; },
                          1.0);
        import_parameter ("PixelBandwidth",
                          [] (Frame* f) -> default_type { return f->pixel_bandwidth; },
                          1.0);
        import_parameter ("RepetitionTime",
                          [] (Frame* f) -> default_type { return f->repetition_time; },
                          0.001);

        if (std::isfinite (frame.bvalue)) {
          if (frame.bipolar_flag) {
            switch (frame.bipolar_flag) {
              case 1: H.keyval()["DiffusionScheme"] = "Bipolar"; break;
              case 2: H.keyval()["DiffusionScheme"] = "Monopolar"; break;
              default: WARN("Unsupported DWI polarity scheme flag (" + str(frame.bipolar_flag) + ")");
            }
          } else if (frame.readoutmode_flag) {
            switch (frame.readoutmode_flag) {
              case 1: H.keyval()["DiffusionScheme"] = "Monopolar"; break;
              case 2: H.keyval()["DiffusionScheme"] = "Bipolar"; break;
              default: WARN("Unsupported DWI readout mode flag (" + str(frame.readoutmode_flag) + ")");
            }
          }
        }

        if (frame.flip_angles.size() > 1) {
          // Are all entries in the vector the same?
          bool all_equal = true;
          for (size_t index = 1; index != frame.flip_angles.size(); ++index) {
            if (frame.flip_angles[index] != frame.flip_angles[0]) {
              all_equal = false;
              break;
            }
          }
          if (!all_equal)
            H.keyval()["FlipAngle"] = join (frame.flip_angles, ",");
        }

        // Some DICOM objects store multiple frames consecutively within each instance,
        // without the per-frame functional groups of enhanced multi-frame objects
        // (e.g. all Nuclear Medicine images). Frame Increment Pointer (0028,0009)
        // indicates what the frames are:
        // - Where they hold slices (e.g. Nuclear Medicine RECON TOMO / RECON GATED
        //   TOMO, indexed by Slice Vector), Number of Slices (0054,0081) gives the
        //   number of slices per volume, and further multiples of it form volumes.
        // - Otherwise (e.g. Nuclear Medicine TOMO projections, DYNAMIC time frames),
        //   each frame forms a volume.
        // Number of Slices is also present in conventional PET, where each instance
        // holds a single frame and Number of Slices is instead the maximum number of
        // slices in the series: there, as for any other single-frame data, slices are
        // determined from the positions of the instances.
        const bool multiframe = frame.number_of_frames > 1 && !image.frames.size();
        const bool multislice_frames = multiframe && frame.frames_are_slices();
        if (multislice_frames && dim[1] > 1)
          throw Exception ("unsupported DICOM image \"" + H.name() + "\": multiple instances holding slices as frames "
                           "are located at different positions");
        vector<vector<size_t>> frame_order;
        bool frames_in_order = true;
        if (multiframe) {
          for (const auto f : frames) {
            frame_order.push_back (f->get_multiframe_order());
            if (frame_order.back().size() != frame_order.front().size())
              throw Exception ("inconsistent number of frames between DICOM files of image \"" + H.name() + "\"");
            for (size_t n = 0; n < frame_order.back().size(); ++n)
              frames_in_order &= (frame_order.back()[n] == n);
          }
        }
        const size_t slices_per_instance = multislice_frames ? frame.number_of_slices : 1;
        const size_t volumes_per_instance = multiframe ? frame_order.front().size() / slices_per_instance : 1;
        const size_t num_slices = dim[1] * slices_per_instance;
        const size_t num_volumes = dim[0] * dim[2] * volumes_per_instance;
        if (multislice_frames && slice_separation < 0.0) {
          // Spacing Between Slices (0018,0088) is negative for Nuclear Medicine
          // reconstructions whose slices are stacked in front of the first slice
          // (i.e. opposite to the cross product of row & column directions)
          slice_separation = -slice_separation;
          slice_direction = -1.0;
        }

        size_t nchannels = image.samples_per_pixel;
        if (nchannels == 1 && !image.frames.size() && transfer_syntax_supported && !multiframe) {
          // Samples per Pixel (0028,0002) equal to 1 cannot be distinguished from its
          // absence; for single-frame instances whose pixel data are larger than one
          // frame, interpret the excess as interleaved channels. This is never done
          // for multi-frame instances, whose frames are stored consecutively.
          nchannels = image.data_size / (frame.dim[0] * frame.dim[1] * (frame.bits_alloc/8));
          if (nchannels > 1)
            INFO ("data segment is larger than expected from image dimensions - interpreting as multi-channel data");
        }

        H.ndim() = 3 + (num_volumes>1) + (nchannels>1);

        size_t current_axis = 0;

        if (nchannels > 1) {
          H.stride(3) = 1;
          H.size(3) = nchannels;
          ++current_axis;
        }

        H.stride(0) = ++current_axis;
        H.size(0) = frame.dim[0];
        H.spacing(0) = frame.pixel_size[0];

        H.stride(1) = ++current_axis;
        H.size(1) = frame.dim[1];
        H.spacing(1) = frame.pixel_size[1];

        H.stride(2) = ++current_axis;
        H.size(2) = num_slices;
        H.spacing(2) = slice_separation;

        if (num_volumes > 1) {
          H.stride(current_axis) = current_axis+1;
          H.size(current_axis) = num_volumes;
          ++current_axis;
        }

        // Pixel Representation (0028,0103) is 1 for two's complement (signed) data
        if (frame.bits_alloc == 8)
          H.datatype() = frame.pixel_signed ? DataType::Int8 : DataType::UInt8;
        else if (frame.bits_alloc == 16)
          H.datatype() = (frame.pixel_signed ? DataType::Int16 : DataType::UInt16)
                         | (image.is_BE ? DataType::BigEndian : DataType::LittleEndian);
        else throw Exception ("unexpected number of allocated bits per pixel (" + str (frame.bits_alloc)
            + ") in file \"" + H.name() + "\"");

        H.set_intensity_scaling (frame.scale_slope, frame.scale_intercept);


        // If multi-frame, take the transform information from the sorted frames; the first entry in the
        // vector should be the first slice of the first volume
        {
          transform_type M;

          M(0,0) = -frame.orientation_x[0];
          M(1,0) = -frame.orientation_x[1];
          M(2,0) = +frame.orientation_x[2];

          M(0,1) = -frame.orientation_y[0];
          M(1,1) = -frame.orientation_y[1];
          M(2,1) = +frame.orientation_y[2];

          M(0,2) = -slice_direction * frame.orientation_z[0];
          M(1,2) = -slice_direction * frame.orientation_z[1];
          M(2,2) = +slice_direction * frame.orientation_z[2];

          M(0,3) = -frame.position_vector[0];
          M(1,3) = -frame.position_vector[1];
          M(2,3) = +frame.position_vector[2];

          H.transform() = M;
          std::string dw_scheme = Frame::get_DW_scheme (frames, dim[1], M);
          if (dw_scheme.size())
            H.keyval()["dw_scheme"] = dw_scheme;
        }

        try {
          Metadata::PhaseEncoding::set_scheme (H.keyval(), Frame::get_PE_scheme (frames, dim[1]));
        } catch (Exception& e) {
          e.display (3);
          WARN ("Malformed phase encoding information; ignored");
        }

        bool inconsistent_scaling = false;
        for (size_t n = 1; n < frames.size(); ++n) { // check consistency of data scaling:
          if (frames[n]->scale_intercept != frames[n-1]->scale_intercept ||
              frames[n]->scale_slope != frames[n-1]->scale_slope) {
            if (image.images_in_mosaic)
              throw Exception ("unable to load series due to inconsistent data scaling between DICOM mosaic frames");
            inconsistent_scaling = true;
            INFO ("DICOM images contain inconsistency scaling - data will be rescaled and stored in 32-bit floating-point format");
            break;
          }
        }

        // Slice timing may come from a few different potential sources
        vector<std::string> slices_timing_str;
        vector<float> slices_timing_float;
        if (image.images_in_mosaic) {
          if (image.mosaic_slices_timing.size() < image.images_in_mosaic) {
            WARN ("Number of entries in mosaic slice timing (" + str(image.mosaic_slices_timing.size()) + ") is smaller than number of images in mosaic (" + str(image.images_in_mosaic) + "); omitting");
          } else {
            DEBUG ("Taking slice timing information from CSA mosaic info");
            // CSA mosaic defines these in ms; we want them in s
            // We also want to avoid floating-point precision issues resulting from
            //   base-10 scaling
            for (size_t n = 0; n < image.images_in_mosaic; ++n) {
              slices_timing_float.push_back (0.001 * image.mosaic_slices_timing[n]);
              std::string temp = str(int(10.0 * image.mosaic_slices_timing[n]));
              const bool neg = image.mosaic_slices_timing[n] < 0.0;
              if (neg)
                temp.erase (temp.begin());
              while (temp.size() < 5)
                temp.insert (temp.begin(), '0');
              temp.insert (temp.begin() + temp.size() - 4, '.');
              if (neg)
                temp.insert (temp.begin(), '-');
              slices_timing_str.push_back (temp);
            }
          }
        } else if (std::isfinite (frame.time_after_start)) {
          DEBUG ("Taking slice timing information from CSA TimeAfterStart field");
          default_type min_time_after_start = std::numeric_limits<default_type>::infinity();
          for (size_t n = 0; n != dim[1]; ++n)
            min_time_after_start = std::min (min_time_after_start, frames[n]->time_after_start);
          for (size_t n = 0; n != dim[1]; ++n)
            slices_timing_float.push_back (frames[n]->time_after_start - min_time_after_start);
        } else if (std::isfinite (static_cast<default_type>(frame.acquisition_time))) {
          DEBUG ("Estimating slice timing from DICOM AcquisitionTime field");
          default_type min_acquisition_time = std::numeric_limits<default_type>::infinity();
          for (size_t n = 0; n != dim[1]; ++n)
            min_acquisition_time = std::min (min_acquisition_time, default_type(frames[n]->acquisition_time));
          for (size_t n = 0; n != dim[1]; ++n)
            slices_timing_float.push_back (default_type(frames[n]->acquisition_time) - min_acquisition_time);
        }
        if (slices_timing_float.size()) {
          const size_t slices_acquired_at_zero = std::count (slices_timing_float.begin(), slices_timing_float.end(), 0.0f);
          if (slices_acquired_at_zero < (image.images_in_mosaic ? image.images_in_mosaic : dim[1])) {
            H.keyval()["SliceTiming"] = slices_timing_str.size() ?
                                        join (slices_timing_str, ",") :
                                        join (slices_timing_float, ",");
            H.keyval()["MultibandAccelerationFactor"] = str (slices_acquired_at_zero);
            H.keyval()["SliceEncodingDirection"] = "k";
          } else {
            DEBUG ("All slices acquired at same time; not writing slice encoding information");
          }
        } else {
          DEBUG ("No slice timing information obtained");
        }


        if (!transfer_syntax_supported) {
          WARN ("unsupported transfer syntax found in DICOM data");
          WARN ("header information is accessible, but commands requiring access to image intensity data will fail");
          WARN ("consider using third-party tools to convert your data to standard uncompressed encoding");
          WARN ("See the MRtrix3 documentation on DICOM handling for details:");
          WARN ("   http://mrtrix.readthedocs.io/en/latest/tips_and_tricks/dicom_handling.html#error-unsupported-transfer-syntax");

          io_handler.reset (new MR::ImageIO::Null (H));
          return io_handler;
        }

        // Segments of image data, in order: (index into frames, byte offset of segment
        // in file); one per file where the data of each file are contiguous in the
        // image, otherwise one per frame of each file: where frames need reordering,
        // or where multi-frame files at different positions each hold multiple volumes
        vector<std::pair<size_t,size_t>> segments;
        if (frames_in_order && (!multiframe || dim[1] == 1)) {
          for (size_t n = 0; n < frames.size(); ++n)
            segments.push_back ({ n, frames[n]->data });
        }
        else {
          // frames are ordered by position (dim[1]), then by volume (dim[0] & dim[2]);
          // image data are ordered by slice, then by volume
          const size_t frame_bytes = frame.dim[0] * frame.dim[1] * (frame.bits_alloc/8) * nchannels;
          for (size_t k = 0; k < dim[0]*dim[2]; ++k)
            for (size_t t = 0; t < volumes_per_instance; ++t)
              for (size_t j = 0; j < dim[1]; ++j) {
                const size_t n = j + dim[1]*k;
                for (size_t s = 0; s < slices_per_instance; ++s)
                  segments.push_back ({ n, frames[n]->data + frame_order[n][s + slices_per_instance*t] * frame_bytes });
              }
        }

        if (image.images_in_mosaic) {

          INFO ("DICOM image \"" + H.name() + "\" is in mosaic format");
          if (H.size (2) != 1)
            throw Exception ("DICOM mosaic contains multiple slices in image \"" + H.name() + "\"");

          size_t mosaic_size = std::ceil (std::sqrt (image.images_in_mosaic));
          H.size(0) = std::floor (frame.dim[0] / mosaic_size);
          H.size(1) = std::floor (frame.dim[1] / mosaic_size);
          H.size(2) = image.images_in_mosaic;

          if (frame.acq_dim[0] > size_t(H.size(0)) || frame.acq_dim[1] > size_t(H.size(1))) {
            WARN ("acquisition matrix [ " + str (frame.acq_dim[0]) + " " + str (frame.acq_dim[1])
                + " ] is smaller than expected [ " + str(H.size(0)) + " " + str(H.size(1)) + " ] in DICOM mosaic");
            WARN ("  image may be incorrectly reformatted");
          }

          if (H.size(0)*mosaic_size != frame.dim[0] || H.size(1)*mosaic_size != frame.dim[1]) {
            WARN ("dimensions of DICOM mosaic [ " + str(frame.dim[0]) + " " + str(frame.dim[1])
                + " ] do not match expected size [ " + str(H.size(0)*mosaic_size) + " " + str(H.size(0)*mosaic_size) + " ]");
            WARN ("  assuming data are stored as " + str(mosaic_size)+"x"+str(mosaic_size) + " mosaic of " + str(H.size(0))+"x"+ str(H.size(1)) + " slices.");
            WARN ("  image may be incorrectly reformatted");
          }

          if (frame.acq_dim[0] != size_t(H.size(0)) || frame.acq_dim[1] != size_t(H.size(1)))
            INFO ("note: acquisition matrix [ " + str (frame.acq_dim[0]) + " " + str (frame.acq_dim[1])
                + " ] differs from reconstructed matrix [ " + str(H.size(0)) + " " + str(H.size(1)) + " ]");

          float xinc = H.spacing(0) * (frame.dim[0] - H.size(0)) / 2.0;
          float yinc = H.spacing(1) * (frame.dim[1] - H.size(1)) / 2.0;
          for (size_t i = 0; i < 3; i++)
            H.transform()(i,3) += xinc * H.transform()(i,0) + yinc * H.transform()(i,1);

          io_handler.reset (new MR::ImageIO::Mosaic (H, frame.dim[0], frame.dim[1], H.size (0), H.size (1), H.size (2)));

        }
        else if (inconsistent_scaling) {

          const DataType stored_datatype = H.datatype();
          H.reset_intensity_scaling();
          H.datatype() = DataType::Float32;
          H.datatype().set_byte_order_native();

          MR::ImageIO::VariableScaling* handler = new MR::ImageIO::VariableScaling (H, stored_datatype);

          for (const auto& segment : segments)
            handler->scale_factors.push_back ({ frames[segment.first]->scale_intercept, frames[segment.first]->scale_slope });

          io_handler.reset (handler);
        }
        else {

          io_handler.reset (new MR::ImageIO::Default (H));

        }

        for (const auto& segment : segments)
          io_handler->files.push_back (File::Entry (frames[segment.first]->filename, segment.second));

        return io_handler;
      }



    }
  }
}

