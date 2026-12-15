#include "atlas.h"

#include <stdlib.h>

enum { ATLAS_SIZE = 2048, ATLAS_MIN_SIZE = 256, ATLAS_PADDING = 1, ATLAS_PAGE_LIMIT = 8 };

struct AtlasEntry {
    GpuImage *owner;
    AtlasPage *page;
    AtlasEntry *next_owner;
    AtlasEntry *previous_page;
    AtlasEntry *next_page;
    ImageView pixels;
    PixelRect source;
    RectPlacement placement;
    uint64_t order;
};

struct AtlasPage {
    AtlasPage *next;
    AtlasEntry *entries;
    GpuTexture *texture;
    MaxRects packing;
    size_t count;
    int used_area;
    int reclaimed_area;
    int size;
    bool linear;
    bool fragmented;
};

static GpuTexture *page_texture(const Atlas *atlas, int size)
{
    SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = (Uint32)size, .height = (Uint32)size,
        .layer_count_or_depth = 1, .num_levels = 1,
    };
    return gpu_texture_create(atlas->draw->device, &info);
}

static AtlasPage *new_page(Atlas *atlas, bool linear, int minimum)
{
    if (atlas->page_count >= ATLAS_PAGE_LIMIT) {
        return NULL;
    }
    AtlasPage *page = calloc(1, sizeof *page);
    if (!page) {
        return NULL;
    }
    for (int size = ATLAS_SIZE; size >= ATLAS_MIN_SIZE && size >= minimum; size /= 2) {
        page->texture = page_texture(atlas, size);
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
    page->linear = linear;
    page->next = atlas->pages;
    atlas->pages = page;
    ++atlas->page_count;
    return page;
}

static AtlasLocation entry_location(const AtlasEntry *entry)
{
    PixelRect padded = entry->placement.rectangle;
    return (AtlasLocation){
        .texture = entry->page->texture,
        .rectangle = {padded.x + ATLAS_PADDING, padded.y + ATLAS_PADDING,
                      padded.width - 2 * ATLAS_PADDING, padded.height - 2 * ATLAS_PADDING},
        .page_size = entry->page->size, .rotated = entry->placement.rotated,
    };
}

static bool same_region(PixelRect a, PixelRect b)
{
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

bool atlas_place(Atlas *atlas, GpuImage *image, ImageView backing, PixelRect rectangle, bool linear,
                 AtlasLocation *location)
{
    if (image->dynamic || rectangle.width > ATLAS_SIZE - 2 * ATLAS_PADDING ||
        rectangle.height > ATLAS_SIZE - 2 * ATLAS_PADDING ||
        rectangle.width * rectangle.height > ATLAS_SIZE * ATLAS_SIZE / 4) {
        return false;
    }
    for (AtlasEntry *entry = image->placements; entry; entry = entry->next_owner) {
        if (entry->page->linear == linear && same_region(entry->source, rectangle)) {
            *location = entry_location(entry);
            return true;
        }
    }
    int width = rectangle.width + 2 * ATLAS_PADDING;
    int height = rectangle.height + 2 * ATLAS_PADDING;
    AtlasPage *page = NULL;
    RectPlacement placement = {0};
    for (AtlasPage *candidate = atlas->pages; candidate; candidate = candidate->next) {
        if (candidate->linear != linear) {
            continue;
        }
        RectPlacement fit;
        if (!maxrects_find(&candidate->packing, width, height, &fit)) {
            candidate->fragmented |= candidate->reclaimed_area > 0;
        } else if (!page || maxrects_better(fit, placement)) {
            page = candidate;
            placement = fit;
        }
    }
    if (!page) {
        page = new_page(atlas, linear, width > height ? width : height);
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
    GpuUploadRegion destination = {.x = placement.rectangle.x, .y = placement.rectangle.y,
                                   .padding = ATLAS_PADDING, .rotated = placement.rotated};
    if (!gpu_texture_upload(atlas->draw, page->texture, pixels, destination) ||
        !maxrects_commit(&page->packing, placement)) {
        free(entry);
        return false;
    }
    *entry = (AtlasEntry){.owner = image, .page = page, .next_owner = image->placements, .next_page = page->entries,
                          .pixels = pixels, .source = rectangle, .placement = placement, .order = ++atlas->last_order};
    if (page->entries) {
        page->entries->previous_page = entry;
    }
    page->entries = entry;
    ++page->count;
    page->used_area += placement.rectangle.width * placement.rectangle.height;
    image->placements = entry;
    *location = entry_location(entry);
    return true;
}

void atlas_forget(GpuImage *image)
{
    AtlasEntry *entry = image->placements;
    image->placements = NULL;
    while (entry) {
        AtlasEntry *next = entry->next_owner;
        AtlasPage *page = entry->page;
        if (entry->previous_page) {
            entry->previous_page->next_page = entry->next_page;
        } else {
            page->entries = entry->next_page;
        }
        if (entry->next_page) {
            entry->next_page->previous_page = entry->previous_page;
        }
        --page->count;
        int area = entry->placement.rectangle.width * entry->placement.rectangle.height;
        page->used_area -= area;
        page->reclaimed_area += area;
        page->fragmented |= page->reclaimed_area >= page->size * page->size / 4;
        free(entry);
        entry = next;
    }
}

static void destroy_page(AtlasPage *page)
{
    AtlasEntry *entry = page->entries;
    while (entry) {
        AtlasEntry *next = entry->next_page;
        AtlasEntry **owner = &entry->owner->placements;
        while (*owner != entry) {
            owner = &(*owner)->next_owner;
        }
        *owner = entry->next_owner;
        free(entry);
        entry = next;
    }
    gpu_texture_release(page->texture);
    maxrects_destroy(&page->packing);
    free(page);
}

void atlas_destroy(Atlas *atlas)
{
    while (atlas->pages) {
        AtlasPage *page = atlas->pages;
        atlas->pages = page->next;
        destroy_page(page);
    }
    *atlas = (Atlas){0};
}

typedef struct {
    AtlasEntry *entry;
    RectPlacement to;
} AtlasMove;

static int compare_size(const void *left, const void *right)
{
    const AtlasEntry *a = ((const AtlasMove *)left)->entry, *b = ((const AtlasMove *)right)->entry;
    int longest_a = a->source.width > a->source.height ? a->source.width : a->source.height;
    int longest_b = b->source.width > b->source.height ? b->source.width : b->source.height;
    if (longest_a != longest_b) {
        return longest_b - longest_a;
    }
    int area = b->source.width * b->source.height - a->source.width * a->source.height;
    if (area) {
        return area;
    }
    return (a->order > b->order) - (a->order < b->order);
}

static void repack_page(Atlas *atlas, AtlasPage *page)
{
    AtlasMove *moves = malloc(page->count * sizeof *moves);
    MaxRects packing = {0};
    GpuTexture *texture = NULL;
    uint8_t *rgba = NULL;
    if (!moves || !maxrects_init(&packing, page->size, page->size)) {
        goto done;
    }
    size_t count = 0;
    for (AtlasEntry *entry = page->entries; entry; entry = entry->next_page) {
        moves[count++] = (AtlasMove){.entry = entry};
    }
    qsort(moves, count, sizeof *moves, compare_size);
    for (size_t i = 0; i < count; ++i) {
        ImageView image = moves[i].entry->pixels;
        if (!maxrects_find(&packing, image.width + 2 * ATLAS_PADDING, image.height + 2 * ATLAS_PADDING, &moves[i].to) ||
            !maxrects_commit(&packing, moves[i].to)) {
            goto done;
        }
    }
    texture = page_texture(atlas, page->size);
    size_t pitch = (size_t)page->size * 4;
    rgba = calloc((size_t)page->size, pitch);
    if (!texture || !rgba) {
        goto done;
    }
    for (size_t i = 0; i < count; ++i) {
        RectPlacement to = moves[i].to;
        uint8_t *destination = rgba + (size_t)to.rectangle.y * pitch + (size_t)to.rectangle.x * 4;
        gpu_copy_pixels(destination, pitch, moves[i].entry->pixels, ATLAS_PADDING, to.rotated, false);
    }
    ImageView view = {rgba, pitch, page->size, page->size};
    if (!gpu_texture_upload(atlas->draw, texture, view, (GpuUploadRegion){0})) {
        goto done;
    }
    for (size_t i = 0; i < count; ++i) {
        moves[i].entry->placement = moves[i].to;
    }
    gpu_texture_release(page->texture);
    page->texture = texture;
    texture = NULL;
    maxrects_destroy(&page->packing);
    page->packing = packing;
    packing = (MaxRects){0};
    page->reclaimed_area = 0;
    ++atlas->repacks;

done:
    gpu_texture_release(texture);
    maxrects_destroy(&packing);
    free(rgba);
    free(moves);
}

void atlas_maintain(Atlas *atlas)
{
    AtlasPage **link = &atlas->pages;
    while (*link) {
        AtlasPage *page = *link;
        if (!page->count) {
            *link = page->next;
            --atlas->page_count;
            destroy_page(page);
            continue;
        }
        if (page->fragmented) {
            repack_page(atlas, page);
            page->fragmented = false;
        }
        link = &page->next;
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
