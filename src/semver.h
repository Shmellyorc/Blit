#ifndef BLIT_SEMVER_H
#define BLIT_SEMVER_H

#include "source.h"

typedef struct {
    uint32_t major, minor, patch;
    Text prerelease;
} Semver;

bool semver_parse(Text text, Semver *version);
int semver_compare(Semver left, Semver right);
bool semver_range(Text expression, const Semver *version, bool *matches);

#endif
