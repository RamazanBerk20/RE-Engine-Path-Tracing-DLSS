-- Test setup for re4_walk.sh: every GPU culling stage off.
local function set(type_name, property, value)
    local t = sdk.find_type_definition(type_name)
    local s = sdk.get_native_singleton(type_name)
    if t and s then sdk.call_native_func(s, t, "set_" .. property, value) end
end
set("via.render.MeshRenderer", "UseGpuOcclusionCulling", false)
set("via.render.MeshRenderer2", "EnableGpuInstanceCulling", false)
set("via.render.MeshRenderer2", "EnableGpuSmallObjectCulling", false)
set("via.render.Renderer", "OcclusionCullingCut", false)
set("via.render.Renderer", "SmallObjectCullingEnable", false)
log.info("[walk_setup] GPU culling off")
