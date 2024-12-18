#!/bin/bash

set -e

if [ ! -f meson_options.txt ]; then
    echo "Run this script from the repo root"
    exit 1
fi

BIN_DIR=$(dirname "$0")
ROOT_DIR=$BIN_DIR/../../..

PYTHON_BUILD=generate_android_build.py

REGEN=0
TARGET="aosp"

for arg in "$@"; do
  if [ "$arg" == "-regen" ]; then
    REGEN=1
  fi
  if [ "$arg" == "-starnix" ]; then
    TARGET="starnix"
  fi
done

if [ ! -f $PYTHON_BUILD ]; then
    REGEN=1
fi

if [ "$REGEN" == "1" ]; then
    time python3 $BIN_DIR/generate_python_build.py
else
    echo "Python build found; use -regen to regenerate it"
fi

echo "TARGET: ${TARGET}"

# Always generate Android.bp because it's fast
PYTHONPATH=$BIN_DIR python3 generate_android_build.py --config="meson_to_hermetic/${TARGET}.toml"

source $ROOT_DIR/build/envsetup.sh

if [ "${TARGET}" == "starnix" ]; then
    lunch trout_arm64-trunk_staging-userdebug
else
    lunch aurora-trunk_staging-userdebug
fi

m vulkan_freedreno
