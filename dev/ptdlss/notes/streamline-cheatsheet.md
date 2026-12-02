# Streamline SDK 2.14.16 - D3D12 injected-mod cheat-sheet

SDK version: `sl_version.h:24-26`. Target: injected DLL, D3D12, Wine/Proton, /MT, features DLSS SR + RR + FG (2x-6x, dynamic) + Reflex.

**Citation key**
- Docs `docs/ProgrammingGuide<X>.md` are cited as `<X>.md:line`: `ProgrammingGuide.md`, `ManualHooking.md`, `DLSS.md`, `DLSS_RR.md`, `DLSS_G.md`, `Reflex.md`, `PCL.md`. Headers are cited by full name (`include/`). `CL:n` = `changelog.txt`. `APIChanges.md` = `docs/APIChangesAndImprovements.md`. `JSON.md` = `docs/Debugging - JSON Configs (Plugin Configs).md`.
- `src:` = `source/plugins/...` (outside your read list; used ONLY where docs/headers are silent about per-feature hooks). `bin:` = checked with `strings` on shipped binaries.
- `[DOC!=HDR]` = doc and header disagree; header trusted. `NOT FOUND in SDK` = not in docs/headers read. `(inference)` = my deduction, not an SDK statement.
- Include order: `sl.h` first. `sl_dlss.h` / `sl_dlss_d.h` do not include `sl.h` themselves (`sl_dlss.h:23-31`); `sl_reflex.h` only pulls `sl_pcl.h` (`sl_reflex.h:25`). `sl_helpers.h` also pulls `sl_nis.h` (`sl_helpers.h:35`).

---------------------------------------------------------------------------
## 1. Init and shutdown

### 1.1 Linking / loading (matters for an injected /MT DLL)
| Fact | Source |
|---|---|
| Statically linking `sl.interposer.lib` is "preferred and easiest"; with dynamic loading the `sl_$feature.h` inline helpers cannot be used because `slGetFeatureFunction` is missing at link time | `ManualHooking.md:22` |
| `lib/x64/sl.interposer.lib` is an IMPORT lib (`__imp_sl*`, targets `sl.interposer.dll`) => load-time dependency, no chance to verify the DLL before it loads | bin: `lib/x64/sl.interposer.lib` |
| Exports verified in shipped interposer: `slInit slShutdown slIsFeatureSupported slIsFeatureLoaded slSetFeatureLoaded slSetTag slSetTagForFrame slSetConstants slGetFeatureRequirements slGetFeatureVersion slAllocateResources slFreeResources slEvaluateFeature slUpgradeInterface slGetNativeInterface slGetFeatureFunction slGetNewFrameToken slSetD3DDevice slSetVulkanInfo`, plus `D3D12CreateDevice CreateDXGIFactory{,1,2} DXGIGetDebugInterface1` | bin: `bin/x64/sl.interposer.dll` |
| Dynamic alternative: `LoadLibraryW(full path)` + `GetProcAddress` for the exports above; write own thin wrappers for feature funcs via `slGetFeatureFunction(feature,"slDLSSSetOptions",fn)` using the `PFun_*` typedefs. `slGetFeatureFunction` must be called AFTER `slSetD3DDevice` | `sl_core_api.h:300`, `sl.h:38`, `sl_dlss.h:151-173` |
| `/MT` safety: API passes only SL POD structs by pointer/reference; cross-DLL array uses `IAllocator` "so memory is freed by the same runtime"; alloc callback returns `Resource` by value. No `std::` type crosses the ABI (inference). SDK never mentions /MT | `sl_core_types.h:720-723,486-487` |
| Interposer prebuilt DLL verifies plugins itself; self-built/dev DLLs are unsigned | `ProgrammingGuide.md:104,107` |

### 1.2 `slInit`
`SL_API sl::Result slInit(const sl::Preferences& pref, uint64_t sdkVersion = sl::kSDKVersion)` `sl_core_api.h:83`. SL keeps a copy of `pref` (`ProgrammingGuide.md:397`). NOT thread safe (`sl_core_api.h:82`).
- Must NOT be called from `DllMain` (deadlock) `ProgrammingGuide.md:139` -> from an injected DLL start a thread / use first-hook time (inference).
- Plain mode: before any D3D/DXGI call `ProgrammingGuide.md:406`. Manual hooking: before any hooked call (e.g. swapchain creation) can trigger; the D3D device may be created before OR after slInit `ManualHooking.md:92,110`.
- After `slInit` features are loaded but NOT initialised: `slSet*/slEvaluate` cannot be used until the device is given `ProgrammingGuide.md:117-119`. Features can still fail to init after device creation even if "supported" `ProgrammingGuide.md:131-134`.
- Only features listed in `featuresToLoad` load; empty = nothing loads `ProgrammingGuide.md:231`. `sl.common` always; PCL loaded by default, need not be requested `PCL.md:25` (header still lets you list it). Feature ids: `kFeatureDLSS=0` `sl_core_types.h:224`, `kFeatureReflex=3` :233, `kFeaturePCL=4` :236, `kFeatureDLSS_G=1000` :244, `kFeatureDLSS_RR=1001` :247.

### 1.3 `sl::Preferences` (header, v1) `sl_core_types.h:560-599`
| Field | Type / default | Notes |
|---|---|---|
| `showConsole` | `bool` false | dev builds only useful `:562` |
| `logLevel` | `LogLevel` `eDefault` | `LogLevel{eOff,eDefault,eVerbose,eCount}` `:267-277` |
| `pathsToPlugins` / `numPathsToPlugins` | `const wchar_t**` / `uint32_t` | ABSOLUTE paths, first = highest priority `:565`; plugins loaded from first path where found `ProgrammingGuide.md:242` |
| `pathToLogsAndData` | `const wchar_t*` null | null = no file logging `:571` |
| `allocateCallback` / `releaseCallback` | `PFun_ResourceAllocateCallback*` / `PFun_ResourceReleaseCallback*` | host takes over SL resource alloc; textures need SRV+UAV flags `:484-487` |
| `logMessageCallback` | `PFun_LogMessageCallback*` = `void(LogType,const char*)` `:506` | `LogType{eInfo,eWarn,eError,eCount}` `:490-499`; warn/error always shown `:492-495`; if set, SL stops using `OutputDebugString` `ProgrammingGuide.md:285` |
| `flags` | `PreferenceFlags` | default = `eDisableCLStateTracking \| eAllowOTA \| eLoadDownloadedPlugins` `:580`. NB `eUseFrameBasedResourceTagging` and `eUseManualHooking` are NOT in default |
| `featuresToLoad` / `numFeaturesToLoad` | `const Feature*` / `uint32_t` | "Required" `:581-584` |
| `applicationId` | `uint32_t` 0 | "Id provided by NVIDIA, if not specified then engine type and version are required" `:585` |
| `engine` | `EngineType` `eCustom` | `EngineType{eCustom,eUnreal,eUnity,eCount}` `sl_appidentity.h:12-18`. [DOC!=HDR] DLSS/RR/FG/PCL docs write `pref.engineType` `DLSS.md:29` |
| `engineVersion` | `const char*` | optional `:589` |
| `projectId` | `const char*` GUID string e.g. `a0f57b54-1daf-4934-90ae-c4035c19df04` | `:591` |
| `renderAPI` | `RenderAPI` `eD3D12` | `RenderAPI{eD3D11,eD3D12,eVulkan,eCount}` `sl_device_wrappers.h:12-18` |

`PreferenceFlags` is an `enum class : uint64_t` `sl_core_types.h:520` (docs show a plain enum with typo `egDisableDebugText` `ProgrammingGuide.md:154`; `PreferenceFlag::` singular `ManualHooking.md:101` -> use `PreferenceFlags::`). Operators from `SL_ENUM_OPERATORS_64`: `a & b` returns **bool** `:555`, `sl_consts.h:30-56`.

| Flag | Bit | Meaning | Source |
|---|---|---|---|
| `eDisableCLStateTracking` | 1<<0 | default; host restores CL state after each `slEvaluateFeature` | `sl_core_types.h:523` |
| `eDisableDebugText` | 1<<1 | no on-screen debug text in dev builds | `:525` |
| `eUseManualHooking` | 1<<2 | REQUIRED for manual hooking | `:527` |
| `eAllowOTA` | 1<<3 | SL/NGX over-the-air updates (default ON) | `:532` |
| `eBypassOSVersionCheck` | 1<<4 | skip OS check; "highly discouraged" | `:538`, `APIChanges.md:24-27` |
| `eUseDXGIFactoryProxy` | 1<<5 | SL makes a factory proxy instead of patching the factory v-table; helps with injected 3rd-party overlays | `:542` |
| `eLoadDownloadedPlugins` | 1<<6 | load OTA-downloaded plugins (with `eAllowOTA`) | `:545` |
| `eUseFrameBasedResourceTagging` | 1<<7 | REQUIRED to use `slSetTagForFrame` / frame-based `slEvaluateFeature` | `:549`, `sl_core_api.h:136,242` |
| `eAll` | - | all of the above | `:552` |
[DOC!=HDR] `ProgrammingGuide.md:147-175` enum lacks `eUseFrameBasedResourceTagging`; text at `:753` says it must be set.

**Flags that matter for you**
- Manual hooking: `eUseManualHooking`, `eUseFrameBasedResourceTagging`, keep `eDisableCLStateTracking`. Possibly `eUseDXGIFactoryProxy` if your own/other injected hooks fight SL's v-table patching (inference).
- Plugins from a custom folder: `pathsToPlugins` (absolute, `numPathsToPlugins`). Dev-only JSON `"pathToPlugins"` overrides everything and `sl.interposer.dll` itself must still be found by the host `JSON.md:76-78`.
- Deterministic offline shipping: clear `eAllowOTA`/`eLoadDownloadedPlugins` (default is ON; interposer only uses OTA cache when ALL requested plugins have newer versions `CL:253`). `eLoadDownloadedPlugins` only gates *Optional* OTA `CL:314-316` (inference: so assigning `pref.flags = ...` explicitly is safer than `|=`).

**Identity**: DLSS docs say `applicationId` "Provided by NVDA, required if using NGX components" `DLSS.md:28`; header says appId OR engine+version; interposer accepts `projectId` instead of appId `CL:346-348`; FG checklist "correct application ID or engine type" `DLSS_G.md:943`. Whether `projectId`+`eCustom` is sufficient for NGX DLSS on retail drivers: NOT FOUND in SDK.

### 1.4 Logging / errors
- Every API returns `sl::Result`; macros `SL_FAILED(r,f)`, `SL_SUCCEEDED(r,f)`, `SL_CHECK` `sl_result.h:25-27`; string helper `getResultAsStr` `sl_helpers.h:81`.
- Errors can be ASYNC (triggered later by DXGI/D3D calls); only `logMessageCallback` sees them `ProgrammingGuide.md:410`. Put a breakpoint/log on `LogType::eError`/`eWarn`.
- Dev JSON (`sl.interposer.json` next to exe or in CWD at `slInit`; `showConsole`,`logLevel`,`logPath`; NGX via `sl.common.json logLevelNGX`) is dev builds ONLY `JSON.md:3,10-12,80-106`.
- Crash in SL code -> minidump in `ProgramData/NVIDIA/Streamline/$exe_name/$unique_id` `ProgrammingGuide.md:1552`.

### 1.5 Shutdown
`slShutdown()` `sl_core_api.h:92` (not thread safe). Call BEFORE destroying DXGI/D3D instances/devices `ManualHooking.md:112`. Early shutdown disables running features; host must fall back `ProgrammingGuide.md:1412-1414`.

### 1.6 Support / requirements
- `slIsFeatureSupported(Feature, const AdapterInfo&)` `sl_core_api.h:106`; `AdapterInfo{uint8_t* deviceLUID; uint32_t deviceLUIDSizeInBytes; void* vkPhysicalDevice}` `sl_core_types.h:709-718`. Pass `DXGI_ADAPTER_DESC::AdapterLuid`, size `sizeof(LUID)` `DLSS.md:77-80`. Empty AdapterInfo = OS/driver-level check only `sl_core_api.h:102-103`. NOT thread safe.
- After device creation the supported set can only shrink `ProgrammingGuide.md:134`.
- `slGetFeatureRequirements(Feature, FeatureRequirements&)` `sl_core_api.h:197` -> error if feature not requested/failed to load `ProgrammingGuide.md:459`. `FeatureRequirements` (v2) fields `sl_core_types.h:645-692`: `flags`(`FeatureRequirementFlags`), `maxNumCPUThreads`, `maxNumViewports`, `numRequiredTags`, `requiredTags` (`const BufferType*`), `osVersionDetected/Required`, `driverVersionDetected/Required` (`sl::Version{major,minor,build}` `sl_version.h:36-97`), `vkNum*`/`vk*` fields (Vulkan only). [DOC!=HDR] `ManualHooking.md:448-457` uses `reqs.numGraphicsQueuesRequired`, `reqs.instanceExtensions`...; header names are `vkNumGraphicsQueuesRequired`, `vkInstanceExtensions`...
- `FeatureRequirementFlags{eD3D11Supported=1,eD3D12Supported=2,eVulkanSupported=4,eVSyncOffRequired=8,eHardwareSchedulingRequired=16}` `sl_core_types.h:625-638`. `requiredTags` = authoritative per-feature required tag list `ProgrammingGuide.md:1029`.
- `slGetFeatureVersion(Feature, FeatureVersion{versionSL,versionNGX}&)` thread safe `sl_core_api.h:208-209`, `sl_core_types.h:697-704`.
- Result codes (all of them) `sl_result.h:32-75`: `eOk eErrorIO eErrorDriverOutOfDate eErrorOSOutOfDate eErrorOSDisabledHWS eErrorDeviceNotCreated eErrorNoSupportedAdapterFound eErrorAdapterNotSupported eErrorNoPlugins eErrorVulkanAPI eErrorDXGIAPI eErrorD3DAPI eErrorNRDAPI eErrorNVAPI eErrorReflexAPI eErrorNGXFailed eErrorJSONParsing eErrorMissingProxy eErrorMissingResourceState eErrorInvalidIntegration eErrorMissingInputParameter eErrorNotInitialized eErrorComputeFailed eErrorInitNotCalled eErrorExceptionHandler eErrorInvalidParameter eErrorMissingConstants eErrorDuplicatedConstants eErrorMissingOrInvalidAPI eErrorCommonConstantsMissing eErrorUnsupportedInterface eErrorFeatureMissing eErrorFeatureNotSupported eErrorFeatureMissingHooks eErrorFeatureFailedToLoad eErrorFeatureWrongPriority eErrorFeatureMissingDependency eErrorFeatureManagerInvalidState eErrorInvalidState eWarnOutOfVRAM`.
- "Why not supported" documented mapping: `eErrorOSOutOfDate` (update OS), `eErrorDriverOutOfDate`, `eErrorNoSupportedAdapterFound`, `eErrorAdapterNotSupported` (older/non-NVIDIA GPU) `ProgrammingGuide.md:522-526,556-560`; `eErrorOSDisabledHWS` for DLSS-G when HW GPU scheduling is off `CL:258-260`; since 2.11 `slIsFeatureSupported` gives detailed errors instead of always `eErrorFeatureMissing` `CL:181-182`. Full code->cause mapping: NOT FOUND in SDK. `CL:61` mentions `sl::Result::eVSyncOffRequired` - no such enumerator exists (`sl_result.h:32-75`); the flag is `FeatureRequirementFlags::eVSyncOffRequired`.
- Wine/Proton: NOT FOUND in SDK (zero mentions). Things SL reads that Wine must provide (inference from SDK text): OS version from `kernel32.dll` product description `APIChanges.md:26` (bypass: `eBypassOSVersionCheck`), HW GPU scheduling state (NO bypass flag exists), registry (`HKLM\SOFTWARE\NVIDIA Corporation\Global\NGXCore` `DLSS_G.md:1048`; stale-key bug `CL:262-264`), NVAPI (`eErrorNVAPI`, Reflex `Reflex.md:220`).

---------------------------------------------------------------------------
## 2. Manual hooking

### 2.1 API
| Call | Use | Source |
|---|---|---|
| `slUpgradeInterface(void** base)` | replace native `IDXGIFactory*`/`ID3D12Device*`(/swapchain) by SL proxy IN PLACE. Call IMMEDIATELY after creation, before any method is invoked. "ONLY for 3rd-party SDKs bypassing SL or manual hooking" | `sl_core_api.h:271-275`, `ProgrammingGuide.md:1495` |
| `slGetNativeInterface(void* proxy, void** base)` | proxy -> native; use native for all non-hooked calls and for NVAPI/3rd-party | `sl_core_api.h:281-289`, `ManualHooking.md:233-241` |
| `slSetD3DDevice(void* d3dDevice)` | pass the NATIVE device (`ManualHooking.md:419`) right after creation; NOT thread safe | `sl_core_api.h:325-326` |
| `QueryInterface({ADEC44E2-61F0-45C3-AD9F-1B37379284FF})` on any object | returns native interface (AddRef'd) if object is an SL proxy, else null; use to detect proxies | `ProgrammingGuide.md:1508-1527` |
| `forceProxies:true` (dev JSON) | makes `slGetNativeInterface` always return proxies | `JSON.md:43-54` |

### 2.2 Hook list (header) `sl_hooks.h:46-79`
D3D-relevant: `eIDXGIFactory_CreateSwapChain`, `eIDXGIFactory_CreateSwapChainForHwnd`, `eIDXGIFactory_CreateSwapChainForCoreWindow`; `eIDXGISwapChain_Present`, `_Present1`, `_GetBuffer`, `_GetDesc`, `_ResizeBuffers`, `_ResizeBuffers1`, `_GetCurrentBackBufferIndex`, `_SetFullscreenState` (`_Destroyed` = internal, ignore `:62-63`); `eID3D12Device_CreateCommandQueue`. (Vulkan `eVulkan_*` ignore.) All marked "Mandatory".
[DOC!=HDR] `ManualHooking.md:43-76,247-256` lists no `eIDXGISwapChain_GetDesc`; header has it `sl_hooks.h:57`. NOT intercepted (call native): e.g. `GetFullscreenDesc` `ManualHooking.md:258-264`. No command-list / `ExecuteCommandLists` hook exists.

### 2.3 Which objects are proxies vs native, per feature
Rule from docs: use NATIVE interfaces everywhere EXCEPT the APIs in `sl_hooks.h` `ManualHooking.md:233-234`. In manual mode the host no longer uses SL proxies for command lists `ManualHooking.md:539-540` => pass NATIVE `ID3D12GraphicsCommandList*` (cast to `sl::CommandBuffer*`, which is `void`, `sl_core_types.h:50`). Docs do NOT give a per-feature proxy table: **per-feature table NOT FOUND in docs/headers**; the table below uses the plugin hook manifests (`src:`) which are authoritative about what each plugin intercepts.

| Feature | Needs SL proxy objects? | Evidence |
|---|---|---|
| DLSS SR (`sl.dlss`) | No D3D/DXGI hooks. Needs `slSetD3DDevice(native)` + `slEvaluateFeature` on native CL | `src: sl.dlss/dlss.json:8-10` (`"hooks":[]`), `DLSS.md:53-59` |
| DLSS-RR (`sl.dlss_d`) | same as SR | `src: sl.dlss_d/dlss_d.json:8-10` |
| Reflex (`sl.reflex`) / PCL (`sl.pcl`) | None on D3D (reflex hooks are Vulkan-only; pcl `hooks:[]`). Needs `slSetD3DDevice(native)` | `src: sl.reflex/reflex.json:12-29`, `sl.pcl/pcl.json:10` |
| `sl.common` (always loaded) | Hooks `IDXGIFactory::CreateSwapChain/ForHwnd/ForCoreWindow` (before), `IDXGISwapChain::ResizeBuffers`, `Present`, `Present1` (before+after) => `presentCommon()` garbage collection/bookkeeping runs from the proxy swapchain Present. In manual hooking you "must ensure `presentCommon()` is called every frame" or memory grows (esp. across resizes); recommended way = `slUpgradeInterface` on the swapchain right after creation | `src: sl.common/common.json:41-89`, `ProgrammingGuide.md:378-386`, `ManualHooking.md:78-88` |
| DLSS-G (`sl.dlss_g`) | YES, all D3D hooks of 2.2: proxy factory (`CreateSwapChain*`), proxy swapchain (`Present`,`Present1`,`GetBuffer`,`GetDesc`,`ResizeBuffers(1)`,`GetCurrentBackBufferIndex`,`SetFullscreenState`), proxy device for `CreateCommandQueue`. SL creates and OWNS the real swapchain; host gets a proxy and renders OFF-SCREEN (no direct access to real back buffers); extra SL graphics queue for async present. `sl.dlss_g` source is not shipped, so hook list is from `sl_hooks.h` only | `DLSS_G.md:8,763,984`, `sl_hooks.h:46-79`; status `eFailGetCurrentBackBufferIndexNotCalled` "D3D integrations must use SwapChain::GetCurrentBackBufferIndex API" `sl_dlss_g.h:137-138` |
| Overall | `APIChanges.md:18`: interposer disabled "unless explicitly requested by at least one supported plugin" - whether SR-only forces proxies: NOT FOUND | - |

Practical (inference): SR/RR/Reflex alone work with only native objects + a proxy swapchain Present for `presentCommon()`; adding FG forces the full proxy set.

### 2.4 What the host must do when it did NOT create the swapchain through SL
Ordered recipe from `ManualHooking.md:170-231`, `DLSS_G.md:1004-1010`, adapted to a hook-injected mod:
1. `slInit` with `eUseManualHooking` (before first hooked call).
2. Hook `D3D12CreateDevice`; after creation: `slSetD3DDevice(nativeDevice)`; `slUpgradeInterface((void**)&dev)` -> `proxyDevice`; create ALL command queues via `proxyDevice->CreateCommandQueue` (hook `eID3D12Device_CreateCommandQueue`) `ManualHooking.md:293-304`.
3. Hook `CreateDXGIFactory*`/`IDXGIFactory::CreateSwapChainForHwnd`: `slUpgradeInterface((void**)&factory)` -> `proxyFactory`; create the swapchain through the proxy factory (D3D12: first arg is the command queue; whether that queue must be the proxy-created one: NOT FOUND, assume yes (inference)). Load FG first (`slSetFeatureLoaded(kFeatureDLSS_G,true)`) so the proxy swapchain is created `DLSS_G.md:195-221`.
4. Return the PROXY swapchain to the game (or route its calls to `Present/Present1/GetBuffer/GetDesc/ResizeBuffers/ResizeBuffers1/GetCurrentBackBufferIndex/SetFullscreenState` to the proxy). Use `slGetNativeInterface(proxySwapchain,&native)` for all other swapchain calls `ManualHooking.md:224-228,246-280`.
5. Only the FIRST swapchain is hooked, others log a warning; upgrade only the main one `ProgrammingGuide.md:1418-1422`. FG: multi-swapchain unsupported `DLSS_G.md:357`.
6. Retrofitting SL onto a swapchain/queue the game ALREADY created (mod attached late): NOT FOUND in SDK; `slUpgradeInterface` requires "IMMEDIATELY after base interface is created" `sl_core_api.h:274`. FG needs SL to create the real swapchain (`DLSS_G.md:763`) => hook must be live before game creates it (inference).
7. A game already using NVAPI Reflex: "Any existing Reflex SDK integration that does not use Streamline cannot be used with DLSS-G" `DLSS_G.md:684`.
8. Third-party overlays must not use SL proxies `ProgrammingGuide.md:1529-1530`, must intercept `CreateSwapChain*` `:1502`.

### 2.5 Sequence cheat (D3D12, manual)
`slInit` -> (device created) `slSetD3DDevice(native)` -> `slUpgradeInterface(device)` / `slUpgradeInterface(factory)` -> `slIsFeatureSupported` per adapter -> `slGetFeatureRequirements` -> (optional `slAllocateResources`) -> per frame: token, constants, options, tags, `slEvaluateFeature`, `proxySwapchain->Present` -> `slShutdown`.

---------------------------------------------------------------------------
## 3. Per-frame common

### 3.1 Frame token
`SL_API sl::Result slGetNewFrameToken(sl::FrameToken*& token, const uint32_t* frameIndex = nullptr)` `sl_core_api.h:316`.
- Thread safe `sl_core_api.h:315`. [DOC!=HDR] `ProgrammingGuide.md:1098` says NOT thread safe.
- Call at start of the simulation of a new frame (same place as `PCLMarker::eSimulationStart`) `ProgrammingGuide.md:1087`. `*token` converts to `uint32_t` frame index `sl_core_types.h:608`. `FrameToken` is SL-owned with protected ctor - never construct/copy `sl_core_types.h:606`.
- Optional own index: pass `&idx` to bypass SL counting if host tracks it reliably `ProgrammingGuide.md:1129`; prev/next tokens via `idx-1` / `idx+1` `ProgrammingGuide.md:1133-1143`.
- SL expects <= 3 frames in flight `sl_core_api.h:313`; hard cap `MAX_FRAMES_IN_FLIGHT = 6` `sl_consts.h:95`.
- The same token + viewport must be used for `slSetConstants`, options, tags, `slEvaluateFeature`, and the PCL present markers `sl_core_api.h:256`, `DLSS.md:226`, `DLSS_G.md:684`.

### 3.2 Viewport
`sl::ViewportHandle{uint32_t}` is just an app-chosen unique integer (ctor from `uint32_t`/`int32_t`; no creation API) `sl_core_types.h:614-621`, `ProgrammingGuide.md:650-655`. Derives `BaseStructure`, so `&viewport` can be an `slEvaluateFeature` input. Use the SAME handle for tags, constants, options and FG (`DLSS_G.md:511`). FG checklist line "Tag buffers with unique id 0" `DLSS_G.md:24` is unexplained (meaning of "0" NOT FOUND; likely viewport 0).

### 3.3 `sl::Constants` (v2) `sl_consts.h:182-258`; `slSetConstants(const Constants&, const FrameToken&, const ViewportHandle&)` thread safe, SL copies `sl_core_api.h:185`
Set EVERY non-optional field every frame, as early in the frame as possible `ProgrammingGuide.md:1149`. Do NOT set constants more than once per frame `DLSS_G.md:952`. Float defaults are `INVALID_FLOAT`, Boolean default `eInvalid` (`sl_consts.h:90,172-177`) i.e. unset = error.

| Field | Type | Meaning / convention | Source |
|---|---|---|---|
| `cameraViewToClip` | `float4x4` | view->clip. NO jitter | `sl_consts.h:188` |
| `clipToCameraView` | `float4x4` | inverse of above | `:190` |
| `clipToLensClip` | `float4x4` | OPTIONAL lens-distortion matrix in clip space | `:192` |
| `clipToPrevClip` | `float4x4` | current clip -> previous clip; `clipToView * viewToViewPrev * viewToClipPrev`; reference code `sl_matrix_helpers.h:154-170,206-214` | `:196` |
| `prevClipToClip` | `float4x4` | inverse of `clipToPrevClip` | `:199` |
| `jitterOffset` | `float2` | "pixel space jitter offset"; matrices must NOT contain jitter. Sign/axis direction and whether it is the pixel offset applied to the projection: NOT FOUND in SDK | `:202` |
| `mvecScale` | `float2` | scale that brings tagged mvec values to [-1,1]; mvec already in [-1,1] -> `{1,1}`; mvec in pixels -> `{1/renderWidth, 1/renderHeight}` | `:204`, `DLSS.md:206-215` |
| `cameraPinholeOffset` | `float2` | OPTIONAL | `:206` |
| `cameraPos` | `float3` | world space | `:208` |
| `cameraUp`,`cameraRight`,`cameraFwd` | `float3` | world space basis; DLSS-G ASCD needs them orthonormal (3x3 with columns right/up/fwd) else scene-change detection is disabled | `:210-214`, `DLSS_G.md:1060-1068` |
| `cameraNear`,`cameraFar` | `float` | view-plane distances | `:217-219` |
| `cameraFOV` | `float` | RADIANS | `:221` |
| `cameraAspectRatio` | `float` | width / height | `:223` |
| `motionVectorsInvalidValue` | `float` | value marking invalid mvec; only needed if `cameraMotionIncluded==eFalse` and SL must compute it | `:226` |
| `depthInverted` | `Boolean` | true = closer pixels have HIGHER depth (reverse-Z) | `:229` |
| `cameraMotionIncluded` | `Boolean` | camera motion already in mvec | `:231` |
| `motionVectors3D` | `Boolean` | 3D mvecs | `:233` |
| `reset` | `Boolean` | previous frame unrelated (cut/teleport) | `:235` |
| `orthographicProjection` | `Boolean` default eFalse | | `:237` |
| `motionVectorsDilated` | `Boolean` default eFalse | | `:239` |
| `motionVectorsJittered` | `Boolean` default eFalse | | `:241` |
| `minRelativeLinearDepthObjectSeparation` | `float` default 40.0 (v2) | min linear-depth gap between objects; `lin = 1/(1-depth)` (not inverted) or `1/depth` (inverted) | `:255` |

- [DOC!=HDR] `ProgrammingGuide.md:1210` and `DLSS_G.md:950` mention `Constants::renderingGameFrames`; it does NOT exist in the header (`sl_consts.h:182-258`). The way to signal non-game frames (menus, loading) is FG `mode=eOff` + null tags `DLSS_G.md:351,954`.
- Matrix layout: row-major storage `sl_consts.h:131-141`; row-vector math (`v * M`, translation in row 3): camera->world rows are right, up, fwd, pos `sl_matrix_helpers.h:185-190`, `matrixMul` = `a*b` row-major `:31-56`, `clipToPrevClip = clipToCameraView * camToPrevCam * camToClipPrev` `:211-213`. Helper builds `up = fwd x right` (implies left-handed-style basis) `:183`. Warning in file: `recalculateCameraMatrices` is "DO NOT USE THIS IN ANYTHING PROPER" `:191`. `sl::transpose()` exists `sl_helpers.h:62`. Column-major hosts (typical D3D HLSL `mul(M,v)`) must transpose. Depth range / clip-space Z convention (0..1 vs -1..1) NOT FOUND in SDK. Motion-vector sign (prev->cur or cur->prev) NOT FOUND in SDK.
- Common issues list: matrices row-major, no jitter, correct multiplication order, mvec scale, jitter in pixels `ProgrammingGuide.md:1459-1461`.

---------------------------------------------------------------------------
## 4. Resource tagging

### 4.1 Structures
`sl::Resource` (v1) `sl_core_types.h:331-389`; ctor `Resource(ResourceType, void* native, void* mem, void* view, uint32_t state = UINT_MAX)` `:338` (D3D12: pass `nullptr,nullptr`).
| Field | Notes |
|---|---|
| `type` | `ResourceType{eTex2d,eBuffer,eCommandQueue,eCommandBuffer,eCommandPool,eFence,eSwapchain,eHostFence,eUnknown,eCount}` `:280-293` (docs write `Tex2d` `ManualHooking.md:514`; header `eTex2d`) |
| `native` | `ID3D12Resource*` `:350` |
| `memory`,`view` | Vulkan only `:352-354` |
| `state` | `D3D12_RESOURCE_STATES` as `uint32_t`. "MANDATORY and needs to be correct when tagged resources are actually used" `:355-358`. Default `UINT_MAX` = unknown. D3D11 uses 0 only `ProgrammingGuide.md:935` |
| `width,height,nativeFormat,mipLevels,arrayLayers,gpuVirtualAddress,flags,usage` | mandatory only for Vulkan `:336,360-375`. NB `flags` has no default initialiser `:373` -> value-init the struct |
| `internalFlags`,`reserved` | "do not modify" `:376-386` |
[DOC!=HDR] doc samples use 6-arg ctor `{Tex2d,res,nullptr,nullptr,state,nullptr}` `ManualHooking.md:514` and put state in `view` slot `DLSS_G.md:304`; no such ctor. Header = `(type,native,mem,view,state)`.

`sl::ResourceTag` (v1) `:412-429`: ctor `ResourceTag(Resource* r, BufferType t, ResourceLifecycle l, const Extent* e = nullptr)`; fields `resource`, `type`, `lifecycle`, `extent`. `next` chain may carry `PrecisionInfo{conversionFormula(eNoTransform|eLinearTransform), bias, scale}` `:437-475` (needed for `kBufferTypeBidirectionalDistortionField` `ProgrammingGuide.md:1064-1083`). Chain extensions must follow their tag immediately `ProgrammingGuide.md:1036`.
`Extent{top,left,width,height}` (note field ORDER top,left,width,height) `sl_consts.h:143-149`; all-zero/null = whole resource `sl_core_types.h:425`. Use for sub-allocated resources and for dynamic resolution (give per-tag extent) `ProgrammingGuide.md:1039-1062`, `DLSS.md:155`. Doc sample `{128,128,512,512}` = top,left,width,height `DLSS_G.md:314`.

### 4.2 Lifecycle `ResourceLifecycle` `sl_core_types.h:397-405`
| Value | Meaning | When |
|---|---|---|
| `eOnlyValidNow` | content may change/die right after the call; SL copies ONLY if an active feature needs it later; needs valid cmd list | wasteful on VRAM, use only if really needed `:393`, `ProgrammingGuide.md:967,983` |
| `eValidUntilPresent` | untouched from tagging until frame is presented; SL holds a reference until a NULL tag is set; no cmd list needed | default choice, especially FG `:395-396`, `DLSS_G.md:278,288` |
| `eValidUntilEvaluate` | untouched until `slEvaluateFeature` returned | |
FG advice: first tag everything `eValidUntilPresent`, only downgrade inputs whose content is wrong at Present `DLSS_G.md:278-279`.
Release a held tag: `ResourceTag{nullptr, type, eValidUntilPresent}` via `slSetTagForFrame` (no cmd list) `ProgrammingGuide.md:1017-1024`.

### 4.3 States
Host must pass the actual D3D12 state: for volatile (`eOnlyValidNow`) = state on the CL given to `slSetTagForFrame`; for immutable (`eValidUntilPresent`) = state at the time SL uses it (during `Present` for FG); for different states at evaluate vs present tag twice (local tag in `slEvaluateFeature` + global tag) `ProgrammingGuide.md:892-897,985-1015`, `DLSS_G.md:295-296`. SL transitions internally and leaves resources in the state they had `ProgrammingGuide.md:1027`; no manual transition needed `DLSS.md:155`. Wrong state => D3D validation errors/bugs `ManualHooking.md:534-535`. Exact states per buffer: NOT FOUND in SDK.
Output/UAV flags needed on tagged resources: NOT FOUND in SDK (only for SL-allocated textures: SRV+UAV `sl_core_types.h:484-485`).

### 4.4 `slSetTag` vs `slSetTagForFrame` (current = `slSetTagForFrame`)
- `slSetTagForFrame(const FrameToken&, const ViewportHandle&, const ResourceTag*, uint32_t, CommandBuffer*)` thread safe, needs device, needs `eUseFrameBasedResourceTagging` `sl_core_api.h:136-152`.
- `slSetTag(viewport, tags, n, cmd)` is `[[deprecated]]`, cannot be mixed with the frame API `sl_core_api.h:169-173`, `ProgrammingGuide.md:753`, `CL:420-425`.
- `cmdBuffer` may be null only if ALL tags are null or `eValidUntilPresent` `sl_core_api.h:145`. GPU work producing a tagged buffer must already be recorded in that CL or in one guaranteed to execute BEFORE it `sl_core_api.h:148-149`.
- Local tags: pass `ResourceTag*` in the `inputs[]` of `slEvaluateFeature`; they don't touch global tags `sl_core_api.h:258-259`, `ProgrammingGuide.md:938-965`.
- When validity can't be guaranteed (loading, paused, menus, video) set all tags null `DLSS_G.md:351`.

### 4.5 Buffer-type constants (values from `sl_core_types.h`; `kBufferTypeMvec` used by docs does NOT exist -> `kBufferTypeMotionVectors`)
| Const | Val | Line | Used by |
|---|---|---|---|
| `kBufferTypeDepth` | 0 | :66 | SR req, RR (alt to LinearDepth), FG req. Must be usable with `clipToPrevClip` |
| `kBufferTypeMotionVectors` | 1 | :68 | SR, RR, FG: dense (camera + object) |
| `kBufferTypeHUDLessColor` | 2 | :70 | FG: scene before UI, same colorspace/post-fx as back buffer |
| `kBufferTypeScalingInputColor` | 3 | :72 | SR/RR input (jittered, render res); RR: noisy RT color |
| `kBufferTypeScalingOutputColor` | 4 | :74 | SR/RR output (final res) (RR doc typo `KBufferType...` `DLSS_RR.md:288`) |
| `kBufferTypeNormals` | 5 | :76 | RR |
| `kBufferTypeRoughness` | 6 | :78 | RR |
| `kBufferTypeAlbedo` | 7 | :80 | RR diffuse albedo |
| `kBufferTypeSpecularAlbedo` | 8 | :82 | RR |
| `kBufferTypeSpecularMotionVectors` | 10 | :86 | RR |
| `kBufferTypeExposure` | 13 | :92 | SR optional 1x1 |
| `kBufferTypeNormalRoughness` | 14 | :94 | RR (roughness in A) |
| `kBufferTypeUIColorAndAlpha` | 23 | :113 | FG; alpha needs precision, no R10G10B10A2 |
| `kBufferTypeReactiveMaskHint` | 36 | :139 | header: optional hint (no SR doc coverage) |
| `kBufferTypeColorBeforeTransparency` | 40 | :147 | RR optional |
| `kBufferTypeSpecularHitDistance` | 42 | :151 | RR alt to specular mvec |
| `kBufferTypeLinearDepth` | 49 | :165 | RR: "Required either this or kBufferTypeDepth" |
| `kBufferTypeBidirectionalDistortionField` | 50 | :167 | FG optional |
| `kBufferTypeTransparencyLayer` | 51 | :169 | RR optional |
| `kBufferTypeTransparencyLayerOpacity` | 52 | :172 | RR optional |
| `kBufferTypeBackbuffer` | 53 | :174 | FG: only to pass subrect extent |
| `kBufferTypeScreenSpaceSubsurfaceScatteringGuide` | 58 | :184 | RR optional |
| `kBufferTypeDepthOfFieldGuide` | 64 | :196 | RR optional |
| `kBufferTypeResponsivityMask` | 68 | :204 | RR optional (added 2.12 `CL:91-92`) |
| `kBufferTypeUIAlpha` | 69 | :208 | FG: 1-channel alpha; preferred over color+alpha |

Per-feature required sets are in 5/6/7. Other header-only constants (hints, ray directions, etc.; values 15-22, 24-35, 37-39, 41, 43-48, 54-57, 59-63, 65-67, 70-72) have no DLSS/RR/FG documentation.

---------------------------------------------------------------------------
## 5. DLSS Super Resolution (`sl_dlss.h`)

### 5.1 `sl::DLSSOptions` (v3) `sl_dlss.h:71-106`
| Field | Type / default | Meaning |
|---|---|---|
| `mode` | `DLSSMode` `eOff` | see 5.2 |
| `outputWidth`,`outputHeight` | `uint32_t` `INVALID_UINT` | final target size (REQUIRED) |
| `sharpness` | `float` 0.0, `[[deprecated("Sharpness is not supported")]]` | see 5.5 |
| `preExposure` | `float` 1.0 | pre-exposure |
| `exposureScale` | `float` 1.0 | exposure scale |
| `colorBuffersHDR` | `Boolean` `eTrue` | set `eFalse` for an LDR pipeline |
| `indicatorInvertAxisX`,`indicatorInvertAxisY` | `Boolean` `eFalse` | on-screen indicator axis |
| `dlaaPreset`,`qualityPreset`,`balancedPreset`,`performancePreset`,`ultraPerformancePreset`,`ultraQualityPreset` | `DLSSPreset` `eDefault` | per-mode preset |
| `useAutoExposure` | `Boolean` `eFalse` | DLSS auto exposure; also automatic when no `kBufferTypeExposure` tagged `DLSS.md:158` |
| `alphaUpscalingEnabled` | `Boolean` `eFalse` | experimental alpha upscale, costs perf `DLSS.md:200` |
Doc sample for `DLSSOptions` sets `sharpness` `DLSS.md:179` -> don't (deprecated). No dynamic-res fields; DRS is expressed via per-tag extents.

### 5.2 `DLSSMode : uint32_t` `sl_dlss.h:34-44`
`eOff=0, eMaxPerformance=1, eBalanced=2, eMaxQuality=3, eUltraPerformance=4, eUltraQuality=5, eDLAA=6, eCount=7`. [DOC!=HDR] docs use `eDLSSModeBalanced`, `eLogLevelDefault` etc. `ProgrammingGuide.md:1244`. Mapping to the preset fields (`performancePreset` <-> `eMaxPerformance`, `qualityPreset` <-> `eMaxQuality`) is by name only (inference).

### 5.3 `DLSSPreset : uint32_t` `sl_dlss.h:46-68`
| Value | Num | Header comment | Type per SDK text |
|---|---|---|---|
| `eDefault` | 0 | "may or may not change after an OTA" `:49` | - |
| A-D | 1-4 | removed, "use presets J or K" `:51-54`; `CL:300-305` | removed |
| `ePresetE` | 5 | "Deprecated" `:55` | legacy `DLSS.md:191`; [DOC!=HDR] `CL:305` says removed in 2.9 but header still defines it |
| `ePresetF` | 6 | "Deprecated" `:56` | legacy `DLSS.md:191` |
| `ePresetG`,`H`,`I` | 7,8,9 | "Reverts to default, not recommended" `:57-59` | reserved `DLSS.md:190` |
| `ePresetJ` | 10 | "Similar to K; slightly less ghosting, more flicker; K generally recommended" `:60` | Transformer (`CL:465-466`, BETA) |
| `ePresetK` | 11 | "Default for DLAA/Balanced/Quality, transformer based, best IQ, higher perf cost" `:61` | Transformer (`CL:427-428`) |
| `ePresetL` | 12 | "Default for UltraPerformance; sharper, more stable, less ghosting than J/K; more expensive" `:62` | Transformer (`CL:245-248`) |
| `ePresetM` | 13 | "Default for Performance; similar gains as L, speed closer to J/K" `:63` | Transformer (`CL:245-248`) |
| `ePresetN`,`O` | 14,15 | "Reverts to default, not recommended" `:64-65` | - |
Presets "typically set once while evaluating IQ" `DLSS.md:165-174`. The word "CNN" appears NOWHERE in docs/headers; E/F (and removed A-D) are the pre-transformer models only by implication. Whether `ePresetE/F` still work or silently map to default: NOT FOUND in SDK. `ultraQualityPreset` default model: NOT FOUND. Odd: `sl_helpers.h:395-405 resolveDLSSPreset` returns the preset only for J/K and `eDefault` for everything else (incl. L, M) - unclear whether the plugin uses it; contradicts header comments for L/M (flagged, unverified).
Set `eDefault` for the 6 slots to track NVIDIA's defaults; explicit sample from docs: DLAA/Q/B = K, Performance = M, UltraPerf = L `DLSS.md:170-174` (equals the defaults).

### 5.4 Functions (feature functions, fetched via `slGetFeatureFunction(kFeatureDLSS, name, fn)`; inline helpers `sl_dlss.h:177-193`)
- `slDLSSGetOptimalSettings(const DLSSOptions&, DLSSOptimalSettings&)` `PFun_` `sl_dlss.h:151`. Only `mode`,`outputWidth`,`outputHeight` needed. Call whenever mode/output size changes; render at `optimalRenderWidth x optimalRenderHeight` `DLSS.md:103-124`. NOT thread safe.
- `DLSSOptimalSettings` (v1): `optimalRenderWidth`, `optimalRenderHeight`, `optimalSharpness`, `renderWidthMin`, `renderHeightMin`, `renderWidthMax`, `renderHeightMax` `sl_dlss.h:111-128`. [DOC!=HDR] docs use `dlssSettings.renderWidth/Height` `DLSS.md:123`. Min/max = dynamic-resolution range `DLSS.md:126`.
- `slDLSSSetOptions(const ViewportHandle&, const DLSSOptions&)` `sl_dlss.h:173`; per viewport; NOT thread safe. Must be re-set when anything changes so plugin tracks it `DLSS.md:160-162`. `mode=eOff` turns DLSS off but does NOT free resources `DLSS.md:194` ([DOC conflict] `ProgrammingGuide.md:1257` says off also unloads resources; trust the DLSS-specific statement) - free with `slFreeResources(kFeatureDLSS, viewport)` after flushing the CL `sl_core_api.h:233-237`.
- `slDLSSGetState(viewport, DLSSState&)` -> `estimatedVRAMUsageInBytes` `sl_dlss.h:133-138,162`.
- `slAllocateResources(cmd, feature, viewport)` optional explicit allocation after options are set `sl_core_api.h:222`; otherwise lazy on first evaluate `ProgrammingGuide.md:660`.

### 5.5 Sharpening
`DLSSOptions::sharpness` is deprecated, "Sharpness is not supported" `sl_dlss.h:26,78-79`. `DLSSOptimalSettings::optimalSharpness` still exists `:117` but treat as ignored (inference). Do your own sharpen pass. (RR ignores `sharpness` `DLSS_RR.md:404`.)

### 5.6 Required inputs `DLSS.md:128-158`
Required: `kBufferTypeDepth`(0), `kBufferTypeMotionVectors`(1), `kBufferTypeScalingInputColor`(3, render-res extent), `kBufferTypeScalingOutputColor`(4, output-res extent). Optional: `kBufferTypeExposure`(13) 1x1 extent; absent or `useAutoExposure==eTrue` -> auto exposure. mvec low-res flag is derived from tagged size/extent automatically `DLSS.md:342`. Formats: NOT FOUND in SR doc (RR doc says mvec `RG16_FLOAT/RG32_FLOAT`, depth any 1-channel or depth-stencil `DLSS_RR.md:186,194`). `DLSS.md:134,143-147` samples pass `nullptr` as state - wrong for manual hooking.

### 5.7 Evaluate call shape
```cpp
const sl::BaseStructure* inputs[] = { &viewport /*, &depthTag, &mvecTag, ... local tags */ };
sl::Result r = slEvaluateFeature(sl::kFeatureDLSS, *frameToken, inputs, _countof(inputs), (sl::CommandBuffer*)nativeCmdList);
// then restoreState(cmdList)
```
`sl_core_api.h:262`; NOT thread safe; device required; frame+viewport must equal those used for constants/options/tags `sl_core_api.h:256`. [DOC!=HDR] `DLSS.md:280` uses an old 6-arg form `slEvaluateFeature(feat, frameIndex, viewportId, nullptr, 0, cmd)`; header = 5 args.

### 5.8 Command-list state after evaluate
- `eDisableCLStateTracking` is the default (`sl_core_types.h:522-523`) => SL does NOT restore CL state; host MUST after every `slEvaluateFeature` `ProgrammingGuide.md:1315`, `ManualHooking.md:539-545`.
- What SL's own restore covers (restore the same, `ManualHooking.md:546-583`): `SetDescriptorHeaps`; compute root signature (`SetComputeRootSignature`) and ALL compute root params (`SetComputeRootDescriptorTable`, root CBV/SRV/UAV views, `SetComputeRoot32BitConstants`); `SetPipelineState`; state object `SetPipelineState1`. Graphics-pipeline bindings are not listed (NOT FOUND whether they survive; treat everything as dirty, inference).
- Resources: left in the state they were in (`ProgrammingGuide.md:1027`). Failure to restore => crash/misbehaviour `ManualHooking.md:610`.
- Which queue type / CL type (direct vs compute) is required: NOT FOUND in SDK ("must be created on device where feature is supported" `sl_core_api.h:253`).

---------------------------------------------------------------------------
## 6. DLSS Ray Reconstruction (`sl_dlss_d.h`, feature `kFeatureDLSS_RR`, plugin `sl.dlss_d`)

### 6.1 `sl::DLSSDOptions` (v3) `sl_dlss_d.h:62-101`
| Field | Type / default | Notes |
|---|---|---|
| `mode` | `DLSSMode` `eOff` | SAME enum as SR (5.2); RR runs in the same perf/quality mode set for DLSS `DLSS_RR.md:105` |
| `outputWidth`,`outputHeight` | `uint32_t` INVALID_UINT | |
| `sharpness` | `float` 0.0 | IGNORED by RR `DLSS_RR.md:404` (not marked deprecated in header) |
| `preExposure`,`exposureScale` | `float` 1.0 | |
| `colorBuffersHDR` | `Boolean` `eTrue` | MUST be `eTrue` ("only HDR inputs") `DLSS_RR.md:384,401` |
| `indicatorInvertAxisX/Y` | `Boolean` `eFalse` | |
| `normalRoughnessMode` | `DLSSDNormalRoughnessMode` `eUnpacked` | `{eUnpacked, ePacked, eCount}` `:53-59` |
| `worldToCameraView` | `float4x4` | world->view; needed with `kBufferTypeSpecularHitDistance` |
| `cameraViewToWorld` | `float4x4` | inverse of previous |
| `alphaUpscalingEnabled` | `Boolean` `eFalse` | |
| `dlaaPreset`,`qualityPreset`,`balancedPreset`,`performancePreset`,`ultraPerformancePreset`,`ultraQualityPreset` | `DLSSDPreset` `eDefault` | |
`useAutoExposure` does not exist in `DLSSDOptions`; docs say RR "ignores sharpness and useAutoExposure" `DLSS_RR.md:404`. Doc sample uses undeclared `dlssdConstants` and passes `dlssOptions` to `slDLSSDSetOptions` `DLSS_RR.md:370-388` (typos).

### 6.2 `DLSSDPreset` `sl_dlss_d.h:30-51`
`eDefault=0`; A-C removed ("use preset D, E or F" `:34-36`, `CL:307-310`); `ePresetD=4` "Transformer model"; `ePresetE=5` "Transformer model"; `ePresetF=6` "Latest and default transformer model" (new in 2.14, default `CL:18-20`); `ePresetG..L=7..12` "Reverts to default"; `ePresetM,N,O=13..15` "Reverts to default. Not recommended". Doc sample sets all slots to D `DLSS_RR.md:375-379` - stale (default is F). No CNN preset exists any more. `resolveDLSSDPreset` `sl_helpers.h:408-411` again passes only J/K through (appears irrelevant to RR; unverified).

### 6.3 Functions
`slDLSSDGetOptimalSettings(const DLSSDOptions&, DLSSDOptimalSettings&)` (same 7 fields as SR, `sl_dlss_d.h:106-123`), `slDLSSDSetOptions(viewport, options)`, `slDLSSDGetState(viewport, DLSSDState&)` (`estimatedVRAMUsageInBytes`) `sl_dlss_d.h:146,157,168,172-188`. [DOC!=HDR] docs call `slDLSSGetState`/`dlssdSettings.renderWidth` `DLSS_RR.md:122,127,537`.

### 6.4 How RR replaces SR
- Set up SR as usual (mode, output size, optimal settings) then also RR; "When DLSS-RR is switched on, it completely overrides DLSS" `DLSS_RR.md:105-107`; RR options "are an extension of DLSS options and must be set in addition" `DLSS_RR.md:367`. In practice: evaluate `kFeatureDLSS_RR` at the SAME point where you would evaluate `kFeatureDLSS`, and skip the SR evaluate `DLSS_RR.md:437-461` (inference). Load both `kFeatureDLSS` and `kFeatureDLSS_RR` (changelog notes both coexisting `CL:433-435`). Whether SR options must be set / `mode=eOff` explicitly while RR is on: NOT FOUND.
- RR does NOT support dynamic resolution; input-size change re-initialises the denoiser `DLSS_RR.md:409-410`. Output is HDR-only, input at render res.

### 6.5 Input buffers (exact text from `DLSS_RR.md:132-290`)
| Buffer (tag) | Required? | Encoding / definition |
|---|---|---|
| Diffuse albedo `kBufferTypeAlbedo` | REQ | diffuse reflectance, any standard 3-channel format, input res, LINEAR (sRGB textures NOT supported) `:136-142` |
| Specular albedo `kBufferTypeSpecularAlbedo` | REQ | specular reflectance, 3-channel, input res, linear (no sRGB). Reference generator `EnvBRDFApprox2(SpecularColor, alpha = roughness*roughness, NoV)` (Ray Tracing Gems ch.32 fit; `bias *= saturate(SpecularColor.g*50)`; returns `SpecularColor*max(0,scale)+max(0,bias)`) `:144-150,327-359` |
| Normals `kBufferTypeNormals` or `kBufferTypeNormalRoughness` | REQ | shading normals, NORMALIZED, "View Space or World Space" (no header field says which; selection mechanism: NOT FOUND in docs/headers), `RGB_F16`/`RGB_F32` (RGBA for packed), input res `:152-162`. With `kBufferTypeNormalRoughness` (14) set `normalRoughnessMode=ePacked`(roughness in A, `sl_dlss_d.h:56`) else `eUnpacked` |
| Roughness `kBufferTypeRoughness` or packed in `kBufferTypeNormalRoughness`.w | REQ | LINEAR roughness, input res; standalone texture: single channel, value in R; or packed in normal alpha `:164-174,361-363` |
| Color in `kBufferTypeScalingInputColor` | REQ | noisy ray-traced color, any 3-channel format, input res, HDR `:176-180` |
| Motion vectors `kBufferTypeMotionVectors` | REQ | dense (camera + dynamic objects), `RG16_FLOAT` or `RG32_FLOAT`, input res `:184-190` |
| Depth `kBufferTypeDepth` OR `kBufferTypeLinearDepth` | REQ one | same depth used to generate mvec; any 1-channel (R32F, D32F) or depth-stencil (D24S8); view-space depth (Linear) or HW depth; input res `:192-198`; header `sl_core_types.h:164` |
| Specular motion vectors `kBufferTypeSpecularMotionVectors` | REQ one of two | virtual-reflection dense mvecs, `RG16F/RG32F`, input res `:200-208` |
| Specular hit distance `kBufferTypeSpecularHitDistance` | alt to spec mvec | world-space distance specular-ray-origin -> hit point; origin must lie on the primary surface; scalar FP16/FP32; REQUIRES `DLSSDOptions::worldToCameraView` + `cameraViewToWorld` (+ view-to-clip, i.e. `Constants::cameraViewToClip`) `:210-220` |
| Output `kBufferTypeScalingOutputColor` | REQ | denoised/upscaled full-res, 3 or 4 channel, output res `:282-288` |
| Transparency layer `kBufferTypeTransparencyLayer` (+ `kBufferTypeTransparencyLayerOpacity`) | opt | particles/transparents rendered separately: single RGBA with RGB PRE-MULTIPLIED by alpha, OR two 3-channel inputs (color RcGcBc + alpha RaGaBa) `:222-232` |
| Color before transparency `kBufferTypeColorBeforeTransparency` | opt | snapshot of noisy color before transparents; SAME format as noisy input (precision differences cause artifacts) `:234-244` |
| SSS guide `kBufferTypeScreenSpaceSubsurfaceScatteringGuide` | opt | 1-ch FP16, input res: `luminance(colorAfterSSS - colorBeforeSSS)` (or `((diffuseAfter - diffuseBefore)*diffuseAlbedo)`), `luminance(s)=(s.r+2*s.g+s.b)/4`; 0 on non-SSS pixels `:246-264` |
| DoF guide `kBufferTypeDepthOfFieldGuide` | opt | 1-ch FP16: `luminance(colorAfterDOF - colorBeforeDOF)`; 0 where no DOF; or apply DOF after RR `:266-280` |
| Responsivity mask `kBufferTypeResponsivityMask` | opt | per-pixel temporal-responsivity bias (2.12); encoding NOT FOUND `CL:91-92` |
Required-tag list is authoritative via `slGetFeatureRequirements(kFeatureDLSS_RR).requiredTags`.
Extents: input-res extent for all but output (`DLSS_RR.md:296-320`). HDR/LDR: HDR only. `colorBuffersHDR` MUST be `eTrue`; "Low Resolution" mvec only `:401`.

---------------------------------------------------------------------------
## 7. DLSS Frame Generation (`sl_dlss_g.h`, feature `kFeatureDLSS_G`, plugin `sl.dlss_g`)

### 7.1 Requirements / support
- OS Windows 10 20H1 (2004, build 19041+) AND Hardware-accelerated GPU Scheduling ON; else DLSS-G unavailable + logged error `DLSS_G.md:45-46`; surfaces as `Result::eErrorOSDisabledHWS` `CL:258-260`, `FeatureRequirementFlags::eHardwareSchedulingRequired` `sl_core_types.h:634`. No bypass flag for HWS exists (only OS-version bypass).
- GPU: no explicit list. Doc perf table shows RTX 4090 with 2x only; RTX 5080/5090 with 2x and 4x `DLSS_G.md:58-68`; "Multi frame support is dependent on the hardware and system" `:533`; test machine "Ada board" `:971`. Query, don't assume.
- Driver: Dynamic MFG needs NVIDIA driver >= 595.41 and D3D12 `DLSS_G.md:551-553`. Other minimum driver: NOT FOUND (use `FeatureRequirements::driverVersionRequired`).
- VSync: `eVSyncOffRequired` flag exists `sl_core_types.h:632`, but D3D12 VSync with FG is supported when `DLSSGState::bIsVsyncSupportAvailable==eTrue` (7.6).
- HDR: use UINT10/RGB10 + HDR10/BT.2100; FP16/scRGB NOT supported `DLSS_G.md:746-751`; status `eFailHDRFormatNotSupported`.
- Min size: back-buffer below `DLSSGState::minWidthOrHeight` -> disable `DLSS_G.md:958`; status `eFailResolutionTooLow`.
- Reflex REQUIRED (7.5). Frame generation memory ~272/489/725 MB at 1080p/1440p/4K `DLSS_G.md:75-79`.

### 7.2 `sl::DLSSGOptions` (v5) `sl_dlss_g.h:72-122`
| Field | Type / default | Notes |
|---|---|---|
| `mode` | `DLSSGMode` `eOff` | `{eOff=0,eOn=1,eAuto=2,eDynamic=3,eCount}` `:34-41`. `eOn` = fixed multiplier; `eDynamic` = dynamic MFG; `eAuto` legacy = fixed multiplier but SL auto-disables when FG would be slower `DLSS_G.md:497-504,571-579` |
| `numFramesToGenerate` | `uint32_t` 1 | generated frames per real frame: 1=2x, 2=3x, 3=4x ... up to 5=6x; must be in `[1, DLSSGState::numFramesToGenerateMax]`; IGNORED when `eDynamic` `:75-79`, `DLSS_G.md:525-536,554`. 0 was a bug (stale frames) `CL:370-372` |
| `flags` | `DLSSGFlags` 0 | see 7.3 |
| `dynamicResWidth`,`dynamicResHeight` | `uint32_t` | used only with `eDynamicResolutionEnabled`; fixed target mvec/depth res, don't change per frame; 0 => half of final color (or subrect) `:82-85`, `DLSS_G.md:715-721` |
| `numBackBuffers` | `uint32_t` | VRAM-estimate input only `:86-87`, `DLSS_G.md:885-886` |
| `mvecDepthWidth`,`mvecDepthHeight` | `uint32_t` | expected mvec/depth size (VRAM estimate) `:88-91` |
| `colorWidth`,`colorHeight` | `uint32_t` | expected back-buffer size `:92-95` |
| `colorBufferFormat`,`mvecBufferFormat`,`depthBufferFormat`,`hudLessBufferFormat`,`uiBufferFormat` | `uint32_t` native (DXGI) formats | VRAM estimate `:96-105` |
| `onErrorCallback` | `PFunOnAPIErrorCallback*` | `void(const APIError&)`; `APIError{union{HRESULT hres; SL_VKResult vkRes}}` `sl_core_types.h:508-517`; called on the Present thread ONLY if return != 0; store + return immediately `DLSS_G.md:626-654` |
| `bReserved15` | `Boolean` | reserved (v2) |
| `queueParallelismMode` | `DLSSGQueueParallelismMode` | `{eBlockPresentingClientQueue, eBlockNoClientQueues, eCount}`; 2nd is Vulkan-only, D3D defaults to 1st `:55-66` |
| `enableUserInterfaceRecomposition` | `Boolean` `eFalse` | needs Hudless + UI buffer tagged; can be overridden by NVIDIA App `:114-116`, `DLSS_G.md:617-624` |
| `dynamicTargetFrameRate` | `float` 0.0 | target FPS for `eDynamic`; 0 => display refresh of the monitor holding the window; ignored when VSync on (SL uses optimal refresh) `:118-120`, `DLSS_G.md:556-564`. Designed for the Reflex limiter (`ReflexOptions::frameLimitUs`) `DLSS_G.md:566-569` |

### 7.3 `DLSSGFlags` `sl_dlss_g.h:43-53`
`eShowOnlyInterpolatedFrame=1<<0` (debug), `eDynamicResolutionEnabled=1<<1` (set only while DRS is active; leaving it on with fixed-ratio hurts perf/IQ `DLSS_G.md:714`), `eRequestVRAMEstimate=1<<2` (never per frame `DLSS_G.md:788`), `eRetainResourcesWhenOff=1<<3` (off keeps memory; then call `slFreeResources` for long off periods `DLSS_G.md:592-604`), `eEnableFullscreenMenuDetection=1<<4` (needs `kBufferTypeUIColorAndAlpha`; may toggle per frame; resources always retained `DLSS_G.md:606-615`), `eAll`.

### 7.4 `sl::DLSSGState` (v4) `sl_dlss_g.h:149-183`; `slDLSSGGetState(viewport, DLSSGState&, const DLSSGOptions* options)` `:197`
| Field | Meaning |
|---|---|
| `estimatedVRAMUsageInBytes` | non-zero only when `options` passed with `eRequestVRAMEstimate` `DLSS_G.md:883-889` |
| `status` | `DLSSGStatus` bitmask (enumerators listed right below this table) |
| `minWidthOrHeight` | min supported dimension |
| `numFramesActuallyPresented` | frames presented since the LAST `slDLSSGGetState` call (real FPS = fps * this) `DLSS_G.md:793-801` |
| `numFramesToGenerateMax` | MAX generated frames system supports (upper bound of `numFramesToGenerate`); 1 => no MFG, 5 => 6x `:159-164`, `DLSS_G.md:837-841`. **This is how the host queries multi-frame capability** |
| `bReserved4` | reserved |
| `bIsVsyncSupportAvailable` | show VSync toggle only if `eTrue` |
| `inputsProcessingCompletionFence`, `lastPresentInputsProcessingCompletionFenceValue` | client must wait on fence before modifying/destroying FG inputs of a previous frame on non-presenting queues; call `slGetState` on the present thread to fetch `:170-177`, `DLSS_G.md:893-904` |
| `bIsDynamicMFGSupported` | must be `eTrue` before `eDynamic`; else enabling errors `DLSS_G.md:545-552,843-849` |
Header [DOC!=HDR]: helper signature `slDLSSGGetState(viewport, state, const DLSSGOptions* options)` has NO default for `options`; docs call it with 2 args `DLSS_G.md:781` -> pass `nullptr` (lowest overhead `DLSS_G.md:959`).

`DLSSGStatus` `sl_dlss_g.h:125-143` (compare against `DLSSGStatus::eOk`, docs write `eDLSSGStatusOk`): `eOk=0`, `eFailResolutionTooLow=1<<0`, `eFailReflexNotDetectedAtRuntime=1<<1`, `eFailHDRFormatNotSupported=1<<2`, `eFailCommonConstantsInvalid=1<<3`, `eFailGetCurrentBackBufferIndexNotCalled=1<<4`, `eReserved5=1<<5`, `eAll`. If `status != eOk`: turn FG off and read the log; an invalid FG adds a PINK overlay `DLSS_G.md:853-876`.

### 7.5 Required tags and constants, Reflex
- Required: `kBufferTypeDepth`(0), `kBufferTypeMotionVectors`(1) (same data as SR); back buffer = intercepted automatically `DLSS_G.md:227-231,264`. Strongly needed for IQ: Hudless `kBufferTypeHUDLessColor`(2) + UI buffer: `kBufferTypeUIAlpha`(69, 1 channel, preferred, used if both tagged) or `kBufferTypeUIColorAndAlpha`(23, RGB PRE-MULTIPLIED by alpha; alpha precise) `DLSS_G.md:241-257,269`. Blend rule `Final.RGB = UI.RGB + (1-UI.Alpha)*Hudless.RGB`; UI = 0 where no UI `:269`. Hudless same colorspace/post-fx as back buffer; Hudless/UI extent or size must EXACTLY match the back buffer `DLSS_G.md:36,265,268`.
- Optional: `kBufferTypeBackbuffer`(53) tagged ONLY to carry a subrect extent (resource may be null; non-subrect pixels copied as-is) `DLSS_G.md:232-239,281-289`; `kBufferTypeBidirectionalDistortionField`(50): 4-channel signed same-bit-count format (not R10G10B10A2), recommended half back-buffer size, RG = undistorted-pixel UV offset, BA = distorted-pixel UV offset, normalized pixel space, same scale as mvecs, with `PrecisionInfo` `DLSS_G.md:270`.
- Lifecycle/states: 4.2-4.3. Dynamic res: mvec/depth extents may vary per frame, color/subrect must stay fixed `DLSS_G.md:710`.
- Constants: all common constants every frame (3.3), `slSetConstants` frame index must equal the frame in `ePresentStart/ePresentEnd` markers; warning "common constants cannot be found for frame N" = markers out of sync `DLSS_G.md:684-689,951`.
- Reflex is MANDATORY via Streamline (`sl.reflex` + PCL markers); Reflex must be "turned on" while FG on (`eFailReflexNotDetectedAtRuntime` `sl_dlss_g.h:131-132`); `slReflexSleep` + `slPCLSetMarker` every frame `DLSS_G.md:684`, `Reflex.md:171,247`.

### 7.6 Rules: when options change, swapchain, VSync
- `slDLSSGSetOptions(viewport, options)` takes effect at the next `Present()` after it; from a non-presenting thread SL cannot guarantee which Present picks it up -> call on the presenting thread or synchronise yourself `DLSS_G.md:487-495`. Header: not thread safe `sl_dlss_g.h:207`. Loading plugin + tagging does NOT start FG; `slDLSSGSetOptions(mode!=eOff)` must be called `DLSS_G.md:519-521`. Use the SAME viewport as the tags `DLSS_G.md:511`; `queueParallelismMode` same for all viewports `DLSS_G.md:964`.
- Window/resolution/fullscreen changes: set `mode=eOff` first (Present then runs synchronously on the host thread; otherwise deadlock/instability) `DLSS_G.md:754-756,954`. DLSS-G on/off (`mode`) is NOT the same as `slSetFeatureLoaded` `DLSS_G.md:759`.
- Swapchain recreation: documented practice = recreate swapchain whenever FG is turned on/off (`slSetFeatureLoaded(kFeatureDLSS_G,true/false)` around it) to avoid the extra offscreen copy + queue sync while off `DLSS_G.md:30,962,982-1035`. Cost only; for a mod that can't recreate the game's swapchain, keep FG loaded and use `mode=eOff` (+ `eRetainResourcesWhenOff`) (inference). `slSetFeatureLoaded`: flush, no parallel D3D calls `ProgrammingGuide.md:1363-1373`.
- Swapchain resize / recreate: turn FG off, wait idle, release back buffers + NULL all `eValidUntilPresent` tags (SL holds refs `DLSS_G.md:288`), resize/recreate, re-tag `DLSS_G.md:988-1029` (inference for tag nulling).
- Waitable object: SL's internal swapchain always has `DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT`. If the app did NOT request it (recommended): app MUST NOT call `GetFrameLatencyWaitableObject`/`SetMaximumFrameLatency` (they alias SL's pacer); pace with `slReflexSleep`. If app requested it: app owns it; SL only sets latency once at creation `DLSS_G.md:761-769`, `CL:33-40`. Applies even when `mode=eOff` while plugin loaded.
- VSync: control via `Present` `SyncInterval` 0 or 1; >1 clamped to 1 with a warning; NVCPL force settings win; D3D12 only; needs Independent Flip; not on GeForce NOW; check `bIsVsyncSupportAvailable` `DLSS_G.md:1097-1196`. Max multiplier is 6x (5 generated); at 60Hz >4x and 75Hz >5x gives high latency with VSync `DLSS_G.md:1182-1189`.
- FG always presents the real frame; interpolated frames may be dropped; reported FPS can exceed Nx `DLSS_G.md:803-811`. Measure with FrameView `MsBetweenDisplayChange` `DLSS_G.md:820-831`.
- Auto Scene Change Detection runs always; needs orthonormal camera basis `DLSS_G.md:1052-1068`. Indicator text via registry `HKLM\SOFTWARE\NVIDIA Corporation\Global\NGXCore\DLSSG_IndicatorText` (0/1/2) `DLSS_G.md:1043-1050`.

---------------------------------------------------------------------------
## 8. Reflex and PCL

### 8.1 Reflex (`sl_reflex.h`, plugin `sl.reflex`, feature `kFeatureReflex`)
`ReflexMode` is an UNSCOPED `enum`: `eOff, eLowLatency, eLowLatencyWithBoost, ReflexMode_eCount` `sl_reflex.h:30-39`.
`sl::ReflexOptions` (v1) `sl_reflex.h:42-62`:
| Field | Type / default | Meaning |
|---|---|---|
| `mode` | `ReflexMode` `eOff` | |
| `frameLimitUs` | `uint32_t` 0 | FPS cap in microseconds, 0=off; independent of `mode` (works with `eOff`); re-send when other options change; dev JSON can override `:45-50` |
| `useMarkersToOptimize` | `bool` false | leave unset unless Reflex team says so `:51-53` |
| `virtualKey` | `uint16_t` 0 | VK_F13/F14/F15 instead of ping message `:54-56` |
| `idThread` | `uint32_t` 0 | thread for PCL stats messages `:57-59` |
Functions `sl_reflex.h`: `slReflexSetOptions(const ReflexOptions&)` (NOT thread safe `:176`), `slReflexSleep(const FrameToken&)` (thread safe `:165-166`), `slReflexGetState(ReflexState&)` (NOT thread safe `:156`), `slReflexSetCameraData`/`slReflexGetPredictedCameraData` (thread safe `:188,200`; optional).
`ReflexState` (v2) `:97-113`: `lowLatencyAvailable`, `latencyReportAvailable`, `statsWindowMessage`, `frameReport[64]` (`ReflexReport`: `frameID`, `inputSampleTime`, `simStartTime`, `simEndTime`, `renderSubmitStartTime`, `renderSubmitEndTime`, `presentStartTime`, `presentEndTime`, `driverStartTime`, `driverEndTime`, `osRenderQueueStartTime`, `osRenderQueueEndTime`, `gpuRenderStartTime`, `gpuRenderEndTime`, `gpuActiveRenderTimeUs`, `gpuFrameTimeUs` `:65-84`), `flashIndicatorDriverControlled`, `frameReport2[64]` (`ReflexReport2`: `cameraConstructedTime`, `crossAdapterCopyTimeUs`). Use `kReflexFrameReportCount=64` `:94`.
Rules: call `slReflexSetOptions` at least once even if Off; no need every frame `Reflex.md:176-177`. Call `slReflexSleep(frame)` and `slPCLSetMarker` EVERY frame regardless of mode/support/vendor `Reflex.md:117-118,171,247`. UI: hide Reflex UI only when `ReflexState::lowLatencyAvailable==false`; everything else behaves identically `Reflex.md:25,133-141`. If `flashIndicatorDriverControlled`: always send `PCLMarker::eTriggerFlash` on left click `Reflex.md:142-149`. Hardware: low latency GeForce 900+, driver 456.38+ `Reflex.md:16`. Placement of `slReflexSleep` inside the frame: NOT FOUND in the .md (defers to external "Reflex SDK Integration Guide" PDF `Reflex.md:210`); sample puts it right after obtaining the frame token `Reflex.md:192-205`. [DOC!=HDR] `Reflex.md:162` uses `eLowLatency` unqualified (header: unscoped, so valid as `sl::eLowLatency`/`sl::ReflexMode::eLowLatency`); `Reflex.md:229` says `ReflexOptions::statsWindowMessage` -> it's `ReflexState::statsWindowMessage` (`sl_reflex.h:103`) / `PCLState::statsWindowMessage` (`sl_pcl.h:55`).
Supported configs table: GPU-bound / VSync cases `Reflex.md:390-396`.

### 8.2 PCL (`sl_pcl.h`, plugin `sl.pcl`, feature `kFeaturePCL`)
- `slPCLSetMarker(PCLMarker, const FrameToken&)` thread safe `sl_pcl.h:133,153`; `slPCLSetOptions(const PCLOptions&)` `PCLOptions{PCLHotKey virtualKey; uint32_t idThread}` `:42-50,143`; `slPCLGetState(PCLState&)` -> `statsWindowMessage` `:53-58,122`. `PCLHotKey{eUsePingMessage=0, eVK_F13=0x7C, eVK_F14=0x7D, eVK_F15=0x7E}` `:33-39`. [DOC!=HDR] docs spell `slPclSetMarker`, `sl::PclMarker`, `sl::ReflexMarker`, `slReflexSetMarker` `PCL.md:120,144`, `ProgrammingGuide.md:1087`; header: `slPCLSetMarker`, `sl::PCLMarker` (enum CLASS, explicit cast to int) `PCL.md:189-192`.
- Supported on all GPUs/vendors; call same markers always, no vendor checks `PCL.md:114-115`. Keep `kFeaturePCL` loaded (default).
- `PCLMarker : uint32_t` `sl_pcl.h:60-87`:
| Marker | Val | Where (as stated by SDK) |
|---|---|---|
| `eSimulationStart` | 0 | start of simulation of frame N = where you call `slGetNewFrameToken` `ProgrammingGuide.md:1087`, `PCL.md:143-147` |
| `eSimulationEnd` | 1 | end of simulation `PCL.md:151-155` |
| `eRenderSubmitStart` | 2 | begin of render submission; exact placement NOT FOUND in SDK .md (Reflex SDK guide) |
| `eRenderSubmitEnd` | 3 | end of render submission; same |
| `ePresentStart` | 4 | immediately before `Present`; frame index MUST equal that of `slSetConstants` (FG) `DLSS_G.md:684` |
| `ePresentEnd` | 5 | immediately after `Present` returns; same frame index |
| `eTriggerFlash` | 7 | on left-mouse click when `flashIndicatorDriverControlled` `Reflex.md:142-149` (`:6` = removed `eInputSample`) |
| `ePCLatencyPing` | 8 | when window message `PCLState::statsWindowMessage` arrives (message pump); exact time irrelevant, frame index matters; if sent before sim start of the next frame use `current+1` via `slGetNewFrameToken(&tok,&idx)` `PCL.md:15-20,157-180` |
| `eOutOfBandRenderSubmitStart/End`, `eOutOfBandPresentStart/End` | 9-12 | header only; semantics NOT FOUND |
| `eControllerInputSample`, `eDeltaTCalculation`, `eLateWarp*`, `eCameraConstructed`, `eVendorInternalAsyncPresent*`, `eNumPresentsInBatch` | 13-22 | header only; NOT FOUND |
| `eMaximum` | 23 | sentinel |
- DLSS-G needs from them: Reflex active, `slReflexSleep` each frame, sim/render/present markers with correct frame indices; `ePresentStart/End` frame index == constants frame index `DLSS_G.md:684-689`. Doc checklist item "PCL markers always sent regardless of Reflex mode" `Reflex.md:246`.
- Don't mix native NVAPI Reflex and SL Reflex (7. in `DLSS_G.md:684`). NVAPI->SL mapping: `NvAPI_D3D_SetSleepMode`->`slReflexSetOptions`, `NvAPI_D3D_Sleep`->`slReflexSleep`, `NvAPI_D3D_SetLatencyMarker`->`slPCLSetMarker`, `NvAPI_D3D_GetLatency`->`ReflexState` `Reflex.md:216-229`.

---------------------------------------------------------------------------
## 9. Files to ship (`bin/x64`, all verified present)

| Need | DLLs | Source |
|---|---|---|
| Always | `sl.interposer.dll`, `sl.common.dll` ("mandatory modules") | `ProgrammingGuide.md:1438-1441` |
| PCL (always loaded by default) | `sl.pcl.dll` | `PCL.md:25` |
| Reflex | `sl.reflex.dll` (+ `sl.pcl.dll`); `reflex.license.txt` present | `Reflex.md:214` |
| DLSS SR | `sl.dlss.dll` + `nvngx_dlss.dll` | `ProgrammingGuide.md:1445` |
| DLSS RR | `sl.dlss_d.dll` + `nvngx_dlssd.dll`; also ship `sl.dlss.dll`/`nvngx_dlss.dll` because RR is documented as an extension to SR (dependency: NOT FOUND, `required_plugins` is only `sl.common` `src: sl.dlss_d/dlss_d.json:4`) | `DLSS_RR.md:105,367` |
| DLSS-G | `sl.dlss_g.dll` + `nvngx_dlssg.dll` + `sl.reflex.dll` + `sl.pcl.dll` (Reflex mandatory) | `DLSS_G.md:684` |
| NOT needed (D3D12 mod) | `sl.nis.dll`, `sl.deepdvc.dll`/`nvngx_deepdvc.dll`, `sl.directsr.dll`, `sl.nvperf.dll`, `NvLowLatencyVk.dll` (Vulkan), dev-only `sl.imgui.dll`, `WinPixEventRuntime.dll` | file listing |
- Plugins go next to the exe or in `pathsToPlugins`; NGX `nvngx_*.dll` in the plugin folder next to `sl.*.dll` (inferred from listing; sl.common uses the SL plugin dir as NGX `InApplicationDataPath` `CL:21-22`). `sl.interposer.dll` is located by the HOST, not via `pathsToPlugins`.
- `bin/x64/` = production (signed); `bin/x64/development/` = unsigned dev builds + `sl.imgui.dll` + JSON configs + on-screen debug (`ProgrammingGuide.md:107`, `JSON.md:3-4`). Don't mix: production interposer refuses unsigned plugins ("will not load unsecured modules" `sl_security.h:429`), dev builds need signature checks disabled `JSON.md:4`. OTA plugins disabled on non-production `CL:377`.
- Signatures: every production DLL has TWO signatures: a Windows code-signing cert (checked with `WinVerifyTrust`) and a custom NVIDIA nested signature `ProgrammingGuide.md:98`. Host should verify `sl.interposer.dll` with FULL path (relative not allowed) `ProgrammingGuide.md:100-102`; prebuilt interposer verifies plugins itself `:104`.
- `sl::security::verifyEmbeddedSignature(const wchar_t* fullPath)` `sl_security.h:331-459`: (1) `WinVerifyTrust` with `WINTRUST_ACTION_GENERIC_VERIFY_V2`, no UI, no revocation check, strong-sign policy `szOID_CERT_STRONG_SIGN_OS_CURRENT` `:375-423`; (2) requires exactly 1 secondary signature `:434`; (3) `isSignedByNVIDIA` `:134-326`: finds nested-signature attribute OID 1.3.6.1.4.1.311.2.4.1 `:214`, opens it as PKCS7 store, finds signer cert, decodes its RSA public key (`CNG_RSA_PUBLIC_KEY_BLOB`) and `memcmp`s with an embedded 3072-bit key `s_rsaStreamlinePublicKey` `:274-304`. Loads `crypt32.dll`/`wintrust.dll` via `LOAD_LIBRARY_SEARCH_SYSTEM32` `:149,349`; prints to stdout `:429-449`. Win10+ only `:148`. Under Wine this depends on Wine's crypt32/wintrust implementing nested/strong signatures: NOT FOUND in SDK (likely to fail => for Proton, skipping verification may be the only practical option; that is your policy decision).
- sl_security.h hygiene: header defines NON-inline functions and non-static globals (`pfnCryptMsgOpenToDecode`, `pfnCryptMsgUpdate`, `verifyEmbeddedSignature`, `isSignedByNVIDIA` `:84,92,134,331`) => include in exactly ONE translation unit; also `#define UNICODE/_UNICODE` + `windows.h` + `GetProc` macro `:25-37`.
- Dev DLLs unsigned: "should be used ONLY in development... never shipped" `ProgrammingGuide.md:107`. "Only full production non-watermarked libraries in release builds" `DLSS_G.md:34`.

---------------------------------------------------------------------------
## 10. Pitfalls (every explicit warning relevant to a mod)

**Init/order**
- `slInit` never from `DllMain` `ProgrammingGuide.md:139`; not thread safe `sl_core_api.h:82`.
- `slInit` before hooked D3D/DXGI use `ProgrammingGuide.md:406`, `ManualHooking.md:92`; `slUpgradeInterface` right after creation, before any method call `ProgrammingGuide.md:1495`; `slSetD3DDevice` right after device creation `sl_core_api.h:325`.
- Features unusable until device set; `slGetFeatureFunction`-based helpers only after `slSetD3DDevice` `sl.h:38`, `sl_core_api.h:300`.
- `slShutdown` before releasing D3D/DXGI objects `ManualHooking.md:112`.
- Default flags enable OTA; default flags LACK `eUseManualHooking`/`eUseFrameBasedResourceTagging` `sl_core_types.h:580`.
- Pass the ABI `sdkVersion` default from the header you compiled with; header = 2.14.16 `sl_version.h:33-34` (mismatch behaviour NOT FOUND).

**Hooking/proxies**
- Use native interfaces everywhere except hooked APIs; never hand SL proxies to NVAPI/3rd party/overlays `ManualHooking.md:233-241`, `ProgrammingGuide.md:1529-1530`.
- Ensure `presentCommon()` runs each frame (proxy swapchain Present) or memory grows, esp. on resize `ProgrammingGuide.md:378-386`, `ManualHooking.md:78-88`.
- Only first swapchain hooked; FG single-swapchain only `ProgrammingGuide.md:1418-1422`, `DLSS_G.md:357`.
- FG: no `GetFrameLatencyWaitableObject`/`SetMaximumFrameLatency` unless you requested the flag `DLSS_G.md:765`; must call `GetCurrentBackBufferIndex` via proxy `sl_dlss_g.h:137-138`; host has no access to real back buffers `DLSS_G.md:984`.
- Existing NVAPI Reflex in the game cannot coexist with FG `DLSS_G.md:684`.
- Overlays must not assume swapchain/queue; FG creates extra queues + async presents `ProgrammingGuide.md:1501`.
- If SL proxies are disabled by 3rd party overlay still call `slSetD3DDevice` `ProgrammingGuide.md:1458`; `eUseDXGIFactoryProxy` helps `:1504`.

**Threading**
- NOT thread safe: `slInit`, `slShutdown`, `slIsFeatureSupported`, `slIsFeatureLoaded`, `slSetFeatureLoaded`, `slGetFeatureRequirements`, `slAllocateResources`, `slFreeResources`, `slEvaluateFeature`, `slUpgradeInterface`, `slGetNativeInterface`, `slSetD3DDevice`, `slDLSS*`, `slDLSSD*`, `slDLSSG*`, `slReflexSetOptions`, `slReflexGetState`, `slPCLSetOptions`, `slPCLGetState` (`sl_core_api.h:82,91,105,117,133,196,221,239,261,274,288,325`; `sl_dlss.h:150,161,172`; `sl_dlss_d.h:145,156,167`; `sl_dlss_g.h:196,207`; `sl_reflex.h:155,175`; `sl_pcl.h:121,142`).
- Thread safe: `slSetTagForFrame`, `slSetConstants`, `slGetFeatureVersion`, `slGetFeatureFunction`, `slGetNewFrameToken`, `slReflexSleep`, `slPCLSetMarker`, `slReflex*CameraData` (`sl_core_api.h:151,184,208,302,315`; `sl_reflex.h:165,187,199`; `sl_pcl.h:132`).
- `slDLSSGSetOptions` from another thread: ordering vs Present undefined `DLSS_G.md:490-495`.
- FG API-error callback runs on Present thread: don't block `DLSS_G.md:637,651`.
- `slSetFeatureLoaded`: no other D3D/DXGI calls in parallel; flush first `sl_core_api.h:128-130`.
- Same CL used to tag multiple frames in flight: "at developer's discretion", correctness not guaranteed `ProgrammingGuide.md:757`.

**Call order / consistency**
- Frame token + viewport must match across `slSetConstants`, options, tags, evaluate, Reflex present markers `sl_core_api.h:256`, `DLSS_G.md:684`.
- Set constants once per frame, early; all required fields `ProgrammingGuide.md:1149`, `DLSS_G.md:952`.
- Mixing `slSetTag` and `slSetTagForFrame` is invalid `ProgrammingGuide.md:753`.
- Producer GPU work of a tag must precede the tagging CL `sl_core_api.h:148-149`.
- FG needs Reflex on + sleep + markers every frame `DLSS_G.md:684`; `slReflexSleep`/`slPCLSetMarker` even when Reflex Off `Reflex.md:171`.
- `slReflexSetOptions` at least once `Reflex.md:176`.
- FG mode=eOff before resize/fullscreen/minimize/etc. `DLSS_G.md:954`.

**State restore**
- Host restores CL state after every `slEvaluateFeature` (heaps, compute root sig + params, PSO, SO) `ManualHooking.md:539-583,610`.
- Flush the CL before `slFreeResources` (pending evaluate) `sl_core_api.h:233-237`, `ProgrammingGuide.md:693`.
- Provide correct D3D12 resource state (volatile=state on tagging CL; immutable=state at use) `ProgrammingGuide.md:892`, `sl_core_types.h:355-358`; D3D validation noise otherwise `ProgrammingGuide.md:1455`.

**Tag lifetime**
- `eValidUntilPresent`: SL holds a reference until NULL tag; null before destroy; set all tags null when content invalid (menu, loading, video) `DLSS_G.md:288,351`, `ProgrammingGuide.md:1017`.
- Overusing `eOnlyValidNow`/`eValidUntilEvaluate` wastes VRAM `ProgrammingGuide.md:983`.
- Hudless/UI size must match back buffer `DLSS_G.md:36`; UI alpha precision (no R10G10B10A2) `sl_core_types.h:112`.
- SL deferred-frees GPU resources a few frames; GC runs in `presentCommon()` `ProgrammingGuide.md:376-379`.

**Error handling**
- Async errors only visible via `logMessageCallback`; `eError`/`eWarn` always logged `ProgrammingGuide.md:410`, `sl_core_types.h:492-495`.
- FG: Present calls return "last known error" unless `onErrorCallback` set `DLSS_G.md:628`.
- `FG status != eOk` -> turn FG off `DLSS_G.md:862-870`.
- Don't request `eRequestVRAMEstimate` per frame `DLSS_G.md:788`.

**Feature-specific**
- DLSS `sharpness` deprecated; presets A-D removed, E/F deprecated, G/H/I/N/O revert to default.
- RR: HDR only; no DRS; HDR `colorBuffersHDR=eTrue`; both normals-space selection and responsivity encoding undocumented here `DLSS_RR.md:401,409`.
- FG: FP16/scRGB unsupported `DLSS_G.md:751`; `SyncInterval>1` clamped `DLSS_G.md:1128`; dynamic-res flag only when really dynamic `DLSS_G.md:714`; `dynamicResWidth/Height` fixed `DLSS_G.md:717`.
- "Reduce motion blur (halve) when FG is on" `DLSS_G.md:31,955`.

**Doc-vs-header conflict table (header wins)**
| Topic | Docs say | Header says |
|---|---|---|
| Buffer id for motion vectors | `kBufferTypeMvec` (`DLSS.md:146`) | `kBufferTypeMotionVectors` (`sl_core_types.h:68`) |
| Feature handle | `sl::Feature::eDLSS` (`ProgrammingGuide.md:517`) | `sl::kFeatureDLSS` (`sl_core_types.h:224`) |
| Enum names | `eDLSSModeBalanced`, `eLogLevelDefault`, `eDLSSGModeOn`, `eDLSSGStatusOk` | `DLSSMode::eBalanced`, `LogLevel::eDefault`, `DLSSGMode::eOn`, `DLSSGStatus::eOk` |
| Preferences engine | `pref.engineType` | `pref.engine` (`sl_core_types.h:588`) |
| Flags | enum list without `eUseFrameBasedResourceTagging`, `egDisableDebugText` | present / `eDisableDebugText` (`:525,549`) |
| `slGetNewFrameToken` thread safety | NOT thread safe (`ProgrammingGuide.md:1098`) | thread safe (`sl_core_api.h:315`) |
| `DLSSOptimalSettings` | `renderWidth/renderHeight` | `optimalRenderWidth/Height` (`sl_dlss.h:113-115`) |
| `slDLSSGGetState` args | 2 (`DLSS_G.md:781`) | 3, `options` mandatory pointer (`sl_dlss_g.h:212`) |
| `Constants::renderingGameFrames` | exists (`ProgrammingGuide.md:1210`) | absent (`sl_consts.h:182-258`) |
| `FeatureRequirements` Vulkan fields | `numGraphicsQueuesRequired`, `instanceExtensions` | `vkNumGraphicsQueuesRequired`, `vkInstanceExtensions` (`sl_core_types.h:668-689`) |
| `Resource` ctor | 6-arg / state in `view` slot | `(type,native,mem,view,state)` (`sl_core_types.h:338`) |
| `slEvaluateFeature` | 6-arg old form (`DLSS.md:280`) | 5 args (`sl_core_api.h:262`) |
| Hook list | no `eIDXGISwapChain_GetDesc` (`ManualHooking.md:43-76`) | has it (`sl_hooks.h:57`) |
| PCL/Reflex markers | `slPclSetMarker`, `sl::PclMarker`, `sl::ReflexMarker` | `slPCLSetMarker`, `sl::PCLMarker` (`sl_pcl.h:60,153`) |
| Preset E | removed in 2.9 (`CL:305`) | still defined, "Deprecated" (`sl_dlss.h:55`) |
| `Result::eVSyncOffRequired` | `CL:61` | no such enumerator (`sl_result.h`) |
| Sharpness | set `sharpness` (`DLSS.md:179`) | deprecated, unsupported (`sl_dlss.h:26,79`) |
| DLSS `eOff` frees resources? | `ProgrammingGuide.md:1257` yes | `DLSS.md:194` no -> `slFreeResources` |
| RR preset default | sample uses `ePresetD` | default is `ePresetF` (`CL:18-20`, `sl_dlss_d.h:39`) |
