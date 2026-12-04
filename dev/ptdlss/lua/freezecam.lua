-- Holds the main camera still for measurements: its position and rotation are taken once and written back every
-- frame before rendering, so the player's idle sway no longer moves bright edges across pixels.
-- FREEZE_CAM = false (put in front of this) lets it go again.
if FREEZE_CAM == false then
    CAM_FREEZE_ON = false
    log.info("[freezecam] released")
    return
end
local transform = sdk.get_primary_camera():call("get_GameObject"):call("get_Transform")
CAM_FREEZE_POS = transform:call("get_Position")
CAM_FREEZE_ROT = transform:call("get_Rotation")
CAM_FREEZE_ON = true
if not CAM_FREEZE_HOOKED then
    CAM_FREEZE_HOOKED = true
    re.on_pre_application_entry("BeginRendering", function()
        if not CAM_FREEZE_ON then return end
        local camera = sdk.get_primary_camera()
        if not camera then return end
        local t = camera:call("get_GameObject"):call("get_Transform")
        t:call("set_Position", CAM_FREEZE_POS)
        t:call("set_Rotation", CAM_FREEZE_ROT)
    end)
end
log.info("[freezecam] holding the camera at " .. tostring(CAM_FREEZE_POS.x) .. ", " .. tostring(CAM_FREEZE_POS.y) .. ", " .. tostring(CAM_FREEZE_POS.z))
