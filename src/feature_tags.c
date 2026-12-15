#include "feature_tags.h"
#include "wire.h"

enum { FEATURE_TAG_LIMIT = 128, FEATURE_TAG_LENGTH = 96 };

static bool valid_tag(Text tag)
{
    if (!tag.length || tag.length > FEATURE_TAG_LENGTH) {
        return false;
    }
    for (size_t i = 0; i < tag.length; ++i) {
        char code = tag.data[i];
        if ((code < 'a' || code > 'z') && (code < '0' || code > '9') &&
            code != '-' && code != '_' && code != '.') {
            return false;
        }
    }
    return true;
}

const char *feature_tags_read(Heap *heap, Arena *arena, Value tags, HostPlatform platform,
                              bool packaged, FeatureTags *result)
{
    if (tags.kind != VALUE_ARRAY && tags.kind != VALUE_NIL) {
        return "feature tags must be an array";
    }
    size_t count = wire_count(heap, tags);
    Text os = platform_tag(platform);
    if (packaged && tags.kind != VALUE_NIL &&
        (!count || !text_equal(wire_text(wire_at(heap, tags, 0)), os))) {
        return "the platform must be the first packaged feature tag";
    }
    if (count > FEATURE_TAG_LIMIT + (size_t)packaged) {
        return "too many feature tags";
    }
    Text *entries = arena_alloc(arena, (count + 1) * sizeof *entries);
    if (!entries) {
        return "cannot allocate feature tags";
    }
    entries[0] = os;
    size_t unique = 1;
    for (size_t i = 0; i < count; ++i) {
        Text tag = wire_text(wire_at(heap, tags, i));
        if (!valid_tag(tag)) {
            return "feature tags must use lowercase letters, digits, dots, underscores or hyphens";
        }
        for (HostPlatform reserved = HOST_LINUX; reserved < HOST_PLATFORM_COUNT; ++reserved) {
            if (reserved != platform && text_equal(tag, platform_tag(reserved))) {
                return "feature tags cannot contain a different platform";
            }
        }
        size_t index = 0;
        while (index < unique && !text_equal(tag, entries[index])) {
            ++index;
        }
        if (index == unique) {
            entries[unique++] = tag;
        }
    }
    *result = (FeatureTags){entries, unique};
    return NULL;
}
