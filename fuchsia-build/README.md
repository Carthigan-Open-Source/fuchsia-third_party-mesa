# Reference

This build structure is mirrored from:

https://fuchsia.googlesource.com/sdk-samples/drivers

To incorporate updates:

- check out the reference repo
- in MODULE.bazel, sync dependencies and overrides (NOTE, our version includes fuchsia-build in local paths and ensure_file labels)
- run `git submodule` in the reference repo to see the `fuchsia-infra-bazel-rules` hash to be used in build.sh
- for cipd based dependencies (bazel_sdk, rules_fuchsia, clang), sync manifests/* to fuchsia-build/manifests (or resolve the latest CIPD versions with `cipd ensure-file-resolve`)
- update fuchsia_api_level in fuchsia-build/sdk/package_utils.bzl

# Build

Run the following command:

```
./fuchsia-build/build.sh
```

# Upload

Run the following command:

```
./fuchsia-build/build.sh --upload
```


# Manual Setup

Fetch submodule:

NOTE: git submodule not used because AOSP doesn't allow it.

```
git clone https://fuchsia.googlesource.com/fuchsia-infra-bazel-rules fuchsia-build/third_party/fuchsia-infra-bazel-rules
```

Bootstrap:

```
fuchsia-build/third_party/fuchsia-infra-bazel-rules/scripts/bootstrap.sh
```

Fetch the toolchain (separately from the SDK):

```
./.cipd_client ensure -root fuchsia-build/toolchain/clang -ensure-file fuchsia-build/manifests/clang.ensure
```

# Building with a local SDK

If you are iterating on changes within fuchsia you can include the local SDK with the following steps.

Add the sdk to your fuchsia build rules:

```
fx add-test //sdk:final_fuchsia_sdk_head_only
```

Build the fuchsia sdk:

```
fx build //sdk:final_fuchsia_sdk
```

Build this repository with `-override`:

```
./fuchsia-build/build.sh --override

```
