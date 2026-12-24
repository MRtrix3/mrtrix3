#!/usr/bin/env python3

# Copyright (c) 2008-2026 the MRtrix3 contributors.
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.
#
# Covered Software is provided under this License on an "as is"
# basis, without warranty of any kind, either expressed, implied, or
# statutory, including without limitation, warranties that the
# Covered Software is free of defects, merchantable, or non-infringing.
# See the Mozilla Public License v. 2.0 for more details.
#
# For more details, see http://www.mrtrix.org/.

"""Release version names for GitHub Actions workflows (release_checks.yml, docker-publish.yml).

A release version is a Semantic Versioning 2.0.0 version (https://semver.org/),
without build metadata ("+..."), which is not permitted in a Docker image tag:
  X.Y.Z               a release;
  X.Y.Z-<prerelease>  a pre-release, e.g. 3.1.0-rc.1, which precedes release X.Y.Z.
Other tags in the repository (e.g. "3.0_RC3", "nightly-dev") are not release versions.

Usage:
  semver.py check <version>
      Exit status 0 if <version> is a release version, 1 otherwise;
      prints "release" or "prerelease".
  semver.py sort [--releases]
      Reads names from standard input, one per line;
      prints those that are release versions in ascending order of Semantic Versioning precedence.
      With --releases, pre-release versions are omitted.
"""

import re
import sys

VERSION_REGEX = re.compile(
    r'^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)'
    r'(?:-((?:0|[1-9]\d*|\d*[a-zA-Z-][0-9a-zA-Z-]*)(?:\.(?:0|[1-9]\d*|\d*[a-zA-Z-][0-9a-zA-Z-]*))*))?$')


def parse(name):
  match = VERSION_REGEX.match(name)
  if not match:
    return None
  core = tuple(int(item) for item in match.group(1, 2, 3))
  prerelease = match.group(4)
  return core, prerelease


def precedence(name):
  core, prerelease = parse(name)
  # A pre-release precedes the corresponding release;
  #   pre-release identifiers compare numerically if numeric, lexically in ASCII otherwise,
  #   with numeric identifiers preceding alphanumeric ones,
  #   and a shorter sequence of identifiers preceding a longer one of which it is a prefix
  if prerelease is None:
    return core, (1,)
  identifiers = tuple((0, int(item), '') if item.isdigit() else (1, 0, item) for item in prerelease.split('.'))
  return core, (0,) + identifiers


def main(argv):
  if len(argv) == 2 and argv[0] == 'check':
    parsed = parse(argv[1])
    if parsed is None:
      return 1
    print('release' if parsed[1] is None else 'prerelease')
    return 0
  if argv and argv[0] == 'sort' and argv[1:] in ([], ['--releases']):
    names = {line.strip() for line in sys.stdin}
    versions = [name for name in names if parse(name) is not None]
    if argv[1:]:
      versions = [name for name in versions if parse(name)[1] is None]
    for name in sorted(versions, key=precedence):
      print(name)
    return 0
  sys.stderr.write(__doc__)
  return 2


if __name__ == '__main__':
  sys.exit(main(sys.argv[1:]))
