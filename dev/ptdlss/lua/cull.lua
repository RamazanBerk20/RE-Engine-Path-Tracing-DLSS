local function single(name)
    local t = sdk.find_type_definition(name)
    local ok, s = pcall(sdk.get_native_singleton, name)
    return t, ok and s or nil
end
local line = "[cull] "
for _, item in ipairs({
    {"via.render.MeshRenderer", {"UseGpuOcclusionCulling", "LodBias"}},
    {"via.render.MeshRenderer2", {"EnableGpuInstanceCulling", "EnableGpuSmallObjectCulling"}},
    {"via.render.Renderer", {"OcclusionCullingCut", "SmallObjectCullingEnable", "SmallObjectCullingRatio"}},
}) do
    local t, s = single(item[1])
    for _, p in ipairs(item[2]) do
        local v = "?"
        if t and s then
            if CULL_SET and CULL_SET[p] ~= nil then pcall(sdk.call_native_func, s, t, "set_" .. p, CULL_SET[p]) end
            local ok, r = pcall(sdk.call_native_func, s, t, "get_" .. p)
            v = ok and tostring(r) or "err"
        elseif not s then v = "nosingleton" end
        line = line .. p .. "=" .. v .. " "
    end
end
log.info(line)
