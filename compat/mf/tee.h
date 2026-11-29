/* SPDX-License-Identifier: MIT */
#ifndef TEE_H
#define TEE_H
#include <mftransform.h>

/* a 1-in, `outputs`-out pass-through transform (see tee.c) */
HRESULT tee_transform_create(DWORD outputs, IMFMediaType *type, IMFTransform **out);

#endif
