local out = {}
local t = sdk.find_type_definition("via.render.RenderConfig")
local rc = sdk.get_native_singleton("via.render.Renderer")
local line = "RenderConfig: "
for _, m in ipairs(t:get_methods()) do
    local n = m:get_name()
    if n:sub(1, 3) == "set" then
        local ptypes = {}
        for _, p in ipairs(m:get_param_types()) do table.insert(ptypes, p:get_full_name()) end
        line = line .. n .. "(" .. table.concat(ptypes, ",") .. ") "
    end
end
table.insert(out, line)
local function dump(name)
    local e = sdk.find_type_definition(name)
    if not e then return end
    local l = name .. ": "
    for _, f in ipairs(e:get_fields()) do
        if f:is_static() then
            local ok, v = pcall(function() return f:get_data(nil) end)
            l = l .. f:get_name() .. "=" .. tostring(ok and v or "?") .. " "
        end
    end
    table.insert(out, l)
end
for _, e in ipairs({"RenderingMethod", "AntiAliasingType", "LensDistortionSetting", "FramerateType", "UpscaleType", "RenderingMode", "InterlaceType", "TransparentBufferQuality"}) do dump("via.render.RenderConfig." .. e) end
local cam = sdk.get_primary_camera()
if cam then
    local go = cam:call("get_GameObject")
    local comps = go:call("get_Components")
    local l = "camera components: "
    for i = 0, comps:get_size() - 1 do
        local c = comps:get_element(i)
        if c then l = l .. c:get_type_definition():get_full_name() .. " " end
    end
    table.insert(out, l)
end
local f = io.open("rcdump.txt", "w")
f:write(table.concat(out, "\n"))
f:close()
