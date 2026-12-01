/*
 * helpermp4mux: GStreamer's mp4mux with a queue in front of each input.
 *
 * Wine's MPEG-4 media sink (winegstreamer wg_muxer) pushes every stream into the muxer
 * from one thread while holding the sink's lock. mp4mux's inputs hold one buffer each and
 * it takes buffers only while every input holds one, so with audio and video a push into
 * an input that still holds a buffer blocks for good: the other stream can't be pushed.
 * The queues take every buffer at once (their own threads feed mp4mux), so both streams
 * keep flowing; mp4mux interleaves them as usual.
 *
 * Wine picks the muxer by rank among those that accept the streams and produce MPEG-4:
 * this one ranks above mp4mux. Installed by linux-steam-3dmark-helper for PCMark 10's
 * prefix only (GST_PLUGIN_PATH of its launch).
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include <gst/gst.h>

#define PACKAGE "linux-steam-3dmark-helper"

typedef struct { GstBin parent; GstElement *mux; } HelperMp4Mux;
typedef struct { GstBinClass parent_class; } HelperMp4MuxClass;

G_DEFINE_TYPE(HelperMp4Mux, helper_mp4mux, GST_TYPE_BIN)

static GstStaticPadTemplate src_template = GST_STATIC_PAD_TEMPLATE("src", GST_PAD_SRC, GST_PAD_ALWAYS,
        GST_STATIC_CAPS("video/quicktime, variant = (string) iso"));
static GstStaticPadTemplate video_template = GST_STATIC_PAD_TEMPLATE("video_%u", GST_PAD_SINK, GST_PAD_REQUEST,
        GST_STATIC_CAPS("video/x-h264, stream-format = (string) avc, alignment = (string) au; "
                        "video/x-h265, stream-format = (string) { hvc1, hev1 }, alignment = (string) au; "
                        "video/mpeg, mpegversion = (int) 4, systemstream = (boolean) false; "
                        "video/x-vp9; video/x-av1"));
static GstStaticPadTemplate audio_template = GST_STATIC_PAD_TEMPLATE("audio_%u", GST_PAD_SINK, GST_PAD_REQUEST,
        GST_STATIC_CAPS("audio/mpeg, mpegversion = (int) 4, stream-format = (string) raw; "
                        "audio/mpeg, mpegversion = (int) 1, layer = (int) [ 1, 3 ]; "
                        "audio/x-ac3; audio/x-opus; audio/x-alac"));

/* Around a decoder format change Wine's H.264 path can hand mp4mux a buffer without a
 * presentation time ("Buffer has no PTS"), which stops the whole file. Give it one: the
 * previous buffer's time plus its duration, else its decode time. */
/* Video: Wine gives the H.264 parser no decode times, and it numbers frames at the type's
 * frame rate, which for a variable frame rate source (PCMark's 25-30 fps clips) is not the
 * frames' rate; mp4mux times samples by decode time, so the track came out short (8.2 s of
 * a 10.25 s clip). Wine's H.264 encoder emits no B-frames: decode time = presentation time,
 * as long as presentation times keep increasing (else the parser's, kept increasing). */
typedef struct { GstClockTime next, last_pts, last_dts; gboolean video, reordered; } PtsState;

static GstPadProbeReturn fix_pts(GstPad *pad, GstPadProbeInfo *info, gpointer data)
{
    PtsState *state = data;
    GstBuffer *buf;

    if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM)
    {
        /* a new timeline: the previous buffer's time means nothing for it */
        GstEventType type = GST_EVENT_TYPE(GST_PAD_PROBE_INFO_EVENT(info));
        if (type == GST_EVENT_SEGMENT || type == GST_EVENT_FLUSH_STOP || type == GST_EVENT_STREAM_START)
        {
            state->next = state->last_pts = state->last_dts = GST_CLOCK_TIME_NONE;
            state->reordered = FALSE;
        }
        return GST_PAD_PROBE_OK;
    }
    buf = GST_PAD_PROBE_INFO_BUFFER(info);

    if (!GST_BUFFER_PTS_IS_VALID(buf))
    {
        GstClockTime pts = GST_CLOCK_TIME_IS_VALID(state->next) ? state->next : GST_BUFFER_DTS(buf);
        if (GST_CLOCK_TIME_IS_VALID(pts))
        {
            buf = gst_buffer_make_writable(buf);
            GST_BUFFER_PTS(buf) = pts;
            GST_PAD_PROBE_INFO_DATA(info) = buf;
            GST_WARNING_OBJECT(pad, "buffer without PTS: using %" GST_TIME_FORMAT, GST_TIME_ARGS(pts));
        }
    }
    if (GST_BUFFER_PTS_IS_VALID(buf))
        state->next = GST_BUFFER_PTS(buf) + (GST_BUFFER_DURATION_IS_VALID(buf) ? GST_BUFFER_DURATION(buf) : 0);
    if (state->video && GST_BUFFER_PTS_IS_VALID(buf))
    {
        GstClockTime pts = GST_BUFFER_PTS(buf), dts;
        if (GST_CLOCK_TIME_IS_VALID(state->last_pts) && pts <= state->last_pts && !state->reordered)
        {
            state->reordered = TRUE;
            GST_WARNING_OBJECT(pad, "frames out of order: keeping the parser's decode times");
        }
        dts = state->reordered ? GST_BUFFER_DTS(buf) : pts;
        if (GST_CLOCK_TIME_IS_VALID(state->last_dts) && (!GST_CLOCK_TIME_IS_VALID(dts) || dts <= state->last_dts))
            dts = state->last_dts + 1;
        if (dts != GST_BUFFER_DTS(buf))
        {
            buf = gst_buffer_make_writable(buf);
            GST_BUFFER_DTS(buf) = dts;
            GST_PAD_PROBE_INFO_DATA(info) = buf;
        }
        state->last_pts = pts;
        state->last_dts = dts;
    }
    return GST_PAD_PROBE_OK;
}

static GstPad *request_new_pad(GstElement *element, GstPadTemplate *templ, const gchar *name, const GstCaps *caps)
{
    HelperMp4Mux *self = (HelperMp4Mux *)element;
    GstPadTemplate *mux_templ;
    GstPad *mux_pad, *queue_src, *queue_sink, *ghost;
    GstElement *queue;
    PtsState *state;

    if (!self->mux) return NULL; /* no mp4mux in this GStreamer */

    if (!(mux_templ = gst_element_class_get_pad_template(GST_ELEMENT_GET_CLASS(self->mux),
            GST_PAD_TEMPLATE_NAME_TEMPLATE(templ))))
        return NULL;
    if (!(mux_pad = gst_element_request_pad(self->mux, mux_templ, NULL, caps)))
        return NULL;
    if (!(queue = gst_element_factory_make("queue", NULL)))
    {
        gst_element_release_request_pad(self->mux, mux_pad);
        gst_object_unref(mux_pad);
        return NULL;
    }
    /* unbounded: a limit would block Wine's single pushing thread again (the case this
     * plugin exists for). One stream runs ahead by at most one of mp4mux's chunks (250 ms),
     * and the helper's mf.dll holds at most 64 samples per stream */
    g_object_set(queue, "max-size-buffers", 0u, "max-size-bytes", 0u, "max-size-time", (guint64)0, NULL);
    gst_bin_add(GST_BIN(self), queue);
    queue_src = gst_element_get_static_pad(queue, "src");
    gst_pad_link(queue_src, mux_pad);
    gst_object_unref(queue_src);
    gst_element_sync_state_with_parent(queue);

    queue_sink = gst_element_get_static_pad(queue, "sink");
    state = g_new0(PtsState, 1);
    state->next = state->last_pts = state->last_dts = GST_CLOCK_TIME_NONE;
    state->video = g_str_has_prefix(GST_PAD_TEMPLATE_NAME_TEMPLATE(templ), "video");
    gst_pad_add_probe(queue_sink, GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM, fix_pts, state, g_free);
    ghost = gst_ghost_pad_new_from_template(GST_PAD_NAME(mux_pad), queue_sink, templ);
    gst_object_unref(queue_sink);
    if (GST_STATE(element) > GST_STATE_NULL) gst_pad_set_active(ghost, TRUE);
    /* what release_pad takes down with it */
    g_object_set_data_full(G_OBJECT(ghost), "helper-queue", gst_object_ref(queue), gst_object_unref);
    g_object_set_data_full(G_OBJECT(ghost), "helper-mux-pad", gst_object_ref(mux_pad), gst_object_unref);
    gst_object_unref(mux_pad);
    gst_element_add_pad(element, ghost);
    return ghost;
}

static void release_pad(GstElement *element, GstPad *pad)
{
    HelperMp4Mux *self = (HelperMp4Mux *)element;
    GstElement *queue = g_object_get_data(G_OBJECT(pad), "helper-queue");
    GstPad *mux_pad = g_object_get_data(G_OBJECT(pad), "helper-mux-pad");

    if (queue) gst_object_ref(queue);
    if (mux_pad) gst_object_ref(mux_pad);
    gst_pad_set_active(pad, FALSE);
    gst_element_remove_pad(element, pad);
    if (queue)
    {
        gst_element_set_state(queue, GST_STATE_NULL);
        gst_bin_remove(GST_BIN(self), queue);
        gst_object_unref(queue);
    }
    if (mux_pad)
    {
        if (self->mux) gst_element_release_request_pad(self->mux, mux_pad);
        gst_object_unref(mux_pad);
    }
}

static void helper_mp4mux_init(HelperMp4Mux *self)
{
    GstPad *src;

    self->mux = gst_element_factory_make("mp4mux", NULL);
    if (!self->mux) return;
    gst_bin_add(GST_BIN(self), self->mux);
    src = gst_element_get_static_pad(self->mux, "src");
    gst_element_add_pad(GST_ELEMENT(self), gst_ghost_pad_new("src", src));
    gst_object_unref(src);
}

static void helper_mp4mux_class_init(HelperMp4MuxClass *klass)
{
    GstElementClass *element_class = GST_ELEMENT_CLASS(klass);

    gst_element_class_add_static_pad_template(element_class, &src_template);
    gst_element_class_add_static_pad_template(element_class, &video_template);
    gst_element_class_add_static_pad_template(element_class, &audio_template);
    gst_element_class_set_static_metadata(element_class, "MP4 muxer with queued inputs", "Codec/Muxer",
            "mp4mux behind a queue per input, for Wine's MPEG-4 media sink", "linux-steam-3dmark-helper");
    element_class->request_new_pad = request_new_pad;
    element_class->release_pad = release_pad;
}

static gboolean plugin_init(GstPlugin *plugin)
{
    return gst_element_register(plugin, "helpermp4mux", GST_RANK_PRIMARY + 100, helper_mp4mux_get_type());
}

/* built with newer headers: claim the oldest version needed, or older GStreamer refuses it */
GstPluginDesc gst_plugin_desc = { 1, 16, "helpermp4mux", "mp4mux with queued inputs (linux-steam-3dmark-helper)",
        plugin_init, "1.0", "LGPL", PACKAGE, PACKAGE, "https://github.com/ventura8/linux-steam-3dmark-helper", NULL, { 0 } };
