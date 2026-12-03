local scene_manager = sdk.get_native_singleton("via.SceneManager")
local scene = sdk.call_native_func(scene_manager, sdk.find_type_definition("via.SceneManager"), "get_CurrentScene")
local meshes = scene:call("findComponents(System.Type)", sdk.typeof("via.render.Mesh"))
local total, streaming, loaded_all, examples = 0, 0, 0, {}
local n = meshes and meshes:get_size() or 0
for i = 0, n - 1 do
    local m = meshes:get_element(i)
    if m then
        total = total + 1
        local ok, is_streaming = pcall(m.call, m, "get_StreamingMesh")
        if ok and is_streaming then
            streaming = streaming + 1
            local ok2, count = pcall(m.call, m, "get_StreamingMeshLoadedCount")
            if #examples < 6 then
                local go = m:call("get_GameObject")
                table.insert(examples, (go and go:call("get_Name") or "?") .. ":" .. tostring(ok2 and count or "?"))
            end
        end
    end
end
log.info("[meshscan] " .. total .. " meshes, " .. streaming .. " with streamed detail levels; examples (name:loaded count) " .. table.concat(examples, ", "))
