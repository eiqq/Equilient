# Third-party software

Equilient uses the software below. Each project keeps its own license.

| Project | License | Where |
| :-- | :-- | :-- |
| [SDL 3](https://github.com/libsdl-org/SDL) | zlib | `third_party/SDL3`, `SDL3.dll` in builds |
| [shaderc](https://github.com/google/shaderc), with [glslang](https://github.com/KhronosGroup/glslang) and [SPIRV-Tools](https://github.com/KhronosGroup/SPIRV-Tools) | Apache 2.0, BSD and others | `shaderc.dll` in builds |
| [FreeType](https://freetype.org) | FreeType License | `freetype.dll` in builds |
| [OpenAL Soft](https://github.com/kcat/openal-soft) | LGPL 2.0 or later | `OpenAL.dll` in builds |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | Apache 2.0 or MIT | `third_party/vulkan` |
| [Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) | MIT | `third_party/vma` |
| [volk](https://github.com/zeux/volk) | MIT | `third_party/volk` |
| [stb_image, stb_image_write, stb_vorbis](https://github.com/nothings/stb) | MIT or public domain | `third_party/stb` |
| [WebView2 SDK](https://www.nuget.org/packages/Microsoft.Web.WebView2) | BSD 3-Clause | `third_party/webview2`, `WebView2Loader.dll` in builds |

Except for the WebView2 loader, which comes from Microsoft's package, the DLLs are the unmodified files that Minecraft: Java Edition 26.3 also uses, built by the [LWJGL](https://www.lwjgl.org) project. They are separate files inside the program folder (`.minecraft/bin`), so you can replace them with your own builds.

Portions of this software are copyright © The FreeType Project (https://freetype.org). All rights reserved.

## WebView2 SDK

Copyright (C) Microsoft Corporation. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are
met:

   * Redistributions of source code must retain the above copyright
notice, this list of conditions and the following disclaimer.
   * Redistributions in binary form must reproduce the above
copyright notice, this list of conditions and the following disclaimer
in the documentation and/or other materials provided with the
distribution.
   * The name of Microsoft Corporation, or the names of its contributors 
may not be used to endorse or promote products derived from this
software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
