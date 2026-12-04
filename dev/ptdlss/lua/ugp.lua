-- Sets user global shader parameter slot UGP_SLOT (default 31) to (UGP_X, UGP_Y, UGP_Z, UGP_W), missing ones 0, and
-- logs it back; they are put in front of this. The patched path tracing shaders read their switches there.
local t = sdk.find_type_definition("via.render.Renderer")
local r = sdk.get_native_singleton("via.render.Renderer")
local slot = UGP_SLOT or 31
sdk.call_native_func(r, t, "setUserGlobalParamSlot(System.Int32, via.Float4)", slot, Vector4f.new(UGP_X or 0, UGP_Y or 0, UGP_Z or 0, UGP_W or 0))
local v = sdk.call_native_func(r, t, "getUserGlobalParamSlot(System.Int32)", slot)
log.info(string.format("[ugp] slot %d = (%g, %g, %g, %g)", slot, v.x, v.y, v.z, v.w))
