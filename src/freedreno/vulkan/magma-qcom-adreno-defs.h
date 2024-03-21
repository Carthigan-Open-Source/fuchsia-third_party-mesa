// Copyright 2024 The Fuchsia Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MAGMA_QCOM_ADRENO_DEFS_H
#define MAGMA_QCOM_ADRENO_DEFS_H

#include <lib/magma/magma_common_defs.h>

#define MAGMA_VENDOR_VERSION_QCOM 1

enum MagmaQcomAdrenoQuery {
   // Returns the size of the virtual address region where client buffers may be mapped (simple result)
   kMagmaQcomAdrenoQueryMappableClientSize = MAGMA_QUERY_VENDOR_PARAM_0,
   // Returns result of integration test run (simple result)
   kMagmaQcomAdrenoQuerySelfTestResult = MAGMA_QUERY_VENDOR_PARAM_0 + 1000,
};

#endif /* MAGMA_QCOM_ADRENO_DEFS_H */
