#include "upload_policy.h"

bool webUploadFits(size_t totalBytes, size_t currentChunkBytes, size_t limitBytes) {
  return totalBytes <= limitBytes && currentChunkBytes <= limitBytes - totalBytes;
}
