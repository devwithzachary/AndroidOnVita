/* SPDX-License-Identifier: MIT */
/*
 * vita_gles2_shim.c - Thin /vendor/lib/egl/libGLESv2_vita.so shim
 *
 * Keeps a live DT_NEEDED reference to /vendor/lib/libvita_gles_core.so so
 * Android's sphal EGL loader resolves all GLES 2.0 entry points from the
 * single shared SGX543 core library in /vendor/lib/.
 */

#include "vita_gl_internal.h"

VITA_GL_EXPORT void *vita_glesv2_core_anchor(const char *name) {
    return vita_gl_get_proc_address(name);
}
