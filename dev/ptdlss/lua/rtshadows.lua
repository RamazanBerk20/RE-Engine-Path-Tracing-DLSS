-- Switches the engine's shadow maps (SHADOW_MAPS) and the camera's ray tracer (GAME_RT) for a cost test; nil leaves
-- one alone. They are put in front of this.
local line = "[rtshadows]"
local renderer = sdk.find_type_definition("via.render.Renderer")
if SHADOW_MAPS ~= nil and renderer then
    pcall(function() renderer:get_method("set_DynamicShadowEnable"):call(nil, SHADOW_MAPS) end)
    line = line .. " shadow maps " .. tostring(renderer:get_method("get_DynamicShadowEnable"):call(nil))
end
local camera = sdk.get_primary_camera()
local object = camera and camera:get_GameObject()
local rt = object and object:call("getComponent(System.Type)", sdk.typeof("via.render.ExperimentalRayTrace"))
if GAME_RT ~= nil and rt then
    rt:call("set_Enabled", GAME_RT)
end
line = line .. " ray tracer " .. (rt and (tostring(rt:call("get_Enabled")) .. " mode " .. tostring(rt:call("get_RaytracingMode"))) or "none")
local config = sdk.call_native_func(sdk.get_native_singleton("via.render.Renderer"), renderer, "get_RenderConfig")
if config then
    line = line .. " rt quality " .. tostring(config:call("get_RayTracingQuality")) .. " roughness " .. tostring(config:call("get_RayTracingSpecularRoughnessThresholdQuality"))
end
local lr = sdk.get_native_singleton("via.render.LightRenderer")
if lr then
    line = line .. " shadow res " .. tostring(sdk.call_native_func(lr, sdk.find_type_definition("via.render.LightRenderer"), "get_ShadowResolution"))
end
log.info(line)
