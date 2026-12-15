#ifndef BLIT_LOCALIZATION_H
#define BLIT_LOCALIZATION_H

#include "heap.h"
#include "text_layout.h"

enum { LOCALE_TAG_LIMIT = 128 };

typedef enum {
    PLURAL_ZERO, PLURAL_ONE, PLURAL_TWO, PLURAL_FEW, PLURAL_MANY, PLURAL_OTHER, PLURAL_COUNT,
} LocalePluralForm;

typedef struct {
    char tag[LOCALE_TAG_LIMIT];
    char id[2 * LOCALE_TAG_LIMIT];
} LocaleTag;

typedef struct {
    Value key;
    Value value;
} LocaleParameter;

typedef struct {
    LocaleParameter *items;
    size_t count;
} LocaleParameters;

typedef struct LocaleBinding {
    Value key;
    LocaleParameters parameters;
    Value count;
} LocaleBinding;

typedef struct LocaleCatalog LocaleCatalog;
typedef struct LocaleWarning LocaleWarning;

typedef struct {
    LocaleCatalog *catalogs;
    size_t catalog_count;
    size_t catalog_capacity;
    LocaleWarning *warnings;
    size_t warning_count;
    size_t warning_capacity;
    LocaleTag current;
    LocaleTag fallback;
    LocaleTag system;
} Localization;

void localization_init(Localization *store, Text system);
void localization_destroy(Localization *store);
const char *localization_tag(Text input, LocaleTag *result);
const char *localization_load(Localization *store, Heap *heap, Value json, LocaleTag *language);
Text localization_language_at(const Localization *store, size_t index);
bool localization_has_text(const Localization *store, Text key);
TextDirection localization_direction(const Localization *store, const LocaleTag *language);
const Font *localization_font(const Localization *store, const LocaleTag *language, const LocaleTag *fallback);
const char *localization_set_font(Localization *store, const LocaleTag *language, const Font *font);
const char *localization_parameters(Heap *heap, Value dictionary, LocaleParameters *parameters);
void localization_release_parameters(LocaleParameters *parameters);
void localization_destroy_binding(LocaleBinding *binding);
const char *localization_plural(const LocaleTag *language, Value count, LocalePluralForm *result);
const char *localization_number(const LocaleTag *language, Value value, int digits, bool grouping, Value *result);
const char *localization_text(const Localization *store, const LocaleTag *language, const LocaleTag *fallback,
                              Text key, const LocaleParameters *parameters, Value count, Value *result,
                              const LocaleTag **resolved, bool *missing);
bool localization_first_missing(Localization *store, const LocaleTag *language, Text key);

#endif
