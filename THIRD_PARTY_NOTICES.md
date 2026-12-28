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

The four DLLs are the unmodified files that Minecraft: Java Edition 26.3 also uses, built by the [LWJGL](https://www.lwjgl.org) project. They are separate files inside the program folder (`.minecraft/bin`), so you can replace them with your own builds.

Portions of this software are copyright © The FreeType Project (https://freetype.org). All rights reserved.
