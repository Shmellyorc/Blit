#ifndef BLIT_GAME_PACKAGE_H
#define BLIT_GAME_PACKAGE_H

#include "archive.h"
#include "heap.h"

#define BLIT_GAME_PROGRAM ".blit/program.blc"
#define BLIT_GAME_MANIFEST ".blit/publish.json"
#define BLIT_GAME_NOTICES ".blit/licenses.txt"
#define BLIT_GAME_BACKEND ".blit/backend"
#define BLIT_GAME_NATIVE "blit-native.so"
#define BLIT_XPACK_MANIFEST ".blit/xpack.json"

const char *game_package_key(uint8_t key[ARCHIVE_KEY_LENGTH]);
const char *game_package_launch(const char *player, const char *pack, const char *destination,
                                bool embedded, bool encrypted);
const char *game_package_bundle_info(const char *pack, const char *descriptor, bool embedded, bool encrypted);
const char *game_package_open(const char *executable, Archive **archive, char **root, char *message, size_t size);
const char *game_package_manifest(Archive *archive, Heap *heap, Value *metadata);

#endif
