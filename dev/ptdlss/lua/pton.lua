local cam = sdk.get_primary_camera()
local go = cam:call("get_GameObject")
local rt_type = sdk.typeof("via.render.ExperimentalRayTrace")
local rt = go:call("getComponent(System.Type)", rt_type)
log.info("[pton] camera object " .. go:call("get_Name") .. " rt " .. tostring(rt))
if not rt then
    rt = go:call("createComponent(System.Type)", rt_type)
    log.info("[pton] created " .. tostring(rt))
end
if rt then
    log.info("[pton] enabled " .. tostring(rt:call("get_Enabled")) .. " mode " .. tostring(rt:call("get_RaytracingMode")))
    rt:call("set_Enabled", true)
    rt:call("set_RaytracingMode", PT_MODE or 2)
    rt:call("setBounce", 1)
    rt:call("setSpp", 0)
    log.info("[pton] now mode " .. tostring(rt:call("get_RaytracingMode")))
end
