local t = sdk.find_type_definition("via.render.StreamingResourceManager")
local s = sdk.get_native_singleton("via.render.StreamingResourceManager")
local frames, lo, hi, last, changes = 0, 1e18, 0, -1, 0
log.info(string.format("[meshstream] budget %.0f MB used %.0f MB", sdk.call_native_func(s, t, "get_MeshStreamingBudgetSize") / 1048576, sdk.call_native_func(s, t, "get_UsedMeshStreamingSize") / 1048576))
re.on_frame(function()
    frames = frames + 1
    local used = sdk.call_native_func(s, t, "get_UsedMeshStreamingSize")
    if used ~= last then changes = changes + 1; last = used end
    if used < lo then lo = used end
    if used > hi then hi = used end
    if frames % 300 == 0 then
        log.info(string.format("[meshstream] used %.0f MB (min %.0f max %.0f, %d changes in 300 frames) of budget %.0f MB", used / 1048576, lo / 1048576, hi / 1048576, changes, sdk.call_native_func(s, t, "get_MeshStreamingBudgetSize") / 1048576))
        lo, hi, changes = 1e18, 0, 0
    end
end)
