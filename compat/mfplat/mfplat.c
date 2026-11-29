/*
 * mfplat.dll wrapper for PCMark 10 under Proton (linux-steam-3dmark-helper).
 *
 * PCMark 10's Video Conferencing workload (PCMark10-Chat.exe) imports
 * MFCreateVideoMediaTypeFromBitMapInfoHeaderEx, which Wine's mfplat only has as a stub:
 * the call aborts the encoder thread and the whole PCMark 10 run ends in ERROR.
 *
 * This DLL implements that one function and forwards every other export to Proton's own
 * mfplat, installed next to it as mfplat_wine.dll (see exports.txt / build.sh). It is
 * only placed in PCMark 10's prefix, with a native,builtin override for mfplat.
 *
 * SPDX-License-Identifier: MIT
 */
#define COBJMACROS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>

/* imported from the real (Wine) mfplat, which implements these */
HRESULT WINAPI wine_MFCreateVideoMediaTypeFromSubtype(const GUID *subtype, IMFVideoMediaType **type);
HRESULT WINAPI wine_MFGetStrideForBitmapInfoHeader(DWORD format, DWORD width, LONG *stride);
HRESULT WINAPI wine_MFCalculateImageSize(REFGUID subtype, UINT32 width, UINT32 height, UINT32 *size);

static GUID subtype_from_bih(const BITMAPINFOHEADER *bih)
{
    GUID g = MFVideoFormat_Base; /* {XXXXXXXX-0000-0010-8000-00AA00389B71} */

    if (bih->biCompression == BI_RGB || bih->biCompression == BI_BITFIELDS)
    {
        switch (bih->biBitCount)
        {
        case 32: return MFVideoFormat_RGB32;
        case 24: return MFVideoFormat_RGB24;
        case 16: return MFVideoFormat_RGB555;
        case 8: return MFVideoFormat_RGB8;
        default: return GUID_NULL;
        }
    }
    g.Data1 = bih->biCompression; /* FOURCC formats: NV12, YUY2, I420, ... */
    return g;
}

HRESULT WINAPI MFCreateVideoMediaTypeFromBitMapInfoHeaderEx(const BITMAPINFOHEADER *bih, UINT32 size,
        DWORD par_x, DWORD par_y, MFVideoInterlaceMode interlace, QWORD flags, DWORD fps_num,
        DWORD fps_den, DWORD max_bitrate, IMFVideoMediaType **out)
{
    IMFVideoMediaType *type;
    UINT32 width, height, sample_size = 0;
    LONG stride = 0;
    GUID subtype;
    HRESULT hr;

    if (!bih || !out || size < sizeof(*bih)) return E_INVALIDARG;
    *out = NULL;

    subtype = subtype_from_bih(bih);
    if (IsEqualGUID(&subtype, &GUID_NULL)) return MF_E_INVALIDMEDIATYPE;
    width = bih->biWidth;
    height = bih->biHeight < 0 ? -bih->biHeight : bih->biHeight;

    if (FAILED(hr = wine_MFCreateVideoMediaTypeFromSubtype(&subtype, &type))) return hr;

    IMFVideoMediaType_SetUINT64(type, &MF_MT_FRAME_SIZE, ((UINT64)width << 32) | height);
    if (SUCCEEDED(wine_MFGetStrideForBitmapInfoHeader(subtype.Data1, width, &stride)))
    {
        /* bottom-up RGB bitmaps have a negative stride */
        if (bih->biHeight > 0 && (bih->biCompression == BI_RGB || bih->biCompression == BI_BITFIELDS))
            stride = -stride;
        IMFVideoMediaType_SetUINT32(type, &MF_MT_DEFAULT_STRIDE, (UINT32)stride);
    }
    sample_size = bih->biSizeImage;
    if (!sample_size) wine_MFCalculateImageSize(&subtype, width, height, &sample_size);
    if (sample_size) IMFVideoMediaType_SetUINT32(type, &MF_MT_SAMPLE_SIZE, sample_size);
    IMFVideoMediaType_SetUINT32(type, &MF_MT_FIXED_SIZE_SAMPLES, TRUE);
    IMFVideoMediaType_SetUINT32(type, &MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
    if (par_x && par_y)
        IMFVideoMediaType_SetUINT64(type, &MF_MT_PIXEL_ASPECT_RATIO, ((UINT64)par_x << 32) | par_y);
    IMFVideoMediaType_SetUINT32(type, &MF_MT_INTERLACE_MODE, interlace);
    if (fps_num && fps_den)
        IMFVideoMediaType_SetUINT64(type, &MF_MT_FRAME_RATE, ((UINT64)fps_num << 32) | fps_den);
    if (max_bitrate) IMFVideoMediaType_SetUINT32(type, &MF_MT_AVG_BITRATE, max_bitrate);
    (void)flags; /* MFVideoFlags: no attribute needed for PCMark's uncompressed input */

    *out = type;
    return S_OK;
}

/* ---------------------------------------------------------------------------------------
 * Event queue wrapper.
 *
 * PCMark's own media source announces its stream with MEUpdatedStream on the first start.
 * Wine's media session subscribes to streams only on MENewStream, so it never sees
 * MEStreamStarted and the session hangs in "starting sources". A stream that was never
 * announced before is new by definition: queue MENewStream for it instead.
 * ------------------------------------------------------------------------------------- */
HRESULT WINAPI wine_MFCreateEventQueue(IMFMediaEventQueue **queue);
HRESULT WINAPI wine_MFCreateMediaEvent(MediaEventType type, REFGUID ext, HRESULT status,
        const PROPVARIANT *value, IMFMediaEvent **event);

static IUnknown *announced[256];
static LONG announced_count;
static SRWLOCK announced_lock = SRWLOCK_INIT;

/* returns TRUE if `stream` was not announced before (and records it) */
static BOOL first_announcement(IUnknown *stream)
{
    BOOL first = TRUE;
    LONG i;

    AcquireSRWLockExclusive(&announced_lock);
    for (i = 0; i < announced_count; i++)
        if (announced[i] == stream) { first = FALSE; break; }
    if (first) announced[announced_count++ % ARRAYSIZE(announced)] = stream;
    if (announced_count > (LONG)ARRAYSIZE(announced)) announced_count = ARRAYSIZE(announced);
    ReleaseSRWLockExclusive(&announced_lock);
    return first;
}

struct queue
{
    IMFMediaEventQueue IMFMediaEventQueue_iface;
    LONG refcount;
    IMFMediaEventQueue *wine;
};

static struct queue *queue_from(IMFMediaEventQueue *iface)
{
    return CONTAINING_RECORD(iface, struct queue, IMFMediaEventQueue_iface);
}

static HRESULT WINAPI queue_QueryInterface(IMFMediaEventQueue *iface, REFIID riid, void **out)
{
    if (IsEqualIID(riid, &IID_IMFMediaEventQueue) || IsEqualIID(riid, &IID_IUnknown))
    {
        *out = iface;
        IMFMediaEventQueue_AddRef(iface);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI queue_AddRef(IMFMediaEventQueue *iface)
{
    return InterlockedIncrement(&queue_from(iface)->refcount);
}

static ULONG WINAPI queue_Release(IMFMediaEventQueue *iface)
{
    struct queue *queue = queue_from(iface);
    ULONG refcount = InterlockedDecrement(&queue->refcount);

    if (!refcount)
    {
        IMFMediaEventQueue_Release(queue->wine);
        HeapFree(GetProcessHeap(), 0, queue);
    }
    return refcount;
}

static HRESULT WINAPI queue_GetEvent(IMFMediaEventQueue *iface, DWORD flags, IMFMediaEvent **event)
{
    return IMFMediaEventQueue_GetEvent(queue_from(iface)->wine, flags, event);
}

static HRESULT WINAPI queue_BeginGetEvent(IMFMediaEventQueue *iface, IMFAsyncCallback *callback, IUnknown *state)
{
    return IMFMediaEventQueue_BeginGetEvent(queue_from(iface)->wine, callback, state);
}

static HRESULT WINAPI queue_EndGetEvent(IMFMediaEventQueue *iface, IMFAsyncResult *result, IMFMediaEvent **event)
{
    return IMFMediaEventQueue_EndGetEvent(queue_from(iface)->wine, result, event);
}

static MediaEventType fix_type(MediaEventType type, IUnknown *stream)
{
    if (type == MENewStream && stream) first_announcement(stream);
    else if (type == MEUpdatedStream && stream && first_announcement(stream)) type = MENewStream;
    return type;
}

static HRESULT WINAPI queue_QueueEvent(IMFMediaEventQueue *iface, IMFMediaEvent *event)
{
    struct queue *queue = queue_from(iface);
    MediaEventType type, fixed;
    PROPVARIANT value;
    IMFMediaEvent *copy;
    HRESULT status, hr;
    GUID ext;

    if (event && SUCCEEDED(IMFMediaEvent_GetType(event, &type))
            && (type == MENewStream || type == MEUpdatedStream))
    {
        PropVariantInit(&value);
        IMFMediaEvent_GetValue(event, &value);
        fixed = fix_type(type, value.vt == VT_UNKNOWN ? value.punkVal : NULL);
        if (fixed != type)
        {
            IMFMediaEvent_GetExtendedType(event, &ext);
            IMFMediaEvent_GetStatus(event, &status);
            if (SUCCEEDED(hr = wine_MFCreateMediaEvent(fixed, &ext, status, &value, &copy)))
            {
                hr = IMFMediaEventQueue_QueueEvent(queue->wine, copy);
                IMFMediaEvent_Release(copy);
            }
            PropVariantClear(&value);
            return hr;
        }
        PropVariantClear(&value);
    }
    return IMFMediaEventQueue_QueueEvent(queue->wine, event);
}

static HRESULT WINAPI queue_QueueEventParamVar(IMFMediaEventQueue *iface, MediaEventType type,
        REFGUID ext, HRESULT status, const PROPVARIANT *value)
{
    if (value && value->vt == VT_UNKNOWN) type = fix_type(type, value->punkVal);
    return IMFMediaEventQueue_QueueEventParamVar(queue_from(iface)->wine, type, ext, status, value);
}

static HRESULT WINAPI queue_QueueEventParamUnk(IMFMediaEventQueue *iface, MediaEventType type,
        REFGUID ext, HRESULT status, IUnknown *unk)
{
    type = fix_type(type, unk);
    return IMFMediaEventQueue_QueueEventParamUnk(queue_from(iface)->wine, type, ext, status, unk);
}

static HRESULT WINAPI queue_Shutdown(IMFMediaEventQueue *iface)
{
    return IMFMediaEventQueue_Shutdown(queue_from(iface)->wine);
}

static IMFMediaEventQueueVtbl queue_vtbl =
{
    queue_QueryInterface,
    queue_AddRef,
    queue_Release,
    queue_GetEvent,
    queue_BeginGetEvent,
    queue_EndGetEvent,
    queue_QueueEvent,
    queue_QueueEventParamVar,
    queue_QueueEventParamUnk,
    queue_Shutdown,
};

HRESULT WINAPI MFCreateEventQueue(IMFMediaEventQueue **out)
{
    struct queue *queue;
    HRESULT hr;

    if (!out) return E_POINTER;
    if (!(queue = HeapAlloc(GetProcessHeap(), 0, sizeof(*queue)))) return E_OUTOFMEMORY;
    if (FAILED(hr = wine_MFCreateEventQueue(&queue->wine)))
    {
        HeapFree(GetProcessHeap(), 0, queue);
        return hr;
    }
    queue->IMFMediaEventQueue_iface.lpVtbl = &queue_vtbl;
    queue->refcount = 1;
    *out = &queue->IMFMediaEventQueue_iface;
    return S_OK;
}
