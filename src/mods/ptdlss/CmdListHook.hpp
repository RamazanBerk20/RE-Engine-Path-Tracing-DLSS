#pragma once

#include <chrono>
#include <filesystem>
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
// A marker's callback runs in place of the copy. It may use compute work only: afterwards the descriptor
// heaps, pipeline state, compute root signature and compute root arguments the engine had set are put back.
// shortcut: graphics root state is not tracked or restored, add it if a callback ever needs to draw.
class CmdListHook {
public:
    using Callback = std::function<void(ID3D12GraphicsCommandList* list)>;

    struct Marker {
        // The game frame the marker was recorded in. A frame's markers can reach the command lists in any
        // order (the engine translates a frame on several threads), frames themselves arrive in order.
        uint64_t frame{};
        ID3D12Resource* dst{};
        ID3D12Resource* src{};
        // Empty for a marker that only exists to make the engine put src and dst into the copy states.
        Callback callback{};
    };

    // Hooks the command list vtable shared by all lists of the device. Safe to call repeatedly.
    static bool install(ID3D12Device* device);

    // A placeholder texture of ours that markers copy from or into. Copies touching it are never recorded,
    // so it only needs to exist, at any size.
    static void add_placeholder(ID3D12Resource* resource);

    // One side of every marker must be a placeholder. When the same copy is pending for several frames the
    // oldest is matched, and markers left over from frames before it are dropped.
    static void push(Marker marker);

    // Dev tool: for `duration`, writes every dispatch, texture barrier, copy and debug event the engine records to
    // `file`, one line each, to find the engine's own passes and the textures they write.
    static void trace(std::filesystem::path file, std::chrono::milliseconds duration);
};
} // namespace ptdlss
