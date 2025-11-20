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

"""Utils that are useful when invoking other build systems."""

load(
    "@rules_fuchsia//fuchsia:defs.bzl",
    "fuchsia_package_resource",
)
load("@bazel_skylib//rules:write_file.bzl", "write_file")

def driver_manifests(name, icd_so_filename, api_version = "1.1.0"):
    """Targets to create ICD manifest and metadata json files.

    Args:
      name: ICD target name
      icd_so_filename: complete filename of the ICD shared library.
      api_version: Vulkan API version to report.
    Returns:
      list of target names that need to be packaged."""
    write_file(name = "_%s_manifest" % name, out = name + ".manifest", content = ["""{
  "file_format_version": "1.0.0",
  "ICD": {
    "library_path": "%s",
    "api_version": "%s"
  }
}""" % (icd_so_filename, api_version)])
    fuchsia_package_resource(
        name = "_%s_manifest_resource" % name,
        src = ":_%s_manifest" % name,
        dest = "meta/icd.d/%s.json" % icd_so_filename,
        tags = ["manual"],
        visibility = ["//visibility:private"],
    )

    write_file(
        name = "_%s_metadata" % name,
        out = name + ".metadata",
        content = ["""
{
    "file_path": "lib/%s",
    "library_path": "%s",
    "version": 1,
    "manifest_path": "meta/icd.d/%s.json"
}""" %
                   (icd_so_filename, icd_so_filename, icd_so_filename)],
    )
    fuchsia_package_resource(
        name = "_%s_metadata_resource" % name,
        src = ":_%s_metadata" % name,
        dest = "meta/metadata/metadata.json",
        tags = ["manual"],
        visibility = ["//visibility:private"],
    )

    return [":_%s_manifest_resource" % name, ":_%s_metadata_resource" % name]
