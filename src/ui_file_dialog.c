#include "ui_file_dialog.h"
#include "ui_internal.h"
#include "file_system.h"
#include "paths.h"

#include <stdlib.h>
#include <string.h>

enum FilePart {
    FILE_BODY, FILE_NAVIGATION, FILE_UP, FILE_LOCATION, FILE_GO, FILE_ENTRIES,
    FILE_ACTIONS, FILE_STATUS, FILE_CANCEL, FILE_CHOOSE, FILE_PART_COUNT,
};

typedef struct {
    char *name;
    FileKind kind;
} UiFileEntry;

struct UiFileDialog {
    UiNode *parts[FILE_PART_COUNT];
    UiFileEntry *entries;
    size_t count;
    char *location;
    char *result;
    Text extension;
    int64_t id_base;
    bool directories;
};

static bool valid_path_text(Text text)
{
    if (text.length > 65536) return false;
    for (size_t i = 0; i < text.length;) {
        size_t width = utf8_width(text.data + i, text.length - i);
        if (!width || !text.data[i]) return false;
        i += width;
    }
    return true;
}

static char lower_ascii(char ch)
{
    return ch >= 'A' && ch <= 'Z' ? (char)(ch + ('a' - 'A')) : ch;
}

static bool matches_extension(const UiFileDialog *dialog, const char *path)
{
    if (!dialog->extension.length) return true;
    Text extension = path_extension(path);
    if (extension.length != dialog->extension.length) return false;
    for (size_t i = 0; i < extension.length; ++i) {
        if (lower_ascii(extension.data[i]) != lower_ascii(dialog->extension.data[i])) return false;
    }
    return true;
}

static void free_entries(UiFileEntry *entries, size_t count)
{
    for (size_t i = 0; i < count; ++i) free(entries[i].name);
    free(entries);
}

void ui_free_file_dialog(UiFileDialog *dialog)
{
    if (!dialog) return;
    free_entries(dialog->entries, dialog->count);
    free(dialog->location);
    free(dialog->result);
    free((char *)dialog->extension.data);
    free(dialog);
}

UiNode *ui_file_dialog_owner(const UiNode *part)
{
    for (; part && part->parent; part = part->parent) {
        if (part->parent->kind == UI_FILEDIALOG && part->private_child) return part->parent;
    }
    return NULL;
}

Text ui_file_dialog_location(const UiNode *node)
{
    return text_from_cstr(node->node_overrides->file_dialog->location);
}

Text ui_file_dialog_result(const UiNode *node)
{
    const char *result = node->node_overrides->file_dialog->result;
    return result ? text_from_cstr(result) : (Text){0};
}

UiNode *ui_file_dialog_initial_focus(const UiNode *node)
{
    return node->node_overrides->file_dialog->parts[FILE_ENTRIES];
}

static const char *list_entries(UiFileDialog *dialog, const char *location, UiFileEntry **result, size_t *count)
{
    FileNames names = {0};
    if (file_list(location, &names)) return "Could not read that folder.";
    const char *failure = NULL;
    if (names.count > UI_ITEM_LIMIT) failure = "This folder exceeds the file dialog item limit.";
    UiFileEntry *entries = !failure && names.count ? calloc(names.count, sizeof *entries) : NULL;
    if (!failure && names.count && !entries) failure = "out of memory listing folder entries";
    for (size_t i = 0; i < names.count && !failure; ++i) {
        Text name = text_from_cstr(names.data[i]);
        if (name.length >= 4096 || !valid_path_text(name) || memchr(name.data, '\\', name.length)) continue;
        char *path = path_combine(location, name);
        if (!path) {
            failure = "out of memory resolving a folder entry";
            break;
        }
        FileInfo info;
        int status = file_info(path, &info);
        free(path);
        if (status || (info.kind != FILE_DIRECTORY &&
            (info.kind != FILE_REGULAR || dialog->directories || !matches_extension(dialog, names.data[i])))) continue;
        char *label = names.data[i];
        if (info.kind == FILE_DIRECTORY) {
            label = realloc(label, name.length + 2);
            if (!label) {
                failure = "out of memory labeling a folder entry";
                break;
            }
            label[name.length] = '/';
            label[name.length + 1] = '\0';
        }
        names.data[i] = NULL;
        entries[(*count)++] = (UiFileEntry){label, info.kind};
    }
    file_names_destroy(&names);
    if (failure) free_entries(entries, *count);
    else *result = entries;
    return failure;
}

static const char *browse(UiFileDialog *dialog, char *location)
{
    UiFileEntry *entries = NULL;
    size_t count = 0;
    const char *failure = list_entries(dialog, location, &entries, &count);
    if (failure) {
        free(location);
        return failure;
    }
    UiItemSpec *items = count ? malloc(count * sizeof *items) : NULL;
    if (count && !items) {
        free_entries(entries, count);
        free(location);
        return "out of memory preparing file dialog rows";
    }
    int64_t base = dialog->id_base ? 0 : UI_ITEM_LIMIT;
    size_t row = 0;
    for (unsigned pass = 0; pass < 2; ++pass) {
        FileKind kind = pass == 0 ? FILE_DIRECTORY : FILE_REGULAR;
        for (size_t i = 0; i < count; ++i) {
            if (entries[i].kind == kind)
                items[row++] = (UiItemSpec){.id = base + (int64_t)i, .text = text_from_cstr(entries[i].name)};
        }
    }
    UiNode *list = dialog->parts[FILE_ENTRIES];
    failure = ui_set_items(list, items, count, (Vec2){0, 26}, false);
    free(items);
    if (failure) {
        free_entries(entries, count);
        free(location);
        return failure;
    }
    free_entries(dialog->entries, dialog->count);
    free(dialog->location);
    dialog->entries = entries;
    dialog->count = count;
    dialog->location = location;
    dialog->id_base = base;
    ui_set_scroll(list, (Vec2){0});
    UiNode *up = dialog->parts[FILE_UP];
    UiStyle style = up->authored_style;
    style.enabled = !text_equal(path_dirname(location), text_from_cstr(location));
    failure = ui_set_style(up, style, 0);
    if (!failure) failure = ui_set_text(dialog->parts[FILE_LOCATION], text_from_cstr(location));
    if (!failure) failure = ui_set_text(dialog->parts[FILE_STATUS], count ? (Text){0} : text_from_cstr("No matching entries."));
    return failure;
}

static const char *resolve_location(const char *base, Text text, char **result)
{
    if (!valid_path_text(text)) return "Enter a valid UTF-8 path.";
    const char *failure = path_project(base, text, result);
    if (!failure && !valid_path_text(text_from_cstr(*result))) {
        free(*result);
        *result = NULL;
        return "The resolved path is too long or contains invalid UTF-8.";
    }
    return failure;
}

const char *ui_set_file_dialog_location(UiNode *node, Text location)
{
    if (node->kind != UI_FILEDIALOG) return "expected a FileDialog";
    UiFileDialog *dialog = node->node_overrides->file_dialog;
    char *path;
    const char *failure = resolve_location(dialog->location, location, &path);
    return failure ? failure : browse(dialog, path);
}

const char *ui_refresh_file_dialog(UiNode *node)
{
    UiFileDialog *dialog = node->node_overrides->file_dialog;
    free(dialog->result);
    dialog->result = NULL;
    const char *failure = ui_set_file_dialog_location(node, text_from_cstr("."));
    return failure ? ui_set_text(dialog->parts[FILE_STATUS], text_from_cstr(failure)) : NULL;
}

static const UiFileEntry *selected_entry(const UiFileDialog *dialog, bool active)
{
    UiCollection *list = dialog->parts[FILE_ENTRIES]->node_overrides->collection;
    size_t row = active ? list->active : list->single;
    if (row >= list->count) return NULL;
    int64_t id = list->items[row].id - dialog->id_base;
    return id >= 0 && (uint64_t)id < dialog->count ? &dialog->entries[id] : NULL;
}

static const char *accept_path(UiFileDialog *dialog, char *path, bool *close)
{
    FileInfo info;
    FileKind required = dialog->directories ? FILE_DIRECTORY : FILE_REGULAR;
    if (file_info(path, &info) || info.kind != required) {
        free(path);
        return dialog->directories ? "Choose an existing folder." : "Choose an existing file.";
    }
    if (!dialog->directories && !matches_extension(dialog, path)) {
        free(path);
        return "That file does not match the requested extension.";
    }
    free(dialog->result);
    dialog->result = path;
    *close = true;
    return NULL;
}

const char *ui_file_dialog_action(UiNode *node, UiNode *part, bool *close)
{
    UiFileDialog *dialog = node->node_overrides->file_dialog;
    UiNode **parts = dialog->parts;
    *close = false;
    const char *failure = NULL;
    if (part == parts[FILE_CANCEL]) {
        *close = true;
    } else if (part == parts[FILE_UP]) {
        failure = ui_set_file_dialog_location(node, text_from_cstr(".."));
    } else if (part == parts[FILE_LOCATION] || part == parts[FILE_GO]) {
        char *path;
        failure = resolve_location(dialog->location, ui_text(parts[FILE_LOCATION]), &path);
        if (!failure) {
            FileInfo info;
            if (!dialog->directories && !file_info(path, &info) && info.kind == FILE_REGULAR)
                failure = accept_path(dialog, path, close);
            else failure = browse(dialog, path);
        }
    } else if (part == parts[FILE_ENTRIES] || part == parts[FILE_CHOOSE] || part == node) {
        bool active = part == parts[FILE_ENTRIES];
        const UiFileEntry *entry = selected_entry(dialog, active);
        if (!entry && active) return NULL;
        if (!entry && !dialog->directories) {
            failure = "Choose a file from the list.";
        } else {
            char *path;
            failure = resolve_location(dialog->location, text_from_cstr(entry ? entry->name : "."), &path);
            if (!failure && entry && entry->kind == FILE_DIRECTORY && (active || !dialog->directories))
                failure = browse(dialog, path);
            else if (!failure) failure = accept_path(dialog, path, close);
        }
    }
    return failure ? ui_set_text(parts[FILE_STATUS], text_from_cstr(failure)) : NULL;
}

typedef struct {
    UiKind kind;
    enum FilePart parent;
    const char *label;
    const char *variation;
    bool wide;
    bool tall;
} FilePartLayout;

static const FilePartLayout layout[FILE_PART_COUNT] = {
    [FILE_BODY] = {UI_VBOX, FILE_PART_COUNT, "", "file_dialog.body", true, true},
    [FILE_NAVIGATION] = {UI_HBOX, FILE_BODY, "", "file_dialog.navigation", true, false},
    [FILE_UP] = {UI_BUTTON, FILE_NAVIGATION, "Up", "file_dialog.up", false, false},
    [FILE_LOCATION] = {UI_TEXTBOX, FILE_NAVIGATION, "", "file_dialog.location", true, false},
    [FILE_GO] = {UI_BUTTON, FILE_NAVIGATION, "Go", "file_dialog.go", false, false},
    [FILE_ENTRIES] = {UI_LISTVIEW, FILE_BODY, "", "file_dialog.entries", true, true},
    [FILE_ACTIONS] = {UI_HBOX, FILE_BODY, "", "file_dialog.actions", true, false},
    [FILE_STATUS] = {UI_LABEL, FILE_ACTIONS, "", "file_dialog.status", true, false},
    [FILE_CANCEL] = {UI_BUTTON, FILE_ACTIONS, "Cancel", "file_dialog.cancel", false, false},
    [FILE_CHOOSE] = {UI_BUTTON, FILE_ACTIONS, "Open", "file_dialog.confirm", false, false},
};

static const char *make_part(Heap *heap, uint64_t frame, AllocationSite site, Value root, UiFileDialog *dialog,
                             enum FilePart index)
{
    const FilePartLayout *part = &layout[index];
    UiStyle style = ui_default_style(part->kind);
    unsigned fields = 0;
    if (part->wide) { style.horizontal = UI_STRETCH; fields |= UI_STYLE_HORIZONTAL; }
    if (part->tall) { style.vertical = UI_STRETCH; fields |= UI_STYLE_VERTICAL; }
    if (part->kind == UI_HBOX || part->kind == UI_VBOX) { style.spacing = 6; fields |= UI_STYLE_SPACING; }
    if (index == FILE_LOCATION) { style.minimum.x = 60; fields |= UI_STYLE_MINIMUM; }
    if (index == FILE_STATUS) style.clip = true;
    Text label = text_from_cstr(index == FILE_CHOOSE && dialog->directories ? "Choose folder" : part->label);
    UiNode *node = NULL;
    const char *failure = ui_create(part->kind, (Text){0}, label, style, fields, &node);
    if (!failure) failure = ui_set_variation(node, text_from_cstr(part->variation));
    if (!failure && index == FILE_ENTRIES) failure = ui_set_items(node, NULL, 0, (Vec2){0, 26}, false);
    if (failure) {
        ui_destroy(node);
        return failure;
    }
    Value child;
    HeapStatus status = heap_make_ui(heap, node, frame, site, &child);
    if (status != HEAP_OK) {
        ui_destroy(node);
        return heap_status_message(status);
    }
    Value parent = part->parent == FILE_PART_COUNT ? root : heap_ui_ref(dialog->parts[part->parent]);
    status = part->parent == FILE_PART_COUNT ? heap_ui_add_private(heap, parent, child) :
                                             heap_ui_add(heap, parent, child, false);
    if (status != HEAP_OK) {
        heap_free(heap, child);
        return heap_status_message(status);
    }
    dialog->parts[index] = node;
    return NULL;
}

const char *ui_prepare_file_dialog_location(const char *root, Text location, char **result)
{
    char *path;
    const char *failure = resolve_location(root, location, &path);
    if (failure) return failure;
    FileInfo info;
    if (file_info(path, &info) || info.kind != FILE_DIRECTORY) {
        free(path);
        return "starting location must be an existing local directory";
    }
    *result = path;
    return NULL;
}

const char *ui_make_file_dialog(Heap *heap, uint64_t frame, AllocationSite site,
                               UiFileDialogOptions options, Value *result)
{
    Text extension = options.extension;
    if (extension.length && extension.data[0] == '.') {
        ++extension.data;
        --extension.length;
    }
    if ((options.extension.length && !extension.length) || extension.length > 64 || !valid_path_text(extension) ||
        (extension.length && (memchr(extension.data, '.', extension.length) || memchr(extension.data, '/', extension.length) ||
                              memchr(extension.data, '\\', extension.length)))) return "expected a single file extension";

    char *location;
    const char *failure = NULL;
    if (options.prepared_location) {
        location = path_combine("", text_from_cstr(options.prepared_location));
        if (!location) return "out of memory copying the file dialog location";
    } else {
        failure = ui_prepare_file_dialog_location(options.root, options.location, &location);
        if (failure) return failure;
    }
    UiFileDialog *dialog = calloc(1, sizeof *dialog);
    if (!dialog) {
        free(location);
        return "out of memory creating a file dialog";
    }
    dialog->location = location;
    dialog->directories = options.directories;
    if (extension.length) {
        char *copy = malloc(extension.length);
        if (!copy) {
            ui_free_file_dialog(dialog);
            return "out of memory copying a file extension";
        }
        memcpy(copy, extension.data, extension.length);
        dialog->extension = (Text){copy, extension.length};
    }

    UiStyle style = ui_default_style(UI_FILEDIALOG);
    if (options.has_size) style.size = options.size;
    UiNode *node = NULL;
    failure = ui_create(UI_FILEDIALOG, options.name, options.title, style, options.has_size ? UI_STYLE_SIZE : 0, &node);
    if (failure) {
        ui_free_file_dialog(dialog);
        return failure;
    }
    node->node_overrides->file_dialog = dialog;
    Value root;
    HeapStatus status = heap_make_ui(heap, node, frame, site, &root);
    if (status != HEAP_OK) {
        ui_destroy(node);
        return heap_status_message(status);
    }
    for (enum FilePart i = FILE_BODY; i < FILE_PART_COUNT && !failure; ++i) failure = make_part(heap, frame, site, root, dialog, i);
    if (!failure) failure = ui_set_text(dialog->parts[FILE_LOCATION], text_from_cstr(location));
    if (failure) heap_free(heap, root);
    else *result = root;
    return failure;
}
