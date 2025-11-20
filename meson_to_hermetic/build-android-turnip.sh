#!/bin/bash

set -e

if [ "${ANDROID_BUILD_TOP}" == "" ]; then
  echo "Can't find ANDROID_BUILD_TOP"
  exit 1
fi

BIN_DIR=$(dirname "$0")

"${BIN_DIR}/generate-android-turnip.sh" $@

source "${ANDROID_BUILD_TOP}/build/envsetup.sh"

m vulkan.freedreno
