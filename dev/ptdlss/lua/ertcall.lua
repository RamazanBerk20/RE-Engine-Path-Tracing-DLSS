-- Calls setters of the camera's ray tracer for a test: ERT_CALL = { {"setLightSelection", 1}, {"set_RayTracingResRatio", 1.0} }
-- is put in front of this. Logs what it did.
local camera = sdk.get_primary_camera()
local object = camera and camera:get_GameObject()
local rt = object and object:call("getComponent(System.Type)", sdk.typeof("via.render.ExperimentalRayTrace"))
if not rt then log.info("[ertcall] no ray tracer") return end
local line = "[ertcall]"
for _, c in ipairs(ERT_CALL or {}) do
    local ok = pcall(function() rt:call(c[1], c[2]) end)
    local getter = c[1]:gsub("^set", "get")
    local ok2, v = pcall(function() return rt:call(getter) end)
    line = line .. " " .. c[1] .. (ok and "" or " FAILED") .. " -> " .. (ok2 and tostring(v) or "?")
end
log.info(line)
