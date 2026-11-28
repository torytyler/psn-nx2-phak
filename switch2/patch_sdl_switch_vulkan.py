#!/usr/bin/env python3
"""Patch devkitPro/SDL (switch-sdl-3.4) for Switch 2:
  1. Enable SDL_VULKAN / HAVE_VULKAN in CMakeLists.txt for NINTENDO_SWITCH.
  2. Add VK_NN_vi_surface + static vkGetInstanceProcAddr hooks and EGL-optional
     window creation/resize in src/video/switch/SDL_switchvideo.c.
  3. Fix audio buffer zeroing / PlayDevice wavebuf loop in
     src/audio/switch/SDL_switchaudio.c.

Run against a devkitPro/SDL `switch-sdl-3.4` checkout:
    python switch2/patch_sdl_switch_vulkan.py ../SDL-switch34

Idempotent: re-running is a no-op. Preserves CRLF/LF line endings.
"""
import io
import os
import sys

CMAKE_DEP_OLD = 'dep_option(SDL_VULKAN              "Enable Vulkan support" ON "SDL_VIDEO;ANDROID OR APPLE OR LINUX OR FREEBSD OR WINDOWS" OFF)\n'
CMAKE_DEP_NEW = (
    'dep_option(SDL_VULKAN              "Enable Vulkan support" ON "SDL_VIDEO;ANDROID OR APPLE OR LINUX OR FREEBSD OR WINDOWS OR NINTENDO_SWITCH" OFF)\n'
    'dep_option(SDL_RENDER_VULKAN       "Enable the Vulkan render driver" ON "SDL_RENDER;SDL_VULKAN" OFF)\n'
    '\n'
    '# Switch 2: cmake_dependent_option treats OR-lists inconsistently for NINTENDO_SWITCH.\n'
    'if(NINTENDO_SWITCH)\n'
    '  set(SDL_VULKAN ON)\n'
    'endif()\n'
)
CMAKE_RENDER_OLD = 'dep_option(SDL_RENDER_VULKAN       "Enable the Vulkan render driver" ON "SDL_RENDER;SDL_VULKAN" OFF)\n'

CMAKE_SWITCH_OLD = "elseif(NINTENDO_SWITCH)\n  sdl_link_dependency(nx LIBS nx)\n"
CMAKE_SWITCH_NEW = (
    "elseif(NINTENDO_SWITCH)\n"
    "  sdl_link_dependency(nx LIBS nx)\n\n"
    "  if(SDL_VULKAN)\n"
    "    set(SDL_VIDEO_VULKAN 1)\n"
    "    set(HAVE_VULKAN TRUE)\n"
    "    if(SDL_RENDER_VULKAN)\n"
    "      set(SDL_VIDEO_RENDER_VULKAN 1)\n"
    "      set(HAVE_RENDER_VULKAN TRUE)\n"
    "    endif()\n"
    "  endif()\n"
)

INCLUDES = '''#include "SDL_switchvideo.h"

#if defined(SDL_VIDEO_VULKAN)
#include "../SDL_vulkan_internal.h"
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_vi.h>

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char *pName);
#endif
'''

BLOCK = '''#if defined(SDL_VIDEO_VULKAN)
static bool SWITCH_Vulkan_LoadLibrary(SDL_VideoDevice *_this, const char *path)
{
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)vkGetInstanceProcAddr;

    (void)path;
    if (_this->vulkan_config.loader_handle) {
        return true;
    }
    if (!gipa) {
        return SDL_SetError("Vulkan: vkGetInstanceProcAddr is not linked in (link libouncevk.a with -Wl,-u,vkGetInstanceProcAddr)");
    }
    _this->vulkan_config.loader_handle = (SDL_SharedObject *)&vkGetInstanceProcAddr;
    SDL_strlcpy(_this->vulkan_config.loader_path, "libouncevk.a", SDL_arraysize(_this->vulkan_config.loader_path));
    _this->vulkan_config.vkGetInstanceProcAddr = (SDL_FunctionPointer)gipa;
    _this->vulkan_config.vkEnumerateInstanceExtensionProperties =
        (SDL_FunctionPointer)gipa(VK_NULL_HANDLE, "vkEnumerateInstanceExtensionProperties");
    if (!_this->vulkan_config.vkEnumerateInstanceExtensionProperties) {
        _this->vulkan_config.loader_handle = NULL;
        return SDL_SetError("Vulkan: the ICD has no vkEnumerateInstanceExtensionProperties");
    }
    return true;
}

static void SWITCH_Vulkan_UnloadLibrary(SDL_VideoDevice *_this)
{
    _this->vulkan_config.loader_handle = NULL;
    _this->vulkan_config.vkGetInstanceProcAddr = NULL;
    _this->vulkan_config.vkEnumerateInstanceExtensionProperties = NULL;
}

static char const *const *SWITCH_Vulkan_GetInstanceExtensions(SDL_VideoDevice *_this, Uint32 *count)
{
    static const char *const extensions[] = {
        VK_KHR_SURFACE_EXTENSION_NAME,
        VK_NN_VI_SURFACE_EXTENSION_NAME
    };
    (void)_this;
    if (count) {
        *count = SDL_arraysize(extensions);
    }
    return extensions;
}

static bool SWITCH_Vulkan_CreateSurface(SDL_VideoDevice *_this,
                                        SDL_Window *window,
                                        VkInstance instance,
                                        const struct VkAllocationCallbacks *allocator,
                                        VkSurfaceKHR *surface)
{
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)_this->vulkan_config.vkGetInstanceProcAddr;
    PFN_vkCreateViSurfaceNN create;
    VkViSurfaceCreateInfoNN info;
    VkResult result;

    (void)window;
    *surface = VK_NULL_HANDLE;
    if (!gipa) {
        return SDL_SetError("Vulkan is not loaded");
    }
    create = (PFN_vkCreateViSurfaceNN)gipa(instance, "vkCreateViSurfaceNN");
    if (!create) {
        return SDL_SetError("Vulkan: the ICD has no " VK_NN_VI_SURFACE_EXTENSION_NAME " (vkCreateViSurfaceNN)");
    }
    SDL_zero(info);
    info.sType = VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN;
    info.pNext = NULL;
    info.flags = 0;
    info.window = nwindowGetDefault();
    result = create(instance, &info, allocator, surface);
    if (result != VK_SUCCESS) {
        return SDL_SetError("vkCreateViSurfaceNN failed: %s", SDL_Vulkan_GetResultString(result));
    }
    return true;
}

static void SWITCH_Vulkan_DestroySurface(SDL_VideoDevice *_this,
                                         VkInstance instance,
                                         VkSurfaceKHR surface,
                                         const struct VkAllocationCallbacks *allocator)
{
    if (_this->vulkan_config.vkGetInstanceProcAddr) {
        SDL_Vulkan_DestroySurface_Internal(_this->vulkan_config.vkGetInstanceProcAddr, instance, surface, allocator);
    }
}

#endif /* SDL_VIDEO_VULKAN */

'''

WINDOW_EGL_REQUIRE = '''    if (!_this->egl_data) {
        return SDL_SetError("EGL not initialized");
    }
'''

WINDOW_EGL_CREATE = '''    window_data->egl_surface = SDL_EGL_CreateSurface(_this, window, nWindow);
    if (window_data->egl_surface == EGL_NO_SURFACE) {
        return SDL_SetError("Could not create GLES window surface");
    }
'''

WINDOW_NO_GL = '''    /* No EGL requirement here: an EGL surface is only what GLES presents through. SDL_GPU's Vulkan
     * backend presents through VK_NN_vi_surface on nwindowGetDefault() (SWITCH_Vulkan_CreateSurface)
     * and never touches egl_surface. */
'''

WINDOW_EGL_CREATE_GUARDED = '''    if (_this->egl_data) {
        window_data->egl_surface = SDL_EGL_CreateSurface(_this, window, nWindow);
        if (window_data->egl_surface == EGL_NO_SURFACE) {
            return SDL_SetError("Could not create GLES window surface");
        }
    } else {
        window_data->egl_surface = EGL_NO_SURFACE;
    }
'''

WINDOW_RESIZE_OLD = '''            nwindowSetDimensions(nWindow, window->w, window->h);
            data->egl_surface = SDL_EGL_CreateSurface(_this, window, nWindow);
            SDL_EGL_MakeCurrent(_this, data->egl_surface, ctx);
        }
    }
}'''

WINDOW_RESIZE_NEW = '''            nwindowSetDimensions(nWindow, window->w, window->h);
            data->egl_surface = SDL_EGL_CreateSurface(_this, window, nWindow);
            SDL_EGL_MakeCurrent(_this, data->egl_surface, ctx);
        } else if (data != NULL) {
            nwindowSetDimensions(nWindow, window->w, window->h);
        }
    }
}'''

AUDIO_OPEN_OLD = '''    device->hidden->pool = memalign(0x1000, size);
    for (int i = 0; i < 2; i++) {
        device->hidden->buffer[i].data_raw = device->hidden->pool;
        device->hidden->buffer[i].size = device->buffer_size * 2;
        device->hidden->buffer[i].start_sample_offset = i * device->sample_frames;
        device->hidden->buffer[i].end_sample_offset = device->hidden->buffer[i].start_sample_offset + device->sample_frames;
        device->hidden->buffer_tmp = SDL_malloc(device->buffer_size);
    }'''

AUDIO_OPEN_NEW = '''    device->hidden->pool = memalign(0x1000, size);
    memset(device->hidden->pool, 0, size);
    device->hidden->buffer_tmp = SDL_malloc(device->buffer_size);
    for (int i = 0; i < 2; i++) {
        device->hidden->buffer[i].data_raw = device->hidden->pool;
        device->hidden->buffer[i].size = device->buffer_size * 2;
        device->hidden->buffer[i].start_sample_offset = i * device->sample_frames;
        device->hidden->buffer[i].end_sample_offset = device->hidden->buffer[i].start_sample_offset + device->sample_frames;
    }'''

AUDIO_PLAY_OLD = '''static bool SWITCHAUDIO_PlayDevice(SDL_AudioDevice *device, const Uint8 *buffer, int buflen)
{
    int current = -1;
    for (int i = 0; i < 2; i++) {
        if (device->hidden->buffer[i].state == AudioDriverWaveBufState_Free || device->hidden->buffer[i].state == AudioDriverWaveBufState_Done) {
            current = i;
            break;
        }
    }

    /* paranoia */
    SDL_assert(buffer == device->hidden->buffer_tmp);
    SDL_assert(buflen == device->buffer_size);

    if (current >= 0) {
        Uint8 *ptr = (Uint8 *)(device->hidden->pool + (current * device->buffer_size));
        memcpy(ptr, device->hidden->buffer_tmp, device->buffer_size);
        armDCacheFlush(ptr, device->buffer_size);
        audrvVoiceAddWaveBuf(&device->hidden->driver, 0, &device->hidden->buffer[current]);
    } else if (!audrvVoiceIsPlaying(&device->hidden->driver, 0)) {
        audrvVoiceStart(&device->hidden->driver, 0);
    }

    audrvUpdate(&device->hidden->driver);

    if (current >= 0) {
        while (device->hidden->buffer[current].state != AudioDriverWaveBufState_Playing) {
            audrvUpdate(&device->hidden->driver);
            audrenWaitFrame();
        }
    } else {
        current = -1;
        for (int i = 0; i < 2; i++) {
            if (device->hidden->buffer[i].state == AudioDriverWaveBufState_Playing) {
                current = i;
                break;
            }
        }
        while (device->hidden->buffer[current].state == AudioDriverWaveBufState_Playing) {
            audrvUpdate(&device->hidden->driver);
            audrenWaitFrame();
        }
    }

    return true;
}'''

AUDIO_PLAY_NEW = '''static bool SWITCHAUDIO_PlayDevice(SDL_AudioDevice *device, const Uint8 *buffer, int buflen)
{
    int current = -1;

    /* paranoia */
    SDL_assert(buffer == device->hidden->buffer_tmp);
    SDL_assert(buflen == device->buffer_size);

    for (;;) {
        audrvUpdate(&device->hidden->driver);
        for (int i = 0; i < 2; i++) {
            if (device->hidden->buffer[i].state == AudioDriverWaveBufState_Free ||
                device->hidden->buffer[i].state == AudioDriverWaveBufState_Done) {
                current = i;
                break;
            }
        }
        if (current >= 0) {
            break;
        }
        if (!audrvVoiceIsPlaying(&device->hidden->driver, 0)) {
            audrvVoiceStart(&device->hidden->driver, 0);
        }
        audrenWaitFrame();
    }

    Uint8 *ptr = (Uint8 *)(device->hidden->pool + (current * device->buffer_size));
    memcpy(ptr, device->hidden->buffer_tmp, device->buffer_size);
    armDCacheFlush(ptr, device->buffer_size);
    audrvVoiceAddWaveBuf(&device->hidden->driver, 0, &device->hidden->buffer[current]);
    if (!audrvVoiceIsPlaying(&device->hidden->driver, 0)) {
        audrvVoiceStart(&device->hidden->driver, 0);
    }
    audrvUpdate(&device->hidden->driver);

    return true;
}'''


def edit_file(path, fn):
    raw = io.open(path, "rb").read()
    crlf = b"\r\n" in raw
    s = raw.decode("utf-8").replace("\r\n", "\n")
    s, changed = fn(s)
    if changed:
        if crlf:
            s = s.replace("\n", "\r\n")
        io.open(path, "wb").write(s.encode("utf-8"))
    return changed


def patch_cmake(s):
    changed = []
    if "OR NINTENDO_SWITCH" not in s:
        assert CMAKE_DEP_OLD in s and CMAKE_RENDER_OLD in s, "CMakeLists.txt SDL_VULKAN option not found"
        s = s.replace(CMAKE_DEP_OLD + CMAKE_RENDER_OLD, CMAKE_DEP_NEW, 1)
        changed.append("SDL_VULKAN option")
    if "set(HAVE_VULKAN TRUE)" not in s.split("elseif(NINTENDO_SWITCH)")[1].split("elseif(")[0]:
        assert CMAKE_SWITCH_OLD in s, "CMakeLists.txt NINTENDO_SWITCH branch not found"
        s = s.replace(CMAKE_SWITCH_OLD, CMAKE_SWITCH_NEW, 1)
        changed.append("NINTENDO_SWITCH HAVE_VULKAN")
    return s, changed


def patch_video(s):
    changed = []
    if "SWITCH_Vulkan_LoadLibrary" not in s:
        inc = '#include "SDL_switchvideo.h"\n'
        assert inc in s, "no SDL_switchvideo.h include"
        s = s.replace(inc, INCLUDES, 1)

        anchor = "static SDL_VideoDevice *SWITCH_CreateDevice()\n"
        assert anchor in s, "no SWITCH_CreateDevice"
        s = s.replace(anchor, BLOCK + anchor, 1)

        wire = "    device->GL_LoadLibrary = SWITCH_GLES_LoadLibrary;"
        assert wire in s, "no GL_LoadLibrary wiring"
        s = s.replace(wire,
                      "#if defined(SDL_VIDEO_VULKAN)\n"
                      "    device->Vulkan_LoadLibrary = SWITCH_Vulkan_LoadLibrary;\n"
                      "    device->Vulkan_UnloadLibrary = SWITCH_Vulkan_UnloadLibrary;\n"
                      "    device->Vulkan_GetInstanceExtensions = SWITCH_Vulkan_GetInstanceExtensions;\n"
                      "    device->Vulkan_CreateSurface = SWITCH_Vulkan_CreateSurface;\n"
                      "    device->Vulkan_DestroySurface = SWITCH_Vulkan_DestroySurface;\n"
                      "#endif\n\n" + wire, 1)
        changed.append("Vulkan hooks")

    if "No EGL requirement here" not in s:
        assert WINDOW_EGL_REQUIRE in s and WINDOW_EGL_CREATE in s, "EGL window block not found"
        s = s.replace(WINDOW_EGL_REQUIRE, WINDOW_NO_GL, 1)
        s = s.replace(WINDOW_EGL_CREATE, WINDOW_EGL_CREATE_GUARDED, 1)
        changed.append("EGL-optional window")

    if "else if (data != NULL)" not in s:
        assert WINDOW_RESIZE_OLD in s, "SWITCH_SetWindowSize block not found"
        s = s.replace(WINDOW_RESIZE_OLD, WINDOW_RESIZE_NEW, 1)
        changed.append("non-EGL resize")

    return s, changed


def patch_audio(s):
    changed = []
    if "memset(device->hidden->pool, 0, size);" not in s:
        assert AUDIO_OPEN_OLD in s, "SWITCHAUDIO_OpenDevice block not found"
        s = s.replace(AUDIO_OPEN_OLD, AUDIO_OPEN_NEW, 1)
        changed.append("OpenDevice zero-init")
    if "for (;;) {\n        audrvUpdate(&device->hidden->driver);" not in s:
        assert AUDIO_PLAY_OLD in s, "SWITCHAUDIO_PlayDevice block not found"
        s = s.replace(AUDIO_PLAY_OLD, AUDIO_PLAY_NEW, 1)
        changed.append("PlayDevice wavebuf loop")
    return s, changed


def main(argv):
    root = argv[0] if argv else os.path.join(os.path.dirname(__file__), "..", "..", "SDL-switch34")
    any_changed = False
    for rel, fn in [
        ("CMakeLists.txt", patch_cmake),
        ("src/video/switch/SDL_switchvideo.c", patch_video),
        ("src/audio/switch/SDL_switchaudio.c", patch_audio),
    ]:
        p = os.path.join(root, rel)
        ch = edit_file(p, fn)
        if ch:
            print("patched %s: %s" % (p, ", ".join(ch)))
            any_changed = True
    if not any_changed:
        print("already patched: " + root)


if __name__ == "__main__":
    main(sys.argv[1:])
