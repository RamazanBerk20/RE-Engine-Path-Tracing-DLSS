local t = sdk.find_type_definition("via.render.MeshRenderer")
local s = sdk.get_native_singleton("via.render.MeshRenderer")
local function get(n) return tostring(sdk.call_native_func(s, t, "get_" .. n)) end
local before = get("StreamingDistanceThreshold")
sdk.call_native_func(s, t, "set_StreamingDistanceThreshold", STREAM_DISTANCE or 1000.0)
log.info("[streamdist] threshold was " .. before .. ", now " .. get("StreamingDistanceThreshold") .. " (use " .. get("UseStreamingDistanceThreshold") .. ", load lod rate " .. get("StreamingLoadLodRate") .. ")")
