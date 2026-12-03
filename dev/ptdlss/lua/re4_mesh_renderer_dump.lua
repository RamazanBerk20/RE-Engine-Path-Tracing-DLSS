local out = {}
for _, name in ipairs({"via.render.MPMR", "via.render.MeshRenderer2", "via.render.MPMRSetting", "via.render.MeshRenderer"}) do
    local t = sdk.find_type_definition(name)
    if t then
        local ok, s = pcall(sdk.get_native_singleton, name)
        local line = name .. " (singleton " .. tostring(ok and s ~= nil) .. "): "
        for _, m in ipairs(t:get_methods()) do
            local n = m:get_name()
            if n:sub(1, 4) == "get_" and m:get_num_params() == 0 then
                local v = ""
                if ok and s then
                    local ok2, r = pcall(sdk.call_native_func, s, t, n)
                    if ok2 and (type(r) == "number" or type(r) == "boolean") then v = "=" .. tostring(r) end
                end
                line = line .. n:sub(5) .. v .. " "
            end
        end
        table.insert(out, line)
    else
        table.insert(out, name .. ": no such type")
    end
end
local f = io.open("mpmr.txt", "w")
f:write(table.concat(out, "\n"))
f:close()
log.info("[mpmr] done")
