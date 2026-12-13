/*
 * Copyright 2026 Turing Software LLC
 * SPDX-License-Identifier: Apache-2.0
 *
 * The embedder API: the plain-C functions a native D3D backend exports
 * beside D3D11CreateDevice / D3D12CreateDevice / CreateDXGIFactory*, which
 * an embedder resolves with dlsym.
 *
 * Every symbol is <prefix><suffix>: this header defines the suffixes, and
 * the prefix is the backend's own, agreed between it and its embedder.  A
 * backend may export all of them from one library or split them across its
 * D3D11 and D3D12 libraries, and need export only those it supports.
 *
 * Anything a backend hands out behind a pointer (an event HANDLE, a shared
 * resource descriptor) belongs to the backend's own copy of this library:
 * the embedder reaches it only through these exports, or through a kernel
 * fd the backend gave it, never through its own copy of the code.
 *
 * Every library that exports any of these also exports
 * <prefix>native_abi_version, returning the DXN_ABI_VERSION it was built
 * with; an embedder refuses the library's embedder API unless that equals
 * its own DXN_ABI_VERSION.  Define it with DXN_DEFINE_NATIVE_ABI_VERSION.
 *
 * All of these use the platform's plain C calling convention (SysV), NOT
 * the MS ABI of the D3D entry points and COM methods.  HRESULTs are int32_t,
 * COM pointers are void *, IIDs point at the 16-byte GUID.
 */

#ifndef DXN_EMBEDDER_H
#define DXN_EMBEDDER_H

#include <stddef.h>
#include <stdint.h>

#include "dxn_event.h"
#include "dxn_version.h"

#ifdef __cplusplus
extern "C" {
#endif

/* -- Every backend ------------------------------------------------------ */

#define DXN_SYM_NATIVE_ABI_VERSION "native_abi_version"
typedef uint32_t (*PFN_dxn_native_abi_version)(void);

/* Defines the exported <prefix>native_abi_version() (with its prototype, so
 * -Wmissing-prototypes builds stay clean).  In C++, prefix it with
 * extern "C". */
#define DXN_DEFINE_NATIVE_ABI_VERSION(prefix)                               \
    __attribute__((visibility("default"))) uint32_t                        \
    prefix##native_abi_version(void);                                      \
    __attribute__((visibility("default"))) uint32_t                        \
    prefix##native_abi_version(void) { return DXN_ABI_VERSION; }

/* Which program's workload this process hosts, so the backend's
 * per-application profiles match that program and not the embedder.
 * `path` is the program's Windows path or bare file name, UTF-8
 * ("C:\\Games\\x.exe" or "x.exe"); NULL or "" restores the backend's own
 * notion.  Backends pick a profile once per process, so call it before the
 * first factory or device is created.  Returns 0, or a negative error.
 * Optional. */
#define DXN_SYM_SET_EXECUTABLE_PATH "set_executable_path"
typedef int32_t (*PFN_dxn_set_executable_path)(const char *path);

/* -- Events (macOS) ---------------------------------------------------- */
/* The backend's event HANDLEs (dxn_event.h): the embedder creates them
 * through the backend's exports, passes them wherever the backend's D3D APIs
 * take an event HANDLE (SetEventOnCompletion, ...), and observes them only
 * through dup_fd.  It never signals, waits on or otherwise touches one with
 * its own copy of this library, and never mixes handles of two backends.
 * On Linux an event HANDLE is an eventfd and there is nothing to export. */

#define DXN_SYM_EVENT_CREATE "event_create"
#define DXN_SYM_EVENT_CLOSE  "event_close"
#define DXN_SYM_EVENT_DUP_FD "event_dup_fd"

typedef void *(*PFN_dxn_event_create)(int manual_reset, int initial_state);
typedef void (*PFN_dxn_event_close)(void *handle);
typedef int (*PFN_dxn_event_dup_fd)(void *handle);

/* -- Shared handles ----------------------------------------------------- */

/* CloseHandle for an NT-style shared handle (the CreateSharedHandle family,
 * dxn_shared.h): closes the descriptor's fd and frees it.  Returns 0, or a
 * negative error for NULL, a legacy GetSharedHandle value, an
 * already-closed handle or anything the backend did not vend (then nothing
 * is touched).  Optional: a backend without it ties NT handles to the
 * exporting resource. */
#define DXN_SYM_SHARED_HANDLE_CLOSE "shared_handle_close"
typedef int (*PFN_dxn_shared_handle_close)(void *handle);

/* -- Imported placed-buffer heaps (D3D12) ------------------------------- */
/* Import a window of a shared-memory object as an ID3D12Heap on `device` (an
 * ID3D12Device *): buffers later placed on it via CreatePlacedResource alias
 * those pages exactly (heap offset preserved), so a CPU writer of the object
 * and the GPU see one allocation.  `fd` is borrowed.  On success *heap is an
 * AddRef'd interface `iid` (normally IID_ID3D12Heap). */

/* macOS: [offset, offset + size) of a shm fd; offset page-aligned, size
 * nonzero and at most 4 GiB, the window inside the object.  heap_type /
 * heap_flags are the app's D3D12_HEAP_TYPE / D3D12_HEAP_FLAGS (advisory). */
#define DXN_SYM_OPEN_EXISTING_HEAP_FROM_FD "open_existing_heap_from_fd"
typedef int32_t (*PFN_dxn_open_existing_heap_from_fd)(
    void *device, int fd, uint64_t offset, uint64_t size, uint32_t heap_type,
    uint32_t heap_flags, const void *iid, void **heap);

/* Linux: a whole dma-buf of `size` bytes. */
#define DXN_SYM_OPEN_EXISTING_HEAP_FROM_DMABUF "open_existing_heap_from_dmabuf"
typedef int32_t (*PFN_dxn_open_existing_heap_from_dmabuf)(
    void *device, int dmabuf_fd, uint64_t size, const void *iid, void **heap);

/* -- Externally-backed D3D11 DYNAMIC buffers ---------------------------- */
/* Make the embedder's memory fd (macOS: its shm object; Linux: a dma-buf of
 * it) the storage of one rename allocation of a DYNAMIC ID3D11Buffer, so a
 * Map writes the bytes the GPU reads with no copy.  backing_length must
 * cover the buffer and be page aligned.  The fd is dup'ed; the caller keeps
 * its own.  The allocation is tagged with `cookie` and queued for a later
 * Map(WRITE_DISCARD) rename.  Returns an HRESULT. */
#define DXN_SYM_D3D11_BUFFER_BIND_EXTERNAL_FD "d3d11_buffer_bind_external_fd"
typedef int32_t (*PFN_dxn_d3d11_buffer_bind_external_fd)(
    void *d3d11_buffer, int fd, uint64_t backing_length, uint32_t cookie);

/* 0 and *out_cookie if mapped_ptr (from ID3D11DeviceContext::Map) is an
 * external allocation of that buffer, -1 if it is ordinary device memory. */
#define DXN_SYM_D3D11_BUFFER_EXTERNAL_COOKIE "d3d11_buffer_external_cookie"
typedef int (*PFN_dxn_d3d11_buffer_external_cookie)(
    void *d3d11_buffer, const void *mapped_ptr, uint32_t *out_cookie);

/* -- A blit on a D3D11 context ------------------------------------------ */
/* Copy src_rect of one subresource onto dst_rect of another: scaled when
 * the rectangles differ in size, converted when the formats differ, and
 * turned by `rotation`.  What a presenter needs of a back end, without the
 * shaders and the pipeline state of its own that a draw would take: the
 * D3D11 state bound on the context is as it was when the call returns.
 *
 * d3d11_context is the device's immediate ID3D11DeviceContext.  Both
 * resources are 2D colour textures of its device; the destination is
 * single-sampled, a multisampled source is resolved.  A NULL rectangle is
 * the whole subresource.  filter is DXN_BLT_FILTER_POINT or _LINEAR.
 *
 * rotation is a DXGI_MODE_ROTATION, the orientation of the display the
 * destination is shown on, and the picture is turned as that display's
 * pictures are (DEVMODE.dmDisplayOrientation: measured counter-clockwise):
 *   0 UNSPECIFIED, 1 IDENTITY  as it is;
 *   2 ROTATE90   a quarter turn counter-clockwise: the source's top left
 *                corner at the destination's bottom left, its top edge up
 *                the destination's left edge;
 *   3 ROTATE180  a half turn;
 *   4 ROTATE270  a quarter turn clockwise: the source's top left corner at
 *                the destination's top right.
 * src_rect is in the source's own coordinates, before the turn; dst_rect is
 * where the turned picture goes.
 *
 * Returns an HRESULT: E_INVALIDARG for what is outside this contract.
 * Optional: when a backend does not export it, the embedder draws the blit
 * itself. */
typedef struct dxn_rect {
    int32_t left, top, right, bottom;
} dxn_rect;

#define DXN_BLT_FILTER_POINT  0u
#define DXN_BLT_FILTER_LINEAR 1u

#define DXN_SYM_D3D11_CONTEXT_BLT "d3d11_context_blt"
typedef int32_t (*PFN_dxn_d3d11_context_blt)(
    void *d3d11_context, void *dst_resource, uint32_t dst_subresource,
    const dxn_rect *dst_rect, void *src_resource, uint32_t src_subresource,
    const dxn_rect *src_rect, uint32_t filter, uint32_t rotation);

/* -- A CPU signal of a D3D11 fence --------------------------------------- */
/* Raise d3d11_fence (an ID3D11Fence of the backend's) to `value` from the
 * CPU, as ID3D12Fence::Signal does a D3D12 fence: GPU work which an
 * ID3D11DeviceContext4::Wait holds for that value goes on, and
 * GetCompletedValue / SetEventOnCompletion see it.  D3D11 itself has no
 * such call, and a Signal queued on a context runs behind whatever that
 * context holds.  Safe from any thread.
 *
 * A raise never lowers the fence.  The backend serializes the raises of a
 * fence, so that two at once leave it at the higher value; a value at or
 * below the fence's changes nothing.  A GPU signal of the fence which
 * lands while a raise is under way is not covered where the fence's own
 * value can go down (D3DMetal: the raise reads, then sets, and the set can
 * undo such a signal): an embedder does not raise a fence a context also
 * signals.
 *
 * The value is clamped to what the backend can represent: where it cannot
 * move the fence that far (a Vulkan timeline semaphore moves by at most
 * maxTimelineSemaphoreValueDifference), it raises the fence as far as it
 * can and returns S_FALSE.
 *
 * A GPU signal of the fence which a context has queued (Signal) and which
 * has not run is a raise to its value too.  Where the backend's API
 * forbids a CPU signal at or past a pending GPU signal (Vulkan), a raise
 * while one is pending may leave the fence alone and return S_FALSE; the
 * GPU signal raises the fence when it runs.  Otherwise (Metal) the raise
 * takes effect at once.  Either way a GPU signal which runs after a raise
 * and names a value at or below the fence's leaves the fence where it is.
 *
 * Returns an HRESULT: S_OK when the fence is at or above `value` (raised,
 * or there already); S_FALSE when it may still be below it (clamped, or
 * behind a pending GPU signal), which an embedder must not count as a
 * raise to `value` and may ask again later; E_INVALIDARG for NULL or for
 * a fence the backend cannot raise so (one it has no signal for).
 * Optional: an embedder without it must not hold D3D11 work behind a
 * fence only it would release. */
#define DXN_SYM_D3D11_FENCE_SIGNAL "d3d11_fence_signal"
typedef int32_t (*PFN_dxn_d3d11_fence_signal)(void *d3d11_fence,
                                              uint64_t value);

#ifdef __cplusplus
}
#endif

#endif /* DXN_EMBEDDER_H */
