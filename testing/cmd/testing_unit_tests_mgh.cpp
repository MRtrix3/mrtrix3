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

#include <sstream>

#include "command.h"
#include "header.h"
#include "mrtrix.h"
#include "types.h"
#include "file/mgh.h"


using namespace MR;
using namespace App;
using File::MGH::store;


void usage ()
{
  AUTHOR = "Robert E. Smith (robert.smith@florey.edu.au)";

  SYNOPSIS = "Test import of the MGH format \"other data\" section from well-formed and malformed data";

  REQUIRES_AT_LEAST_ONE_ARGUMENT = false;
}



vector<default_type> sequence (const size_t count)
{
  vector<default_type> result;
  for (size_t i = 1; i <= count; ++i)
    result.push_back (default_type (i));
  return result;
}

// Matrix text as written by FreeSurfer's znzWriteMatrix(), padded to MGH_MATRIX_STRLEN bytes
std::string matrix_text (const vector<default_type>& values, const char padding)
{
  std::string text ("AutoAlign");
  for (auto v : values) {
    char buffer[32];
    snprintf (buffer, sizeof (buffer), " %10lf", v);
    text += buffer;
  }
  text.resize (MGH_MATRIX_STRLEN, padding);
  return text;
}

std::string matrix_tag (const std::string& text)
{
  std::ostringstream out;
  store<int32_t> (MGH_TAG_AUTO_ALIGN, out);
  store<int64_t> (MGH_MATRIX_STRLEN, out);
  out.write (text.data(), MGH_MATRIX_STRLEN);
  return out.str();
}

// TR, flip angle, TE, TI and FoV precede the tags
std::string scalars ()
{
  std::ostringstream out;
  for (size_t i = 0; i != 5; ++i)
    store<float32> (0.0f, out);
  return out.str();
}

std::string frame_tag (const std::string& name, const int32_t dof, const std::string& text, const int64_t declared_length = -1)
{
  std::ostringstream body;
  store<int32_t> (MGH_FRAME_TYPE_ORIGINAL, body);
  for (size_t i = 0; i != 6; ++i) // TE, TR, flip, TI, TD, TM
    store<float32> (0.0f, body);
  store<int32_t> (0, body); // sequence type
  for (size_t i = 0; i != 11; ++i) // echo spacing, echo train length, read / phase / slice directions
    store<float32> (0.0f, body);
  store<int32_t> (0, body); // label
  std::string name_field (name);
  name_field.resize (MGH_STRLEN, '\0');
  body.write (name_field.data(), MGH_STRLEN);
  store<int32_t> (dof, body);
  body << matrix_tag (text);
  store<float32> (0.0f, body); // threshold
  store<int32_t> (0, body); // units
  std::ostringstream out;
  store<int32_t> (MGH_TAG_MRI_FRAME, out);
  store<int64_t> (declared_length < 0 ? int64_t (body.str().size()) : declared_length, out);
  out << body.str();
  return out.str();
}

std::string tag_header (const int32_t id, const int64_t declared_length)
{
  std::ostringstream out;
  store<int32_t> (id, out);
  store<int64_t> (declared_length, out);
  return out.str();
}

std::string int32_field (const int32_t value)
{
  std::ostringstream out;
  store<int32_t> (value, out);
  return out.str();
}

// Header entry expected for a single MRI frame with all-zero scalar fields
std::string frame_entry (const std::string& name, const std::string& dof, const std::string& matrix)
{
  return "0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0," + name + "," + dof + "," + matrix + ",0,0";
}



vector<std::string> failures;

void run ()
{
  const std::string auto_align_values ("1,2,3,4\n5,6,7,8\n9,10,11,12\n13,14,15,16");
  const std::string frame_values ("1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16");

  struct Test { NOMEMALIGN
    std::string description;
    std::string data;
    std::string key;      // empty if an MR::Exception is expected
    std::string expected;
  } tests[] = {

    { "auto-align matrix, NUL-padded (as written by FreeSurfer)",
      scalars() + matrix_tag (matrix_text (sequence (16), '\0')),
      "MGH_TAG_AUTO_ALIGN", auto_align_values },
    { "auto-align matrix, space-padded",
      scalars() + matrix_tag (matrix_text (sequence (16), ' ')),
      "MGH_TAG_AUTO_ALIGN", auto_align_values },
    { "MRI frame, NUL-padded matrix",
      scalars() + frame_tag ("frame", 0, matrix_text (sequence (16), '\0')),
      "MGH_TAG_MRI_FRAME", frame_entry ("frame", "0", frame_values) },
    { "auto-align matrix with fewer than 16 values",
      scalars() + matrix_tag (matrix_text (sequence (10), '\0')),
      "", "" },
    // dof (0x41414141 = "AAAA") directly follows the frame name in memory,
    //   and must not be read as part of the name
    { "MRI frame name lacking a NUL terminator",
      scalars() + frame_tag (std::string (MGH_STRLEN, 'N'), 0x41414141, matrix_text (sequence (16), '\0')),
      "MGH_TAG_MRI_FRAME", frame_entry (std::string (MGH_STRLEN - 1, 'N'), "1094795585", frame_values) },
    { "MRI frame tag length exceeding file content",
      scalars() + frame_tag ("frame", 0, matrix_text (sequence (16), '\0'), int64_t (64) << 20),
      "MGH_TAG_MRI_FRAME", frame_entry ("frame", "0", frame_values) },
    { "tag of negative length",
      scalars() + tag_header (99, -8) + std::string (16, 'x'),
      "", "" },
    { "tag length vastly exceeding file content",
      scalars() + matrix_tag (matrix_text (sequence (16), '\0')) + tag_header (99, int64_t (1) << 40) + std::string (16, 'x'),
      "MGH_TAG_AUTO_ALIGN", auto_align_values },
    { "colour table file name of negative length",
      scalars() + int32_field (MGH_TAG_OLD_COLORTABLE) + int32_field (1) + int32_field (-1) + std::string (16, 'x'),
      "", "" },
    // Last: with an unbounded string parse, this overflows a stack buffer
    { "auto-align matrix text without whitespace",
      scalars() + matrix_tag (std::string (MGH_MATRIX_STRLEN, 'A')),
      "", "" }

  };

  for (const auto& t : tests) {
    try {
      Header H;
      H.ndim() = 3;
      H.name() = t.description;
      std::istringstream in (t.data);
      File::MGH::read_other (H, in);
      if (t.key.empty()) {
        failures.push_back ("\"" + t.description + "\": no exception thrown");
        continue;
      }
      const auto entry = H.keyval().find (t.key);
      if (entry == H.keyval().end()) {
        failures.push_back ("\"" + t.description + "\": key \"" + t.key + "\" absent");
        continue;
      }
      if (entry->second != t.expected) {
        failures.push_back ("\"" + t.description + "\": key \"" + t.key + "\" is \"" + entry->second + "\", expected \"" + t.expected + "\"");
        continue;
      }
      // Formats::MGZ::read() re-encodes the imported entries; these must survive a round trip
      std::ostringstream out;
      File::MGH::write_other (H, out);
      Header H2;
      H2.ndim() = 3;
      H2.name() = t.description + " (round trip)";
      std::istringstream in2 (out.str());
      File::MGH::read_other (H2, in2);
      if (H2.keyval()[t.key] != entry->second)
        failures.push_back ("\"" + t.description + "\": key \"" + t.key + "\" altered on round trip (\"" + H2.keyval()[t.key] + "\")");
    }
    catch (Exception& e) {
      if (t.key.size())
        failures.push_back ("\"" + t.description + "\": unexpected exception: " + e[0]);
    }
    catch (std::exception& e) {
      failures.push_back ("\"" + t.description + "\": unexpected exception of non-MRtrix3 type: " + e.what());
    }
  }

  if (failures.size()) {
    Exception e (str(failures.size()) + " of " + str(sizeof(tests)/sizeof(Test)) + " tests failed:");
    for (const auto& s : failures)
      e.push_back (s);
    throw e;
  }

  CONSOLE ("All tests passed OK");
}

