#include "atlas.h"

#include <stdlib.h>
#include <string.h>

enum { ATLAS_SIZE = 2048, ATLAS_MIN_SIZE = 256, ATLAS_PADDING = 1, ATLAS_RECLAIM_BUDGET = 128 };

struct AtlasEntry {
    AtlasPage *page;
    AtlasEntry *next_owner;
    AtlasEntry **owner_link;
    AtlasEntry *previous_page;
    AtlasEntry *next_page;
    PixelRect source;
    PixelRect packed;
    uint64_t retire_after;
    bool rotated;
};

struct AtlasPage {
    Atlas *atlas;
    AtlasPage *next;
    AtlasEntry *entries;
    GpuTexture *texture;
    MaxRects packing;
    size_t live;
    size_t retired;
    uint64_t last_use;
    int used_area;
    int size;
};

static AtlasPage *new_page(Atlas *atlas, int minimum)
{
    AtlasPage *page = calloc(1, sizeof *page);
    if (!page) {
        return NULL;
    }
    for (int size = ATLAS_SIZE; size >= ATLAS_MIN_SIZE && size >= minimum; size /= 2) {
        SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = (Uint32)size, .height = (Uint32)size,
            .layer_count_or_depth = 1, .num_levels = 1,
        };
        page->texture = gpu_texture_create(atlas->draw, &info);
        if (page->texture) {
            page->size = size;
            break;
        }
    }
    if (!page->texture || !maxrects_init(&page->packing, page->size, page->size)) {
        gpu_texture_release(page->texture);
        free(page);
        return NULL;
    }
    page->atlas = atlas;
    page->next = atlas->pages;
    atlas->pages = page;
    ++atlas->page_count;
    return page;
}

static bool contains(PixelRect outer, PixelRect inner)
{
    return inner.x >= outer.x && inner.y >= outer.y &&
           inner.x + inner.width <= outer.x + outer.width && inner.y + inner.height <= outer.y + outer.height;
}

static AtlasLocation use_entry(AtlasEntry *entry, PixelRect rectangle)
{
    AtlasPage *page = entry->page;
    page->atlas->recording = true;
    page->last_use = page->atlas->submitted + 1;
    int x = rectangle.x - entry->source.x, y = rectangle.y - entry->source.y;
    int left = entry->packed.x + ATLAS_PADDING, top = entry->packed.y + ATLAS_PADDING;
    PixelRect region = entry->rotated ?
        (PixelRect){left + entry->source.height - y - rectangle.height, top + x, rectangle.height, rectangle.width} :
        (PixelRect){left + x, top + y, rectangle.width, rectangle.height};
    return (AtlasLocation){page->texture, region, page->size, entry->rotated};
}

bool atlas_find(Atlas *atlas, GpuImage *image, PixelRect rectangle, bool allow_rotation, AtlasLocation *location)
{
    for (AtlasEntry *entry = image->placements; entry; entry = entry->next_owner) {
        if (entry->page->atlas == atlas && (allow_rotation || !entry->rotated) && contains(entry->source, rectangle)) {
            *location = use_entry(entry, rectangle);
            return true;
        }
    }
    return false;
}

bool atlas_place(Atlas *atlas, SDL_GPUCommandBuffer *commands, GpuImage *image, ImageView backing,
                 PixelRect rectangle, AtlasLocation *location)
{
    if (atlas_find(atlas, image, rectangle, true, location)) {
        return true;
    }
    if (image->dynamic || (image->texture && image->texture->owner == atlas->draw) ||
        rectangle.width <= 0 || rectangle.height <= 0 ||
        rectangle.width > ATLAS_SIZE - 2 * ATLAS_PADDING || rectangle.height > ATLAS_SIZE - 2 * ATLAS_PADDING ||
        rectangle.width * rectangle.height > ATLAS_SIZE * ATLAS_SIZE / 4) {
        return false;
    }
    int width = rectangle.width + 2 * ATLAS_PADDING;
    int height = rectangle.height + 2 * ATLAS_PADDING;
    AtlasPage *page = NULL;
    RectPlacement placement = {0};
    for (AtlasPage *candidate = atlas->pages; candidate; candidate = candidate->next) {
        if (!candidate->live && candidate->retired) {
            continue;
        }
        RectPlacement fit;
        if (maxrects_find(&candidate->packing, width, height, &fit) && (!page || maxrects_better(fit, placement))) {
            page = candidate;
            placement = fit;
        }
    }
    if (!page) {
        page = new_page(atlas, width > height ? width : height);
        if (!page || !maxrects_find(&page->packing, width, height, &placement)) {
            return false;
        }
    }
    AtlasEntry *entry = malloc(sizeof *entry);
    if (!entry) {
        return false;
    }
    ImageView pixels = {
        .pixels = backing.pixels + (size_t)rectangle.y * backing.stride + (size_t)rectangle.x * 4,
        .stride = backing.stride, .width = rectangle.width, .height = rectangle.height,
    };
    PixelRect packed = placement.rectangle;
    GpuUploadRegion destination = {.x = packed.x, .y = packed.y, .padding = ATLAS_PADDING, .rotated = placement.rotated};
    if (!gpu_texture_upload(atlas->draw, page->texture, pixels, destination, commands) ||
        !maxrects_commit(&page->packing, placement)) {
        free(entry);
        return false;
    }
    *entry = (AtlasEntry){.page = page, .next_owner = image->placements, .owner_link = &image->placements,
                          .next_page = page->entries, .source = rectangle, .packed = packed, .rotated = placement.rotated};
    if (entry->next_owner) {
        entry->next_owner->owner_link = &entry->next_owner;
    }
    if (page->entries) {
        page->entries->previous_page = entry;
    }
    page->entries = entry;
    ++page->live;
    page->used_area += packed.width * packed.height;
    image->placements = entry;
    *location = use_entry(entry, rectangle);
    return true;
}

static void unlink_owner(AtlasEntry *entry)
{
    *entry->owner_link = entry->next_owner;
    if (entry->next_owner) {
        entry->next_owner->owner_link = entry->owner_link;
    }
    entry->owner_link = NULL;
    entry->next_owner = NULL;
}

void atlas_forget(GpuImage *image)
{
    while (image->placements) {
        AtlasEntry *entry = image->placements;
        unlink_owner(entry);
        AtlasPage *page = entry->page;
        Atlas *atlas = page->atlas;
        if (entry->previous_page) {
            entry->previous_page->next_page = entry->next_page;
        } else {
            page->entries = entry->next_page;
        }
        if (entry->next_page) {
            entry->next_page->previous_page = entry->previous_page;
        }
        --page->live;
        ++page->retired;
        page->used_area -= entry->packed.width * entry->packed.height;
        entry->previous_page = entry->next_page = NULL;
        entry->retire_after = page->last_use;
        if (atlas->last_retired) {
            atlas->last_retired->next_page = entry;
        } else {
            atlas->retired = entry;
        }
        atlas->last_retired = entry;
    }
}

static void destroy_page(AtlasPage *page)
{
    AtlasEntry *entry = page->entries;
    while (entry) {
        AtlasEntry *next = entry->next_page;
        unlink_owner(entry);
        free(entry);
        entry = next;
    }
    gpu_texture_release(page->texture);
    maxrects_destroy(&page->packing);
    free(page);
}

void atlas_destroy(Atlas *atlas)
{
    for (size_t i = 0; i < atlas->submission_count; ++i) {
        SDL_ReleaseGPUFence(atlas->draw->device, atlas->submissions[i]);
    }
    free(atlas->submissions);
    while (atlas->retired) {
        AtlasEntry *entry = atlas->retired;
        atlas->retired = entry->next_page;
        free(entry);
    }
    while (atlas->pages) {
        AtlasPage *page = atlas->pages;
        atlas->pages = page->next;
        destroy_page(page);
    }
    *atlas = (Atlas){0};
}

void atlas_submitted(Atlas *atlas, SDL_GPUFence *fence)
{
    if (!fence || atlas->submission_count == SIZE_MAX ||
        !reserve(&atlas->submissions, &atlas->submission_capacity, atlas->submission_count + 1,
                 sizeof *atlas->submissions)) {
        if (fence) {
            SDL_ReleaseGPUFence(atlas->draw->device, fence);
        }
        GpuDraw *draw = atlas->draw;
        uint64_t reclaims = atlas->reclaims;
        atlas_destroy(atlas);
        atlas->draw = draw;
        atlas->reclaims = reclaims;
        return;
    }
    atlas->submissions[atlas->submission_count++] = fence;
    ++atlas->submitted;
    atlas->recording = false;
}

void atlas_maintain(Atlas *atlas)
{
    size_t completed = 0;
    while (completed < atlas->submission_count && completed < ATLAS_RECLAIM_BUDGET &&
           SDL_QueryGPUFence(atlas->draw->device, atlas->submissions[completed])) {
        SDL_ReleaseGPUFence(atlas->draw->device, atlas->submissions[completed++]);
    }
    if (completed) {
        atlas->completed += completed;
        atlas->submission_count -= completed;
        if (atlas->submission_count) {
            memmove(atlas->submissions, atlas->submissions + completed, atlas->submission_count * sizeof *atlas->submissions);
        }
    }
    // Retired texels can be written again only after earlier draws have finished.
    for (unsigned budget = ATLAS_RECLAIM_BUDGET; budget && atlas->retired; --budget) {
        AtlasEntry *entry = atlas->retired;
        AtlasPage *page = entry->page;
        if (entry->retire_after > atlas->completed ||
            (page->live && !maxrects_release(&page->packing, entry->packed))) {
            break;
        }
        atlas->retired = entry->next_page;
        if (!atlas->retired) {
            atlas->last_retired = NULL;
        }
        --page->retired;
        atlas->reclaims += page->live != 0;
        free(entry);
    }
    AtlasPage **link = &atlas->pages;
    while (*link) {
        AtlasPage *page = *link;
        if (!page->live && !page->retired) {
            *link = page->next;
            --atlas->page_count;
            destroy_page(page);
        } else {
            link = &page->next;
        }
    }
}

AtlasUsage atlas_usage(const Atlas *atlas)
{
    AtlasUsage usage = {.pages = atlas->page_count};
    for (const AtlasPage *page = atlas->pages; page; page = page->next) {
        usage.used_pixels += (uint64_t)page->used_area;
        usage.capacity_pixels += (uint64_t)page->size * (uint64_t)page->size;
    }
    return usage;
}
