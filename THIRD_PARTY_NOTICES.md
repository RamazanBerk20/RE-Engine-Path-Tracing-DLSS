# Third-party notices

The release zip contains files that are not under this project's MIT license. Each keeps its own license, and
the license texts are in the zip next to the files.

| Files | From | License |
|---|---|---|
| `dinput8.dll` | This project and [REFramework](https://github.com/praydog/REFramework) by praydog, with the open-source libraries REFramework uses (see `dependencies/` in the source) | MIT (`LICENSE.txt`) |
| `reframework/streamline/sl.*.dll` | [NVIDIA Streamline](https://github.com/NVIDIA-RTX/Streamline) SDK 2.14.16 | MIT (`reframework/streamline/license.txt`) |
| `reframework/streamline/nvngx_dlss.dll`, `nvngx_dlssd.dll`, `nvngx_dlssg.dll` | NVIDIA DLSS Super Resolution, Ray Reconstruction and Frame Generation, from the Streamline SDK | NVIDIA RTX SDK license (`reframework/streamline/nvngx_dlss.license.txt`) |
| NVIDIA Reflex, inside `sl.reflex.dll` and `sl.pcl.dll` | The Streamline SDK | NVIDIA Reflex SDK license (`reframework/streamline/reflex.license.txt`) |
| `reframework/dxc/dxcompiler.dll`, `dxil.dll` | Microsoft DirectX Shader Compiler, Windows SDK 10.0.26100 `Redist` folder | Windows SDK license, Distributable Code ([DirectXShaderCompiler](https://github.com/microsoft/DirectXShaderCompiler) is open source under the LLVM license) |

The NVIDIA and Microsoft files are distributed unmodified, as part of this application, and not as stand-alone
products. NVIDIA, DLSS, Reflex and RTX are trademarks of NVIDIA Corporation. Resident Evil and RE Engine are
trademarks of Capcom. This project is not affiliated with NVIDIA, Microsoft or Capcom.
