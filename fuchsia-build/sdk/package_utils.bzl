"""
Copyright © 2024 Google, LLC

Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice (including the next
paragraph) shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
IN THE SOFTWARE.
"""

"""Rules for packaging an ICD into a package."""

load(
    "@rules_fuchsia//fuchsia:defs.bzl",
    "fuchsia_component",
    "fuchsia_package",
    "fuchsia_package_resource",
)
load("utils.bzl", "driver_manifests")

def fuchsia_icd_package(name, shlib_target, manifest_target):
    """Generate the set of targets to package an ICD.

    Args:
      name: ICD target name
      src: target to use as an input.
    """

    icd_so_filename = "%s.so" % name
    symbol_file = "%s_symbols.tar" % name
    stamp_file = "%s_symbols.stamp" % name

    native.genrule(
        name = "_%s_strip" % name,
        srcs = [shlib_target],
        outs = [
            icd_so_filename,
            symbol_file,
            stamp_file,
        ],
        tools = [
            "//fuchsia-build/toolchain:llvm-strip",
            "//fuchsia-build/tools:buildidtool",
        ],
        cmd = "$(location //fuchsia-build/toolchain:llvm-strip) --strip-all $(location %s) -o $(location %s) && \
            $(location //fuchsia-build/tools:buildidtool) -build-id-dir=symbols -entry .debug=$(location %s) -stamp=$(location %s) && \
            tar -C symbols --dereference -cf $(location %s) ." %
              (shlib_target, icd_so_filename, shlib_target, stamp_file, symbol_file),
    )

    fuchsia_package_resource(
        name = "_%s_resource" % name,
        src = icd_so_filename,
        dest = "lib/%s" % icd_so_filename,
        tags = ["manual"],
        visibility = ["//visibility:private"],
    )

    icd_driver_manifests = driver_manifests(
        name = "%s_manifests" % name,
        icd_so_filename = icd_so_filename,
    )

    fuchsia_component(
        name = "_%s_component" % name,
        manifest = manifest_target,
        deps = [
            ":_%s_resource" % name,
        ] + icd_driver_manifests,
    )

    fuchsia_package(
        name = name,
        components = [":_%s_component" % name],
        fuchsia_api_level = "32",
    )
