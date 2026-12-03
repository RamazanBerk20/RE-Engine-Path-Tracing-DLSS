local sm_t = sdk.find_type_definition("via.render.StreamingManager")
local sm = sdk.get_native_singleton("via.render.StreamingManager")
local r_t = sdk.find_type_definition("via.render.Renderer")
local r = sdk.get_native_singleton("via.render.Renderer")
local function s(n) local ok, v = pcall(sdk.call_native_func, sm, sm_t, n); return ok and tostring(v) or "?" end
local function rr(n) local ok, v = pcall(sdk.call_native_func, r, r_t, n); return ok and tostring(v) or "?" end
local names = {}
for _, m in ipairs(sm_t:get_methods()) do local n = m:get_name(); if n:sub(1,4) == "get_" then table.insert(names, n) end end
local line = "[stream] "
for _, n in ipairs(names) do line = line .. n:sub(5) .. "=" .. s(n) .. " " end
line = line .. "| device vram " .. rr("get_VramSize64") .. " used " .. rr("get_UsedVramSize64")
log.info(line)
