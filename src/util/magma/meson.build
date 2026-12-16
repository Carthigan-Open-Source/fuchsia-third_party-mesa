# Mesa 3-D graphics library
#
# Copyright (C) 2022 Roman Stratiienko (r.stratiienko@gmail.com)
# SPDX-License-Identifier: MIT

files_u_magma = files(
  'u_magma.c',
  'u_magma.h',
  'u_magma_map.c',
  'u_magma_map.h',
  'u_magma_mmap.c',
  'u_magma_mmap.h',
  'magma_wait.h',
  'magma_wait.c',
)

_libmesa_u_magma = static_library(
  '_mesa_u_magma',
  [files_u_magma],
  include_directories : [inc_include, inc_util],
  gnu_symbol_visibility : 'hidden',
  build_by_default : false,
  dependencies: dep_magma,
)

idep_u_magma = declare_dependency(link_with: _libmesa_u_magma)
