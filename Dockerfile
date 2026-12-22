ARG MAKE_JOBS="1"
ARG DEBIAN_FRONTEND="noninteractive"

FROM python:3.8-slim AS base
FROM buildpack-deps:bookworm AS base-builder

FROM base-builder AS mrtrix3-builder

# Command-line arguments for `./configure`
ARG MRTRIX3_CONFIGURE_FLAGS=""
# Command-line arguments for `./build`
ARG MRTRIX3_BUILD_FLAGS="-persistent -nopaginate"

RUN apt-get -qq update \
    && apt-get install -yq --no-install-recommends \
        libeigen3-dev \
        libfftw3-dev \
        libgl1-mesa-dev \
        libpng-dev \
        libqt5opengl5-dev \
        libqt5svg5-dev \
        libtiff5-dev \
        python3 \
        qtbase5-dev \
        zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*

# Build and install MRtrix3 from the source code in the build context,
#   i.e. the MRtrix3 source tree from which "docker build" is invoked;
#   to build a particular version, check out that version prior to "docker build".
# Content excluded from the build context is listed in ".dockerignore";
#   this includes version control metadata,
#   so the version reported by MRtrix3 commands within the image is
#   the contents of MRTRIX_BASE_VERSION in core/version.h,
#   which is updated to the name of the forthcoming tag prior to its creation.
# "./build clean" removes any executables compiled outside of the image.
# The testing commands are also compiled and retained (testing/bin/),
#   so that the test suite can be executed against the image
#   without compiling anything:
#   see MRTRIX_TESTING_BINDIR in run_tests, and .github/workflows/release_checks.yml.
# TODO Once the CMake build system on the "dev" branch is adopted:
#   - "./configure" & "./build" are replaced by "cmake -B ..." & "cmake --build ...",
#     with the number of jobs provided explicitly to "cmake --build -j";
#   - the base version is instead set in the top-level CMakeLists.txt "project(... VERSION ...)",
#     and cmake/FindVersion.cmake falls back to it in the absence of ".git";
#   - .dockerignore must additionally exclude any CMake build directories in the source tree;
#   - the testing commands are built by -DMRTRIX_BUILD_TESTS=ON (testing/tools/),
#     and test execution is via ctest rather than run_tests.
ARG MAKE_JOBS
WORKDIR /opt/mrtrix3
COPY . .
RUN python3 ./configure $MRTRIX3_CONFIGURE_FLAGS \
    && python3 ./build clean \
    && NUMBER_OF_PROCESSORS=$MAKE_JOBS python3 ./build $MRTRIX3_BUILD_FLAGS \
    && cd testing \
    && NUMBER_OF_PROCESSORS=$MAKE_JOBS python3 ../build $MRTRIX3_BUILD_FLAGS \
    && cd .. \
    && rm -rf tmp testing/tmp

# Download minified ART ACPCdetect (V2.0).
FROM base-builder AS acpcdetect-installer
WORKDIR /opt/art
RUN curl -fsSL https://osf.io/73h5s/download \
    | tar xz --strip-components 1

# Download minified ANTs (2.3.4-2).
FROM base-builder AS ants-installer
WORKDIR /opt/ants
RUN curl -fsSL https://osf.io/yswa4/download \
    | tar xz --strip-components 1

# Download FreeSurfer files.
FROM base-builder AS freesurfer-installer
WORKDIR /opt/freesurfer
RUN curl -fsSLO https://raw.githubusercontent.com/freesurfer/freesurfer/v7.1.1/distribution/FreeSurferColorLUT.txt

# Download minified FSL (6.0.7.7)
FROM base-builder AS fsl-installer
WORKDIR /opt/fsl
RUN curl -fsSL https://osf.io/ph9ex/download \
    | tar xz --strip-components 1

# Build final image.
FROM base AS final

# Install runtime system dependencies.
RUN apt-get -qq update \
    && apt-get install -yq --no-install-recommends \
        binutils \
        dc \
        less \
        libfftw3-single3 \
        libfftw3-double3 \
        libgl1-mesa-glx \
        libgomp1 \
        liblapack3 \
        libpng16-16 \
        libqt5core5a \
        libqt5gui5 \
        libqt5network5 \
        libqt5svg5 \
        libqt5widgets5 \
        libquadmath0 \
        libtiff5-dev \
        python3 \
        python3-distutils \
        procps \
    && rm -rf /var/lib/apt/lists/*

COPY --from=acpcdetect-installer /opt/art /opt/art
COPY --from=ants-installer /opt/ants /opt/ants
COPY --from=freesurfer-installer /opt/freesurfer /opt/freesurfer
COPY --from=fsl-installer /opt/fsl /opt/fsl
COPY --from=mrtrix3-builder /opt/mrtrix3 /opt/mrtrix3

ENV ANTSPATH="/opt/ants/bin" \
    ARTHOME="/opt/art" \
    FREESURFER_HOME="/opt/freesurfer" \
    FSLDIR="/opt/fsl" \
    FSLOUTPUTTYPE="NIFTI_GZ" \
    FSLMULTIFILEQUIT="TRUE" \
    FSLTCLSH="/opt/fsl/bin/fsltclsh" \
    FSLWISH="/opt/fsl/bin/fslwish" \
    PATH="/opt/mrtrix3/bin:/opt/ants/bin:/opt/art/bin:/opt/fsl/share/fsl/bin:$PATH"

# Fix "Singularity container cannot load libQt5Core.so.5" on CentOS 7
RUN strip --remove-section=.note.ABI-tag /usr/lib/x86_64-linux-gnu/libQt5Core.so.5 \
    && ldconfig \
    && apt-get purge -yq binutils

RUN ln -s /usr/bin/python3 /usr/bin/python

CMD ["/bin/bash"]
