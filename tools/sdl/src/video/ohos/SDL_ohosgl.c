/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

#if defined(SDL_VIDEO_DRIVER_OHOS) && defined(SDL_VIDEO_OPENGL_EGL)

#include <dlfcn.h>
#include <stdlib.h>

#include "../SDL_egl_c.h"
#include "SDL_ohosgl.h"
#include "SDL_ohoswindow.h"

/*
 * EGL provides context/surface/swap, but GL *entry-point resolution* must match
 * the module Minecraft's LWJGL side already holds: MC 26.3's renderpearl
 * GlBackend.loadLibrary() asserts
 *     GL.getFunctionProvider().getFunctionAddress("glGetError")
 *         == SDL_GL_GetProcAddress("glGetError")
 * i.e. pointer identity. LWJGL resolves GL symbols with dlsym() on the library
 * path it loaded (MC passes that exact path to SDL_GL_LoadLibrary). So we dlopen
 * that same path and serve SDL_GL_GetProcAddress() through dlsym() -- NOT through
 * eglGetProcAddress(), which returns EGL dispatch stubs and would fail the check.
 * Surfaces are built on the external OHNativeWindow* the ArkTS side owns.
 */

static void *ohos_gl_handle = NULL;
static Uint64 ohos_last_rebuild_fail_log_ms = 0;

bool OHOS_GL_LoadLibrary(SDL_VideoDevice *_this, const char *path)
{
    if (!SDL_EGL_LoadLibrary(_this, path, (NativeDisplayType)0, 0)) {
        return false;
    }
    if (!ohos_gl_handle) {
        const char *lib = (path && *path) ? path : "libGLv4.so";
        ohos_gl_handle = dlopen(lib, RTLD_NOW | RTLD_GLOBAL);
        if (!ohos_gl_handle) {
            // Non-fatal: fall back to EGL proc addresses (identity check may fail).
            SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                        "ohos: dlopen('%s') for GL proc identity failed: %s",
                        lib, dlerror());
        }
    }
    return true;
}

SDL_FunctionPointer OHOS_GL_GetProcAddress(SDL_VideoDevice *_this, const char *proc)
{
    if (ohos_gl_handle) {
        void *p = dlsym(ohos_gl_handle, proc);
        if (p) {
            return (SDL_FunctionPointer)p;
        }
    }
    return SDL_EGL_GetProcAddressInternal(_this, proc);
}

void OHOS_GL_UnloadLibrary(SDL_VideoDevice *_this)
{
    OHOS_CancelEGLContextRestore(NULL, NULL);
    OHOS_DestroySharedEGLSurface(_this);
    if (ohos_gl_handle) {
        dlclose(ohos_gl_handle);
        ohos_gl_handle = NULL;
    }
    SDL_EGL_UnloadLibrary(_this);
}

SDL_GLContext OHOS_GL_CreateContext(SDL_VideoDevice *_this, SDL_Window *window)
{
    EGLSurface surface = EGL_NO_SURFACE;
    SDL_GLContext context;

    if (window) {
        surface = OHOS_EnsureEGLSurface(_this, window);
        if (surface == EGL_NO_SURFACE) {
            SDL_SetError("ohos: no EGL surface for window at context creation");
            return NULL;
        }
    }
    context = SDL_EGL_CreateContext(_this, surface);
    if (context != NULL) {
        /* A new context supersedes any deferred restore of an older context. */
        OHOS_CancelEGLContextRestore(NULL, NULL);
    }
    return context;
}

bool OHOS_GL_MakeCurrent(SDL_VideoDevice *_this, SDL_Window *window, SDL_GLContext context)
{
    EGLSurface surface = EGL_NO_SURFACE;
    bool result;

    if (window) {
        surface = OHOS_EnsureEGLSurface(_this, window);
        if (surface == EGL_NO_SURFACE) {
            /* Report failure instead of falling through to a surfaceless current
             * context: SDL_GL_MakeCurrent must not claim success when a window
             * surface is required and absent, or TLS would hide a detached state. */
            return SDL_SetError("ohos: no EGL surface for window");
        }
    }
    result = SDL_EGL_MakeCurrent(_this, surface, context);
    if (result) {
        /* A valid current state supersedes any deferred failure-path restore. */
        OHOS_CancelEGLContextRestore(NULL, NULL);
    }
    return result;
}

/*
 * Mesa's threaded context (GALLIUM_THREAD=1) keeps a command queue that can
 * still reference an EGL surface after the app has submitted its last command.
 * Drain it before destroying/recreating the surface; mirror the bridge's
 * tested rule and pay this only when glthread is actually enabled.
 */
static void OHOS_GL_DrainThreadedContext(void)
{
    static int checked = 0;
    static int threaded = 0;
    static void (*finish)(void) = NULL;

    if (!checked) {
        const char *v = getenv("GALLIUM_THREAD");
        threaded = (v != NULL && v[0] != '\0' && !(v[0] == '0' && v[1] == '\0'));
        if (threaded) {
            finish = (void (*)(void))SDL_GL_GetProcAddress("glFinish");
        }
        checked = 1;
    }
    if (threaded && finish != NULL) {
        finish();
    }
}

static void OHOS_GL_RebuildSurfaceIfNeeded(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_GLContext context;
    int interval = 0;

    if (!window || !OHOS_SharedEGLSurfaceNeedsResize(window)) {
        return;
    }
    context = SDL_GL_GetCurrentContext();
    if (!context) {
        return; /* defer; SwapWindow has a fallback hook */
    }
    OHOS_GL_DrainThreadedContext();
    if (SDL_EGL_GetSwapInterval(_this, &interval)) {
        if (OHOS_RebuildSharedEGLSurface(_this, window, context, interval)) {
            ohos_last_rebuild_fail_log_ms = 0;
        } else {
            Uint64 now = SDL_GetTicks();

            /* The rebuild layer already logs details; this is a rate-limited
             * summary so a persistent failure retried every frame cannot flood
             * the log. */
            if (ohos_last_rebuild_fail_log_ms == 0 ||
                (now - ohos_last_rebuild_fail_log_ms) >= 1000) {
                ohos_last_rebuild_fail_log_ms = now;
                SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                            "ohos: shared EGL surface rebuild failed; will retry");
            }
        }
    }
}

bool OHOS_GL_SetSwapInterval(SDL_VideoDevice *_this, int interval)
{
    SDL_Window *window = SDL_GL_GetCurrentWindow();

    /*
     * MC 26.4's GlSurface.configure() calls SDL_GL_SetSwapInterval immediately
     * after a pixel-size-change reconfigure, i.e. on the GL thread at the top
     * of the frame. This is the safe pre-render hook to rebuild the shared
     * EGL surface after a resize; ensure it also receives the requested
     * interval below.
     */
    if (window) {
        OHOS_GL_RebuildSurfaceIfNeeded(_this, window);
    }
    if (!SDL_GL_GetCurrentContext()) {
        /* A failed rebuild releases the context. Do not call eglSwapInterval
         * without one; the event pump retries the restore on the next frame. */
        return SDL_SetError("ohos: GL context is not current after surface rebuild");
    }
    return SDL_EGL_SetSwapInterval(_this, interval);
}

bool OHOS_GL_GetSwapInterval(SDL_VideoDevice *_this, int *interval)
{
    return SDL_EGL_GetSwapInterval(_this, interval);
}

bool OHOS_GL_SwapWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    // Ensure the (shared) surface: MC may present on a window whose surface was
    // never created by an earlier MakeCurrent (e.g. the real game window).
    EGLSurface surface = OHOS_EnsureEGLSurface(_this, window);
    bool swapped;

    if (surface == EGL_NO_SURFACE) {
        return SDL_SetError("ohos: no EGL surface for window");
    }
    swapped = SDL_EGL_SwapBuffers(_this, surface);
    if (swapped) {
        /* Fallback for apps that resize without calling SetSwapInterval. The
         * current frame was presented from the old buffer; rebuild here so the
         * next frame is correct. MC hits the pre-render hook above. */
        OHOS_GL_RebuildSurfaceIfNeeded(_this, window);
    } else if (OHOS_SharedEGLSurfaceNeedsResize(window)) {
        /* Present failed while a resize is pending (e.g. after a rebuild
         * rollback): retry the rebuild now so the next frame can recover. */
        OHOS_GL_RebuildSurfaceIfNeeded(_this, window);
    }
    return swapped;
}

bool OHOS_GL_DestroyContext(SDL_VideoDevice *_this, SDL_GLContext context)
{
    OHOS_CancelEGLContextRestore(NULL, context);
    return SDL_EGL_DestroyContext(_this, context);
}

EGLSurface OHOS_GL_GetEGLSurface(SDL_VideoDevice *_this, SDL_Window *window)
{
    (void)_this;
    return window ? OHOS_EnsureEGLSurface(_this, window) : EGL_NO_SURFACE;
}

#endif // SDL_VIDEO_DRIVER_OHOS && SDL_VIDEO_OPENGL_EGL
