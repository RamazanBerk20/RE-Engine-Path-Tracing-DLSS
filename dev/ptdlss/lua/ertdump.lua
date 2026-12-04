-- Logs every property of the camera's ray tracer (via.render.ExperimentalRayTrace) with its value, and the members
-- of its enums, as "[ertdump]" lines.
local camera = sdk.get_primary_camera()
local object = camera and camera:get_GameObject()
local t = sdk.find_type_definition("via.render.ExperimentalRayTrace")
local rt = object and t and object:call("getComponent(System.Type)", sdk.typeof("via.render.ExperimentalRayTrace"))
if not rt then log.info("[ertdump] no ray tracer") return end
local line = "[ertdump] values:"
for _, m in ipairs(t:get_methods()) do
    local n = m:get_name()
    if n:sub(1, 4) == "get_" and m:get_num_params() == 0 then
        local ok, v = pcall(function() return m:call(rt) end)
        line = line .. " " .. n:sub(5) .. "=" .. (ok and tostring(v) or "?")
    end
end
log.info(line)
for _, e in ipairs({"LightSelection", "RayTracingSamplingPattern", "Raytracing", "Bounce", "Spp", "RayTracingResolution", "RayTracingDenoiserDebugView", "GuideMapResolution", "RayTracingFeature"}) do
    local et = sdk.find_type_definition("via.render.ExperimentalRayTrace." .. e)
    if et then
        local members = {}
        for _, f in ipairs(et:get_fields()) do
            if f:is_static() then
                local ok, v = pcall(function() return f:get_data(nil) end)
                table.insert(members, f:get_name() .. "=" .. tostring(ok and v or "?"))
            end
        end
        log.info("[ertdump] " .. e .. ": " .. table.concat(members, " "))
    end
end
