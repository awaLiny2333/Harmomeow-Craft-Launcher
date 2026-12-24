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

#ifdef SDL_VIDEO_DRIVER_OHOS

#include <native_window/external_window.h>

#include "../SDL_sysvideo.h"
#include "../../events/SDL_keyboard_c.h"
#include "../../events/SDL_mouse_c.h"
#include "../../events/SDL_windowevents_c.h"

#include "SDL_ohosvideo.h"
#include "SDL_ohoswindow.h"
#include "ohos_meow_environ.h"

extern uintptr_t OHOS_GetBridgeBase(void);

/*
 * Resolve the OHNativeWindow* for a new window:
 *   1. the explicit create-time SDL property (tools that embed SDL can pass it), or
 *   2. the Meowcraft bridge's shared state (MEOWCRAFT_ENVIRON), where ArkTS
 *      publishes the window it created from the XComponent surface id.
 */
static void *OHOS_ResolveNativeWindow(SDL_PropertiesID create_props)
{
    void *native = NULL;

    if (create_props) {
        native = SDL_GetPointerProperty(create_props, SDL_PROP_WINDOW_CREATE_OHOS_NATIVE_WINDOW_POINTER, NULL);
    }
    if (!native) {
        native = OHOS_GetBridgeNativeWindow();
    }
    return native;
}

/* Pin the producer buffer geometry to the real client size. Without this the
 * OHNativeWindow keeps whatever geometry was set when the surface id was first
 * bound, so the EGL window surface size can disagree with the XComponent. */
static void OHOS_ApplyBufferGeometry(void *native, int w, int h)
{
    if (native && w > 0 && h > 0) {
        OH_NativeWindow_NativeWindowHandleOpt((OHNativeWindow *)native, SET_BUFFER_GEOMETRY, w, h);
    }
}

bool OHOS_CreateWindow(SDL_VideoDevice *_this, SDL_Window *window, SDL_PropertiesID create_props)
{
    SDL_VideoData *videodata = _this->internal;
    SDL_WindowData *data;
    int bridge_w = 0, bridge_h = 0;

    data = (SDL_WindowData *)SDL_calloc(1, sizeof(SDL_WindowData));
    if (!data) {
        return false;
    }

    data->sdl_window = window;
    data->native_window = OHOS_ResolveNativeWindow(create_props);
#ifdef SDL_VIDEO_OPENGL_EGL
    data->egl_surface = EGL_NO_SURFACE;
#endif

    /*
     * The surface geometry is authoritative on the ArkTS side. Mirror it when
     * known so SDL's window size matches the XComponent surface, otherwise fall
     * back to the requested size and finally to a sane desktop default.
     */
    OHOS_GetBridgeWindowSize(&bridge_w, &bridge_h);
    if (bridge_w > 0 && bridge_h > 0) {
        window->w = bridge_w;
        window->h = bridge_h;
    } else {
        if (window->w <= 0) {
            window->w = (videodata && videodata->default_width > 0) ? videodata->default_width : 1280;
        }
        if (window->h <= 0) {
            window->h = (videodata && videodata->default_height > 0) ? videodata->default_height : 720;
        }
    }

    if (window->x == SDL_WINDOWPOS_UNDEFINED) {
        window->x = 0;
    }
    if (window->y == SDL_WINDOWPOS_UNDEFINED) {
        window->y = 0;
    }

    /* The native window belongs to ArkTS: SDL must never own or destroy it. */
    window->flags |= SDL_WINDOW_EXTERNAL;

    /* Our external window is always shown (ArkTS owns it). SDL never clears
     * SDL_WINDOW_HIDDEN itself, and a hidden window short-circuits
     * SDL_SetWindowFullscreen / SetWindowSize / … before reaching the driver. */
    window->flags &= ~SDL_WINDOW_HIDDEN;

    if (data->native_window) {
        SDL_SetPointerProperty(SDL_GetWindowProperties(window),
                               SDL_PROP_WINDOW_OHOS_NATIVE_WINDOW_POINTER,
                               data->native_window);
    }

    window->internal = data;

    /* Single full-screen surface: make it the focus target for later input. */
    SDL_SetMouseFocus(window);
    SDL_SetKeyboardFocus(window);

    return true;
}

void OHOS_DestroyWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_WindowData *data = window ? window->internal : NULL;

    if (data) {
#ifdef SDL_VIDEO_OPENGL_EGL
        /*
         * The EGL surface is SHARED across all SDL windows (a single external
         * OHNativeWindow serves the whole app). Do NOT destroy it here: MC 26.3
         * creates probe/test windows and destroys them, which would otherwise
         * blank the real game window's surface. It is released at GL unload.
         */
        OHOS_CancelEGLContextRestore(window, NULL);
        data->egl_surface = EGL_NO_SURFACE;
#endif
        SDL_free(data);
        window->internal = NULL;
    }
}

void OHOS_SetWindowSize(SDL_VideoDevice *_this, SDL_Window *window)
{
    /* External window: ArkTS owns the size. Ignore Minecraft's request (it asks
     * for its own default, e.g. 1280x720, which does not match the client area);
     * OHOS_SyncSurfaceSize() drives the real size from the bridge every frame. */
    (void)_this;
    (void)window;
}

void OHOS_GetWindowSizeInPixels(SDL_VideoDevice *_this, SDL_Window *window, int *w, int *h)
{
    (void)_this;
    if (w) {
        *w = window ? window->w : 0;
    }
    if (h) {
        *h = window ? window->h : 0;
    }
}

/* ArkTS owns the external window's visibility, but SDL still needs to learn the
 * window is shown: SDL_WINDOW_HIDDEN gates SDL_SetWindowFullscreen (and
 * SetWindowSize/Position/Raise…). Real drivers clear/set the flag here; without
 * it F11 never reaches our SetWindowFullscreen. */
void OHOS_ShowWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    (void)_this;
    if (window) {
        window->flags &= ~SDL_WINDOW_HIDDEN;
    }
}

void OHOS_HideWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    (void)_this;
    if (window) {
        window->flags |= SDL_WINDOW_HIDDEN;
    }
}

/*
 * SDL 3.4.16 changed SDL_SetWindowBordered/Resizable/AlwaysOnTop to return
 * SDL_Unsupported when the video driver leaves the hook NULL (3.4.14 returned
 * true and only updated SDL's flags). Our window is the external ArkTS
 * OHNativeWindow, so these properties cannot be changed from SDL; install
 * no-op hooks to preserve the pre-3.4.16 return value and flag semantics.
 */
void OHOS_SetWindowBordered(SDL_VideoDevice *_this, SDL_Window *window, bool bordered)
{
    (void)_this;
    (void)window;
    (void)bordered;
}

void OHOS_SetWindowResizable(SDL_VideoDevice *_this, SDL_Window *window, bool resizable)
{
    (void)_this;
    (void)window;
    (void)resizable;
}

void OHOS_SetWindowAlwaysOnTop(SDL_VideoDevice *_this, SDL_Window *window, bool on_top)
{
    (void)_this;
    (void)window;
    (void)on_top;
}

/* MC's SDL_SetWindowFullscreen arrives here. We never resize an external window;
 * instead we forward the request to the ArkTS window owner (the same
 * maximize()/recover() chain the GLFW path used) and report success so SDL core
 * sets SDL_WINDOW_FULLSCREEN and posts ENTER/LEAVE_FULLSCREEN. The real pixel
 * size then arrives via OHOS_SyncSurfaceSize. */
SDL_FullscreenResult OHOS_SetWindowFullscreen(SDL_VideoDevice *_this, SDL_Window *window,
                                              SDL_VideoDisplay *display, SDL_FullscreenOp fullscreen)
{
    struct meow_environ_s *env = (struct meow_environ_s *)OHOS_GetBridgeBase();
    int want = (fullscreen == SDL_FULLSCREEN_OP_ENTER) ? 1 : 0;

    (void)_this;
    (void)window;
    (void)display;

    /* The bridge and this driver share the meow_environ block (MEOWCRAFT_ENVIRON),
     * so we raise the request by writing its fs* fields directly -- no dlsym, which
     * does not resolve across linker namespaces. ArkTS polls it via
     * takeFullscreenRequest and drives maximize()/recover(). */
    if (env != NULL && want != env->fsActive) {
        env->fsActive = want;
        env->fsX = 0;
        env->fsY = 0;
        env->fsW = 0;
        env->fsH = 0;
        env->fsRequest = want ? 1 : 2;
    }
    return SDL_FULLSCREEN_SUCCEEDED;
}

#ifdef SDL_VIDEO_OPENGL_EGL
/*
 * One external OHNativeWindow serves the whole app, so every SDL window shares a
 * single EGL surface. MC 26.3 opens several SDL windows (a hidden probe window,
 * the real game window, and a throwaway test window it destroys); binding each
 * to its own eglCreateWindowSurface on the same native window, and tearing the
 * surface down when any window went away, left nothing presented -> black screen.
 */
static EGLSurface ohos_shared_egl_surface = EGL_NO_SURFACE;
/* Size the cached surface was created with. EGL has no surface-resize call, so
 * growth/shrink must destroy and recreate the OHNativeWindow surface. */
static int ohos_shared_egl_w = 0;
static int ohos_shared_egl_h = 0;

/* Failure-path state: if a rebuild cannot re-bind the GL context, SDL's TLS is
 * left NULL (truthful) and the event pump retries SDL_GL_MakeCurrent on later
 * frames instead of leaving the context detached forever. */
static SDL_Window *ohos_pending_restore_window = NULL;
static SDL_GLContext ohos_pending_restore_context = NULL;
static Uint64 ohos_last_egl_warn_ms = 0;

static bool OHOS_ShouldLogEGLFailure(void)
{
    Uint64 now = SDL_GetTicks();

    if (ohos_last_egl_warn_ms != 0 && (now - ohos_last_egl_warn_ms) < 1000) {
        return false;
    }
    ohos_last_egl_warn_ms = now;
    return true;
}

static void OHOS_ScheduleEGLContextRestore(SDL_Window *window, SDL_GLContext context)
{
    if (!window || !context) {
        return;
    }
    ohos_pending_restore_window = window;
    ohos_pending_restore_context = context;
}

void OHOS_CancelEGLContextRestore(SDL_Window *window, SDL_GLContext context)
{
    if (window != NULL && ohos_pending_restore_window != window) {
        return;
    }
    if (context != NULL && ohos_pending_restore_context != context) {
        return;
    }
    ohos_pending_restore_window = NULL;
    ohos_pending_restore_context = NULL;
}

static EGLSurface OHOS_CreateEGLWindowSurface(SDL_VideoDevice *_this, SDL_Window *window,
                                              SDL_WindowData *data, int w, int h)
{
    OHOS_ApplyBufferGeometry(data->native_window, w, h);
    return SDL_EGL_CreateSurface(_this, window, (NativeWindowType)data->native_window);
}

static void OHOS_SetSharedEGLSurface(SDL_VideoDevice *_this, EGLSurface surface, int w, int h)
{
    SDL_Window *iter;

    ohos_shared_egl_surface = surface;
    ohos_shared_egl_w = w;
    ohos_shared_egl_h = h;
    for (iter = _this ? _this->windows : NULL; iter; iter = iter->next) {
        if (iter->internal) {
            iter->internal->egl_surface = surface;
        }
    }
}

/* Destroy the cached shared surface (if any) and clear it from every window.
 * Only call while no context is current on it. */
static void OHOS_DropSharedEGLSurface(SDL_VideoDevice *_this)
{
    EGLSurface surface = ohos_shared_egl_surface;

    OHOS_SetSharedEGLSurface(_this, EGL_NO_SURFACE, 0, 0);
    if (surface != EGL_NO_SURFACE) {
        SDL_EGL_DestroySurface(_this, surface);
    }
}

EGLSurface OHOS_EnsureEGLSurface(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_WindowData *data = window ? window->internal : NULL;
    EGLSurface surface;

    if (!data) {
        return EGL_NO_SURFACE;
    }
    if (ohos_shared_egl_surface != EGL_NO_SURFACE) {
        data->egl_surface = ohos_shared_egl_surface;
        return ohos_shared_egl_surface;
    }
    if (!data->native_window) {
        /* The bridge may publish the window after SDL window creation. */
        data->native_window = OHOS_GetBridgeNativeWindow();
        if (data->native_window) {
            SDL_SetPointerProperty(SDL_GetWindowProperties(window),
                                   SDL_PROP_WINDOW_OHOS_NATIVE_WINDOW_POINTER,
                                   data->native_window);
        }
    }
    if (!data->native_window || !_this->egl_data) {
        return EGL_NO_SURFACE;
    }

    surface = OHOS_CreateEGLWindowSurface(_this, window, data, window->w, window->h);
    if (surface == EGL_NO_SURFACE) {
        data->egl_surface = EGL_NO_SURFACE;
        if (OHOS_ShouldLogEGLFailure()) {
            SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                        "ohos: SDL_EGL_CreateSurface failed: %s", SDL_GetError());
        }
        return EGL_NO_SURFACE;
    }
    ohos_shared_egl_surface = surface;
    ohos_shared_egl_w = window->w;
    ohos_shared_egl_h = window->h;
    data->egl_surface = surface;
    return surface;
}

bool OHOS_SharedEGLSurfaceNeedsResize(SDL_Window *window)
{
    if (!window || ohos_shared_egl_surface == EGL_NO_SURFACE) {
        return false;
    }
    return ohos_shared_egl_w != window->w || ohos_shared_egl_h != window->h;
}

/*
 * Rebuild the one shared window surface at a safe point on the GL thread,
 * preserving the caller's context. The caller must have drained Mesa's
 * threaded context (glFinish when GALLIUM_THREAD is on) first.
 *
 * EGL has no rotate/resize primitive: it pins the default framebuffer size in
 * eglCreateWindowSurface. Changing OHNativeWindow buffer geometry alone leaves
 * that default framebuffer stale, so MC's new-sized presentTexture() lands in
 * the bottom of the old (larger) framebuffer while the compositor scales the
 * buffer into the resized window -> black band above the game. Tear down and
 * recreate instead, and re-make the saved context current on the new surface.
 *
 * Failure handling (the old surface is gone after the destroy, so the context
 * must be put back on *some* surface before returning):
 *   1. If creating the new-size surface fails, recreate the old-size surface
 *      and re-bind the context to it. The cached size stays old, so
 *      OHOS_SharedEGLSurfaceNeedsResize() remains true and the next GL
 *      pre-render hook / SwapWindow fallback retries the resize.
 *   2. If binding the context to the new surface fails, drop that surface and
 *      roll back the same way.
 *   3. If the rollback also fails, keep SDL TLS NULL and schedule a pump-time
 *      SDL_GL_MakeCurrent retry; the pump runs on the same thread as GL.
 * All context releases/restores go through SDL_GL_MakeCurrent so SDL's
 * current-window/context TLS never claims a detached context is current.
 */
bool OHOS_RebuildSharedEGLSurface(SDL_VideoDevice *_this, SDL_Window *window,
                                  SDL_GLContext context, int swap_interval)
{
    SDL_WindowData *data;
    EGLSurface new_surface;
    EGLSurface restored_surface;
    bool log_failure = false;
    int old_w, old_h;

    if (!_this || !window || !context) {
        return false;
    }
    if (!OHOS_SharedEGLSurfaceNeedsResize(window)) {
        return true;
    }
    data = window->internal;
    if (!data) {
        return false;
    }
    if (!data->native_window) {
        data->native_window = OHOS_GetBridgeNativeWindow();
    }
    if (!data->native_window || !_this->egl_data) {
        return false;
    }

    old_w = ohos_shared_egl_w;
    old_h = ohos_shared_egl_h;

    /* Release through SDL so its TLS is cleared; the saved context stays valid. */
    if (!SDL_GL_MakeCurrent(NULL, NULL)) {
        if (OHOS_ShouldLogEGLFailure()) {
            SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                        "ohos: cannot release EGL context for surface rebuild: %s",
                        SDL_GetError());
        }
        return false; /* old surface and current state are intact; retry later */
    }

    /* EGL cannot resize a window surface: drop the old one first. */
    OHOS_DropSharedEGLSurface(_this);

    new_surface = OHOS_CreateEGLWindowSurface(_this, window, data, window->w, window->h);
    if (new_surface != EGL_NO_SURFACE) {
        OHOS_SetSharedEGLSurface(_this, new_surface, window->w, window->h);
        if (SDL_GL_MakeCurrent(window, context)) {
            if (swap_interval >= 0) {
                SDL_EGL_SetSwapInterval(_this, swap_interval);
            }
            ohos_last_egl_warn_ms = 0;
            SDL_Log("ohos: shared EGL surface rebuilt %dx%d -> %dx%d",
                    old_w, old_h, window->w, window->h);
            return true;
        }
        log_failure = OHOS_ShouldLogEGLFailure();
        if (log_failure) {
            SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                        "ohos: cannot restore EGL context on rebuilt %dx%d surface: %s; rolling back",
                        window->w, window->h, SDL_GetError());
        }
        /* The new surface is not current anywhere; drop it before rolling back. */
        OHOS_DropSharedEGLSurface(_this);
    } else {
        log_failure = OHOS_ShouldLogEGLFailure();
        if (log_failure) {
            SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                        "ohos: EGL surface rebuild %dx%d -> %dx%d failed: %s; rolling back",
                        old_w, old_h, window->w, window->h, SDL_GetError());
        }
        OHOS_DropSharedEGLSurface(_this);
    }

    /*
     * Roll back: recreate the old-size surface so this and the next frame have a
     * valid default framebuffer/context. The cached size stays old, keeping
     * OHOS_SharedEGLSurfaceNeedsResize() true for the next retry.
     */
    if (old_w > 0 && old_h > 0) {
        restored_surface = OHOS_CreateEGLWindowSurface(_this, window, data, old_w, old_h);
        if (restored_surface != EGL_NO_SURFACE) {
            OHOS_SetSharedEGLSurface(_this, restored_surface, old_w, old_h);
            if (SDL_GL_MakeCurrent(window, context)) {
                if (swap_interval >= 0) {
                    SDL_EGL_SetSwapInterval(_this, swap_interval);
                }
                if (log_failure) {
                    SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                                "ohos: restored previous %dx%d EGL surface; resize retry deferred",
                                old_w, old_h);
                }
                return false;
            }
            if (log_failure) {
                SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                            "ohos: cannot make EGL context current on restored %dx%d surface: %s",
                            old_w, old_h, SDL_GetError());
            }
            OHOS_DropSharedEGLSurface(_this);
        } else if (log_failure) {
            SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                        "ohos: could not restore previous %dx%d EGL surface: %s",
                        old_w, old_h, SDL_GetError());
        }
    }

    /*
     * Last immediate attempt: SDL_GL_MakeCurrent lets the driver create a surface
     * at the current window size once more. If it also fails, keep TLS NULL and
     * hand recovery to the event pump (same GL thread), which retries each frame.
     */
    if (SDL_GL_MakeCurrent(window, context)) {
        if (swap_interval >= 0) {
            SDL_EGL_SetSwapInterval(_this, swap_interval);
        }
        ohos_last_egl_warn_ms = 0;
        SDL_Log("ohos: recovered EGL context at %dx%d after rebuild failure",
                window->w, window->h);
        return true;
    }

    if (log_failure || OHOS_ShouldLogEGLFailure()) {
        SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                    "ohos: EGL context remains detached after rebuild failure: %s; retrying from event pump",
                    SDL_GetError());
    }
    /* Any surface Ensure may have created is not current; drop it for a fresh retry. */
    OHOS_DropSharedEGLSurface(_this);
    OHOS_ScheduleEGLContextRestore(window, context);
    return false;
}

/* Retry a context restore that failed during a surface rebuild. Runs in the
 * event pump, which MC calls every frame on the same thread as GL. */
static void OHOS_TryEGLContextRestore(SDL_VideoDevice *_this)
{
    SDL_Window *window;
    SDL_GLContext context;
    int interval = -1;

    if (!_this || _this->is_quitting) {
        return;
    }
    window = ohos_pending_restore_window;
    context = ohos_pending_restore_context;
    if (!window || !context) {
        return;
    }
    ohos_pending_restore_window = NULL;
    ohos_pending_restore_context = NULL;

    if (window->is_destroying) {
        return;
    }
    if (SDL_GL_MakeCurrent(window, context)) {
        if (SDL_EGL_GetSwapInterval(_this, &interval) && interval >= 0) {
            SDL_EGL_SetSwapInterval(_this, interval);
        }
        ohos_last_egl_warn_ms = 0;
        SDL_Log("ohos: restored GL context on window %u after EGL surface rebuild failure",
                (unsigned int)window->id);
    } else {
        if (OHOS_ShouldLogEGLFailure()) {
            SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                        "ohos: GL context restore still failing on window %u: %s; will retry",
                        (unsigned int)window->id, SDL_GetError());
        }
        /* Drop a cached surface that could not be made current so the next retry
         * creates a fresh one instead of reusing a bad surface. */
        OHOS_DropSharedEGLSurface(_this);
        OHOS_ScheduleEGLContextRestore(window, context);
    }
}

void OHOS_DestroySharedEGLSurface(SDL_VideoDevice *_this)
{
    OHOS_CancelEGLContextRestore(NULL, NULL);
    OHOS_DropSharedEGLSurface(_this);
}
#endif // SDL_VIDEO_OPENGL_EGL

static void OHOS_AnnounceWindowResize(SDL_Window *window, SDL_WindowData *data,
                                      int bw, int bh, bool initial)
{
    int stale_w = window->w;
    int stale_h = window->h;

    if (initial && stale_w == bw && stale_h == bh) {
        /* SDL_SendWindowEvent(RESIZED) drops an event whose size equals the
         * current window->w/h. At startup our SDL window was already created at
         * the real client size, so equal (or near-equal) is the normal case.
         * Temporarily expose a one-pixel-different internal size so SDL runs its
         * normal RESIZED bookkeeping and dispatches the event; it applies the
         * real bw/bh before dispatching, and we pin it again below. */
        window->w = (bw > 1) ? bw - 1 : bw + 1;
        window->h = (bh > 1) ? bh - 1 : bh + 1;
    }

    /* Notify BEFORE updating window->w/h in the non-initial case: SDL drops a
     * RESIZED event whose size equals window->w, so the still-stale value is
     * what makes it post. Minecraft updates its logical Window width/height
     * (mouse mapping) only from this event on the SDL path. */
    SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_RESIZED, bw, bh);
    SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED, bw, bh);
    window->w = bw;
    window->h = bh;
    window->pending.w = bw;
    window->pending.h = bh;

    if (initial) {
        if (data) {
            data->initial_resize_announced = true;
        }
        SDL_Log("ohos: initial window resize announcement %dx%d (window %u)",
                bw, bh, (unsigned int)window->id);
    }
}

void OHOS_SyncSurfaceSize(SDL_VideoDevice *_this)
{
    SDL_Window *window;
    SDL_WindowData *data;
    void *native = NULL;
    int bw = 0, bh = 0;
    bool changed = false;

#ifdef SDL_VIDEO_OPENGL_EGL
    /* Retry a GL context restore that failed during an EGL surface rebuild. */
    OHOS_TryEGLContextRestore(_this);
#endif

    OHOS_GetBridgeWindowSize(&bw, &bh);
    if (bw <= 0 || bh <= 0) {
        return;
    }

    for (window = _this->windows; window; window = window->next) {
        if (window->is_destroying) {
            continue;
        }
        data = window->internal;
        if (!native && data) {
            native = data->native_window;
        }
        bool initial = data && !data->initial_resize_announced;
        if (!initial && window->w == bw && window->h == bh) {
            continue;
        }
        OHOS_AnnounceWindowResize(window, data, bw, bh, initial);
        changed = true;
    }

    /* Re-pin buffer geometry now. The EGL surface itself cannot be resized here
     * (this is the render thread's event pump, and tearing the current surface
     * down mid-frame made the picture freeze); it is rebuilt lazily from the GL
     * thread's pre-render hooks (see OHOS_GL_SetSwapInterval / SwapWindow). */
    if (!changed) {
        return;
    }
    OHOS_ApplyBufferGeometry(native, bw, bh);
}

#endif // SDL_VIDEO_DRIVER_OHOS
