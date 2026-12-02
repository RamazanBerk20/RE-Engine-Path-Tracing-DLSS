local out = {}
local function dump(name)
    local t = sdk.find_type_definition(name)
    if not t then table.insert(out, name .. ": MISSING") return end
    local line = name .. ": "
    for _, f in ipairs(t:get_fields()) do
        if f:is_static() then
            local ok, v = pcall(function() return f:get_data(nil) end)
            line = line .. f:get_name() .. "=" .. tostring(ok and v or "?") .. " "
        end
    end
    table.insert(out, line)
end
local t = sdk.find_type_definition("via.render.ExperimentalRayTrace")
if t then
    local line = "methods: "
    for _, m in ipairs(t:get_methods()) do
        local n = m:get_name()
        if n:sub(1, 4) == "set_" or n:sub(1, 3) == "set" then
            local ptypes = {}
            for _, p in ipairs(m:get_param_types()) do table.insert(ptypes, p:get_name()) end
            line = line .. n .. "(" .. table.concat(ptypes, ",") .. ") "
        end
    end
    table.insert(out, line)
end
for _, e in ipairs({"Raytracing", "Bounce", "Spp", "LightSelection", "RayTracingResolution", "RayTracingSamplingPattern", "RayTracingDenoiserDebugView", "Denoiser", "RayTracingDenoiser"}) do
    dump("via.render.ExperimentalRayTrace." .. e)
end
local f = io.open("ptdump.txt", "w")
f:write(table.concat(out, "\n"))
f:close()
log.info("[ptdump] done " .. #out)
