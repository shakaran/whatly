// whisper.cpp always refers to this Apple-only encoder, which would load a library
// named by an environment variable. Whatly does not include it.
#include "aneforge/whisper-aneforge.h"

whisper_aneforge_context *whisper_aneforge_init(const char *) { return nullptr; }
void whisper_aneforge_encode(whisper_aneforge_context *, int64_t, int64_t,
                             const float *, float *) {}
void whisper_aneforge_free(whisper_aneforge_context *) {}
