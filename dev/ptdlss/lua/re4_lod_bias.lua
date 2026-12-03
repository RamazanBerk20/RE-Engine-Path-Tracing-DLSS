-- Test setup for re4_walk.sh: models switch to their detailed versions from further away.
local t = sdk.find_type_definition("via.render.MeshRenderer")
local s = sdk.get_native_singleton("via.render.MeshRenderer")
sdk.call_native_func(s, t, "set_LodBias", -4)
log.info("[walk_setup] LodBias " .. tostring(sdk.call_native_func(s, t, "get_LodBias")))
