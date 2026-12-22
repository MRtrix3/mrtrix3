Bootstrap: debootstrap
OSVersion: focal
MirrorURL: http://us.archive.ubuntu.com/ubuntu/
Include: apt

%files
    . /opt/mrtrix3

%environment

# ACPCdetect
    ARTHOME=/opt/art
    export ARTHOME

# ANTs
    ANTSPATH=/opt/ants/bin
    export ANTSPATH

# FreeSurfer
    FREESURFER_HOME=/opt/freesurfer
    export FREESURFER_HOME

# FSL
    FSLDIR=/opt/fsl
    FSLOUTPUTTYPE=NIFTI_GZ
    FSLMULTIFILEQUIT=TRUE
    FSLTCLSH=/opt/fsl/bin/fsltclsh
    FSLWISH=/opt/fsl/bin/fslwish
    export FSLDIR FSLOUTPUTTYPE FSLMULTIFILEQUIT FSLTCLSH FSLWISH

# All
    LD_LIBRARY_PATH="/.singularity.d/libs:/usr/lib:$LD_LIBRARY_PATH"
    PATH="/opt/mrtrix3/bin:/opt/ants/bin:/opt/art/bin:/opt/fsl/share/fsl/bin:$PATH"
    export LD_LIBRARY_PATH PATH

%post
# Non-interactive installation of packages
    export DEBIAN_FRONTEND=noninteractive

# Grab additional repositories
    sed -i 's/main/main restricted universe multiverse/g' /etc/apt/sources.list
    apt-get update && apt-get upgrade -y

# Runtime requirements
    apt-get update && apt-get install -y --no-install-recommends dbus dc less libfftw3-bin liblapack3 libpng16-16 libqt5network5 libqt5widgets5 libtiff5 python3 python3-distutils zlib1g

# Build requirements
    apt-get update && apt-get install -y --no-install-recommends build-essential ca-certificates curl libeigen3-dev libfftw3-dev libgl1-mesa-dev libpng-dev libqt5opengl5-dev libqt5svg5-dev libtiff5-dev qt5-qmake qtbase5-dev-tools wget zlib1g-dev

# Neuroimaging software / data dependencies
    # Download minified ART ACPCdetect (V2.0).
    mkdir -p /opt/art && curl -fsSL https://osf.io/73h5s/download | tar xz -C /opt/art --strip-components 1
    # Download minified ANTs (2.3.4-2).
    mkdir -p /opt/ants && curl -fsSL https://osf.io/yswa4/download | tar xz -C /opt/ants --strip-components 1
    # Download FreeSurfer lookup table file (v7.1.1).
    mkdir -p /opt/freesurfer && curl -fsSL -o /opt/freesurfer/FreeSurferColorLUT.txt https://raw.githubusercontent.com/freesurfer/freesurfer/v7.1.1/distribution/FreeSurferColorLUT.txt
    # Download minified FSL (6.0.7.7).
    mkdir -p /opt/fsl && curl -fsSL https://osf.io/ph9ex/download | tar xz -C /opt/fsl --strip-components 1

# Use Python3 for anything requesting Python, since Python2 is not installed
    ln -s /usr/bin/python3 /usr/bin/python

# MRtrix3 setup
# MRtrix3 is built from the source code in the directory from which "apptainer build" is invoked,
#   which must be the root of the MRtrix3 source tree in which this file resides:
#   to build a particular version, check out that version prior to "apptainer build".
# All content of that directory is copied into /opt/mrtrix3 by %files;
#   build products, version control metadata and test data are erased here
#   (see also .dockerignore, for which there is no Apptainer equivalent).
# In the absence of version control metadata,
#   the version reported by MRtrix3 commands within the image is
#   the contents of MRTRIX_BASE_VERSION in core/version.h,
#   which is updated to the name of the forthcoming tag prior to its creation.
# "./build clean" removes any executables compiled outside of the image.
# The testing commands are also compiled and retained (testing/bin/),
#   so that the test suite can be executed against the image
#   without compiling anything:
#   see MRTRIX_TESTING_BINDIR in run_tests, and .github/workflows/release_checks.yml.
# TODO Once the CMake build system on the "dev" branch is adopted:
#   - "./configure" & "./build" are replaced by "cmake -B ..." & "cmake --build ...";
#   - the base version is instead set in the top-level CMakeLists.txt "project(... VERSION ...)",
#     and cmake/FindVersion.cmake falls back to it in the absence of ".git";
#   - any CMake build directories copied from the source tree must additionally be erased;
#   - the testing commands are built by -DMRTRIX_BUILD_TESTS=ON (testing/tools/),
#     and test execution is via ctest rather than run_tests.
    cd /opt/mrtrix3 \
      && rm -rf .git .github .claude .idea .vscode config configure.log build.* tmp release dev debug assert lib/libmrtrix* *.sif \
        core/version.cpp src/exec_version.cpp src/project_version.h lib/mrtrix3/_version.py \
        testing/bin testing/tmp testing/build.* testing/binaries/data testing/scripts/data testing/scripts/tmp \
      && find . \( -name '*.o' -o -name '*.so' -o -name '*_moc.cpp' -o -name '*.pyc' -o -name '__pycache__' \) -prune -exec rm -rf {} + \
      && ./configure \
      && ./build clean \
      && ./build -persistent -nopaginate \
      && cd testing && ../build -persistent -nopaginate && cd .. \
      && rm -rf tmp/ testing/tmp/ \
      && cd /

# apt cleanup to recover as much space as possible
    apt-get remove -y build-essential ca-certificates curl libeigen3-dev libfftw3-dev libgl1-mesa-dev libpng-dev libqt5opengl5-dev libqt5svg5-dev libtiff5-dev qt5-qmake qtbase5-dev-tools wget zlib1g-dev && apt-get autoremove -y && apt-get clean && rm -rf /var/lib/apt/lists/*

# Configure DBus to facilitate mrview execution
    dbus-uuidgen

%runscript
    exec "$@"
