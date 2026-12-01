/*
 * AAC encoder Media Foundation transform for PCMark 10 under Proton (linux-steam-3dmark-helper).
 *
 * Wine has no AAC encoder MFT, so PCMark 10's Video Editing transcodes lost their audio track.
 * This is a synchronous MFT with the Windows AAC encoder's interface: 16-bit PCM in, raw AAC-LC
 * out (MF_MT_AAC_PAYLOAD_TYPE 0, profile level 0x29, MF_MT_USER_DATA = HEAACWAVEINFO tail +
 * AudioSpecificConfig). The encoding itself is FFmpeg's native AAC encoder (LGPL-2.1-or-later),
 * linked statically (see README.md). compat/mf registers it in-process with MFTRegisterLocal.
 *
 * SPDX-License-Identifier: MIT
 */
#define COBJMACROS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <mftransform.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/log.h>

/* {6F3C5E8A-2B1D-4C7E-9A41-3D6B8E0F2A57} */
static const CLSID CLSID_HelperAACEncoder =
    { 0x6f3c5e8a, 0x2b1d, 0x4c7e, { 0x9a, 0x41, 0x3d, 0x6b, 0x8e, 0x0f, 0x2a, 0x57 } };

#define FRAME 1024                 /* AAC-LC samples per channel per frame */
#define MAX_PENDING (FRAME * 64)   /* buffered input frames before MF_E_NOTACCEPTING */

static const UINT32 rates[] = { 44100, 48000 };
static const UINT32 bitrates[] = { 12000, 16000, 20000, 24000 }; /* bytes per second, as Windows */

struct encoder
{
    IMFTransform IMFTransform_iface;
    LONG refcount;
    CRITICAL_SECTION cs;
    IMFAttributes *attrs;
    IMFMediaType *in_type, *out_type;
    UINT32 channels, rate;
    AVCodecContext *ctx;
    AVFrame *frame;
    AVPacket *packet;
    INT16 *pcm;                    /* interleaved input not yet encoded */
    UINT32 pcm_frames, pcm_cap;
    BOOL have_base, draining, sent_eof;
    LONGLONG base;                 /* time of the first input sample, 100 ns */
    UINT64 out_frames;             /* AAC frames emitted since base */
};

static struct encoder *impl(IMFTransform *iface) { return CONTAINING_RECORD(iface, struct encoder, IMFTransform_iface); }

static int freq_index(UINT32 rate)
{
    static const UINT32 table[] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350 };
    int i;
    for (i = 0; i < ARRAYSIZE(table); i++) if (table[i] == rate) return i;
    return -1;
}

/* MF_MT_USER_DATA: HEAACWAVEINFO after its WAVEFORMATEX (12 bytes), then AudioSpecificConfig */
static void set_user_data(IMFMediaType *type, UINT32 rate, UINT32 channels)
{
    BYTE data[14] = { 0 };
    int f = freq_index(rate);
    data[2] = 0x29;                /* wAudioProfileLevelIndication; wPayloadType 0 = raw */
    data[12] = (2 << 3) | (f >> 1);                    /* object type 2 (LC), frequency index */
    data[13] = ((f & 1) << 7) | (channels << 3);       /* channel configuration */
    IMFMediaType_SetBlob(type, &MF_MT_USER_DATA, data, sizeof(data));
}

static HRESULT make_aac_type(UINT32 rate, UINT32 channels, UINT32 bytes_per_sec, IMFMediaType **out)
{
    IMFMediaType *type;
    HRESULT hr;

    if (FAILED(hr = MFCreateMediaType(&type))) return hr;
    IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
    IMFMediaType_SetGUID(type, &MF_MT_SUBTYPE, &MFAudioFormat_AAC);
    IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
    IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_NUM_CHANNELS, channels);
    IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, bytes_per_sec);
    IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_BLOCK_ALIGNMENT, 1);
    IMFMediaType_SetUINT32(type, &MF_MT_AAC_PAYLOAD_TYPE, 0);
    IMFMediaType_SetUINT32(type, &MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, 0x29);
    IMFMediaType_SetUINT32(type, &MF_MT_ALL_SAMPLES_INDEPENDENT, 1);
    set_user_data(type, rate, channels);
    *out = type;
    return S_OK;
}

static HRESULT make_pcm_type(UINT32 rate, UINT32 channels, IMFMediaType **out)
{
    IMFMediaType *type;
    HRESULT hr;

    if (FAILED(hr = MFCreateMediaType(&type))) return hr;
    IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
    IMFMediaType_SetGUID(type, &MF_MT_SUBTYPE, &MFAudioFormat_PCM);
    IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
    IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_NUM_CHANNELS, channels);
    IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_BLOCK_ALIGNMENT, 2 * channels);
    IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 2 * channels * rate);
    IMFMediaType_SetUINT32(type, &MF_MT_ALL_SAMPLES_INDEPENDENT, 1);
    *out = type;
    return S_OK;
}

static void close_codec(struct encoder *e)
{
    avcodec_free_context(&e->ctx);
    /* the PCM buffer is sized in frames of the old channel count: drop it */
    free(e->pcm);
    e->pcm = NULL;
    e->pcm_cap = 0;
    e->pcm_frames = 0;
    e->have_base = e->draining = e->sent_eof = FALSE;
    e->out_frames = 0;
}

static HRESULT open_codec(struct encoder *e)
{
    const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
    UINT32 bytes = 24000;

    close_codec(e);
    if (!e->in_type || !e->out_type) return S_OK;
    if (!codec || !(e->ctx = avcodec_alloc_context3(codec))) return E_OUTOFMEMORY;
    IMFMediaType_GetUINT32(e->out_type, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, &bytes);
    e->ctx->sample_fmt = AV_SAMPLE_FMT_FLTP;
    e->ctx->sample_rate = e->rate;
    av_channel_layout_default(&e->ctx->ch_layout, e->channels);
    e->ctx->bit_rate = (int64_t)bytes * 8;
    e->ctx->profile = AV_PROFILE_AAC_LOW;
    e->ctx->time_base = (AVRational){ 1, e->rate };
    if (avcodec_open2(e->ctx, codec, NULL) < 0)
    {
        avcodec_free_context(&e->ctx);
        return E_FAIL;
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE t_QueryInterface(IMFTransform *iface, REFIID riid, void **obj)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IMFTransform))
    {
        *obj = iface;
        IMFTransform_AddRef(iface);
        return S_OK;
    }
    *obj = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE t_AddRef(IMFTransform *iface) { return InterlockedIncrement(&impl(iface)->refcount); }

static ULONG STDMETHODCALLTYPE t_Release(IMFTransform *iface)
{
    struct encoder *e = impl(iface);
    ULONG ref = InterlockedDecrement(&e->refcount);

    if (!ref)
    {
        close_codec(e);
        av_frame_free(&e->frame);
        av_packet_free(&e->packet);
        free(e->pcm);
        if (e->in_type) IMFMediaType_Release(e->in_type);
        if (e->out_type) IMFMediaType_Release(e->out_type);
        if (e->attrs) IMFAttributes_Release(e->attrs);
        DeleteCriticalSection(&e->cs);
        free(e);
    }
    return ref;
}

static HRESULT STDMETHODCALLTYPE t_GetStreamLimits(IMFTransform *iface, DWORD *imin, DWORD *imax, DWORD *omin, DWORD *omax)
{
    *imin = *imax = *omin = *omax = 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE t_GetStreamCount(IMFTransform *iface, DWORD *in, DWORD *out)
{
    *in = *out = 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE t_GetStreamIDs(IMFTransform *iface, DWORD in_size, DWORD *in, DWORD out_size, DWORD *out)
{
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE t_GetInputStreamInfo(IMFTransform *iface, DWORD id, MFT_INPUT_STREAM_INFO *info)
{
    struct encoder *e = impl(iface);
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    memset(info, 0, sizeof(*info));
    info->cbSize = e->channels ? 2 * e->channels : 0;
    info->cbAlignment = 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE t_GetOutputStreamInfo(IMFTransform *iface, DWORD id, MFT_OUTPUT_STREAM_INFO *info)
{
    struct encoder *e = impl(iface);
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    memset(info, 0, sizeof(*info));
    info->dwFlags = MFT_OUTPUT_STREAM_WHOLE_SAMPLES | MFT_OUTPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER
            | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES;
    info->cbSize = 768 * (e->channels ? e->channels : 2);   /* 6144 bits per channel per frame */
    info->cbAlignment = 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE t_GetAttributes(IMFTransform *iface, IMFAttributes **attrs)
{
    struct encoder *e = impl(iface);
    IMFAttributes_AddRef(*attrs = e->attrs);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE t_GetInputStreamAttributes(IMFTransform *iface, DWORD id, IMFAttributes **attrs) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE t_GetOutputStreamAttributes(IMFTransform *iface, DWORD id, IMFAttributes **attrs) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE t_DeleteInputStream(IMFTransform *iface, DWORD id) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE t_AddInputStreams(IMFTransform *iface, DWORD count, DWORD *ids) { return E_NOTIMPL; }

/* input: the PCM layout matching the output type once it is set, otherwise each rate x {2, 1} */
static HRESULT STDMETHODCALLTYPE t_GetInputAvailableType(IMFTransform *iface, DWORD id, DWORD index, IMFMediaType **type)
{
    struct encoder *e = impl(iface);
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (e->out_type)
        return index ? MF_E_NO_MORE_TYPES : make_pcm_type(e->rate, e->channels, type);
    if (index >= ARRAYSIZE(rates) * 2) return MF_E_NO_MORE_TYPES;
    return make_pcm_type(rates[index / 2], 2 - index % 2, type);
}

/* output: rates x channels {1, 2} x bitrates, as the Windows encoder lists them */
static HRESULT STDMETHODCALLTYPE t_GetOutputAvailableType(IMFTransform *iface, DWORD id, DWORD index, IMFMediaType **type)
{
    struct encoder *e = impl(iface);
    UINT32 n = ARRAYSIZE(bitrates);
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (e->in_type)
        return index >= n ? MF_E_NO_MORE_TYPES : make_aac_type(e->rate, e->channels, bitrates[index], type);
    if (index >= ARRAYSIZE(rates) * 2 * n) return MF_E_NO_MORE_TYPES;
    return make_aac_type(rates[index / (2 * n)], 1 + index / n % 2, bitrates[index % n], type);
}

static BOOL get_format(IMFMediaType *type, REFGUID subtype, UINT32 *rate, UINT32 *channels)
{
    GUID major, sub;
    UINT32 bits = 16;

    if (FAILED(IMFMediaType_GetGUID(type, &MF_MT_MAJOR_TYPE, &major)) || !IsEqualGUID(&major, &MFMediaType_Audio)) return FALSE;
    if (FAILED(IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &sub)) || !IsEqualGUID(&sub, subtype)) return FALSE;
    if (FAILED(IMFMediaType_GetUINT32(type, &MF_MT_AUDIO_SAMPLES_PER_SECOND, rate))) return FALSE;
    if (FAILED(IMFMediaType_GetUINT32(type, &MF_MT_AUDIO_NUM_CHANNELS, channels))) return FALSE;
    IMFMediaType_GetUINT32(type, &MF_MT_AUDIO_BITS_PER_SAMPLE, &bits);
    return bits == 16 && *channels >= 1 && *channels <= 2 && freq_index(*rate) >= 0 && *rate >= 8000;
}

static HRESULT STDMETHODCALLTYPE t_SetInputType(IMFTransform *iface, DWORD id, IMFMediaType *type, DWORD flags)
{
    struct encoder *e = impl(iface);
    UINT32 rate, channels;
    HRESULT hr = S_OK;

    if (id) return MF_E_INVALIDSTREAMNUMBER;
    EnterCriticalSection(&e->cs);
    if (!type)
    {
        if (!(flags & MFT_SET_TYPE_TEST_ONLY) && e->in_type)
        {
            IMFMediaType_Release(e->in_type);
            e->in_type = NULL;
            close_codec(e);
        }
    }
    else if (!get_format(type, &MFAudioFormat_PCM, &rate, &channels)
            || (e->out_type && (rate != e->rate || channels != e->channels)))
        hr = MF_E_INVALIDMEDIATYPE;
    else if (!(flags & MFT_SET_TYPE_TEST_ONLY))
    {
        IMFMediaType *t = NULL;
        /* build the new type first: on failure the current one stays */
        if (FAILED(hr = make_pcm_type(rate, channels, &t))) goto done;
        if (e->in_type) IMFMediaType_Release(e->in_type);
        e->in_type = t;
        e->rate = rate;
        e->channels = channels;
        if (SUCCEEDED(hr)) hr = open_codec(e);
    }
done:
    LeaveCriticalSection(&e->cs);
    return hr;
}

static HRESULT STDMETHODCALLTYPE t_SetOutputType(IMFTransform *iface, DWORD id, IMFMediaType *type, DWORD flags)
{
    struct encoder *e = impl(iface);
    UINT32 rate, channels, bytes = 24000, payload = 0;
    HRESULT hr = S_OK;

    if (id) return MF_E_INVALIDSTREAMNUMBER;
    EnterCriticalSection(&e->cs);
    if (!type)
    {
        if (!(flags & MFT_SET_TYPE_TEST_ONLY) && e->out_type)
        {
            IMFMediaType_Release(e->out_type);
            e->out_type = NULL;
            close_codec(e);
        }
    }
    else if (!get_format(type, &MFAudioFormat_AAC, &rate, &channels)
            || (SUCCEEDED(IMFMediaType_GetUINT32(type, &MF_MT_AAC_PAYLOAD_TYPE, &payload)) && payload)
            || (e->in_type && (rate != e->rate || channels != e->channels)))
        hr = MF_E_INVALIDMEDIATYPE;
    else if (!(flags & MFT_SET_TYPE_TEST_ONLY))
    {
        IMFMediaType_GetUINT32(type, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, &bytes);
        if (bytes < 1000 || bytes > 40000) bytes = 24000;
        IMFMediaType *t = NULL;
        /* build the new type first: on failure the current one stays */
        if (FAILED(hr = make_aac_type(rate, channels, bytes, &t))) goto done;
        if (e->out_type) IMFMediaType_Release(e->out_type);
        e->out_type = t;
        e->rate = rate;
        e->channels = channels;
        if (SUCCEEDED(hr)) hr = open_codec(e);
    }
done:
    LeaveCriticalSection(&e->cs);
    return hr;
}

static HRESULT copy_type(IMFMediaType *src, IMFMediaType **out)
{
    HRESULT hr;
    if (!src) return MF_E_TRANSFORM_TYPE_NOT_SET;
    if (FAILED(hr = MFCreateMediaType(out))) return hr;
    return IMFMediaType_CopyAllItems(src, (IMFAttributes *)*out);
}

static HRESULT STDMETHODCALLTYPE t_GetInputCurrentType(IMFTransform *iface, DWORD id, IMFMediaType **type)
{
    struct encoder *e = impl(iface);
    HRESULT hr;
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    EnterCriticalSection(&e->cs);
    hr = copy_type(e->in_type, type);
    LeaveCriticalSection(&e->cs);
    return hr;
}

static HRESULT STDMETHODCALLTYPE t_GetOutputCurrentType(IMFTransform *iface, DWORD id, IMFMediaType **type)
{
    struct encoder *e = impl(iface);
    HRESULT hr;
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    EnterCriticalSection(&e->cs);
    hr = copy_type(e->out_type, type);
    LeaveCriticalSection(&e->cs);
    return hr;
}

static HRESULT STDMETHODCALLTYPE t_GetInputStatus(IMFTransform *iface, DWORD id, DWORD *flags)
{
    struct encoder *e = impl(iface);
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    HRESULT hr = S_OK;
    EnterCriticalSection(&e->cs);
    if (!e->ctx) hr = MF_E_TRANSFORM_TYPE_NOT_SET;
    /* matches ProcessInput: no input while draining or with a full buffer */
    else *flags = !e->draining && e->pcm_frames < MAX_PENDING ? MFT_INPUT_STATUS_ACCEPT_DATA : 0;
    LeaveCriticalSection(&e->cs);
    return hr;
}

static HRESULT STDMETHODCALLTYPE t_GetOutputStatus(IMFTransform *iface, DWORD *flags)
{
    struct encoder *e = impl(iface);
    if (!e->ctx) return MF_E_TRANSFORM_TYPE_NOT_SET;
    *flags = e->pcm_frames >= FRAME ? MFT_OUTPUT_STATUS_SAMPLE_READY : 0;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE t_SetOutputBounds(IMFTransform *iface, LONGLONG lower, LONGLONG upper) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE t_ProcessEvent(IMFTransform *iface, DWORD id, IMFMediaEvent *event) { return E_NOTIMPL; }

static HRESULT STDMETHODCALLTYPE t_ProcessMessage(IMFTransform *iface, MFT_MESSAGE_TYPE message, ULONG_PTR param)
{
    struct encoder *e = impl(iface);
    HRESULT hr = S_OK;

    EnterCriticalSection(&e->cs);
    switch (message)
    {
    case MFT_MESSAGE_COMMAND_FLUSH:
        hr = open_codec(e);        /* drops buffered input and the encoder's state */
        break;
    case MFT_MESSAGE_COMMAND_DRAIN:
        if (e->ctx) e->draining = TRUE;
        break;
    default:
        break;
    }
    LeaveCriticalSection(&e->cs);
    return hr;
}

static HRESULT STDMETHODCALLTYPE t_ProcessInput(IMFTransform *iface, DWORD id, IMFSample *sample, DWORD flags)
{
    struct encoder *e = impl(iface);
    IMFMediaBuffer *buffer = NULL;
    DWORD length;
    BYTE *data;
    UINT32 frames;
    LONGLONG time;
    HRESULT hr;

    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (!sample) return E_POINTER;
    EnterCriticalSection(&e->cs);
    if (!e->ctx) hr = MF_E_TRANSFORM_TYPE_NOT_SET;
    else if (e->draining || e->pcm_frames >= MAX_PENDING) hr = MF_E_NOTACCEPTING;
    else if (SUCCEEDED(hr = IMFSample_ConvertToContiguousBuffer(sample, &buffer))
            && SUCCEEDED(hr = IMFMediaBuffer_Lock(buffer, &data, NULL, &length)))
    {
        frames = length / (2 * e->channels);
        if (!e->have_base)
        {
            e->base = SUCCEEDED(IMFSample_GetSampleTime(sample, &time)) ? time : 0;
            e->have_base = TRUE;
        }
        if (e->pcm_frames + frames > e->pcm_cap)
        {
            UINT32 cap = max(e->pcm_cap * 2, e->pcm_frames + frames + FRAME);
            INT16 *p = realloc(e->pcm, (size_t)cap * 2 * e->channels);
            if (!p) hr = E_OUTOFMEMORY;
            else { e->pcm = p; e->pcm_cap = cap; }
        }
        if (SUCCEEDED(hr))
        {
            memcpy(e->pcm + (size_t)e->pcm_frames * e->channels, data, (size_t)frames * 2 * e->channels);
            e->pcm_frames += frames;
        }
        IMFMediaBuffer_Unlock(buffer);
    }
    if (buffer) IMFMediaBuffer_Release(buffer);
    LeaveCriticalSection(&e->cs);
    return hr;
}

/* one frame of buffered PCM (fewer samples only when draining) to the encoder */
static int send_frame(struct encoder *e)
{
    UINT32 n = min(e->pcm_frames, FRAME), c, i;
    int ret;

    e->frame->nb_samples = n;
    e->frame->format = AV_SAMPLE_FMT_FLTP;
    e->frame->sample_rate = e->rate;
    av_channel_layout_copy(&e->frame->ch_layout, &e->ctx->ch_layout);
    if ((ret = av_frame_get_buffer(e->frame, 0)) < 0) return ret;
    for (c = 0; c < e->channels; c++)
    {
        float *dst = (float *)e->frame->extended_data[c];
        for (i = 0; i < n; i++) dst[i] = e->pcm[i * e->channels + c] / 32768.0f;
    }
    e->frame->pts = (int64_t)e->out_frames * FRAME; /* informational; output times are counted */
    ret = avcodec_send_frame(e->ctx, e->frame);
    av_frame_unref(e->frame);
    if (ret < 0) return ret;
    e->pcm_frames -= n;
    memmove(e->pcm, e->pcm + (size_t)n * e->channels, (size_t)e->pcm_frames * 2 * e->channels);
    return 0;
}

static HRESULT STDMETHODCALLTYPE t_ProcessOutput(IMFTransform *iface, DWORD flags, DWORD count,
        MFT_OUTPUT_DATA_BUFFER *out, DWORD *status)
{
    struct encoder *e = impl(iface);
    IMFMediaBuffer *buffer = NULL;
    IMFSample *sample;
    DWORD max_len;
    BYTE *data;
    HRESULT hr = S_OK;
    int ret;

    if (count != 1 || !out) return E_INVALIDARG;
    *status = 0;
    out->dwStatus = 0;
    EnterCriticalSection(&e->cs);
    if (!e->ctx)
    {
        LeaveCriticalSection(&e->cs);
        return MF_E_TRANSFORM_TYPE_NOT_SET;
    }
    for (;;)
    {
        ret = avcodec_receive_packet(e->ctx, e->packet);
        if (ret >= 0) break;
        if (ret == AVERROR(EAGAIN) && e->pcm_frames >= FRAME) ret = send_frame(e);
        else if (ret == AVERROR(EAGAIN) && e->draining && e->pcm_frames) ret = send_frame(e);
        else if (ret == AVERROR(EAGAIN) && e->draining && !e->sent_eof)
        {
            ret = avcodec_send_frame(e->ctx, NULL);
            e->sent_eof = TRUE;
        }
        else
        {
            /* drained (AVERROR_EOF): ready for a new stream */
            if (e->draining) open_codec(e);
            LeaveCriticalSection(&e->cs);
            return ret == AVERROR(EAGAIN) || ret == AVERROR_EOF ? MF_E_TRANSFORM_NEED_MORE_INPUT : E_FAIL;
        }
        if (ret < 0)
        {
            LeaveCriticalSection(&e->cs);
            return E_FAIL;
        }
    }

    if ((sample = out->pSample)) IMFSample_AddRef(sample);
    else hr = MFCreateSample(&sample);
    if (SUCCEEDED(hr))
    {
        if (out->pSample)
            hr = IMFSample_ConvertToContiguousBuffer(sample, &buffer);
        else if (SUCCEEDED(hr = MFCreateMemoryBuffer(e->packet->size, &buffer)))
            hr = IMFSample_AddBuffer(sample, buffer);
    }
    if (SUCCEEDED(hr) && SUCCEEDED(hr = IMFMediaBuffer_Lock(buffer, &data, &max_len, NULL)))
    {
        if (max_len < (DWORD)e->packet->size) hr = MF_E_BUFFERTOOSMALL;
        else memcpy(data, e->packet->data, e->packet->size);
        IMFMediaBuffer_Unlock(buffer);
        if (SUCCEEDED(hr)) IMFMediaBuffer_SetCurrentLength(buffer, e->packet->size);
    }
    if (SUCCEEDED(hr))
    {
        LONGLONG start = e->base + (LONGLONG)(e->out_frames * FRAME * 10000000ULL / e->rate);
        LONGLONG end = e->base + (LONGLONG)((e->out_frames + 1) * FRAME * 10000000ULL / e->rate);
        IMFSample_SetSampleTime(sample, start);
        IMFSample_SetSampleDuration(sample, end - start);
        IMFSample_SetUINT32(sample, &MFSampleExtension_CleanPoint, 1);
        e->out_frames++;
        if (!out->pSample) out->pSample = sample;
        else IMFSample_Release(sample);
        sample = NULL;
    }
    av_packet_unref(e->packet);
    if (buffer) IMFMediaBuffer_Release(buffer);
    if (sample) IMFSample_Release(sample);
    LeaveCriticalSection(&e->cs);
    return hr;
}

static IMFTransformVtbl transform_vtbl =
{
    t_QueryInterface, t_AddRef, t_Release, t_GetStreamLimits, t_GetStreamCount, t_GetStreamIDs,
    t_GetInputStreamInfo, t_GetOutputStreamInfo, t_GetAttributes, t_GetInputStreamAttributes,
    t_GetOutputStreamAttributes, t_DeleteInputStream, t_AddInputStreams, t_GetInputAvailableType,
    t_GetOutputAvailableType, t_SetInputType, t_SetOutputType, t_GetInputCurrentType,
    t_GetOutputCurrentType, t_GetInputStatus, t_GetOutputStatus, t_SetOutputBounds, t_ProcessEvent,
    t_ProcessMessage, t_ProcessInput, t_ProcessOutput,
};

static HRESULT create_encoder(REFIID riid, void **obj)
{
    struct encoder *e = calloc(1, sizeof(*e));
    HRESULT hr;

    if (!e) return E_OUTOFMEMORY;
    e->IMFTransform_iface.lpVtbl = &transform_vtbl;
    e->refcount = 1;
    InitializeCriticalSection(&e->cs);
    e->frame = av_frame_alloc();
    e->packet = av_packet_alloc();
    if (!e->frame || !e->packet || FAILED(MFCreateAttributes(&e->attrs, 2)))
    {
        IMFTransform_Release(&e->IMFTransform_iface);
        return E_OUTOFMEMORY;
    }
    hr = IMFTransform_QueryInterface(&e->IMFTransform_iface, riid, obj);
    IMFTransform_Release(&e->IMFTransform_iface);
    return hr;
}

static HRESULT STDMETHODCALLTYPE cf_QueryInterface(IClassFactory *iface, REFIID riid, void **obj)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IClassFactory))
    {
        *obj = iface;
        return S_OK;
    }
    *obj = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE cf_AddRef(IClassFactory *iface) { return 2; }
static ULONG STDMETHODCALLTYPE cf_Release(IClassFactory *iface) { return 1; }
static HRESULT STDMETHODCALLTYPE cf_CreateInstance(IClassFactory *iface, IUnknown *outer, REFIID riid, void **obj)
{
    *obj = NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    return create_encoder(riid, obj);
}
static HRESULT STDMETHODCALLTYPE cf_LockServer(IClassFactory *iface, BOOL lock) { return S_OK; }
static const IClassFactoryVtbl cf_vtbl = { cf_QueryInterface, cf_AddRef, cf_Release, cf_CreateInstance, cf_LockServer };
static IClassFactory factory = { (IClassFactoryVtbl *)&cf_vtbl };

HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void **obj)
{
    if (!IsEqualCLSID(clsid, &CLSID_HelperAACEncoder)) return CLASS_E_CLASSNOTAVAILABLE;
    av_log_set_level(AV_LOG_QUIET);
    return IClassFactory_QueryInterface(&factory, riid, obj);
}

HRESULT WINAPI DllCanUnloadNow(void) { return S_FALSE; }
