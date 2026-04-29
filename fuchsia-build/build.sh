#!/bin/bash
# Copyright 2024 The Fuchsia Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

set -e

CIPD_PACKAGE_ROOT="fuchsia_internal/lib/vulkan/libvulkan_freedreno"

BAZEL_RULES_DIR="fuchsia-build/third_party/fuchsia-infra-bazel-rules"
BAZEL_RULES_HASH="6dba3051f6d2f9c7d80b920e0abb3c41ad873d9b"

PLATFORMS_DIR="fuchsia-build/third_party/platforms"
PLATFORMS_HASH="5cf94563e35494b0dab15435868dd7f9e3cab2c8"

PROTOBUF_DIR="fuchsia-build/third_party/protobuf"
PROTOBUF_HASH="a978b75794a6ce4547c9db08a115c458d9190934"

RULESCC_DIR="fuchsia-build/third_party/rules_cc"
RULESCC_HASH="a1162270a0bb680190e8b4f3dab066f15a1ede6c"

SETUP_BAZEL=true
EXECUTE_BUILD=true
# If true, CIPD packages will be manually uploaded.
UPLOAD_PACKAGES=false
# If specified, the build will use a local SDK at the HEAD API level.
SDK_OVERRIDE=""
# If specified, infra uses this to upload the packages created here.
CIPD_YAML_MANIFEST=""
# For infra to specify the magma-dev branch, since they use a minimal git checkout.
MAGMA_DEV_OVERRIDE=""

while [[ $# -gt 0 ]]; do
  case "$1" in
    --dry)
      echo "Dry run, no CIPD packages will be uploaded"
      UPLOAD_PACKAGES=false
      shift
      ;;
    --upload)
      echo "Uploading CIPD packages on successful build"
      UPLOAD_PACKAGES=true
      shift
      ;;
    --override)
      echo "Overriding SDK with in-tree version"
      SDK_OVERRIDE="-override"
      shift
      ;;
    --cipd-yaml-manifest)
      echo "Creating cipd YAML manifest at: ${CIPD_YAML_MANIFEST}"
      CIPD_YAML_MANIFEST="$2"
      UPLOAD_PACKAGES=false
      shift
      shift
      ;;
    --magma-dev)
      echo "Overriding branch to magma-dev"
      MAGMA_DEV_OVERRIDE="magma-dev"
      shift
      ;;
    *)
      exit "Unrecognized argument: $1"
      shift
      ;;
  esac
done

# move to the root of the repo
SCRIPT_DIR=$(dirname "$0")
cd "${SCRIPT_DIR}/../"

mkdir -p out

BRANCH="$(git rev-parse --abbrev-ref --symbolic-full-name @{u} 2>/dev/null || echo "unknown")"
if [ "${MAGMA_DEV_OVERRIDE}" != "" ]; then
  BRANCH='magma-dev'
elif [ "${BRANCH}" == "origin/main" ]; then
  BRANCH='main'
elif [ "${BRANCH}" == "origin/magma-dev" ]; then
  BRANCH='magma-dev'
else
  echo "Upstream branch not recognized (${BRANCH}); defaulting to main"
  BRANCH='main'
fi

# Don't allow uploading if there are local changes
if "${UPLOAD_PACKAGES}"; then
  if [[ -n "$(git status -uno --porcelain)" ]]; then
    echo "Please don't upload local changes to CIPD, use --dry to build without uploading."
    exit 1
  fi
  if [[ -n "$(git log origin/${BRANCH}..HEAD)" ]]; then
    echo "Please don't upload local commits to CIPD, use --dry to build without uploading."
    exit 1
  fi
fi

GIT_REV=`git rev-parse HEAD`
GIT_REPO="https://fuchsia.googlesource.com/third_party/mesa/+/refs/heads/${BRANCH}"

CIPD_CLIENT="cipd"
if [ -f ".cipd_client" ]; then
  CIPD_CLIENT=$(readlink -f ".cipd_client")
fi

# setup bazel
if [ -d "${BAZEL_RULES_DIR}" ]; then
  SETUP_BAZEL=false
fi
if ${SETUP_BAZEL}; then

    git clone https://fuchsia.googlesource.com/fuchsia-infra-bazel-rules "${BAZEL_RULES_DIR}"
    git -C "${BAZEL_RULES_DIR}" checkout "${BAZEL_RULES_HASH}"

    git clone https://fuchsia.googlesource.com/third_party/github.com/bazelbuild/platforms "${PLATFORMS_DIR}"
    git -C "${PLATFORMS_DIR}" checkout "${PLATFORMS_HASH}"

    git clone https://fuchsia.googlesource.com/third_party/protobuf "${PROTOBUF_DIR}"
    git -C "${PROTOBUF_DIR}" checkout "${PROTOBUF_HASH}"

    git clone https://fuchsia.googlesource.com/third_party/github.com/bazelbuild/rules_cc "${RULESCC_DIR}"
    git -C "${RULESCC_DIR}" checkout "${RULESCC_HASH}"

    "${BAZEL_RULES_DIR}/scripts/bootstrap.sh"
    # If bootstrap installed a local cipd client use that.
    if [ -f ".cipd_client" ]; then
      CIPD_CLIENT=$(readlink -f ".cipd_client")
    fi

    $CIPD_CLIENT ensure -root fuchsia-build/toolchain/clang -ensure-file fuchsia-build/manifests/clang.ensure
    $CIPD_CLIENT ensure -root fuchsia-build/tools/buildidtool -ensure-file fuchsia-build/manifests/buildidtool.ensure
    $CIPD_CLIENT ensure -root fuchsia-build/tools/bison -ensure-file fuchsia-build/manifests/bison.ensure
    $CIPD_CLIENT ensure -root fuchsia-build/tools/flex -ensure-file fuchsia-build/manifests/flex.ensure
    $CIPD_CLIENT ensure -root fuchsia-build/tools/m4 -ensure-file fuchsia-build/manifests/m4.ensure
    $CIPD_CLIENT ensure -root fuchsia-build/tools/cmake -ensure-file fuchsia-build/manifests/cmake.ensure
    $CIPD_CLIENT ensure -root fuchsia-build/tools/ninja -ensure-file fuchsia-build/manifests/ninja.ensure

    git clone https://fuchsia.googlesource.com/third_party/glslang fuchsia-build/tools/glslang
    git clone https://fuchsia.googlesource.com/third_party/spirv-tools fuchsia-build/tools/glslang/External/spirv-tools
    git clone https://fuchsia.googlesource.com/third_party/spirv-headers fuchsia-build/tools/glslang/External/spirv-tools/external/spirv-headers
    mkdir fuchsia-build/tools/glslang/build
    fuchsia-build/tools/cmake/bin/cmake -G Ninja \
      -DCMAKE_MAKE_PROGRAM=$PWD/fuchsia-build/tools/ninja/bin/ninja \
      -DCMAKE_C_COMPILER=$PWD/fuchsia-build/toolchain/clang/bin/clang \
      -B fuchsia-build/tools/glslang/build fuchsia-build/tools/glslang
    fuchsia-build/tools/ninja/bin/ninja -C fuchsia-build/tools/glslang/build
fi

export PATH=$PWD/fuchsia-build/tools/bison/bin/:$PATH
export BISON_PKGDATADIR=$PWD/fuchsia-build/tools/bison/share/bison

export PATH=$PWD/fuchsia-build/tools/flex/bin/:$PATH
export PATH=$PWD/fuchsia-build/tools/m4/bin/:$PATH
export M4=$PWD/fuchsia-build/tools/m4/bin/m4

# setup the meson_to_hermetic build environment
if ${EXECUTE_BUILD}; then
    # Workaround for corp Airlock provider of python packages (b/466163538)
    # Infra doesn't seem to have or need this.
    gpkg setup || true

    pushd meson_to_hermetic
    ./setup-venv.sh
    source venv/bin/activate
    popd

    # build release
    meson_to_hermetic/build-fuchsia-turnip.sh $SDK_OVERRIDE

    # build debug
    meson_to_hermetic/build-fuchsia-turnip.sh $SDK_OVERRIDE -debug
fi

function create_cipd_package() {
  local suffix=$1
  local cipd_package_directory="out/cipd-${suffix}"
  local cipd_yaml_file="out/cipd-${suffix}.yaml"
  local generated_cipd_file="out/cipd-${suffix}.cipd"

  # Create the CIPD yaml file
  tee <<EOF > "${cipd_yaml_file}"
package: ${CIPD_PACKAGE_ROOT}-${suffix}
root: cipd-${suffix}
install_mode: copy
data:
  - dir: .
EOF

  echo
  echo "Creating ${suffix} package..."

  rm -rf "${cipd_package_directory}"
  mkdir -p "${cipd_package_directory}"

  if [ "$suffix" == "release" ]; then
    bazel_out_dir="bazel-out/aarch64-opt"
  else
    bazel_out_dir="bazel-out/aarch64-dbg"
  fi

  find_cmd="find -L ${bazel_out_dir}* -name \"vulkan_freedreno.far\""
  package_file=$(eval "${find_cmd}")

  cp -v "${package_file}" "${cipd_package_directory}"
  cp -v CREDITS.fuchsia "${cipd_package_directory}"
  cp -v fuchsia-build/package/readme "${cipd_package_directory}/README.fuchsia"
  git log -n1 > "${cipd_package_directory}/VERSION"

  $CIPD_CLIENT pkg-build -out "${generated_cipd_file}" -pkg-def "${cipd_yaml_file}"

  if "${UPLOAD_PACKAGES}"; then
    cipd pkg-register "${generated_cipd_file}" \
      -tag "git_repository:${GIT_REPO}" \
      -tag "git_revision:${GIT_REV}"
  fi
}

function create_cipd_symbols_package() {
  local suffix=$1
  local cipd_package_directory="out/cipd-symbols-${suffix}"
  local cipd_yaml_file="out/cipd-symbols-${suffix}.yaml"
  local generated_cipd_file="out/cipd-symbols-${suffix}.cipd"

  # Create the CIPD yaml file
  tee <<EOF > "${cipd_yaml_file}"
package: ${CIPD_PACKAGE_ROOT}-${suffix}-symbols
root: cipd-symbols-${suffix}
install_mode: copy
data:
  - dir: .
EOF

  echo
  echo "Creating ${suffix} symbols package..."

  rm -rf "${cipd_package_directory}"
  mkdir -p "${cipd_package_directory}"

  if [ "$suffix" == "release" ]; then
    bazel_out_dir="bazel-out/aarch64-opt"
  else
    bazel_out_dir="bazel-out/aarch64-dbg"
  fi

  find_cmd="find -L ${bazel_out_dir}* -name \"vulkan_freedreno_symbols.tar\""
  symbols_tar_file=$(eval "${find_cmd}")

  tar -C "${cipd_package_directory}" -xf "${symbols_tar_file}"

  $CIPD_CLIENT pkg-build -out "${generated_cipd_file}" -pkg-def "${cipd_yaml_file}"

  if "${UPLOAD_PACKAGES}"; then
    cipd pkg-register "${generated_cipd_file}" \
      -tag "git_repository:${GIT_REPO}" \
      -tag "git_revision:${GIT_REV}"
  fi
}

create_cipd_package "release"
create_cipd_package "debug"
create_cipd_symbols_package "release"
create_cipd_symbols_package "debug"

if [[ -n "$CIPD_YAML_MANIFEST" ]]; then
  tee <<EOF > "${CIPD_YAML_MANIFEST}"
[
    {
        "path": "out/cipd-release.yaml",
        "tags": {
            "git_repository": "${GIT_REPO}",
            "git_revision": "${GIT_REV}"
        }
    },
    {
        "path": "out/cipd-debug.yaml",
        "tags": {
            "git_repository": "${GIT_REPO}",
            "git_revision": "${GIT_REV}"
        }
    },
    {
        "path": "out/cipd-symbols-release.yaml",
        "tags": {
            "git_repository": "${GIT_REPO}",
            "git_revision": "${GIT_REV}"
        }
    },
    {
        "path": "out/cipd-symbols-debug.yaml",
        "tags": {
            "git_repository": "${GIT_REPO}",
            "git_revision": "${GIT_REV}"
        }
    }
]
EOF
fi
