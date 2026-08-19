#pragma once

#include <stddef.h>

// totalBytes is the amount already accepted before the current chunk.
bool webUploadFits(size_t totalBytes, size_t currentChunkBytes, size_t limitBytes);
