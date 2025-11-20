#!/bin/bash

set -e

if [ ! -f meson_options.txt ]; then
  echo "Run this script from the repo root"
  exit 1
fi

BIN_DIR=$(dirname "$0")

PYTHON_BUILD=generate_android_build.py

REGEN=0
TARGET="aosp"
TARGET_ARCH=""

for arg in "$@"; do
  if [ "$arg" == "-regen" ]; then
    REGEN=1
  fi
  if [ "$arg" == "-starnix" ]; then
    TARGET="starnix"
    TARGET_ARCH="aarch64"
  fi
  if [ "$arg" == "-starnix32" ]; then
    TARGET="starnix"
    TARGET_ARCH="arm"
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

CONFIG="--config=meson_to_hermetic/${TARGET}.toml"

if [ -n "${TARGET_ARCH}" ]; then
  CONFIG="${CONFIG} --config=meson_to_hermetic/${TARGET_ARCH}.toml"
fi

echo "CONFIG: ${CONFIG}"

# Always generate Android.bp because it's fast
PYTHONPATH=$BIN_DIR python3 generate_android_build.py ${CONFIG}

# Android Vulkan shared libraries must be named vulkan.something.so
sed -e "s/vulkan_freedreno/vulkan.freedreno/g" -i Android.bp
