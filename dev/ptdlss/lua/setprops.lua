-- Sets engine singleton properties for a test: PROPS = { {type, property, value}, ... } is put in front of this.
local line = "[setprops] "
for _, p in ipairs(PROPS or {}) do
    local t = sdk.find_type_definition(p[1])
    local ok, s = pcall(sdk.get_native_singleton, p[1])
    if t and ok and s then
        pcall(sdk.call_native_func, s, t, "set_" .. p[2], p[3])
        local ok2, v = pcall(sdk.call_native_func, s, t, "get_" .. p[2])
        line = line .. p[2] .. "=" .. (ok2 and tostring(v) or "?") .. " "
    else
        line = line .. p[2] .. "=unavailable "
    end
end
log.info(line)
