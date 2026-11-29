/*
 * A tee as a Media Foundation transform: one input, N outputs, every input sample is
 * handed (same object, like a Windows tee node) to all outputs.
 *
 * Wine's media session does not support MF_TOPOLOGY_TEE_NODE ("Unsupported node type 3")
 * but does support transforms with several outputs, so mf.c swaps each resolved tee node
 * for a transform node holding this object.
 *
 * SPDX-License-Identifier: MIT
 */
#define COBJMACROS
#include <windows.h>
#include <mfapi.h>
#include <mftransform.h>
#include <mferror.h>

#include "tee.h"

static LONG log_budget = 40;
#define LOG(...) do { if (InterlockedDecrement(&log_budget) > 0) { char log_[200]; \
    wsprintfA(log_, "3dmark-helper tee: " __VA_ARGS__); OutputDebugStringA(log_); } } while (0)

struct tee
{
    IMFTransform IMFTransform_iface;
    LONG refcount;
    DWORD outputs;
    IMFMediaType *type;
    IMFSample *pending;
    SRWLOCK lock;
};

static struct tee *impl_from(IMFTransform *iface)
{
    return CONTAINING_RECORD(iface, struct tee, IMFTransform_iface);
}

static HRESULT WINAPI tee_QueryInterface(IMFTransform *iface, REFIID riid, void **out)
{
    if (IsEqualIID(riid, &IID_IMFTransform) || IsEqualIID(riid, &IID_IUnknown))
    {
        *out = iface;
        IMFTransform_AddRef(iface);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI tee_AddRef(IMFTransform *iface)
{
    return InterlockedIncrement(&impl_from(iface)->refcount);
}

static ULONG WINAPI tee_Release(IMFTransform *iface)
{
    struct tee *tee = impl_from(iface);
    ULONG refcount = InterlockedDecrement(&tee->refcount);

    if (!refcount)
    {
        if (tee->type) IMFMediaType_Release(tee->type);
        if (tee->pending) IMFSample_Release(tee->pending);
        HeapFree(GetProcessHeap(), 0, tee);
    }
    return refcount;
}

static HRESULT WINAPI tee_GetStreamLimits(IMFTransform *iface, DWORD *in_min, DWORD *in_max,
        DWORD *out_min, DWORD *out_max)
{
    struct tee *tee = impl_from(iface);
    *in_min = *in_max = 1;
    *out_min = *out_max = tee->outputs;
    return S_OK;
}

static HRESULT WINAPI tee_GetStreamCount(IMFTransform *iface, DWORD *inputs, DWORD *outputs)
{
    *inputs = 1;
    *outputs = impl_from(iface)->outputs;
    return S_OK;
}

static HRESULT WINAPI tee_GetStreamIDs(IMFTransform *iface, DWORD in_size, DWORD *in_ids,
        DWORD out_size, DWORD *out_ids)
{
    return E_NOTIMPL; /* sequential identifiers */
}

static BOOL valid_output(struct tee *tee, DWORD id)
{
    return id < tee->outputs;
}

static HRESULT WINAPI tee_GetInputStreamInfo(IMFTransform *iface, DWORD id, MFT_INPUT_STREAM_INFO *info)
{
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    memset(info, 0, sizeof(*info));
    info->dwFlags = MFT_INPUT_STREAM_WHOLE_SAMPLES | MFT_INPUT_STREAM_DOES_NOT_ADDREF;
    return S_OK;
}

static HRESULT WINAPI tee_GetOutputStreamInfo(IMFTransform *iface, DWORD id, MFT_OUTPUT_STREAM_INFO *info)
{
    if (!valid_output(impl_from(iface), id)) return MF_E_INVALIDSTREAMNUMBER;
    memset(info, 0, sizeof(*info));
    info->dwFlags = MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_WHOLE_SAMPLES;
    return S_OK;
}

static HRESULT WINAPI tee_GetAttributes(IMFTransform *iface, IMFAttributes **attributes)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI tee_GetInputStreamAttributes(IMFTransform *iface, DWORD id, IMFAttributes **attributes)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI tee_GetOutputStreamAttributes(IMFTransform *iface, DWORD id, IMFAttributes **attributes)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI tee_DeleteInputStream(IMFTransform *iface, DWORD id)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI tee_AddInputStreams(IMFTransform *iface, DWORD count, DWORD *ids)
{
    return E_NOTIMPL;
}

static HRESULT get_type(struct tee *tee, DWORD index, IMFMediaType **type)
{
    HRESULT hr = MF_E_NO_MORE_TYPES;

    AcquireSRWLockShared(&tee->lock);
    if (!index && tee->type)
    {
        IMFMediaType_AddRef((*type = tee->type));
        hr = S_OK;
    }
    ReleaseSRWLockShared(&tee->lock);
    return hr;
}

static HRESULT WINAPI tee_GetInputAvailableType(IMFTransform *iface, DWORD id, DWORD index, IMFMediaType **type)
{
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    return get_type(impl_from(iface), index, type);
}

static HRESULT WINAPI tee_GetOutputAvailableType(IMFTransform *iface, DWORD id, DWORD index, IMFMediaType **type)
{
    if (!valid_output(impl_from(iface), id)) return MF_E_INVALIDSTREAMNUMBER;
    return get_type(impl_from(iface), index, type);
}

/* the tee passes one format through: accept the first type, then only equal ones */
static HRESULT set_type(struct tee *tee, IMFMediaType *type, DWORD flags)
{
    DWORD equal;
    HRESULT hr = S_OK;

    if (!type) return S_OK;
    AcquireSRWLockExclusive(&tee->lock);
    if (tee->type && IMFMediaType_IsEqual(tee->type, type, &equal) != S_OK
            && (equal & (MF_MEDIATYPE_EQUAL_MAJOR_TYPES | MF_MEDIATYPE_EQUAL_FORMAT_TYPES))
                    != (MF_MEDIATYPE_EQUAL_MAJOR_TYPES | MF_MEDIATYPE_EQUAL_FORMAT_TYPES))
        hr = MF_E_INVALIDMEDIATYPE;
    else if (!(flags & MFT_SET_TYPE_TEST_ONLY) && !tee->type)
        IMFMediaType_AddRef((tee->type = type));
    ReleaseSRWLockExclusive(&tee->lock);
    return hr;
}

static HRESULT WINAPI tee_SetInputType(IMFTransform *iface, DWORD id, IMFMediaType *type, DWORD flags)
{
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    return set_type(impl_from(iface), type, flags);
}

static HRESULT WINAPI tee_SetOutputType(IMFTransform *iface, DWORD id, IMFMediaType *type, DWORD flags)
{
    if (!valid_output(impl_from(iface), id)) return MF_E_INVALIDSTREAMNUMBER;
    return set_type(impl_from(iface), type, flags);
}

static HRESULT WINAPI tee_GetInputCurrentType(IMFTransform *iface, DWORD id, IMFMediaType **type)
{
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    return get_type(impl_from(iface), 0, type) == S_OK ? S_OK : MF_E_TRANSFORM_TYPE_NOT_SET;
}

static HRESULT WINAPI tee_GetOutputCurrentType(IMFTransform *iface, DWORD id, IMFMediaType **type)
{
    if (!valid_output(impl_from(iface), id)) return MF_E_INVALIDSTREAMNUMBER;
    return get_type(impl_from(iface), 0, type) == S_OK ? S_OK : MF_E_TRANSFORM_TYPE_NOT_SET;
}

static HRESULT WINAPI tee_GetInputStatus(IMFTransform *iface, DWORD id, DWORD *flags)
{
    struct tee *tee = impl_from(iface);
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    AcquireSRWLockShared(&tee->lock);
    *flags = tee->pending ? 0 : MFT_INPUT_STATUS_ACCEPT_DATA;
    ReleaseSRWLockShared(&tee->lock);
    return S_OK;
}

static HRESULT WINAPI tee_GetOutputStatus(IMFTransform *iface, DWORD *flags)
{
    struct tee *tee = impl_from(iface);
    AcquireSRWLockShared(&tee->lock);
    *flags = tee->pending ? MFT_OUTPUT_STATUS_SAMPLE_READY : 0;
    ReleaseSRWLockShared(&tee->lock);
    return S_OK;
}

static HRESULT WINAPI tee_SetOutputBounds(IMFTransform *iface, LONGLONG lower, LONGLONG upper)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI tee_ProcessEvent(IMFTransform *iface, DWORD id, IMFMediaEvent *event)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI tee_ProcessMessage(IMFTransform *iface, MFT_MESSAGE_TYPE message, ULONG_PTR param)
{
    struct tee *tee = impl_from(iface);

    LOG("%p ProcessMessage %#x\n", tee, message);
    if (message == MFT_MESSAGE_COMMAND_FLUSH)
    {
        AcquireSRWLockExclusive(&tee->lock);
        if (tee->pending) IMFSample_Release(tee->pending);
        tee->pending = NULL;
        ReleaseSRWLockExclusive(&tee->lock);
    }
    return S_OK;
}

static HRESULT WINAPI tee_ProcessInput(IMFTransform *iface, DWORD id, IMFSample *sample, DWORD flags)
{
    struct tee *tee = impl_from(iface);
    HRESULT hr = S_OK;

    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (!sample) return E_POINTER;
    LOG("%p ProcessInput pending %p\n", tee, tee->pending);
    AcquireSRWLockExclusive(&tee->lock);
    if (tee->pending)
        hr = MF_E_NOTACCEPTING;
    else
        IMFSample_AddRef((tee->pending = sample));
    ReleaseSRWLockExclusive(&tee->lock);
    return hr;
}

static HRESULT WINAPI tee_ProcessOutput(IMFTransform *iface, DWORD flags, DWORD count,
        MFT_OUTPUT_DATA_BUFFER *buffers, DWORD *status)
{
    struct tee *tee = impl_from(iface);
    IMFSample *sample;
    DWORD i;

    *status = 0;
    LOG("%p ProcessOutput count %lu pending %p\n", tee, count, tee->pending);
    AcquireSRWLockExclusive(&tee->lock);
    sample = tee->pending;
    tee->pending = NULL;
    ReleaseSRWLockExclusive(&tee->lock);

    if (!sample)
    {
        for (i = 0; i < count; i++) buffers[i].dwStatus = MFT_OUTPUT_DATA_BUFFER_NO_SAMPLE;
        return MF_E_TRANSFORM_NEED_MORE_INPUT;
    }
    for (i = 0; i < count; i++)
    {
        if (buffers[i].pSample) IMFSample_Release(buffers[i].pSample);
        IMFSample_AddRef((buffers[i].pSample = sample));
        buffers[i].dwStatus = 0;
    }
    IMFSample_Release(sample);
    return S_OK;
}

static IMFTransformVtbl tee_vtbl =
{
    tee_QueryInterface,
    tee_AddRef,
    tee_Release,
    tee_GetStreamLimits,
    tee_GetStreamCount,
    tee_GetStreamIDs,
    tee_GetInputStreamInfo,
    tee_GetOutputStreamInfo,
    tee_GetAttributes,
    tee_GetInputStreamAttributes,
    tee_GetOutputStreamAttributes,
    tee_DeleteInputStream,
    tee_AddInputStreams,
    tee_GetInputAvailableType,
    tee_GetOutputAvailableType,
    tee_SetInputType,
    tee_SetOutputType,
    tee_GetInputCurrentType,
    tee_GetOutputCurrentType,
    tee_GetInputStatus,
    tee_GetOutputStatus,
    tee_SetOutputBounds,
    tee_ProcessEvent,
    tee_ProcessMessage,
    tee_ProcessInput,
    tee_ProcessOutput,
};

HRESULT tee_transform_create(DWORD outputs, IMFMediaType *type, IMFTransform **out)
{
    struct tee *tee;

    if (!outputs) return E_INVALIDARG;
    if (!(tee = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*tee)))) return E_OUTOFMEMORY;
    tee->IMFTransform_iface.lpVtbl = &tee_vtbl;
    tee->refcount = 1;
    tee->outputs = outputs;
    InitializeSRWLock(&tee->lock);
    if (type) IMFMediaType_AddRef((tee->type = type));
    *out = &tee->IMFTransform_iface;
    return S_OK;
}
