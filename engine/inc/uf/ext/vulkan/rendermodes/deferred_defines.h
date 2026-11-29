#pragma once

// What the deferred pass and the shaders that read its visibility buffer have to agree on, in one place: this is plain preprocessor on purpose, the renderer (deferred.cpp) and the Slang
// shaders (common/macros.slangh, `-I engine/inc`) include the same file, and the build tracks it from both sides (the C++ dependency files and the shaders' `.spv.d`), so changing a value
// here rebuilds the renderer and the shaders that were built for the old one.

// 1: the base pass writes which triangle a pixel is, and the deferred pass fetches its vertices and shades from them (the visibility buffer)
// 0: the base pass writes the UVs and the normals themselves into attachments
#ifndef UF_DEFERRED_BARYCENTRIC
	#define UF_DEFERRED_BARYCENTRIC 1
#endif

// (with UF_DEFERRED_BARYCENTRIC) how the deferred pass gets the barycentric coordinates of the pixel in its triangle
// 1: it rebuilds them from the depth buffer and the vertices of the triangle (which are skinned there, see SKIN_VERTICES): no attachment, no extension
// 0: the base pass writes them, from the hardware (VK_KHR_fragment_shader_barycentric), into an attachment the deferred pass reads: one more attachment and binding
#ifndef UF_DEFERRED_BARYCENTRIC_CALCULATE
	#define UF_DEFERRED_BARYCENTRIC_CALCULATE 1
#endif
