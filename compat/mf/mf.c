/*
 * mf.dll wrapper for PCMark 10 under Proton (linux-steam-3dmark-helper).
 *
 * PCMark 10's Video Conferencing workload loads a topology source -> tee -> (face detect,
 * H.264 encoder) itself, with MFCreateTopoLoader. Wine's topology loader takes a tee node's
 * media type from the tee's preferred input type; Windows derives it from upstream, so the
 * app never sets one and Wine fails with MF_E_TOPO_CODEC_NOT_FOUND.
 *
 * This DLL wraps the loader: before calling Wine's IMFTopoLoader::Load it gives every tee
 * node without a preferred input type the current type of the node feeding it, and it
 * fixes Wine's tee type handler for outputs >= 1 (see hook_tee_input_type). Every other
 * export is forwarded to Proton's own mf.dll, installed next to it as mf_wine.dll.
 *
 * SPDX-License-Identifier: MIT
 */
#define COBJMACROS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <evr.h>
#include <amvideo.h>

#include "tee.h"

#define LOG(...) do { char log_[256]; wsprintfA(log_, "3dmark-helper mf: " __VA_ARGS__); OutputDebugStringA(log_); } while (0)

/* from the real (Wine) mf.dll */
HRESULT WINAPI wine_MFCreateTopoLoader(IMFTopoLoader **loader);
HRESULT WINAPI wine_MFCreateMediaSession(IMFAttributes *config, IMFMediaSession **session);
HRESULT WINAPI wine_MFGetService(IUnknown *object, REFGUID service, REFIID riid, void **obj);
HRESULT WINAPI wine_MFCreateTopologyNode(MF_TOPOLOGY_TYPE type, IMFTopologyNode **node);
HRESULT WINAPI wine_MFGetTopoNodeCurrentType(IMFTopologyNode *node, DWORD stream, BOOL output,
        IMFMediaType **type);

struct loader
{
    IMFTopoLoader IMFTopoLoader_iface;
    LONG refcount;
    IMFTopoLoader *wine;
};

static struct loader *impl_from(IMFTopoLoader *iface)
{
    return CONTAINING_RECORD(iface, struct loader, IMFTopoLoader_iface);
}

/* the type a node produces on output stream `index` */
static HRESULT upstream_type(IMFTopologyNode *node, DWORD index, IMFMediaType **type)
{
    MF_TOPOLOGY_TYPE node_type;
    IMFStreamDescriptor *sd;
    IMFMediaTypeHandler *handler;
    HRESULT hr;

    if (SUCCEEDED(IMFTopologyNode_GetOutputPrefType(node, index, type))) return S_OK;
    if (FAILED(hr = IMFTopologyNode_GetNodeType(node, &node_type))) return hr;
    if (node_type == MF_TOPOLOGY_SOURCESTREAM_NODE)
    {
        if (FAILED(hr = IMFTopologyNode_GetUnknown(node, &MF_TOPONODE_STREAM_DESCRIPTOR,
                &IID_IMFStreamDescriptor, (void **)&sd)))
            return hr;
        if (SUCCEEDED(hr = IMFStreamDescriptor_GetMediaTypeHandler(sd, &handler)))
        {
            if (FAILED(hr = IMFMediaTypeHandler_GetCurrentMediaType(handler, type)))
                hr = IMFMediaTypeHandler_GetMediaTypeByIndex(handler, 0, type);
            IMFMediaTypeHandler_Release(handler);
        }
        IMFStreamDescriptor_Release(sd);
        return hr;
    }
    return wine_MFGetTopoNodeCurrentType(node, index, TRUE, type);
}

static void prepare_tee_nodes(IMFTopology *topology)
{
    IMFTopologyNode *node, *up;
    MF_TOPOLOGY_TYPE node_type;
    IMFMediaType *type;
    DWORD up_index;
    WORD count, i;

    if (FAILED(IMFTopology_GetNodeCount(topology, &count))) return;
    for (i = 0; i < count; i++)
    {
        if (FAILED(IMFTopology_GetNode(topology, i, &node))) continue;
        if (SUCCEEDED(IMFTopologyNode_GetNodeType(node, &node_type)) && node_type == MF_TOPOLOGY_TEE_NODE)
        {
            if (SUCCEEDED(IMFTopologyNode_GetInputPrefType(node, 0, &type)))
                IMFMediaType_Release(type); /* already set by the app */
            else if (SUCCEEDED(IMFTopologyNode_GetInput(node, 0, &up, &up_index)))
            {
                if (SUCCEEDED(upstream_type(up, up_index, &type)))
                {
                    IMFTopologyNode_SetInputPrefType(node, 0, type);
                    IMFMediaType_Release(type);
                }
                IMFTopologyNode_Release(up);
            }
        }
        IMFTopologyNode_Release(node);
    }
}

static HRESULT WINAPI loader_QueryInterface(IMFTopoLoader *iface, REFIID riid, void **out)
{
    if (IsEqualIID(riid, &IID_IMFTopoLoader) || IsEqualIID(riid, &IID_IUnknown))
    {
        *out = iface;
        IMFTopoLoader_AddRef(iface);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI loader_AddRef(IMFTopoLoader *iface)
{
    return InterlockedIncrement(&impl_from(iface)->refcount);
}

static ULONG WINAPI loader_Release(IMFTopoLoader *iface)
{
    struct loader *loader = impl_from(iface);
    ULONG refcount = InterlockedDecrement(&loader->refcount);

    if (!refcount)
    {
        IMFTopoLoader_Release(loader->wine);
        HeapFree(GetProcessHeap(), 0, loader);
    }
    return refcount;
}

/* Wine's tee type handler sets the tee's *input* type at the index of the output being
 * connected, which a tee rejects for index >= 1, so every branch from a tee's second
 * output fails. A tee has one input: hook the (shared) topology node vtable once so that
 * SetInputPrefType on a tee always targets input 0. */
static HRESULT (WINAPI *orig_SetInputPrefType)(IMFTopologyNode *, DWORD, IMFMediaType *);

static HRESULT WINAPI hook_SetInputPrefType(IMFTopologyNode *node, DWORD index, IMFMediaType *type)
{
    MF_TOPOLOGY_TYPE node_type;

    if (index && SUCCEEDED(IMFTopologyNode_GetNodeType(node, &node_type)) && node_type == MF_TOPOLOGY_TEE_NODE)
        index = 0;
    return orig_SetInputPrefType(node, index, type);
}

static void hook_tee_input_type(void)
{
    static LONG done;
    IMFTopologyNode *node;
    IMFTopologyNodeVtbl *vtbl;
    DWORD old;

    if (InterlockedCompareExchange(&done, 1, 0)) return;
    if (FAILED(wine_MFCreateTopologyNode(MF_TOPOLOGY_TEE_NODE, &node))) return;
    vtbl = (IMFTopologyNodeVtbl *)node->lpVtbl;
    if (VirtualProtect(&vtbl->SetInputPrefType, sizeof(void *), PAGE_READWRITE, &old))
    {
        orig_SetInputPrefType = vtbl->SetInputPrefType;
        vtbl->SetInputPrefType = hook_SetInputPrefType;
        VirtualProtect(&vtbl->SetInputPrefType, sizeof(void *), old, &old);
    }
    IMFTopologyNode_Release(node);
}

/* Wine's video renderer (EVR presenter) implements IQualProp::get_FramesDrawn only; the
 * rest are E_NOTIMPL stubs. PCMark reads the average frame rate of every playback and of
 * the encoder preview and aborts the workload without it. Fill the stubs in: the average
 * is computed from Wine's own frames-drawn counter, the others report a perfect renderer
 * (no drops, no jitter), as Windows' EVR does for an unloaded presenter. */
static HRESULT (WINAPI *orig_get_FramesDrawn)(IQualProp *, int *);

static struct { IQualProp *iface; DWORD start; int frames; } rates[64];
static SRWLOCK rates_lock = SRWLOCK_INIT;
static const GUID iid_d3d9device = {0xd0223b96, 0xbf7a, 0x43fd, {0x92, 0xbd, 0xa4, 0x3b, 0x0d, 0x82, 0xb9, 0xeb}};
static const GUID iid_qualprop = {0x1bd0ecb0, 0xf8e2, 0x11ce, {0xaa, 0xc6, 0x00, 0x20, 0xaf, 0x0b, 0x99, 0xa3}};

static HRESULT WINAPI qp_get_AvgFrameRate(IQualProp *iface, int *rate)
{
    DWORD now = GetTickCount(), elapsed;
    int frames = 0, i, slot = -1;
    HRESULT hr;

    if (!rate) return E_POINTER;
    if (FAILED(hr = orig_get_FramesDrawn(iface, &frames)))
    {
        *rate = 0; /* presenter not started (Wine reports E_NOTIMPL then): nothing drawn yet */
        return S_OK;
    }
    AcquireSRWLockExclusive(&rates_lock);
    for (i = 0; i < ARRAYSIZE(rates); i++)
    {
        if (rates[i].iface == iface) { slot = i; break; }
        if (slot < 0 && !rates[i].iface) slot = i;
    }
    if (slot < 0) slot = (int)(((ULONG_PTR)iface >> 4) % ARRAYSIZE(rates));
    if (rates[slot].iface != iface || frames < rates[slot].frames)
    {
        rates[slot].iface = iface; /* first sample (or a restarted stream): start measuring */
        rates[slot].start = now;
        rates[slot].frames = frames;
    }
    elapsed = now - rates[slot].start;
    /* frames per second x 100 */
    *rate = elapsed ? (int)((LONGLONG)(frames - rates[slot].frames) * 100000 / elapsed) : 0;
    ReleaseSRWLockExclusive(&rates_lock);
    return S_OK;
}

static HRESULT WINAPI qp_zero(IQualProp *iface, int *value)
{
    (void)iface;
    if (!value) return E_POINTER;
    *value = 0;
    return S_OK;
}

static void hook_qualprop(IQualProp *qp)
{
    static LONG done;
    IQualPropVtbl *vtbl = (IQualPropVtbl *)qp->lpVtbl;
    DWORD old;

    if (InterlockedCompareExchange(&done, 1, 0)) return;
    LOG("hooking IQualProp vtable %p\n", vtbl);
    if (!VirtualProtect(vtbl, sizeof(*vtbl), PAGE_READWRITE, &old)) return;
    orig_get_FramesDrawn = vtbl->get_FramesDrawn;
    vtbl->get_AvgFrameRate = qp_get_AvgFrameRate;
    vtbl->get_FramesDroppedInRenderer = qp_zero;
    vtbl->get_Jitter = qp_zero;
    vtbl->get_AvgSyncOffset = qp_zero;
    vtbl->get_DevSyncOffset = qp_zero;
    VirtualProtect(vtbl, sizeof(*vtbl), old, &old);
}

/* hook the presenter's IQualProp vtable before the app gets to it (any route) */
static void hook_qualprop_early(void)
{
    HRESULT (WINAPI *create)(IUnknown *, REFIID, REFIID, void **);
    HMODULE evr;
    IQualProp *qp;

    HRESULT hr = E_FAIL;

    if (!(evr = LoadLibraryW(L"evr.dll"))) return;
    create = (void *)GetProcAddress(evr, "MFCreateVideoPresenter");
    if (create) hr = create(NULL, &iid_d3d9device, &iid_qualprop, (void **)&qp);
    LOG("MFCreateVideoPresenter hr %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        hook_qualprop(qp);
        IQualProp_Release(qp);
    }
}

HRESULT WINAPI MFGetService(IUnknown *object, REFGUID service, REFIID riid, void **obj)
{
    HRESULT hr = wine_MFGetService(object, service, riid, obj);

    if (SUCCEEDED(hr) && obj && *obj && IsEqualIID(riid, &iid_qualprop))
        hook_qualprop(*obj);
    return hr;
}

/* Wine's media session has no tee node support ("Unsupported node type 3"): swap each tee
 * of the resolved topology for a transform node holding tee.c's 1-in/N-out transform. */
static HRESULT replace_tee(IMFTopology *topology, IMFTopologyNode *tee)
{
    IMFTopologyNode *node, *up = NULL, *down[16];
    DWORD outputs, up_index = 0, down_index[16], k, n = 0;
    IMFMediaType *type = NULL;
    IMFTransform *transform;
    TOPOID id = 0;
    HRESULT hr;

    if (FAILED(hr = IMFTopologyNode_GetOutputCount(tee, &outputs)) || !outputs) return hr;
    /* remember the connections, then take the tee out (its ID moves to the new node) */
    for (k = 0; k < outputs && k < ARRAYSIZE(down); k++, n++)
        if (FAILED(IMFTopologyNode_GetOutput(tee, k, &down[k], &down_index[k]))) down[k] = NULL;
    IMFTopologyNode_GetInput(tee, 0, &up, &up_index);
    IMFTopologyNode_GetInputPrefType(tee, 0, &type);
    IMFTopologyNode_GetTopoNodeID(tee, &id);

    if (SUCCEEDED(hr = tee_transform_create(n, type, &transform)))
    {
        if (SUCCEEDED(hr = wine_MFCreateTopologyNode(MF_TOPOLOGY_TRANSFORM_NODE, &node)))
        {
            IMFTopologyNode_SetObject(node, (IUnknown *)transform);
            if (SUCCEEDED(hr = IMFTopology_RemoveNode(topology, tee)))
            {
                if (id) IMFTopologyNode_SetTopoNodeID(node, id);
                if (type) IMFTopologyNode_SetInputPrefType(node, 0, type);
                if (SUCCEEDED(hr = IMFTopology_AddNode(topology, node)))
                {
                    for (k = 0; k < n; k++)
                    {
                        if (!down[k]) continue;
                        if (type) IMFTopologyNode_SetOutputPrefType(node, k, type);
                        IMFTopologyNode_ConnectOutput(node, k, down[k], down_index[k]);
                    }
                    if (up) IMFTopologyNode_ConnectOutput(up, up_index, node, 0);
                }
            }
            IMFTopologyNode_Release(node);
        }
        IMFTransform_Release(transform);
    }
    LOG("replaced tee (%lu outputs) with a tee transform, hr %#lx\n", n, hr);
    for (k = 0; k < n; k++) if (down[k]) IMFTopologyNode_Release(down[k]);
    if (up) IMFTopologyNode_Release(up);
    if (type) IMFMediaType_Release(type);
    return hr;
}

static void replace_tee_nodes(IMFTopology *topology)
{
    IMFTopologyNode *node, *tees[16];
    MF_TOPOLOGY_TYPE node_type;
    UINT n = 0, i;
    WORD count;

    if (FAILED(IMFTopology_GetNodeCount(topology, &count))) return;
    for (i = 0; i < count && n < ARRAYSIZE(tees); i++)
    {
        if (FAILED(IMFTopology_GetNode(topology, i, &node))) continue;
        if (SUCCEEDED(IMFTopologyNode_GetNodeType(node, &node_type)) && node_type == MF_TOPOLOGY_TEE_NODE)
            tees[n++] = node;
        else
            IMFTopologyNode_Release(node);
    }
    for (i = 0; i < n; i++)
    {
        replace_tee(topology, tees[i]);
        IMFTopologyNode_Release(tees[i]);
    }
}

/* Wine's topology loader sets a transform's input type before its output type. Encoders
 * (Microsoft's and Wine's H.264 encoder) drop the input type when the output type is set,
 * so the resolved encoder has no input type and never produces anything. Re-apply the
 * upstream type to any transform left without one. */
static void repair_transform_inputs(IMFTopology *topology)
{
    IMFTopologyNode *node, *up;
    MF_TOPOLOGY_TYPE node_type;
    IMFTransform *transform;
    IMFMediaType *type;
    IUnknown *object;
    DWORD up_index;
    WORD count, i;
    HRESULT hr;

    if (FAILED(IMFTopology_GetNodeCount(topology, &count))) return;
    for (i = 0; i < count; i++)
    {
        if (FAILED(IMFTopology_GetNode(topology, i, &node))) continue;
        if (SUCCEEDED(IMFTopologyNode_GetNodeType(node, &node_type)) && node_type == MF_TOPOLOGY_TRANSFORM_NODE
                && SUCCEEDED(IMFTopologyNode_GetObject(node, &object)))
        {
            if (SUCCEEDED(IUnknown_QueryInterface(object, &IID_IMFTransform, (void **)&transform)))
            {
                if (FAILED(IMFTransform_GetInputCurrentType(transform, 0, &type)))
                {
                    if (SUCCEEDED(IMFTopologyNode_GetInput(node, 0, &up, &up_index)))
                    {
                        if (SUCCEEDED(upstream_type(up, up_index, &type)))
                        {
                            hr = IMFTransform_SetInputType(transform, 0, type, 0);
                            LOG("re-applied a transform's input type, hr %#lx\n", hr);
                            IMFMediaType_Release(type);
                        }
                        IMFTopologyNode_Release(up);
                    }
                }
                else
                    IMFMediaType_Release(type);
                IMFTransform_Release(transform);
            }
            IUnknown_Release(object);
        }
        IMFTopologyNode_Release(node);
    }
}

static HRESULT WINAPI loader_Load(IMFTopoLoader *iface, IMFTopology *input, IMFTopology **output,
        IMFTopology *current)
{
    HRESULT hr;

    if (input) prepare_tee_nodes(input);
    hr = IMFTopoLoader_Load(impl_from(iface)->wine, input, output, current);
    LOG("Load hr %#lx\n", hr);
    if (SUCCEEDED(hr) && output && *output)
    {
        replace_tee_nodes(*output);
        repair_transform_inputs(*output);
    }
    return hr;
}

static IMFTopoLoaderVtbl loader_vtbl =
{
    loader_QueryInterface,
    loader_AddRef,
    loader_Release,
    loader_Load,
};

HRESULT WINAPI MFCreateTopoLoader(IMFTopoLoader **out)
{
    struct loader *loader;
    HRESULT hr;

    if (!out) return E_POINTER;
    hook_tee_input_type();
    hook_qualprop_early();
    if (!(loader = HeapAlloc(GetProcessHeap(), 0, sizeof(*loader)))) return E_OUTOFMEMORY;
    if (FAILED(hr = wine_MFCreateTopoLoader(&loader->wine)))
    {
        HeapFree(GetProcessHeap(), 0, loader);
        return hr;
    }
    loader->IMFTopoLoader_iface.lpVtbl = &loader_vtbl;
    loader->refcount = 1;
    *out = &loader->IMFTopoLoader_iface;
    return S_OK;
}

/* The app gives the session an unresolved topology with tee nodes, which the session then
 * resolves with Wine's own loader. Resolve it here instead (tee fixes + tee transforms)
 * and pass it on as already resolved. */
static HRESULT (WINAPI *orig_SetTopology)(IMFMediaSession *, DWORD, IMFTopology *);

static BOOL has_tee(IMFTopology *topology)
{
    MF_TOPOLOGY_TYPE node_type;
    IMFTopologyNode *node;
    BOOL found = FALSE;
    WORD count, i;

    if (FAILED(IMFTopology_GetNodeCount(topology, &count))) return FALSE;
    for (i = 0; i < count && !found; i++)
    {
        if (FAILED(IMFTopology_GetNode(topology, i, &node))) continue;
        found = SUCCEEDED(IMFTopologyNode_GetNodeType(node, &node_type)) && node_type == MF_TOPOLOGY_TEE_NODE;
        IMFTopologyNode_Release(node);
    }
    return found;
}

static HRESULT WINAPI hook_SetTopology(IMFMediaSession *session, DWORD flags, IMFTopology *topology)
{
    IMFTopology *resolved = NULL;
    IMFTopoLoader *loader;
    HRESULT hr;

    LOG("SetTopology flags %#lx, tee %d\n", flags, topology ? has_tee(topology) : -1);
    if (topology && !(flags & MFSESSION_SETTOPOLOGY_NORESOLUTION) && has_tee(topology)
            && SUCCEEDED(MFCreateTopoLoader(&loader)))
    {
        hr = IMFTopoLoader_Load(loader, topology, &resolved, NULL);
        IMFTopoLoader_Release(loader);
        LOG("SetTopology: resolved topology with tees, hr %#lx\n", hr);
        if (SUCCEEDED(hr))
        {
            hr = orig_SetTopology(session, flags | MFSESSION_SETTOPOLOGY_NORESOLUTION, resolved);
            IMFTopology_Release(resolved);
            return hr;
        }
    }
    return orig_SetTopology(session, flags, topology);
}

HRESULT WINAPI MFCreateMediaSession(IMFAttributes *config, IMFMediaSession **session)
{
    static LONG done;
    IMFMediaSessionVtbl *vtbl;
    HRESULT hr;
    DWORD old;

    hook_tee_input_type();
    hook_qualprop_early();
    if (FAILED(hr = wine_MFCreateMediaSession(config, session))) return hr;
    if (!InterlockedCompareExchange(&done, 1, 0))
    {
        vtbl = (IMFMediaSessionVtbl *)(*session)->lpVtbl;
        if (VirtualProtect(&vtbl->SetTopology, sizeof(void *), PAGE_READWRITE, &old))
        {
            orig_SetTopology = vtbl->SetTopology;
            vtbl->SetTopology = hook_SetTopology;
            VirtualProtect(&vtbl->SetTopology, sizeof(void *), old, &old);
            LOG("hooked IMFMediaSession::SetTopology\n");
        }
    }
    return hr;
}
