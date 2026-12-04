-- Sets properties of the camera's ray tracer (via.render.ExperimentalRayTrace) for a test: ERT_SET = { Name = value }
-- is put in front of this, e.g. ERT_SET = { FilterResult = false }. Logs the values afterwards.
local camera = sdk.get_primary_camera()
local object = camera and camera:get_GameObject()
local rt = object and object:call("getComponent(System.Type)", sdk.typeof("via.render.ExperimentalRayTrace"))
if not rt then log.info("[ertset] no ray tracer") return end
local line = "[ertset]"
for name, value in pairs(ERT_SET or {}) do
    local ok = pcall(function() rt:call("set_" .. name, value) end)
    line = line .. " set " .. name .. (ok and "" or " FAILED")
end
for _, name in ipairs({"FilterResult", "UseNewDenoiser", "AggressiveAccumulateData", "RaytracingMode", "UseAlphaTest", "SpecularSecondaryBounce"}) do
    local ok, v = pcall(function() return rt:call("get_" .. name) end)
    line = line .. " " .. name .. "=" .. (ok and tostring(v) or "?")
end
log.info(line)
