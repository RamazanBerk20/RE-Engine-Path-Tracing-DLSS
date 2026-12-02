#pragma once

#include <functional>

#include <d3d12.h>

namespace ptdlss {
// Runs our own D3D12 work on the engine's command list, at an exact point of the engine's frame.
//
// The engine records its frame as sorted render commands and turns them into D3D12 calls later, on its
// own threads, so a layer hook never sees a command list. Instead we ask the engine to copy one texture
// into another (RenderContext::copy_texture) and watch for that exact copy on the command lists. When it
// shows up we are at the right point of the frame and both textures are in a known state:
// src is COPY_SOURCE, dst is COPY_DEST.
//
// The callback runs before the copy is recorded. It may use compute work only: afterwards the descriptor
// heaps, pipeline state, compute root signature and compute root arguments the engine had set are put back.
// shortcut: graphics root state is not tracked or restored, add it if the callback ever needs to draw.
class CmdListHook {
public:
    using Callback = std::function<void(ID3D12GraphicsCommandList* list)>;

    // Hooks the command list vtable shared by all lists of the device. Safe to call repeatedly.
    static bool install(ID3D12Device* device);

    // Only one marker at a time; a null dst clears it. The callback is called on an engine render thread.
    static void set_marker(ID3D12Resource* dst, ID3D12Resource* src, Callback callback);
};
} // namespace ptdlss
