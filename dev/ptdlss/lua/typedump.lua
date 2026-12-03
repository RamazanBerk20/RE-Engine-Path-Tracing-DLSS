-- Dev: for every type in TYPES, its enum values, its setters, and the value of every getter on the main
-- camera's component of that type (when the camera has one). Writes reframework/data/typedump.txt.
local TYPES = {
    "via.render.DepthOfField", "via.render.MotionBlur", "via.render.SoftBloom", "via.render.FFTBloom", "via.render.LensFlare",
    "via.render.FakeLensflare", "via.render.WaveOpticalLensFlare", "via.render.LDRFilmGrain", "via.render.LDRLensDistortion",
    "via.render.ToneMapping", "via.render.ExperimentalRayTrace", "via.render.LDRPostProcess", "via.render.LDRColorCorrect",
    "via.render.FilmGrain", "via.render.LensDistortion", "via.render.Bloom", "via.render.RenderOutput", "via.render.GodRay",
    "via.render.DepthOfField.DepthOfFieldType", "via.render.ExperimentalRayTrace.Raytracing", "via.Camera",
}
local out = {}
local camera = sdk.get_primary_camera()
local object = camera and camera:call("get_GameObject")
table.insert(out, "camera object: " .. tostring(object and object:call("get_Name")))
if object then
    local comps = object:call("get_Components")
    local names = {}
    if comps then for _, c in ipairs(comps:get_elements()) do table.insert(names, c:get_type_definition():get_full_name()) end end
    table.insert(out, "components: " .. table.concat(names, ", "))
end
for _, name in ipairs(TYPES) do
    local t = sdk.find_type_definition(name)
    if not t then
        table.insert(out, "\n== " .. name .. ": MISSING")
    else
        table.insert(out, "\n== " .. name)
        for _, f in ipairs(t:get_fields()) do
            if f:is_static() then
                local ok, v = pcall(function() return f:get_data(nil) end)
                table.insert(out, "  const " .. f:get_name() .. " = " .. tostring(ok and v or "?"))
            end
        end
        local comp = object and object:call("getComponent(System.Type)", sdk.typeof(name))
        table.insert(out, "  on camera: " .. tostring(comp ~= nil))
        for _, m in ipairs(t:get_methods()) do
            local n = m:get_name()
            local ptypes = {}
            for _, p in ipairs(m:get_param_types()) do table.insert(ptypes, p:get_full_name()) end
            local ret = m:get_return_type()
            local line = "  " .. (ret and ret:get_full_name() or "?") .. " " .. n .. "(" .. table.concat(ptypes, ", ") .. ")"
            if comp and #ptypes == 0 and (n:sub(1, 3) == "get" or n:sub(1, 2) == "is") and not m:is_static() then
                local ok, v = pcall(function() return comp:call(n) end)
                if ok and type(v) == "userdata" then
                    local ok2, s = pcall(function() return string.format("(%s, %s, %s)", tostring(v.x), tostring(v.y), tostring(v.z)) end)
                    v = ok2 and s or tostring(v)
                end
                line = line .. " = " .. tostring(ok and v or "?")
            end
            table.insert(out, line)
        end
    end
end
local f = io.open("typedump.txt", "w")
f:write(table.concat(out, "\n"))
f:close()
log.info("[typedump] done " .. #out)
