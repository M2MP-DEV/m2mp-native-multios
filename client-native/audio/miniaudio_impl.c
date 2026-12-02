/* SPDX-License-Identifier: MIT */
/* miniaudio and stb_vorbis implementation (one translation unit).
   stb_vorbis first as header only: miniaudio then decodes OGG Vorbis. */
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

#define MA_NO_GENERATION     /* no waveform/noise generators */
#define MA_NO_ENCODING       /* playback only */
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
