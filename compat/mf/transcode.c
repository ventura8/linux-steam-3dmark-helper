/*
 * Media Foundation transcode API for PCMark 10 under Proton (linux-steam-3dmark-helper).
 *
 * PCMark 10's Video Editing workload transcodes with MFCreateTranscodeProfile and
 * MFCreateTranscodeTopology. Wine has neither (unimplemented exports: the calling thread
 * aborts and the workload waits forever). This implements both the way Windows documents
 * them: the profile holds audio, video and container attribute stores; the topology is
 * source stream -> encoder MFT -> stream of an MPEG-4 file sink, one branch per selected
 * stream. The media session's topology loader then inserts decoders and converters.
 *
 * SPDX-License-Identifier: MIT
 */
#define COBJMACROS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <mftransform.h>
#include <shlwapi.h>

#define LOG(...) do { char log_[1100]; wsprintfA(log_, "3dmark-helper mf: " __VA_ARGS__); OutputDebugStringA(log_); } while (0) /* wsprintf writes at most 1024 */

HRESULT WINAPI wine_MFCreateTopologyNode(MF_TOPOLOGY_TYPE type, IMFTopologyNode **node);
HRESULT WINAPI wine_MFCreateTopology(IMFTopology **topology);
HRESULT WINAPI wine_MFCreateSampleGrabberSinkActivate(IMFMediaType *type, IMFSampleGrabberSinkCallback *callback,
        IMFActivate **activate);
HRESULT WINAPI wine_MFCreateMPEG4MediaSink(IMFByteStream *stream, IMFMediaType *video,
        IMFMediaType *audio, IMFMediaSink **sink);
HRESULT WINAPI MFCreateCollection(IMFCollection **collection);
HRESULT WINAPI MFCreateMFByteStreamOnStream(IStream *stream, IMFByteStream **bytestream);
HRESULT WINAPI wine_MFTranscodeGetAudioOutputAvailableTypes(REFGUID subtype, DWORD flags,
        IMFAttributes *config, IMFCollection **types);

/* Wine has no AAC encoder. The helper's aacenc.dll (next to this DLL; FFmpeg's AAC encoder
 * behind the Windows encoder's MFT interface) is registered in-process, so MFTEnumEx finds
 * it. Without it, AAC output types are still listed (so the app configures its transcode)
 * and MFCreateTranscodeTopology leaves the audio stream out: video only, logged. */
static const CLSID CLSID_HelperAACEncoder =
    { 0x6f3c5e8a, 0x2b1d, 0x4c7e, { 0x9a, 0x41, 0x3d, 0x6b, 0x8e, 0x0f, 0x2a, 0x57 } };

static BOOL aac_encoder_registered(void)
{
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    static BOOL registered;
    BOOL pending;

    if (InitOnceBeginInitialize(&once, 0, &pending, NULL) && !pending) return registered;
    {
        MFT_REGISTER_TYPE_INFO in = { MFMediaType_Audio, MFAudioFormat_PCM }, out = { MFMediaType_Audio, MFAudioFormat_AAC };
        HRESULT (WINAPI *get_class)(REFCLSID, REFIID, void **);
        IMFActivate **activates = NULL;
        IClassFactory *factory;
        WCHAR path[MAX_PATH], *slash;
        UINT32 count = 0, i;
        HMODULE module = NULL;
        HRESULT hr;

        if (SUCCEEDED(MFTEnumEx(MFT_CATEGORY_AUDIO_ENCODER, MFT_ENUM_FLAG_ALL, NULL, &out, &activates, &count)))
        {
            for (i = 0; i < count; i++) IMFActivate_Release(activates[i]);
            CoTaskMemFree(activates);
        }
        if (count) registered = TRUE;  /* a real one exists: use it */
        else
        {
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    (LPCWSTR)aac_encoder_registered, &module);
            if (GetModuleFileNameW(module, path, MAX_PATH) && (slash = wcsrchr(path, '\\'))
                    && slash - path < MAX_PATH - 12)
            {
                lstrcpyW(slash + 1, L"aacenc.dll");
                module = LoadLibraryW(path);
            }
            else module = NULL;
            get_class = module ? (void *)GetProcAddress(module, "DllGetClassObject") : NULL;
            hr = get_class ? get_class(&CLSID_HelperAACEncoder, &IID_IClassFactory, (void **)&factory) : E_FAIL;
            if (SUCCEEDED(hr))
            {
                hr = MFTRegisterLocal(factory, &MFT_CATEGORY_AUDIO_ENCODER, L"AAC encoder (FFmpeg, 3dmark-helper)",
                        MFT_ENUM_FLAG_SYNCMFT, 1, &in, 1, &out);
                IClassFactory_Release(factory);
            }
            registered = SUCCEEDED(hr);
            LOG("AAC encoder aacenc.dll: %08lx\n", hr);
        }
    }
    InitOnceComplete(&once, 0, NULL);
    return registered;
}

HRESULT WINAPI MFTranscodeGetAudioOutputAvailableTypes(REFGUID subtype, DWORD flags,
        IMFAttributes *config, IMFCollection **types)
{
    static const UINT32 rates[] = { 48000, 44100 };
    IMFCollection *list;
    IMFMediaType *type;
    HRESULT hr;
    UINT i;

    /* the local registration counts only with MFT_ENUM_FLAG_LOCALMFT (flags 0 = defaults include it) */
    if (IsEqualGUID(subtype, &MFAudioFormat_AAC) && aac_encoder_registered() && flags) flags |= MFT_ENUM_FLAG_LOCALMFT;
    hr = wine_MFTranscodeGetAudioOutputAvailableTypes(subtype, flags, config, types);
    if (hr != MF_E_TRANSCODE_NO_MATCHING_ENCODER || !IsEqualGUID(subtype, &MFAudioFormat_AAC)) return hr;
    LOG("no AAC encoder: listing AAC types, audio will be left out of transcodes\n");
    if (FAILED(hr = MFCreateCollection(&list))) return hr;
    for (i = 0; i < ARRAYSIZE(rates); i++)
    {
        if (FAILED(MFCreateMediaType(&type))) continue;
        IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
        IMFMediaType_SetGUID(type, &MF_MT_SUBTYPE, &MFAudioFormat_AAC);
        IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_NUM_CHANNELS, 2);
        IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_SAMPLES_PER_SECOND, rates[i]);
        IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);
        IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_BLOCK_ALIGNMENT, 1);
        IMFMediaType_SetUINT32(type, &MF_MT_AAC_PAYLOAD_TYPE, 0);
        IMFMediaType_SetUINT32(type, &MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, 0x29);
        IMFCollection_AddElement(list, (IUnknown *)type);
        IMFMediaType_Release(type);
    }
    *types = list;
    return S_OK;
}

/* IMFTranscodeProfile (mfidl.idl); MinGW's header declares it without methods */
typedef struct profile_vtbl
{
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *iface, REFIID riid, void **obj);
    ULONG (STDMETHODCALLTYPE *AddRef)(void *iface);
    ULONG (STDMETHODCALLTYPE *Release)(void *iface);
    HRESULT (STDMETHODCALLTYPE *SetAudioAttributes)(void *iface, IMFAttributes *attrs);
    HRESULT (STDMETHODCALLTYPE *GetAudioAttributes)(void *iface, IMFAttributes **attrs);
    HRESULT (STDMETHODCALLTYPE *SetVideoAttributes)(void *iface, IMFAttributes *attrs);
    HRESULT (STDMETHODCALLTYPE *GetVideoAttributes)(void *iface, IMFAttributes **attrs);
    HRESULT (STDMETHODCALLTYPE *SetContainerAttributes)(void *iface, IMFAttributes *attrs);
    HRESULT (STDMETHODCALLTYPE *GetContainerAttributes)(void *iface, IMFAttributes **attrs);
} profile_vtbl;

static const GUID IID_TranscodeProfile =
    { 0x4adfdba3, 0x7ab0, 0x4953, { 0xa6, 0x2b, 0x46, 0x1e, 0x7f, 0xf3, 0xda, 0x1e } };

struct profile
{
    const profile_vtbl *vtbl;
    LONG refcount;
    IMFAttributes *audio, *video, *container;
};

static HRESULT STDMETHODCALLTYPE profile_QueryInterface(void *iface, REFIID riid, void **obj)
{
    if (IsEqualIID(riid, &IID_TranscodeProfile) || IsEqualIID(riid, &IID_IUnknown))
    {
        *obj = iface;
        InterlockedIncrement(&((struct profile *)iface)->refcount);
        return S_OK;
    }
    *obj = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE profile_AddRef(void *iface)
{
    return InterlockedIncrement(&((struct profile *)iface)->refcount);
}

static ULONG STDMETHODCALLTYPE profile_Release(void *iface)
{
    struct profile *p = iface;
    ULONG ref = InterlockedDecrement(&p->refcount);

    if (!ref)
    {
        if (p->audio) IMFAttributes_Release(p->audio);
        if (p->video) IMFAttributes_Release(p->video);
        if (p->container) IMFAttributes_Release(p->container);
        HeapFree(GetProcessHeap(), 0, p);
    }
    return ref;
}

/* the profile keeps its own copy, as Windows does */
static HRESULT set_attrs(IMFAttributes **slot, IMFAttributes *attrs)
{
    IMFAttributes *copy = NULL;
    HRESULT hr;

    if (attrs)
    {
        if (FAILED(hr = MFCreateAttributes(&copy, 0))) return hr;
        if (FAILED(hr = IMFAttributes_CopyAllItems(attrs, copy)))
        {
            IMFAttributes_Release(copy);
            return hr;
        }
    }
    if (*slot) IMFAttributes_Release(*slot);
    *slot = copy;
    return S_OK;
}

static HRESULT get_attrs(IMFAttributes *slot, IMFAttributes **attrs)
{
    if (!attrs) return E_POINTER;
    if ((*attrs = slot)) IMFAttributes_AddRef(slot);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE profile_SetAudio(void *i, IMFAttributes *a) { return set_attrs(&((struct profile *)i)->audio, a); }
static HRESULT STDMETHODCALLTYPE profile_GetAudio(void *i, IMFAttributes **a) { return get_attrs(((struct profile *)i)->audio, a); }
static HRESULT STDMETHODCALLTYPE profile_SetVideo(void *i, IMFAttributes *a) { return set_attrs(&((struct profile *)i)->video, a); }
static HRESULT STDMETHODCALLTYPE profile_GetVideo(void *i, IMFAttributes **a) { return get_attrs(((struct profile *)i)->video, a); }
static HRESULT STDMETHODCALLTYPE profile_SetContainer(void *i, IMFAttributes *a) { return set_attrs(&((struct profile *)i)->container, a); }
static HRESULT STDMETHODCALLTYPE profile_GetContainer(void *i, IMFAttributes **a) { return get_attrs(((struct profile *)i)->container, a); }

static const profile_vtbl profile_vtable =
{
    profile_QueryInterface, profile_AddRef, profile_Release,
    profile_SetAudio, profile_GetAudio, profile_SetVideo, profile_GetVideo,
    profile_SetContainer, profile_GetContainer,
};

HRESULT WINAPI MFCreateTranscodeProfile(IMFTranscodeProfile **out)
{
    struct profile *p;

    if (!out) return E_POINTER;
    if (!(p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*p)))) return E_OUTOFMEMORY;
    p->vtbl = &profile_vtable;
    p->refcount = 1;
    *out = (IMFTranscodeProfile *)p;
    LOG("MFCreateTranscodeProfile\n");
    return S_OK;
}

/* output type: the profile's attributes, completed from the source's current type */
static HRESULT output_type(IMFAttributes *attrs, IMFMediaType *source, REFGUID major, IMFMediaType **out)
{
    static const GUID *inherit_video[] = { &MF_MT_FRAME_SIZE, &MF_MT_FRAME_RATE,
        &MF_MT_PIXEL_ASPECT_RATIO, &MF_MT_INTERLACE_MODE };
    static const GUID *inherit_audio[] = { &MF_MT_AUDIO_NUM_CHANNELS,
        &MF_MT_AUDIO_SAMPLES_PER_SECOND, &MF_MT_AUDIO_BITS_PER_SAMPLE };
    const GUID **keys = IsEqualGUID(major, &MFMediaType_Video) ? inherit_video : inherit_audio;
    UINT count = IsEqualGUID(major, &MFMediaType_Video) ? ARRAYSIZE(inherit_video) : ARRAYSIZE(inherit_audio);
    IMFMediaType *type;
    PROPVARIANT value;
    HRESULT hr;
    UINT i;

    if (FAILED(hr = MFCreateMediaType(&type))) return hr;
    IMFAttributes_CopyAllItems(attrs, (IMFAttributes *)type);
    IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, major);
    for (i = 0; i < count; i++)
    {
        PropVariantInit(&value);
        if (FAILED(IMFMediaType_GetItem(type, keys[i], NULL))
                && SUCCEEDED(IMFMediaType_GetItem(source, keys[i], &value)))
            IMFMediaType_SetItem(type, keys[i], &value);
        PropVariantClear(&value);
    }
    if (IsEqualGUID(major, &MFMediaType_Video) && FAILED(IMFMediaType_GetItem(type, &MF_MT_INTERLACE_MODE, NULL)))
        IMFMediaType_SetUINT32(type, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    *out = type;
    return S_OK;
}

/* Wine's video encoder drops its input type on every SetOutputType. The topology loader
 * sets the (unchanged) output type again after connecting the encoder's input, which left
 * the encoder without an input type. Setting the type it already has is a no-op here. */
static HRESULT (STDMETHODCALLTYPE *wine_encoder_set_output)(IMFTransform *, DWORD, IMFMediaType *, DWORD);

static HRESULT STDMETHODCALLTYPE encoder_set_output(IMFTransform *iface, DWORD id, IMFMediaType *type, DWORD flags)
{
    IMFMediaType *current;
    DWORD equal = 0;

    if (type && !(flags & MFT_SET_TYPE_TEST_ONLY)
            && SUCCEEDED(IMFTransform_GetOutputCurrentType(iface, id, &current)))
    {
        HRESULT hr = IMFMediaType_IsEqual(current, type, &equal);
        IMFMediaType_Release(current);
        if (hr == S_OK) return S_OK;
    }
    return wine_encoder_set_output(iface, id, type, flags);
}

static HRESULT (STDMETHODCALLTYPE *wine_encoder_set_input)(IMFTransform *, DWORD, IMFMediaType *, DWORD);

/* After a format change the H.264 decoder outputs frames padded to 16 lines (1920x1088,
 * with a 1080-line display aperture). Windows inserts a video processor to crop; Wine's
 * session hands the padded type straight to the encoder, which wants 1920x1080 and
 * rejects it. The padded rows are at the bottom and the stride is unchanged, so the
 * encoder can take these buffers as its own frame size: give it its frame size instead. */
static HRESULT STDMETHODCALLTYPE encoder_set_input(IMFTransform *iface, DWORD id, IMFMediaType *type, DWORD flags)
{
    HRESULT hr = wine_encoder_set_input(iface, id, type, flags);
    IMFMediaType *out, *fixed;
    UINT64 want, have;
    UINT32 ww, wh, hw, hh;

    if (hr != MF_E_INVALIDMEDIATYPE || !type) return hr;
    if (FAILED(IMFTransform_GetOutputCurrentType(iface, id, &out))) return hr;
    if (SUCCEEDED(IMFMediaType_GetUINT64(out, &MF_MT_FRAME_SIZE, &want))
            && SUCCEEDED(IMFMediaType_GetUINT64(type, &MF_MT_FRAME_SIZE, &have)))
    {
        ww = want >> 32; wh = (UINT32)want; hw = have >> 32; hh = (UINT32)have;
        if (ww == hw && hh > wh && hh - wh < 16 && SUCCEEDED(MFCreateMediaType(&fixed)))
        {
            IMFMediaType_CopyAllItems(type, (IMFAttributes *)fixed);
            IMFMediaType_SetUINT64(fixed, &MF_MT_FRAME_SIZE, want);
            IMFMediaType_DeleteItem(fixed, &MF_MT_MINIMUM_DISPLAY_APERTURE);
            IMFMediaType_DeleteItem(fixed, &MF_MT_GEOMETRIC_APERTURE);
            IMFMediaType_DeleteItem(fixed, &MF_MT_PAN_SCAN_APERTURE);
            IMFMediaType_DeleteItem(fixed, &MF_MT_SAMPLE_SIZE);
            hr = wine_encoder_set_input(iface, id, fixed, flags);
            LOG("encoder input %ux%u taken as %ux%u: %08lx\n", hw, hh, ww, wh, hr);
            IMFMediaType_Release(fixed);
        }
    }
    IMFMediaType_Release(out);
    return hr;
}

/* After the decoder's format change its frames carry no time stamps; the encoder passes
 * that on and the MPEG-4 muxer stops ("Buffer has no PTS"). A frame without a time gets
 * the next slot of the frame rate, counted from the last stamped frame. */
static HRESULT (STDMETHODCALLTYPE *wine_encoder_process_input)(IMFTransform *, DWORD, IMFSample *, DWORD);
static struct { IMFTransform *mft; LONGLONG next; } stamps[4];

static HRESULT STDMETHODCALLTYPE encoder_process_input(IMFTransform *iface, DWORD id, IMFSample *sample, DWORD flags)
{
    LONGLONG time, duration = 0;
    IMFMediaType *type;
    UINT64 rate;
    UINT i, slot = 0;

    for (i = 0; i < ARRAYSIZE(stamps); i++)
        if (stamps[i].mft == iface || !stamps[i].mft) { slot = i; break; }
    stamps[slot].mft = iface;
    if (sample)
    {
        if (FAILED(IMFSample_GetSampleDuration(sample, &duration)) || duration <= 0)
        {
            duration = 333333;
            if (SUCCEEDED(IMFTransform_GetInputCurrentType(iface, id, &type)))
            {
                if (SUCCEEDED(IMFMediaType_GetUINT64(type, &MF_MT_FRAME_RATE, &rate)) && (UINT32)rate && rate >> 32)
                    duration = 10000000LL * (UINT32)rate / (rate >> 32);
                IMFMediaType_Release(type);
            }
            IMFSample_SetSampleDuration(sample, duration);
        }
        if (FAILED(IMFSample_GetSampleTime(sample, &time)))
        {
            time = stamps[slot].next;
            IMFSample_SetSampleTime(sample, time);
        }
        stamps[slot].next = time + duration;
    }
    return wine_encoder_process_input(iface, id, sample, flags);
}

static void patch(void **slot, void *impl);

/* first encoder MFT producing `type`, with its output type already set */
static HRESULT create_encoder(IMFMediaType *type, BOOL video, BOOL hardware, IMFTransform **out)
{
    MFT_REGISTER_TYPE_INFO info;
    IMFActivate **activates = NULL;
    UINT32 count = 0, i;
    IMFTransform *mft;
    HRESULT hr;

    IMFMediaType_GetMajorType(type, &info.guidMajorType);
    if (FAILED(hr = IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &info.guidSubtype))) return hr;
    if (!video) aac_encoder_registered();
    hr = MFTEnumEx(video ? MFT_CATEGORY_VIDEO_ENCODER : MFT_CATEGORY_AUDIO_ENCODER,
            MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_ASYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER
            | (hardware ? MFT_ENUM_FLAG_HARDWARE : 0), NULL, &info, &activates, &count);
    if (FAILED(hr)) return hr;
    hr = MF_E_TOPO_CODEC_NOT_FOUND;
    for (i = 0; i < count; i++)
    {
        if (FAILED(hr) && SUCCEEDED(IMFActivate_ActivateObject(activates[i], &IID_IMFTransform, (void **)&mft)))
        {
            if (SUCCEEDED(hr = IMFTransform_SetOutputType(mft, 0, type, 0)))
            {
                if (video && (void *)mft->lpVtbl->SetOutputType != (void *)encoder_set_output)
                {
                    wine_encoder_set_output = mft->lpVtbl->SetOutputType;
                    patch((void **)&mft->lpVtbl->SetOutputType, (void *)encoder_set_output);
                    wine_encoder_set_input = mft->lpVtbl->SetInputType;
                    patch((void **)&mft->lpVtbl->SetInputType, (void *)encoder_set_input);
                    wine_encoder_process_input = mft->lpVtbl->ProcessInput;
                    patch((void **)&mft->lpVtbl->ProcessInput, (void *)encoder_process_input);
                }
                *out = mft;
            }
            else IMFTransform_Release(mft);
        }
        IMFActivate_Release(activates[i]);
    }
    CoTaskMemFree(activates);
    return hr;
}

/* Wine's MPEG-4 sink streams don't implement IMFMediaTypeHandler::IsMediaTypeSupported
 * (E_NOTIMPL), which the topology loader calls on every output node. Accept the types
 * whose major type and subtype match the stream's. */
static HRESULT STDMETHODCALLTYPE sink_type_supported(IMFMediaTypeHandler *iface, IMFMediaType *in,
        IMFMediaType **out)
{
    IMFMediaType *current;
    GUID a, b, c, d;
    HRESULT hr;

    if (out) *out = NULL;
    if (!in) return E_POINTER;
    if (FAILED(hr = IMFMediaTypeHandler_GetCurrentMediaType(iface, &current))) return hr;
    hr = SUCCEEDED(IMFMediaType_GetMajorType(in, &a)) && SUCCEEDED(IMFMediaType_GetMajorType(current, &b))
            && SUCCEEDED(IMFMediaType_GetGUID(in, &MF_MT_SUBTYPE, &c))
            && SUCCEEDED(IMFMediaType_GetGUID(current, &MF_MT_SUBTYPE, &d))
            && IsEqualGUID(&a, &b) && IsEqualGUID(&c, &d) ? S_OK : MF_E_INVALIDMEDIATYPE;
    IMFMediaType_Release(current);
    return hr;
}

static HRESULT STDMETHODCALLTYPE sink_type_set(IMFMediaTypeHandler *iface, IMFMediaType *type)
{
    return sink_type_supported(iface, type, NULL);
}

/* Wine's MPEG-4 sink leaves these media sink methods unimplemented; a media session needs
 * them. As on Windows the archive sink is rateless with fixed streams and follows the
 * presentation clock (it starts accepting samples on OnClockStart). */
static struct { IMFMediaSink *sink; IMFPresentationClock *clock; } clocks[8];


static HRESULT STDMETHODCALLTYPE sink_characteristics(IMFMediaSink *iface, DWORD *flags)
{
    if (!flags) return E_POINTER;
    *flags = MEDIASINK_FIXED_STREAMS | MEDIASINK_RATELESS;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE sink_set_clock(IMFMediaSink *iface, IMFPresentationClock *clock)
{
    IMFClockStateSink *state;
    UINT i, slot = ARRAYSIZE(clocks);

    for (i = 0; i < ARRAYSIZE(clocks); i++)
        if (clocks[i].sink == iface || (!clocks[i].sink && slot == ARRAYSIZE(clocks))) slot = i;
    if (slot == ARRAYSIZE(clocks)) return E_OUTOFMEMORY;
    if (FAILED(IMFMediaSink_QueryInterface(iface, &IID_IMFClockStateSink, (void **)&state))) return E_NOINTERFACE;
    if (clocks[slot].clock)
    {
        IMFPresentationClock_RemoveClockStateSink(clocks[slot].clock, state);
        IMFPresentationClock_Release(clocks[slot].clock);
    }
    clocks[slot].sink = clock ? iface : NULL; /* detaching frees the slot */
    if ((clocks[slot].clock = clock))
    {
        IMFPresentationClock_AddRef(clock);
        IMFPresentationClock_AddClockStateSink(clock, state);
    }
    IMFClockStateSink_Release(state);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE sink_get_clock(IMFMediaSink *iface, IMFPresentationClock **clock)
{
    UINT i;

    if (!clock) return E_POINTER;
    for (i = 0; i < ARRAYSIZE(clocks); i++)
        if (clocks[i].sink == iface && clocks[i].clock)
        {
            IMFPresentationClock_AddRef((*clock = clocks[i].clock));
            return S_OK;
        }
    return MF_E_NO_CLOCK;
}

/* The output file: a stream that shares the file and is closed once the sink is
 * finalized (Wine's file byte stream can't be closed, and the app opens the file right
 * after MESessionEnded). */
struct out_file
{
    IStream IStream_iface;
    LONG refcount;
    IStream *inner;             /* NULL once closed */
    IMFMediaSink *sink;
};
static struct out_file *out_files[8];

static struct out_file *out_impl(IStream *iface) { return CONTAINING_RECORD(iface, struct out_file, IStream_iface); }
#define INNER(i) (out_impl(i)->inner)
static HRESULT STDMETHODCALLTYPE of_QueryInterface(IStream *i, REFIID riid, void **obj)
{
    if (IsEqualIID(riid, &IID_IStream) || IsEqualIID(riid, &IID_ISequentialStream) || IsEqualIID(riid, &IID_IUnknown))
    {
        IStream_AddRef((IStream *)(*obj = i));
        return S_OK;
    }
    *obj = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE of_AddRef(IStream *i) { return InterlockedIncrement(&out_impl(i)->refcount); }
static ULONG STDMETHODCALLTYPE of_Release(IStream *i)
{
    struct out_file *f = out_impl(i);
    ULONG ref = InterlockedDecrement(&f->refcount);
    UINT k;
    if (!ref)
    {
        for (k = 0; k < ARRAYSIZE(out_files); k++) if (out_files[k] == f) out_files[k] = NULL;
        if (f->inner) IStream_Release(f->inner);
        HeapFree(GetProcessHeap(), 0, f);
    }
    return ref;
}
static HRESULT STDMETHODCALLTYPE of_Read(IStream *i, void *b, ULONG n, ULONG *r) { return INNER(i) ? IStream_Read(INNER(i), b, n, r) : STG_E_REVERTED; }
static HRESULT STDMETHODCALLTYPE of_Write(IStream *i, const void *b, ULONG n, ULONG *w) { return INNER(i) ? IStream_Write(INNER(i), b, n, w) : STG_E_REVERTED; }
static HRESULT STDMETHODCALLTYPE of_Seek(IStream *i, LARGE_INTEGER m, DWORD o, ULARGE_INTEGER *p) { return INNER(i) ? IStream_Seek(INNER(i), m, o, p) : STG_E_REVERTED; }
static HRESULT STDMETHODCALLTYPE of_SetSize(IStream *i, ULARGE_INTEGER n) { return INNER(i) ? IStream_SetSize(INNER(i), n) : STG_E_REVERTED; }
static HRESULT STDMETHODCALLTYPE of_CopyTo(IStream *i, IStream *d, ULARGE_INTEGER n, ULARGE_INTEGER *r, ULARGE_INTEGER *w) { return INNER(i) ? IStream_CopyTo(INNER(i), d, n, r, w) : STG_E_REVERTED; }
static HRESULT STDMETHODCALLTYPE of_Commit(IStream *i, DWORD f) { return INNER(i) ? IStream_Commit(INNER(i), f) : S_OK; }
static HRESULT STDMETHODCALLTYPE of_Revert(IStream *i) { return INNER(i) ? IStream_Revert(INNER(i)) : S_OK; }
static HRESULT STDMETHODCALLTYPE of_LockRegion(IStream *i, ULARGE_INTEGER o, ULARGE_INTEGER n, DWORD t) { return STG_E_INVALIDFUNCTION; }
static HRESULT STDMETHODCALLTYPE of_UnlockRegion(IStream *i, ULARGE_INTEGER o, ULARGE_INTEGER n, DWORD t) { return STG_E_INVALIDFUNCTION; }
static HRESULT STDMETHODCALLTYPE of_Stat(IStream *i, STATSTG *st, DWORD f) { return INNER(i) ? IStream_Stat(INNER(i), st, f) : STG_E_REVERTED; }
static HRESULT STDMETHODCALLTYPE of_Clone(IStream *i, IStream **c) { return E_NOTIMPL; }
static IStreamVtbl of_vtbl = { of_QueryInterface, of_AddRef, of_Release, of_Read, of_Write, of_Seek, of_SetSize,
    of_CopyTo, of_Commit, of_Revert, of_LockRegion, of_UnlockRegion, of_Stat, of_Clone };

static HRESULT open_out_file(LPCWSTR url, struct out_file **out)
{
    struct out_file *f;
    HRESULT hr;
    UINT k;

    if (!(f = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*f)))) return E_OUTOFMEMORY;
    f->IStream_iface.lpVtbl = &of_vtbl;
    f->refcount = 1;
    hr = SHCreateStreamOnFileEx(url, STGM_CREATE | STGM_READWRITE | STGM_SHARE_DENY_NONE,
            FILE_ATTRIBUTE_NORMAL, TRUE, NULL, &f->inner);
    if (hr == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION) && lstrlenW(url) < MAX_PATH - 16)
    {
        /* a source that read this file earlier still holds it (Wine's file byte stream is
         * never closed); it shares delete access, so move that file aside and start anew */
        static LONG counter;
        WCHAR aside[MAX_PATH];
        BOOL moved = FALSE;
        UINT tries;
        /* never replace an earlier moved-aside file */
        for (tries = 0; tries < 100 && !moved; tries++)
        {
            wsprintfW(aside, L"%s.%u.old", url, (UINT)InterlockedIncrement(&counter));
            moved = MoveFileExW(url, aside, 0);
            if (!moved && GetLastError() != ERROR_ALREADY_EXISTS && GetLastError() != ERROR_FILE_EXISTS) break;
        }
        if (moved)
            hr = SHCreateStreamOnFileEx(url, STGM_CREATE | STGM_READWRITE | STGM_SHARE_DENY_NONE,
                    FILE_ATTRIBUTE_NORMAL, TRUE, NULL, &f->inner);
        LOG("output file in use, moved aside: %08lx\n", hr);
    }
    if (FAILED(hr))
    {
        HeapFree(GetProcessHeap(), 0, f);
        return hr;
    }
    for (k = 0; k < ARRAYSIZE(out_files); k++) if (!out_files[k]) { out_files[k] = f; break; }
    *out = f;
    return S_OK;
}

static void close_out_file(IMFMediaSink *sink)
{
    UINT k;
    for (k = 0; k < ARRAYSIZE(out_files); k++)
        if (out_files[k] && out_files[k]->sink == sink && out_files[k]->inner)
        {
            IStream_Commit(out_files[k]->inner, STGC_DEFAULT);
            IStream_Release(out_files[k]->inner);
            out_files[k]->inner = NULL;
            LOG("closed output file\n");
        }
}

/* Windows' media session finalizes archive sinks when the presentation ends, before
 * MESessionEnded; Wine's only on Close. PCMark opens the output file right after
 * MESessionEnded, so once every stream reached the end of segment the sink is finalized
 * here, and the end-of-segment markers (which let the session end) are sent after that.
 * Finalizing runs on the sink's own work queue, so it must not be waited for here. */
struct pending_marker { IMFStreamSink *stream; PROPVARIANT context; };
static struct
{
    IMFMediaSink *sink;
    LONG ended;
    BOOL finalized;
    struct pending_marker markers[4];
    UINT marker_count;
} finals[8];

static HRESULT (STDMETHODCALLTYPE *wine_begin_finalize)(IMFFinalizableMediaSink *, IMFAsyncCallback *, IUnknown *);
static HRESULT (STDMETHODCALLTYPE *wine_end_finalize)(IMFFinalizableMediaSink *, IMFAsyncResult *);

static HRESULT STDMETHODCALLTYPE fin_QueryInterface(IMFAsyncCallback *iface, REFIID riid, void **obj)
{
    if (IsEqualIID(riid, &IID_IMFAsyncCallback) || IsEqualIID(riid, &IID_IUnknown))
    {
        *obj = iface;
        return S_OK;
    }
    *obj = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE fin_AddRef(IMFAsyncCallback *iface) { return 2; }
static ULONG STDMETHODCALLTYPE fin_Release(IMFAsyncCallback *iface) { return 1; }
static HRESULT STDMETHODCALLTYPE fin_GetParameters(IMFAsyncCallback *iface, DWORD *flags, DWORD *queue)
{
    return E_NOTIMPL;
}

static void mux_forget(IMFMediaSink *sink);

static HRESULT STDMETHODCALLTYPE fin_Invoke(IMFAsyncCallback *iface, IMFAsyncResult *result)
{
    IMFFinalizableMediaSink *sink;
    HRESULT hr = E_FAIL;
    UINT i, j;

    if (FAILED(IMFAsyncResult_GetState(result, (IUnknown **)&sink))) return S_OK;
    hr = wine_end_finalize(sink, result);
    LOG("finalized MPEG-4 sink at end of presentation: %08lx\n", hr);
    close_out_file((IMFMediaSink *)sink);
    mux_forget((IMFMediaSink *)sink);
    for (i = 0; i < ARRAYSIZE(finals); i++)
        if (finals[i].sink == (IMFMediaSink *)sink)
        {
            finals[i].finalized = TRUE;
            for (j = 0; j < finals[i].marker_count; j++)
            {
                struct pending_marker *m = &finals[i].markers[j];
                IMFStreamSink_QueueEvent(m->stream, MEStreamSinkMarker, &GUID_NULL, S_OK, &m->context);
                PropVariantClear(&m->context);
                IMFStreamSink_Release(m->stream);
            }
            finals[i].marker_count = 0;
        }
    IMFFinalizableMediaSink_Release(sink);
    return S_OK;
}

static IMFAsyncCallbackVtbl fin_vtbl = { fin_QueryInterface, fin_AddRef, fin_Release, fin_GetParameters, fin_Invoke };
static IMFAsyncCallback fin_callback = { &fin_vtbl };

static BOOL mux_defer_end(IMFStreamSink *stream, const PROPVARIANT *context);

static HRESULT STDMETHODCALLTYPE stream_place_marker(IMFStreamSink *iface, MFSTREAMSINK_MARKER_TYPE type,
        const PROPVARIANT *value, const PROPVARIANT *context)
{
    IMFFinalizableMediaSink *fin;
    IMFMediaSink *sink;
    DWORD streams = 0;
    UINT i;

    if (type == MFSTREAMSINK_MARKER_ENDOFSEGMENT && mux_defer_end(iface, context)) return S_OK;
    if (type == MFSTREAMSINK_MARKER_ENDOFSEGMENT && SUCCEEDED(IMFStreamSink_GetMediaSink(iface, &sink)))
    {
        IMFMediaSink_GetStreamSinkCount(sink, &streams);
        for (i = 0; i < ARRAYSIZE(finals); i++)
        {
            struct pending_marker *m;

            if (finals[i].sink != sink || finals[i].finalized || finals[i].marker_count >= ARRAYSIZE(finals[i].markers))
                continue;
            m = &finals[i].markers[finals[i].marker_count++];
            IMFStreamSink_AddRef((m->stream = iface));
            PropVariantInit(&m->context);
            if (context) PropVariantCopy(&m->context, context);
            if (InterlockedIncrement(&finals[i].ended) == (LONG)streams
                    && SUCCEEDED(IMFMediaSink_QueryInterface(sink, &IID_IMFFinalizableMediaSink, (void **)&fin)))
            {
                /* the state reference is released in fin_Invoke */
                if (FAILED(wine_begin_finalize(fin, &fin_callback, (IUnknown *)fin)))
                    IMFFinalizableMediaSink_Release(fin);
            }
            IMFMediaSink_Release(sink);
            return S_OK;
        }
        IMFMediaSink_Release(sink);
    }
    return IMFStreamSink_QueueEvent(iface, MEStreamSinkMarker, &GUID_NULL, S_OK, context);
}

/* the session finalizes again on Close: already done, complete at once */
static HRESULT STDMETHODCALLTYPE sink_begin_finalize(IMFFinalizableMediaSink *iface, IMFAsyncCallback *callback,
        IUnknown *state)
{
    IMFAsyncResult *result;
    HRESULT hr;
    UINT i;

    for (i = 0; i < ARRAYSIZE(finals); i++)
        if (finals[i].sink == (IMFMediaSink *)iface && finals[i].finalized)
        {
            if (FAILED(hr = MFCreateAsyncResult(NULL, callback, state, &result))) return hr;
            hr = MFInvokeCallback(result);
            IMFAsyncResult_Release(result);
            return hr;
        }
    return wine_begin_finalize(iface, callback, state);
}

static HRESULT STDMETHODCALLTYPE sink_end_finalize(IMFFinalizableMediaSink *iface, IMFAsyncResult *result)
{
    UINT i;

    for (i = 0; i < ARRAYSIZE(finals); i++)
        if (finals[i].sink == (IMFMediaSink *)iface && finals[i].finalized)
            return S_OK;
    return wine_end_finalize(iface, result);
}

static HRESULT STDMETHODCALLTYPE stream_flush(IMFStreamSink *iface)
{
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE clock_set_rate(IMFClockStateSink *iface, MFTIME time, float rate)
{
    return S_OK;
}

/* A media session sends a stream sink samples only when it asks for them
 * (MEStreamSinkRequestSample); Wine's MPEG-4 sink, written for the sink writer, never
 * asks. Ask once when the clock starts the sink and again after every sample. */
static HRESULT (STDMETHODCALLTYPE *wine_clock_start)(IMFClockStateSink *, MFTIME, LONGLONG);
static HRESULT (STDMETHODCALLTYPE *wine_process_sample)(IMFStreamSink *, IMFSample *);

static HRESULT STDMETHODCALLTYPE clock_start(IMFClockStateSink *iface, MFTIME time, LONGLONG offset)
{
    IMFMediaSink *sink;
    IMFStreamSink *stream;
    DWORD count = 0, i;
    HRESULT hr = wine_clock_start(iface, time, offset);

    if (SUCCEEDED(hr) && SUCCEEDED(IMFClockStateSink_QueryInterface(iface, &IID_IMFMediaSink, (void **)&sink)))
    {
        IMFMediaSink_GetStreamSinkCount(sink, &count);
        for (i = 0; i < count; i++)
            if (SUCCEEDED(IMFMediaSink_GetStreamSinkByIndex(sink, i, &stream)))
            {
                IMFStreamSink_QueueEvent(stream, MEStreamSinkRequestSample, &GUID_NULL, S_OK, NULL);
                IMFStreamSink_Release(stream);
            }
        IMFMediaSink_Release(sink);
    }
    return hr;
}


/* Audio + video into one MPEG-4 file. Wine's sink pushes each sample into GStreamer's mp4mux
 * on its work queue while holding the sink's lock. mp4mux's inputs hold one buffer each and
 * it takes buffers only while every input holds one: a push into an input that still holds
 * one blocks for good, as the other stream can't be pushed meanwhile. The helper's
 * GStreamer plugin (compat/gst-mp4queue, helpermp4mux) puts a queue in front of each input.
 * Here: Wine's sink handles samples on a multithreaded work queue, so two samples sent in a
 * row can reach the muxer in either order; they go one at a time instead (the next once
 * Wine let go of the previous one, which a tracker object stored in the sample sees), the
 * earlier of the two streams first. Sending the next one runs on a work item of our own,
 * outside the sink's locks. */
#define MUX_HELD 64
struct mux_stream
{
    IMFStreamSink *stream;
    UINT held_count;
    IMFSample *held[MUX_HELD];
    BOOL ended, want;    /* end of segment; a sample request is owed */
    BOOL end_sent;       /* the deferred end-of-segment marker went out */
    PROPVARIANT end_context;
};
static struct mux
{
    IMFMediaSink *sink;
    UINT count;
    struct mux_stream st[2];
    LONG busy;          /* a sample is with Wine's sink, not yet done */
} muxes[8];
static CRITICAL_SECTION mux_cs;
static CRITICAL_SECTION_DEBUG mux_cs_debug = { 0, 0, &mux_cs, { &mux_cs_debug.ProcessLocksList, &mux_cs_debug.ProcessLocksList }, 0, 0, 0 };
static CRITICAL_SECTION mux_cs = { &mux_cs_debug, -1, 0, 0, 0, 0 };

/* a sample of our own: the H.264 encoder hands out one sample object for every frame,
 * which it refills while Wine's sink (on its work queue) or this queue still has it */
static HRESULT copy_sample(IMFSample *in, IMFSample **out)
{
    IMFMediaBuffer *src = NULL, *dst = NULL;
    IMFSample *copy = NULL;
    LONGLONG value;
    DWORD length = 0, max;
    BYTE *from, *to;
    HRESULT hr;

    if (FAILED(hr = MFCreateSample(&copy))) return hr;
    if (FAILED(hr = IMFSample_CopyAllItems(in, (IMFAttributes *)copy))) goto done;
    if (SUCCEEDED(IMFSample_GetSampleTime(in, &value))) IMFSample_SetSampleTime(copy, value);
    if (SUCCEEDED(IMFSample_GetSampleDuration(in, &value))) IMFSample_SetSampleDuration(copy, value);
    if (FAILED(hr = IMFSample_ConvertToContiguousBuffer(in, &src))) goto done;
    IMFMediaBuffer_GetCurrentLength(src, &length);
    if (FAILED(hr = MFCreateMemoryBuffer(length ? length : 1, &dst))) goto done;
    if (FAILED(hr = IMFMediaBuffer_Lock(src, &from, &max, NULL))) goto done;
    if (SUCCEEDED(hr = IMFMediaBuffer_Lock(dst, &to, &max, NULL)))
    {
        memcpy(to, from, length);
        IMFMediaBuffer_Unlock(dst);
        IMFMediaBuffer_SetCurrentLength(dst, length);
    }
    IMFMediaBuffer_Unlock(src);
    if (SUCCEEDED(hr)) hr = IMFSample_AddBuffer(copy, dst);
done:
    if (src) IMFMediaBuffer_Release(src);
    if (dst) IMFMediaBuffer_Release(dst);
    if (SUCCEEDED(hr)) *out = copy;
    else IMFSample_Release(copy);
    return hr;
}

static HRESULT sink_push(IMFStreamSink *iface, IMFSample *sample)
{
    HRESULT hr = wine_process_sample(iface, sample);
    UINT i;
    /* Wine starts the sink on a work item: a sample that arrives just before that ran is
     * refused; give it a moment instead of losing it (and with it the next request) */
    for (i = 0; hr == MF_E_INVALIDREQUEST && i < 100; i++)
    {
        Sleep(10);
        hr = wine_process_sample(iface, sample);
    }
    return hr;
}

static const GUID MUX_TRACKER = { 0x5d1c2e4a, 0x7b3f, 0x4e21, { 0x9a, 0x61, 0x3d, 0x2c, 0x8e, 0x4f, 0x10, 0x77 } };
struct tracker { IUnknown IUnknown_iface; LONG ref; struct mux *mux; };

static HRESULT STDMETHODCALLTYPE pump_QueryInterface(IMFAsyncCallback *iface, REFIID riid, void **obj)
{
    if (IsEqualIID(riid, &IID_IMFAsyncCallback) || IsEqualIID(riid, &IID_IUnknown))
    {
        *obj = iface;
        return S_OK;
    }
    *obj = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE pump_AddRef(IMFAsyncCallback *iface) { return 2; }
static ULONG STDMETHODCALLTYPE pump_Release(IMFAsyncCallback *iface) { return 1; }
static HRESULT STDMETHODCALLTYPE pump_GetParameters(IMFAsyncCallback *iface, DWORD *flags, DWORD *queue) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE pump_Invoke(IMFAsyncCallback *iface, IMFAsyncResult *result);
static IMFAsyncCallbackVtbl pump_vtbl = { pump_QueryInterface, pump_AddRef, pump_Release, pump_GetParameters, pump_Invoke };
static IMFAsyncCallback pump_callback = { &pump_vtbl };

static HRESULT STDMETHODCALLTYPE tracker_QueryInterface(IUnknown *iface, REFIID riid, void **obj)
{
    if (IsEqualIID(riid, &IID_IUnknown))
    {
        IUnknown_AddRef(iface);
        *obj = iface;
        return S_OK;
    }
    *obj = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE tracker_AddRef(IUnknown *iface)
{
    return InterlockedIncrement(&CONTAINING_RECORD(iface, struct tracker, IUnknown_iface)->ref);
}
static ULONG STDMETHODCALLTYPE tracker_Release(IUnknown *iface)
{
    struct tracker *t = CONTAINING_RECORD(iface, struct tracker, IUnknown_iface);
    ULONG ref = InterlockedDecrement(&t->ref);
    if (!ref)
    {
        InterlockedExchange(&t->mux->busy, 0);
        if (FAILED(MFPutWorkItem(MFASYNC_CALLBACK_QUEUE_STANDARD, &pump_callback, NULL)))
            LOG("mux: can't schedule the next sample\n");
        HeapFree(GetProcessHeap(), 0, t);
    }
    return ref;
}
static IUnknownVtbl tracker_vtbl = { tracker_QueryInterface, tracker_AddRef, tracker_Release };

/* send the next sample (the earlier stream's), one at a time; TRUE when every stream ended
 * and everything went in: then the end markers are due (mux_send_ends) */
static BOOL mux_pump(struct mux *m)
{
    UINT i, best = ~0u, ended = 0;
    LONGLONG time, best_time = 0;

    if (!m->busy)
    {
        for (i = 0; i < m->count; i++)
        {
            if (!m->st[i].held_count) continue;
            time = 0;
            IMFSample_GetSampleTime(m->st[i].held[0], &time);
            if (best == ~0u || time < best_time) { best = i; best_time = time; }
        }
        if (best != ~0u)
        {
            struct mux_stream *st = &m->st[best];
            IMFSample *sample = st->held[0];
            struct tracker *t;
            HRESULT hr;

            memmove(st->held, st->held + 1, --st->held_count * sizeof(*st->held));
            if ((t = HeapAlloc(GetProcessHeap(), 0, sizeof(*t))))
            {
                t->IUnknown_iface.lpVtbl = &tracker_vtbl;
                t->ref = 1;
                t->mux = m;
                if (SUCCEEDED(IMFSample_SetUnknown(sample, &MUX_TRACKER, &t->IUnknown_iface))) m->busy = 1;
                IUnknown_Release(&t->IUnknown_iface);
            }
            if (FAILED(hr = sink_push(st->stream, sample))) LOG("mux: sample refused: %08lx\n", hr);
            IMFSample_Release(sample); /* the tracker fires once Wine is done with it too */
            /* no tracker (out of memory): nothing will call back, so ask for the next round now */
            if (!m->busy && FAILED(MFPutWorkItem(MFASYNC_CALLBACK_QUEUE_STANDARD, &pump_callback, NULL)))
                LOG("mux: can't schedule the next sample\n");
        }
    }
    for (i = 0; i < m->count; i++)
    {
        ended += m->st[i].ended;
        if (m->st[i].want && m->st[i].held_count < MUX_HELD / 2 && !m->st[i].ended)
        {
            m->st[i].want = FALSE;
            IMFStreamSink_QueueEvent(m->st[i].stream, MEStreamSinkRequestSample, &GUID_NULL, S_OK, NULL);
        }
    }
    if (m->busy || ended < m->count) return FALSE;
    for (i = 0; i < m->count; i++)
        if (m->st[i].held_count) return FALSE;
    for (i = 0; i < m->count; i++)
        if (!m->st[i].end_sent) return TRUE;
    return FALSE;
}

/* the deferred end-of-segment markers, through the usual path (finalizing the sink) */
static void mux_send_ends(struct mux *m)
{
    IMFStreamSink *streams[2];
    PROPVARIANT contexts[2];
    UINT i, n = 0;

    EnterCriticalSection(&mux_cs);
    for (i = 0; i < m->count; i++)
        if (!m->st[i].end_sent)
        {
            m->st[i].end_sent = TRUE;
            streams[n] = m->st[i].stream;
            contexts[n++] = m->st[i].end_context;
            PropVariantInit(&m->st[i].end_context);
        }
    LeaveCriticalSection(&mux_cs);
    for (i = 0; i < n; i++)
    {
        stream_place_marker(streams[i], MFSTREAMSINK_MARKER_ENDOFSEGMENT, NULL, &contexts[i]);
        PropVariantClear(&contexts[i]);
    }
}

static HRESULT STDMETHODCALLTYPE pump_Invoke(IMFAsyncCallback *iface, IMFAsyncResult *result)
{
    struct mux *due[ARRAYSIZE(muxes)];
    UINT i, n = 0;

    EnterCriticalSection(&mux_cs);
    for (i = 0; i < ARRAYSIZE(muxes); i++)
        if (muxes[i].sink && mux_pump(&muxes[i])) due[n++] = &muxes[i];
    LeaveCriticalSection(&mux_cs);
    for (i = 0; i < n; i++) mux_send_ends(due[i]);
    return S_OK;
}

/* the sink's mux state, set up on its first sample; NULL for a single stream */
static struct mux *mux_get(IMFStreamSink *stream, UINT *index)
{
    IMFMediaSink *sink;
    DWORD count = 0, i, j;
    struct mux *m = NULL;

    if (FAILED(IMFStreamSink_GetMediaSink(stream, &sink))) return NULL;
    for (i = 0; i < ARRAYSIZE(muxes) && !m; i++)
        if (muxes[i].sink == sink) m = &muxes[i];
    if (!m && SUCCEEDED(IMFMediaSink_GetStreamSinkCount(sink, &count)) && count == 2)
        for (i = 0; i < ARRAYSIZE(muxes) && !m; i++)
            if (!muxes[i].sink)
            {
                m = &muxes[i];
                memset(m, 0, sizeof(*m));
                m->sink = sink;
                m->count = 2;
                for (j = 0; j < 2; j++)
                    IMFMediaSink_GetStreamSinkByIndex(sink, j, &m->st[j].stream); /* reference kept */
                LOG("mux: audio + video\n");
            }
    if (m) IMFMediaSink_AddRef(m->sink); /* kept with the state: sinks aren't reused */
    IMFMediaSink_Release(sink);
    if (!m) return NULL;
    IMFMediaSink_Release(m->sink);
    for (i = 0; i < m->count; i++)
        if (m->st[i].stream == stream) { *index = i; return m; }
    return NULL;
}

/* a muxed stream's end of segment waits until its held samples went in (mux_pump) */
static BOOL mux_defer_end(IMFStreamSink *stream, const PROPVARIANT *context)
{
    struct mux *m;
    BOOL defer = FALSE, due = FALSE;
    UINT k;

    EnterCriticalSection(&mux_cs);
    if ((m = mux_get(stream, &k)) && !m->st[k].end_sent)
    {
        defer = TRUE;
        m->st[k].ended = TRUE;
        PropVariantClear(&m->st[k].end_context); /* a repeated end marker: the last one counts */
        if (context) PropVariantCopy(&m->st[k].end_context, context);
        due = mux_pump(m);
    }
    LeaveCriticalSection(&mux_cs);
    if (due) mux_send_ends(m);
    return defer;
}

/* per stream sink: time stamp bookkeeping (audio and video are kept apart) */
static struct { IMFStreamSink *stream; LONGLONG next, last, duration; LONG count; } sink_times[32];
static UINT sink_times_next; /* when all are taken: the oldest slot (each stream keeps its own) */

/* a finalized sink: free its slots (mux state, time stamp history of its streams) */
static void mux_forget(IMFMediaSink *sink)
{
    UINT i, j, k;

    EnterCriticalSection(&mux_cs);
    for (i = 0; i < ARRAYSIZE(muxes); i++)
        if (muxes[i].sink == sink)
        {
            for (j = 0; j < muxes[i].count; j++)
            {
                struct mux_stream *st = &muxes[i].st[j];
                while (st->held_count) IMFSample_Release(st->held[--st->held_count]);
                PropVariantClear(&st->end_context);
                for (k = 0; k < ARRAYSIZE(sink_times); k++)
                    if (st->stream && sink_times[k].stream == st->stream) sink_times[k].stream = NULL;
                if (st->stream) IMFStreamSink_Release(st->stream);
            }
            memset(&muxes[i], 0, sizeof(muxes[i]));
        }
    LeaveCriticalSection(&mux_cs);
}


static HRESULT STDMETHODCALLTYPE stream_process_sample(IMFStreamSink *iface, IMFSample *sample)
{
    LONGLONG time, duration;
    struct mux *m;
    BOOL due = FALSE;
    HRESULT hr;
    UINT i, k;

    k = ARRAYSIZE(sink_times);
    for (i = 0; i < ARRAYSIZE(sink_times) && k == ARRAYSIZE(sink_times); i++)
        if (sink_times[i].stream == iface) k = i;
    for (i = 0; i < ARRAYSIZE(sink_times) && k == ARRAYSIZE(sink_times); i++)
        if (!sink_times[i].stream) k = i;
    if (k == ARRAYSIZE(sink_times)) k = sink_times_next++ % ARRAYSIZE(sink_times);
    if (sink_times[k].stream != iface)
    {
        sink_times[k].stream = iface;
        sink_times[k].next = 0;
        sink_times[k].last = -1;
        sink_times[k].duration = 333333;
        sink_times[k].count = 0;
    }
    /* the H.264 encoder emits some frames without a time stamp; the muxer refuses them */
    if (sample)
    {
        if (SUCCEEDED(IMFSample_GetSampleDuration(sample, &duration)) && duration > 0) sink_times[k].duration = duration;
        else IMFSample_SetSampleDuration(sample, (duration = sink_times[k].duration));
        /* ... and around the decoder's format change, frames with repeated (or all but
         * repeated: 208.3332 then 208.3333 ms) times, which the H.264 parser leaves without
         * one: keep the times increasing by at least a quarter frame */
        if (FAILED(IMFSample_GetSampleTime(sample, &time)) || time <= sink_times[k].last
                || (sink_times[k].last >= 0 && time - sink_times[k].last < duration / 4))
        {
            if ((time = sink_times[k].next) <= sink_times[k].last) time = sink_times[k].last + duration;
            IMFSample_SetSampleTime(sample, time);
        }
        sink_times[k].last = time;
        sink_times[k].next = time + duration;
    }
    EnterCriticalSection(&mux_cs);
    if (sample && (m = mux_get(iface, &i)))
    {
        IMFSample *copy;
        hr = MF_E_NOTACCEPTING;
        if (m->st[i].held_count < MUX_HELD && SUCCEEDED(hr = copy_sample(sample, &copy)))
        {
            m->st[i].held[m->st[i].held_count++] = copy;
            m->st[i].want = TRUE;
            due = mux_pump(m);
            hr = S_OK;
        }
        LeaveCriticalSection(&mux_cs);
        if (due) mux_send_ends(m);
        return hr;
    }
    LeaveCriticalSection(&mux_cs);
    hr = sink_push(iface, sample);

    if (SUCCEEDED(hr)) IMFStreamSink_QueueEvent(iface, MEStreamSinkRequestSample, &GUID_NULL, S_OK, NULL);
    return hr;
}

static void patch(void **slot, void *impl)
{
    DWORD old;

    if (*slot != impl && VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old))
    {
        *slot = impl;
        VirtualProtect(slot, sizeof(*slot), old, &old);
    }
}

static void hook_mpeg4_sink(IMFMediaSink *sink, IMFStreamSink *stream_sink)
{
    IMFMediaTypeHandler *handler;
    IMFClockStateSink *state;

    IMFFinalizableMediaSink *fin;
    UINT i;

    for (i = 0; i < ARRAYSIZE(finals); i++)
        if (finals[i].sink == sink) break;
    if (i == ARRAYSIZE(finals))
        for (i = 0; i < ARRAYSIZE(finals); i++)
            if (!finals[i].sink || finals[i].finalized)
            {
                finals[i].sink = sink;
                finals[i].ended = 0;
                finals[i].finalized = FALSE;
                finals[i].marker_count = 0;
                break;
            }
    if (SUCCEEDED(IMFMediaSink_QueryInterface(sink, &IID_IMFFinalizableMediaSink, (void **)&fin)))
    {
        if ((void *)fin->lpVtbl->BeginFinalize != (void *)sink_begin_finalize)
        {
            wine_begin_finalize = fin->lpVtbl->BeginFinalize;
            wine_end_finalize = fin->lpVtbl->EndFinalize;
            patch((void **)&fin->lpVtbl->BeginFinalize, (void *)sink_begin_finalize);
            patch((void **)&fin->lpVtbl->EndFinalize, (void *)sink_end_finalize);
        }
        IMFFinalizableMediaSink_Release(fin);
    }
    patch((void **)&sink->lpVtbl->GetCharacteristics, (void *)sink_characteristics);
    patch((void **)&sink->lpVtbl->SetPresentationClock, (void *)sink_set_clock);
    patch((void **)&sink->lpVtbl->GetPresentationClock, (void *)sink_get_clock);
    patch((void **)&stream_sink->lpVtbl->PlaceMarker, (void *)stream_place_marker);
    patch((void **)&stream_sink->lpVtbl->Flush, (void *)stream_flush);
    if ((void *)stream_sink->lpVtbl->ProcessSample != (void *)stream_process_sample)
    {
        wine_process_sample = stream_sink->lpVtbl->ProcessSample;
        patch((void **)&stream_sink->lpVtbl->ProcessSample, (void *)stream_process_sample);
    }
    if (SUCCEEDED(IMFMediaSink_QueryInterface(sink, &IID_IMFClockStateSink, (void **)&state)))
    {
        patch((void **)&state->lpVtbl->OnClockSetRate, (void *)clock_set_rate);
        if ((void *)state->lpVtbl->OnClockStart != (void *)clock_start)
        {
            wine_clock_start = state->lpVtbl->OnClockStart;
            patch((void **)&state->lpVtbl->OnClockStart, (void *)clock_start);
        }
        IMFClockStateSink_Release(state);
    }
    if (SUCCEEDED(IMFStreamSink_GetMediaTypeHandler(stream_sink, &handler)))
    {
        patch((void **)&handler->lpVtbl->IsMediaTypeSupported, (void *)sink_type_supported);
        patch((void **)&handler->lpVtbl->SetCurrentMediaType, (void *)sink_type_set);
        IMFMediaTypeHandler_Release(handler);
    }
    LOG("hooked MPEG-4 sink\n");
}

/* Wine's MPEG-4 sink pushes every stream into GStreamer's mp4mux from one thread, and sends
 * end-of-stream only when finalizing; mp4mux holds one buffer per input and waits for all
 * inputs, so with audio and video it blocks for good. With video present, the audio is still
 * decoded and AAC-encoded (the same work as on Windows) but goes to a discarding sample
 * grabber: the output file has video only. */
/* audio goes into the file only with the helper's queued mp4mux (compat/gst-mp4queue) on
 * GStreamer's plugin path (Wine's Z: drive is the host's /) */
static BOOL audio_mux_ok(void)
{
    char path[MAX_PATH], file[MAX_PATH + 40], *p;
    DWORD n = GetEnvironmentVariableA("GST_PLUGIN_PATH_1_0", path, sizeof(path));

    if (!n || n >= sizeof(path)) return FALSE;
    for (p = strtok(path, ":"); p; p = strtok(NULL, ":"))
    {
        if (*p != '/') continue;
        wsprintfA(file, "Z:%s/libgsthelpermp4mux.so", p);
        if (GetFileAttributesA(file) != INVALID_FILE_ATTRIBUTES) return TRUE;
    }
    return FALSE;
}

static HRESULT STDMETHODCALLTYPE grab_QueryInterface(IMFSampleGrabberSinkCallback *iface, REFIID riid, void **obj)
{
    if (IsEqualIID(riid, &IID_IMFSampleGrabberSinkCallback) || IsEqualIID(riid, &IID_IMFClockStateSink)
            || IsEqualIID(riid, &IID_IUnknown))
    {
        *obj = iface;
        return S_OK;
    }
    *obj = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE grab_AddRef(IMFSampleGrabberSinkCallback *iface) { return 2; }
static ULONG STDMETHODCALLTYPE grab_Release(IMFSampleGrabberSinkCallback *iface) { return 1; }
static HRESULT STDMETHODCALLTYPE grab_Start(IMFSampleGrabberSinkCallback *i, MFTIME t, LONGLONG o) { return S_OK; }
static HRESULT STDMETHODCALLTYPE grab_Stop(IMFSampleGrabberSinkCallback *i, MFTIME t) { return S_OK; }
static HRESULT STDMETHODCALLTYPE grab_Pause(IMFSampleGrabberSinkCallback *i, MFTIME t) { return S_OK; }
static HRESULT STDMETHODCALLTYPE grab_Restart(IMFSampleGrabberSinkCallback *i, MFTIME t) { return S_OK; }
static HRESULT STDMETHODCALLTYPE grab_SetRate(IMFSampleGrabberSinkCallback *i, MFTIME t, float r) { return S_OK; }
static HRESULT STDMETHODCALLTYPE grab_SetClock(IMFSampleGrabberSinkCallback *i, IMFPresentationClock *c) { return S_OK; }
static HRESULT STDMETHODCALLTYPE grab_Sample(IMFSampleGrabberSinkCallback *i, REFGUID major, DWORD flags,
        LONGLONG time, LONGLONG duration, const BYTE *buffer, DWORD size) { return S_OK; }
static HRESULT STDMETHODCALLTYPE grab_Shutdown(IMFSampleGrabberSinkCallback *i) { return S_OK; }
static IMFSampleGrabberSinkCallbackVtbl grab_vtbl = { grab_QueryInterface, grab_AddRef, grab_Release,
    grab_Start, grab_Stop, grab_Pause, grab_Restart, grab_SetRate, grab_SetClock, grab_Sample, grab_Shutdown };
static IMFSampleGrabberSinkCallback grab_callback = { &grab_vtbl };


static HRESULT add_branch(IMFTopology *topology, IMFMediaSource *source, IMFPresentationDescriptor *pd,
        IMFStreamDescriptor *sd, IMFTransform *encoder, IUnknown *stream_sink)
{
    IMFTopologyNode *src = NULL, *enc = NULL, *out = NULL;
    HRESULT hr;

    if (FAILED(hr = wine_MFCreateTopologyNode(MF_TOPOLOGY_SOURCESTREAM_NODE, &src))) goto done;
    IMFTopologyNode_SetUnknown(src, &MF_TOPONODE_SOURCE, (IUnknown *)source);
    IMFTopologyNode_SetUnknown(src, &MF_TOPONODE_PRESENTATION_DESCRIPTOR, (IUnknown *)pd);
    IMFTopologyNode_SetUnknown(src, &MF_TOPONODE_STREAM_DESCRIPTOR, (IUnknown *)sd);
    if (FAILED(hr = wine_MFCreateTopologyNode(MF_TOPOLOGY_OUTPUT_NODE, &out))) goto done;
    IMFTopologyNode_SetObject(out, stream_sink);
    IMFTopology_AddNode(topology, src);
    IMFTopology_AddNode(topology, out);
    if (encoder)
    {
        if (FAILED(hr = wine_MFCreateTopologyNode(MF_TOPOLOGY_TRANSFORM_NODE, &enc))) goto done;
        IMFTopologyNode_SetObject(enc, (IUnknown *)encoder);
        IMFTopology_AddNode(topology, enc);
        if (SUCCEEDED(hr = IMFTopologyNode_ConnectOutput(src, 0, enc, 0)))
            hr = IMFTopologyNode_ConnectOutput(enc, 0, out, 0);
    }
    else hr = IMFTopologyNode_ConnectOutput(src, 0, out, 0);
done:
    if (src) IMFTopologyNode_Release(src);
    if (enc) IMFTopologyNode_Release(enc);
    if (out) IMFTopologyNode_Release(out);
    return hr;
}

HRESULT WINAPI MFCreateTranscodeTopology(IMFMediaSource *source, LPCWSTR url, IMFTranscodeProfile *profile_iface,
        IMFTopology **out)
{
    struct profile *profile = (struct profile *)profile_iface;
    IMFPresentationDescriptor *pd = NULL;
    IMFStreamDescriptor *sds[2] = { NULL, NULL };      /* video, audio */
    IMFMediaType *types[2] = { NULL, NULL };
    IMFTransform *encoders[2] = { NULL, NULL };
    IMFByteStream *stream = NULL;
    struct out_file *file = NULL;
    IMFMediaSink *sink = NULL;
    IMFTopology *topology = NULL;
    UINT32 mode = MF_TRANSCODE_TOPOLOGYMODE_SOFTWARE_ONLY;
    DWORD count = 0, i, sink_index = 0;
    BOOL mux_audio = TRUE;
    HRESULT hr;

    LOG("MFCreateTranscodeTopology %p %ls\n", source, url ? url : L"-");
    if (!source || !url || !profile || !out) return E_POINTER;
    *out = NULL;
    if (profile->container)
    {
        GUID container;
        IMFAttributes_GetUINT32(profile->container, &MF_TRANSCODE_TOPOLOGYMODE, &mode);
        /* only the MPEG-4 container is implemented (Wine's MPEG-4 sink) */
        if (SUCCEEDED(IMFAttributes_GetGUID(profile->container, &MF_TRANSCODE_CONTAINERTYPE, &container))
                && !IsEqualGUID(&container, &MFTranscodeContainerType_MPEG4))
        {
            LOG("unsupported transcode container\n");
            hr = MF_E_TRANSCODE_NO_CONTAINERTYPE;
            goto done;
        }
    }
    if (FAILED(hr = IMFMediaSource_CreatePresentationDescriptor(source, &pd))) goto done;
    IMFPresentationDescriptor_GetStreamDescriptorCount(pd, &count);
    for (i = 0; i < count; i++)
    {
        IMFStreamDescriptor *sd;
        IMFMediaTypeHandler *handler;
        IMFMediaType *current = NULL;
        GUID major = GUID_NULL;
        BOOL selected;
        int k = -1;

        if (FAILED(IMFPresentationDescriptor_GetStreamDescriptorByIndex(pd, i, &selected, &sd))) continue;
        if (SUCCEEDED(IMFStreamDescriptor_GetMediaTypeHandler(sd, &handler)))
        {
            IMFMediaTypeHandler_GetMajorType(handler, &major);
            IMFMediaTypeHandler_GetCurrentMediaType(handler, &current);
            IMFMediaTypeHandler_Release(handler);
        }
        if (IsEqualGUID(&major, &MFMediaType_Video) && profile->video && !sds[0]) k = 0;
        else if (IsEqualGUID(&major, &MFMediaType_Audio) && profile->audio && !sds[1]) k = 1;
        if (k >= 0 && current
                && SUCCEEDED(output_type(k ? profile->audio : profile->video, current, &major, &types[k])))
        {
            IMFPresentationDescriptor_SelectStream(pd, i);
            sds[k] = sd;
        }
        else
        {
            IMFPresentationDescriptor_DeselectStream(pd, i);
            IMFStreamDescriptor_Release(sd);
        }
        if (current) IMFMediaType_Release(current);
    }
    if (!sds[0] && !sds[1])
    {
        hr = MF_E_TOPO_CODEC_NOT_FOUND;
        goto done;
    }
    for (i = 0; i < 2; i++)
    {
        if (!sds[i]) continue;
        if (FAILED(hr = create_encoder(types[i], i == 0, mode == MF_TRANSCODE_TOPOLOGYMODE_HARDWARE_ALLOWED, &encoders[i])))
        {
            LOG("no %s encoder: %08lx\n", i ? "audio" : "video", hr);
            if (!i || !sds[0]) goto done;
            /* no audio encoder (no aacenc.dll): video only */
            for (count = 0; ; count++)
            {
                IMFStreamDescriptor *sd;
                BOOL selected;
                if (FAILED(IMFPresentationDescriptor_GetStreamDescriptorByIndex(pd, count, &selected, &sd))) break;
                if (sd == sds[1]) IMFPresentationDescriptor_DeselectStream(pd, count);
                IMFStreamDescriptor_Release(sd);
            }
            IMFStreamDescriptor_Release(sds[1]);
            sds[1] = NULL;
            IMFMediaType_Release(types[1]);
            types[1] = NULL;
            hr = S_OK;
        }
        else if (i == 1)
        {
            /* the sink needs the encoder's codec data (MF_MT_USER_DATA: the HEAACWAVEINFO tail,
             * then the AudioSpecificConfig). Proton's winegstreamer strips that 12-byte tail
             * twice (mf_media_type_to_wg_format_audio_mpeg4, then wg_format_to_caps_audio_mpeg4)
             * and the muxer gets no codec_data ("Need codec_data for raw AAC"): repeat the tail
             * in the sink's type so the AudioSpecificConfig survives. */
            IMFMediaType *actual;
            BYTE data[64];
            UINT32 size;
            if (SUCCEEDED(IMFTransform_GetOutputCurrentType(encoders[1], 0, &actual)))
            {
                if (SUCCEEDED(IMFMediaType_GetBlob(actual, &MF_MT_USER_DATA, data + 12, sizeof(data) - 12, &size))
                        && size > 12)
                {
                    memcpy(data, data + 12, 12);
                    IMFMediaType_SetBlob(actual, &MF_MT_USER_DATA, data, size + 12);
                }
                IMFMediaType_Release(types[1]);
                types[1] = actual;
            }
        }
    }
    if (sds[0] && sds[1] && !(mux_audio = audio_mux_ok()))
        LOG("helpermp4mux not on GST_PLUGIN_PATH_1_0: audio encoded, not muxed\n");
    if (FAILED(hr = open_out_file(url, &file))) goto done;
    hr = MFCreateMFByteStreamOnStream(&file->IStream_iface, &stream);
    if (FAILED(hr)) goto done;
    if (FAILED(hr = wine_MFCreateMPEG4MediaSink(stream, types[0],
            sds[0] && !mux_audio ? NULL : types[1], &sink))) goto done;
    file->sink = sink;
    if (FAILED(hr = wine_MFCreateTopology(&topology))) goto done;
    for (i = 0; i < 2; i++)
    {
        IMFStreamSink *stream_sink;

        if (!sds[i]) continue;
        if (i == 1 && sds[0] && !mux_audio)
        {
            IMFActivate *grabber;

            if (FAILED(hr = wine_MFCreateSampleGrabberSinkActivate(types[1], &grab_callback, &grabber))) goto done;
            IMFActivate_SetUINT32(grabber, &MF_SAMPLEGRABBERSINK_IGNORE_CLOCK, TRUE);
            hr = add_branch(topology, source, pd, sds[i], encoders[i], (IUnknown *)grabber);
            IMFActivate_Release(grabber);
            LOG("audio encoded, not muxed (no helpermp4mux)\n");
            if (FAILED(hr)) goto done;
            continue;
        }
        if (FAILED(hr = IMFMediaSink_GetStreamSinkByIndex(sink, sink_index++, &stream_sink))) goto done;
        hook_mpeg4_sink(sink, stream_sink);
        hr = add_branch(topology, source, pd, sds[i], encoders[i], (IUnknown *)stream_sink);
        IMFStreamSink_Release(stream_sink);
        if (FAILED(hr)) goto done;
    }
    *out = topology;
    topology = NULL;
    hr = S_OK;
done:
    LOG("MFCreateTranscodeTopology -> %08lx\n", hr);
    for (i = 0; i < 2; i++)
    {
        if (sds[i]) IMFStreamDescriptor_Release(sds[i]);
        if (types[i]) IMFMediaType_Release(types[i]);
        if (encoders[i]) IMFTransform_Release(encoders[i]);
    }
    if (topology) IMFTopology_Release(topology);
    if (sink) IMFMediaSink_Release(sink);
    if (stream) IMFByteStream_Release(stream);
    if (file) IStream_Release(&file->IStream_iface);
    if (pd) IMFPresentationDescriptor_Release(pd);
    return hr;
}
