-- Calls methods on components of the main camera for a test: SETS = { {type, method, value}, ... } is put in
-- front of this. A nil value just reads the method.
local camera = sdk.get_primary_camera()
local object = camera and camera:call("get_GameObject")
local line = "[camset] " .. tostring(object and object:call("get_Name")) .. ": "
for _, s in ipairs(SETS or {}) do
    local comp = object and object:call("getComponent(System.Type)", sdk.typeof(s[1]))
    if comp then
        local ok, v
        if s[3] == nil then ok, v = pcall(comp.call, comp, s[2]) else ok, v = pcall(comp.call, comp, s[2], s[3]) end
        line = line .. s[2] .. "=" .. (ok and tostring(v) or "error") .. " "
    else
        line = line .. s[1] .. " missing "
    end
end
log.info(line)
