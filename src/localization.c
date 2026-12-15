#include "localization.h"
#include "string_value.h"

#include <unicode/uloc.h>
#include <unicode/unumberformatter.h>
#include <unicode/upluralrules.h>
#include <unicode/ustring.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char *const plural_names[PLURAL_COUNT] = {
    [PLURAL_ZERO] = "zero", [PLURAL_ONE] = "one", [PLURAL_TWO] = "two",
    [PLURAL_FEW] = "few", [PLURAL_MANY] = "many", [PLURAL_OTHER] = "other",
};

typedef struct {
    Text key;
    Text phrases[PLURAL_COUNT];
    bool plural;
} Translation;

struct LocaleCatalog {
    LocaleTag language;
    Translation *translations;
    size_t count;
    TextDirection direction;
    UPluralRules *rules;
    UNumberFormatter *formatter;
    Font *font;
};

struct LocaleWarning {
    Text key;
    char id[sizeof ((LocaleTag *)0)->id];
};

const char *localization_tag(Text input, LocaleTag *result)
{
    if (!input.length || input.length >= LOCALE_TAG_LIMIT || memchr(input.data, '\0', input.length)) {
        return "language tag must be a nonempty BCP 47 tag shorter than 128 bytes";
    }
    char tag[LOCALE_TAG_LIMIT];
    for (size_t i = 0; i < input.length; ++i) {
        tag[i] = input.data[i] == '_' ? '-' : input.data[i];
    }
    tag[input.length] = '\0';
    LocaleTag normalized = {0};
    UErrorCode error = U_ZERO_ERROR;
    int32_t parsed = 0;
    int32_t length = uloc_forLanguageTag(tag, normalized.id, sizeof normalized.id, &parsed, &error);
    if (U_FAILURE(error) || length >= (int32_t)sizeof normalized.id || parsed != (int32_t)input.length) {
        return "invalid BCP 47 language tag";
    }
    length = uloc_toLanguageTag(normalized.id, normalized.tag, sizeof normalized.tag, true, &error);
    if (U_FAILURE(error) || length <= 0 || length >= (int32_t)sizeof normalized.tag) {
        return "invalid BCP 47 language tag";
    }
    error = U_ZERO_ERROR;
    int32_t canonical = uloc_forLanguageTag(normalized.tag, normalized.id, sizeof normalized.id, &parsed, &error);
    if (U_FAILURE(error) || canonical >= (int32_t)sizeof normalized.id || parsed != length) {
        return "invalid canonical language tag";
    }
    *result = normalized;
    return NULL;
}

void localization_init(Localization *store, Text system)
{
    localization_tag(text_from_cstr("en"), &store->fallback);
    if (localization_tag(system, &store->system)) {
        store->system = store->fallback;
    }
    store->current = store->system;
}

static void clear_catalog(LocaleCatalog *catalog)
{
    for (size_t i = 0; i < catalog->count; ++i) {
        Translation *translation = &catalog->translations[i];
        free((char *)translation->key.data);
        for (size_t j = 0; j < PLURAL_COUNT; ++j) {
            free((char *)translation->phrases[j].data);
        }
    }
    free(catalog->translations);
    uplrules_close(catalog->rules);
    unumf_close(catalog->formatter);
    font_destroy(catalog->font);
    *catalog = (LocaleCatalog){0};
}

void localization_destroy(Localization *store)
{
    for (size_t i = 0; i < store->catalog_count; ++i) {
        clear_catalog(&store->catalogs[i]);
    }
    free(store->catalogs);
    for (size_t i = 0; i < store->warning_count; ++i) {
        free((char *)store->warnings[i].key.data);
    }
    free(store->warnings);
    *store = (Localization){0};
}

static bool copy_text(Text input, Text *result)
{
    if (input.length == SIZE_MAX) {
        return false;
    }
    char *copy = malloc(input.length + 1);
    if (!copy) {
        return false;
    }
    if (input.length) {
        memcpy(copy, input.data, input.length);
    }
    copy[input.length] = '\0';
    *result = (Text){copy, input.length};
    return true;
}

bool localization_first_missing(Localization *store, const LocaleTag *language, Text key)
{
    for (size_t i = 0; i < store->warning_count; ++i) {
        const LocaleWarning *warning = &store->warnings[i];
        if (strcmp(warning->id, language->id) == 0 && text_equal(warning->key, key)) {
            return false;
        }
    }
    if (store->warning_count >= 4096 ||
        !reserve(&store->warnings, &store->warning_capacity, store->warning_count + 1, sizeof *store->warnings)) {
        return false;
    }
    LocaleWarning *warning = &store->warnings[store->warning_count];
    if (!copy_text(key, &warning->key)) {
        return false;
    }
    memcpy(warning->id, language->id, sizeof warning->id);
    ++store->warning_count;
    return true;
}

static const char *dictionary_field(Heap *heap, Value dictionary, const char *name, Value *field)
{
    HeapStatus status = heap_dict_get(heap, dictionary, value_string(text_from_cstr(name)), field);
    return status == HEAP_OK ? NULL : heap_status_message(status);
}

static bool has_key(Text key)
{
    if (!key.length || key.length > 256) {
        return false;
    }
    for (size_t i = 0; i < key.length; ++i) {
        if ((unsigned char)key.data[i] < 0x20) {
            return false;
        }
    }
    return true;
}

static bool parameter_name(Text text)
{
    if (!text.length || text.length > 64) {
        return false;
    }
    for (size_t i = 0; i < text.length; ++i) {
        char c = text.data[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' ||
              (i && c >= '0' && c <= '9'))) {
            return false;
        }
    }
    return true;
}

static const char *next_placeholder(Text pattern, size_t *offset, Text *name, bool *escaped)
{
    size_t begin = *offset;
    char brace = pattern.data[begin];
    *escaped = begin + 1 < pattern.length && pattern.data[begin + 1] == brace;
    if (*escaped) {
        *offset = begin + 2;
        return NULL;
    }
    if (brace == '}') {
        return "use }} for a literal closing brace in a translation";
    }
    size_t end = begin + 1;
    while (end < pattern.length && pattern.data[end] != '}') {
        ++end;
    }
    *name = (Text){pattern.data + begin + 1, end - begin - 1};
    if (end == pattern.length || !parameter_name(*name)) {
        return "translation contains a malformed parameter";
    }
    *offset = end + 1;
    return NULL;
}

static const char *load_phrase(Value value, Text *phrase)
{
    if (value_type(value) != TYPE_STRING) {
        return "translation forms must be strings";
    }
    Text text = value_string_text(value);
    if (text.length > 65536) {
        return "translation exceeds 65536 bytes";
    }
    size_t offset = 0;
    while (offset < text.length) {
        char c = text.data[offset];
        if (c == '{' || c == '}') {
            Text name;
            bool escaped;
            const char *failure = next_placeholder(text, &offset, &name, &escaped);
            if (failure) {
                return failure;
            }
        } else {
            ++offset;
        }
    }
    return copy_text(text, phrase) ? NULL : "out of memory storing translation";
}

static LocalePluralForm plural_index(Text name)
{
    for (LocalePluralForm i = PLURAL_ZERO; i < PLURAL_COUNT; ++i) {
        if (text_equal(name, text_from_cstr(plural_names[i]))) {
            return i;
        }
    }
    return PLURAL_COUNT;
}

static const char *load_plurals(Heap *heap, Value forms, Translation *translation)
{
    translation->plural = true;
    uint32_t iterator;
    HeapStatus status = heap_iterator_open(heap, forms, &iterator);
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    const char *failure = NULL;
    bool available;
    Value key, value;
    while (!failure && (status = heap_iterator_next(heap, iterator, &available, &key, &value)) == HEAP_OK && available) {
        LocalePluralForm index = plural_index(value_string_text(key));
        failure = index == PLURAL_COUNT ? "plural form must use a CLDR cardinal category" :
                                          load_phrase(value, &translation->phrases[index]);
    }
    heap_iterator_close(heap, iterator);
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    return failure ? failure : translation->phrases[PLURAL_OTHER].data ? NULL : "plural translation needs an other form";
}

static int compare_keys(Text first, Text second)
{
    size_t overlap = first.length < second.length ? first.length : second.length;
    int order = overlap ? memcmp(first.data, second.data, overlap) : 0;
    return order ? order : first.length < second.length ? -1 : first.length > second.length;
}

static int compare_translations(const void *a, const void *b)
{
    const Translation *first = a;
    const Translation *second = b;
    return compare_keys(first->key, second->key);
}

static const char *load_messages(Heap *heap, Value messages, LocaleCatalog *catalog)
{
    size_t count;
    HeapStatus status = heap_count(heap, messages, &count);
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    if (count > 32768) {
        return "catalog exceeds 32768 translations";
    }
    if (!count) {
        return NULL;
    }
    catalog->translations = calloc(count, sizeof *catalog->translations);
    if (!catalog->translations) {
        return "out of memory storing translation catalog";
    }
    uint32_t iterator;
    status = heap_iterator_open(heap, messages, &iterator);
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    const char *failure = NULL;
    bool available;
    Value key, value;
    while (!failure && (status = heap_iterator_next(heap, iterator, &available, &key, &value)) == HEAP_OK && available) {
        Text name = value_string_text(key);
        Translation *translation = &catalog->translations[catalog->count++];
        if (!has_key(name)) {
            failure = "translation key must have 1..256 bytes without control characters";
        } else if (!copy_text(name, &translation->key)) {
            failure = "out of memory storing translation key";
        } else {
            failure = value.kind == VALUE_DICT ? load_plurals(heap, value, translation) :
                                                load_phrase(value, &translation->phrases[PLURAL_OTHER]);
        }
    }
    heap_iterator_close(heap, iterator);
    if (!failure && status == HEAP_OK) {
        qsort(catalog->translations, catalog->count, sizeof *catalog->translations, compare_translations);
    }
    return failure ? failure : status != HEAP_OK ? heap_status_message(status) : NULL;
}

static size_t catalog_index(const Localization *store, const char *id)
{
    for (size_t i = 0; i < store->catalog_count; ++i) {
        if (strcmp(store->catalogs[i].language.id, id) == 0) {
            return i;
        }
    }
    return store->catalog_count;
}

static UNumberFormatter *open_number_formatter(const char *skeleton, const LocaleTag *language, UErrorCode *error)
{
    UChar options[96];
    size_t length = strlen(skeleton);
    for (size_t i = 0; i < length; ++i) {
        options[i] = (UChar)(unsigned char)skeleton[i];
    }
    return unumf_openForSkeletonAndLocale(options, (int32_t)length, language->id, error);
}

static bool catalog_direction(Text name, TextDirection *direction)
{
    static const char *const names[TEXT_DIRECTION_COUNT] = {
        [TEXT_DIRECTION_AUTO] = "auto", [TEXT_DIRECTION_LTR] = "ltr", [TEXT_DIRECTION_RTL] = "rtl",
    };
    for (size_t i = 0; i < TEXT_DIRECTION_COUNT; ++i) {
        if (text_equal(name, text_from_cstr(names[i]))) {
            *direction = (TextDirection)i;
            return true;
        }
    }
    return false;
}

const char *localization_load(Localization *store, Heap *heap, Value json, LocaleTag *language)
{
    if (json.kind != VALUE_DICT) {
        return "catalog root must be a JSON object";
    }
    Value tag, messages, direction;
    const char *failure = dictionary_field(heap, json, "language", &tag);
    if (!failure) failure = dictionary_field(heap, json, "messages", &messages);
    if (!failure) failure = dictionary_field(heap, json, "direction", &direction);
    if (failure) {
        return failure;
    }
    if (value_type(tag) != TYPE_STRING || messages.kind != VALUE_DICT) {
        return "catalog needs a language string and a messages object";
    }
    LocaleCatalog catalog = {0};
    failure = localization_tag(value_string_text(tag), &catalog.language);
    if (!failure && direction.kind != VALUE_NIL && (value_type(direction) != TYPE_STRING ||
        !catalog_direction(value_string_text(direction), &catalog.direction))) {
        failure = "catalog direction must be auto, ltr or rtl";
    }
    if (!failure) {
        failure = load_messages(heap, messages, &catalog);
    }
    if (!failure) {
        UErrorCode error = U_ZERO_ERROR;
        catalog.rules = uplrules_open(catalog.language.id, &error);
        if (U_SUCCESS(error)) {
            catalog.formatter = open_number_formatter("precision-unlimited", &catalog.language, &error);
        }
        if (U_FAILURE(error)) {
            failure = u_errorName(error);
        }
    }
    if (!failure) {
        size_t index = catalog_index(store, catalog.language.id);
        if (index < store->catalog_count) {
            catalog.font = store->catalogs[index].font;
            store->catalogs[index].font = NULL;
            clear_catalog(&store->catalogs[index]);
            store->catalogs[index] = catalog;
        } else if (store->catalog_count == 256) {
            failure = "locale store exceeds 256 catalogs";
        } else if (!reserve(&store->catalogs, &store->catalog_capacity, index + 1, sizeof *store->catalogs)) {
            failure = "out of memory loading translation catalog";
        } else {
            store->catalogs[store->catalog_count++] = catalog;
        }
    }
    if (failure) {
        clear_catalog(&catalog);
    } else {
        *language = catalog.language;
    }
    return failure;
}

static bool locale_parent(char id[2 * LOCALE_TAG_LIMIT])
{
    char next[2 * LOCALE_TAG_LIMIT];
    UErrorCode error = U_ZERO_ERROR;
    int32_t length = strchr(id, '@') ? uloc_getBaseName(id, next, sizeof next, &error) :
                                     uloc_getParent(id, next, sizeof next, &error);
    if (U_FAILURE(error) || length <= 0 || length >= (int32_t)sizeof next || strcmp(id, next) == 0) {
        return false;
    }
    memcpy(id, next, (size_t)length + 1);
    return true;
}

TextDirection localization_direction(const Localization *store, const LocaleTag *language)
{
    char id[sizeof language->id];
    memcpy(id, language->id, sizeof id);
    do {
        size_t index = catalog_index(store, id);
        if (index < store->catalog_count && store->catalogs[index].direction != TEXT_DIRECTION_AUTO) {
            return store->catalogs[index].direction;
        }
    } while (locale_parent(id));
    return uloc_isRightToLeft(language->id) ? TEXT_DIRECTION_RTL : TEXT_DIRECTION_LTR;
}

static const Font *find_locale_font(const Localization *store, const LocaleTag *language)
{
    char id[sizeof language->id];
    memcpy(id, language->id, sizeof id);
    do {
        size_t index = catalog_index(store, id);
        if (index < store->catalog_count && store->catalogs[index].font) {
            return store->catalogs[index].font;
        }
    } while (locale_parent(id));
    return NULL;
}

const Font *localization_font(const Localization *store, const LocaleTag *language, const LocaleTag *fallback)
{
    const Font *font = find_locale_font(store, language);
    return font ? font : find_locale_font(store, fallback);
}

const char *localization_set_font(Localization *store, const LocaleTag *language, const Font *font)
{
    size_t index = catalog_index(store, language->id);
    if (index == store->catalog_count) {
        return "font language must have a loaded catalog";
    }
    Font *replacement = NULL;
    const char *failure = font ? font_clone(font, &replacement) : NULL;
    if (!failure) {
        font_destroy(store->catalogs[index].font);
        store->catalogs[index].font = replacement;
    }
    return failure;
}

static bool numeric_value(Value value)
{
    return value.kind == VALUE_INT || value.kind == VALUE_SHORT || value.kind == VALUE_BYTE ||
           (value.kind == VALUE_FLOAT && isfinite(value.as.decimal));
}

const char *localization_parameters(Heap *heap, Value dictionary, LocaleParameters *parameters)
{
    if (dictionary.kind == VALUE_NIL) {
        return NULL;
    }
    if (dictionary.kind != VALUE_DICT) {
        return "translation parameters need a dictionary";
    }
    size_t count;
    HeapStatus status = heap_count(heap, dictionary, &count);
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    if (count > 256) {
        return "translation has more than 256 parameters";
    }
    parameters->items = count ? calloc(count, sizeof *parameters->items) : NULL;
    if (count && !parameters->items) {
        return "out of memory reading translation parameters";
    }
    uint32_t iterator;
    status = heap_iterator_open(heap, dictionary, &iterator);
    if (status != HEAP_OK) {
        localization_release_parameters(parameters);
        return heap_status_message(status);
    }
    bool available;
    Value key, value;
    const char *failure = NULL;
    while (!failure && (status = heap_iterator_next(heap, iterator, &available, &key, &value)) == HEAP_OK && available) {
        if (value_type(key) != TYPE_STRING || !parameter_name(value_string_text(key))) {
            failure = "translation parameter names must be identifiers";
        } else if (value_type(value) != TYPE_STRING && value.kind != VALUE_BOOL && !numeric_value(value)) {
            failure = "translation parameters must be strings, booleans or finite numbers";
        } else {
            value_retain(key);
            value_retain(value);
            parameters->items[parameters->count++] = (LocaleParameter){key, value};
        }
    }
    heap_iterator_close(heap, iterator);
    if (failure || status != HEAP_OK) {
        localization_release_parameters(parameters);
        return failure ? failure : heap_status_message(status);
    }
    return NULL;
}

void localization_release_parameters(LocaleParameters *parameters)
{
    for (size_t i = 0; i < parameters->count; ++i) {
        value_release(parameters->items[i].key);
        value_release(parameters->items[i].value);
    }
    free(parameters->items);
    *parameters = (LocaleParameters){0};
}

void localization_destroy_binding(LocaleBinding *binding)
{
    if (binding) {
        value_release(binding->key);
        localization_release_parameters(&binding->parameters);
        free(binding);
    }
}

static void format_number(const UNumberFormatter *format, Value value, UFormattedNumber *result, UErrorCode *error)
{
    if (value.kind == VALUE_FLOAT) {
        unumf_formatDouble(format, value.as.decimal, result, error);
    } else {
        int64_t integer;
        if (value_as_integer(value, &integer)) {
            unumf_formatInt(format, integer, result, error);
        } else {
            *error = U_ILLEGAL_ARGUMENT_ERROR;
        }
    }
}

static const char *append_icu_text(StringBuilder *builder, const UChar *text, int32_t length)
{
    int32_t bytes = 0;
    UErrorCode error = U_ZERO_ERROR;
    u_strToUTF8(NULL, 0, &bytes, text, length, &error);
    if (error != U_BUFFER_OVERFLOW_ERROR && U_FAILURE(error)) {
        return u_errorName(error);
    }
    if (bytes >= 1048576) {
        return "formatted locale text exceeds 1 MiB";
    }
    char buffer[256];
    char *data = bytes < (int32_t)sizeof buffer ? buffer : malloc((size_t)bytes + 1);
    if (!data) {
        return "out of memory formatting locale text";
    }
    error = U_ZERO_ERROR;
    u_strToUTF8(data, bytes + 1, NULL, text, length, &error);
    const char *failure = U_FAILURE(error) ? u_errorName(error) :
        string_builder_append(builder, (Text){data, (size_t)bytes}) ? NULL : "out of memory formatting locale text";
    if (data != buffer) {
        free(data);
    }
    return failure;
}

static const char *append_number(StringBuilder *builder, const LocaleTag *language, Value value, int digits, bool grouping)
{
    if (!numeric_value(value) || digits < -1 || digits > 12) {
        return "localized numbers need a finite value and 0..12 fraction digits";
    }
    char skeleton[48];
    if (digits > 0) {
        snprintf(skeleton, sizeof skeleton, ".%.*s%s", digits, "000000000000", grouping ? "" : " group-off");
    } else {
        snprintf(skeleton, sizeof skeleton, "%s%s", digits < 0 ? ".###" : "precision-integer",
                 grouping ? "" : " group-off");
    }
    UErrorCode error = U_ZERO_ERROR;
    UNumberFormatter *format = open_number_formatter(skeleton, language, &error);
    UFormattedNumber *number = unumf_openResult(&error);
    UChar local[96];
    UChar *text = local;
    int32_t length = 0;
    if (U_SUCCESS(error)) {
        format_number(format, value, number, &error);
        length = unumf_resultToString(number, local, sizeof local / sizeof *local, &error);
        if (error == U_BUFFER_OVERFLOW_ERROR && length < 4096) {
            text = malloc(((size_t)length + 1) * sizeof *text);
            if (text) {
                error = U_ZERO_ERROR;
                unumf_resultToString(number, text, length + 1, &error);
            } else {
                error = U_MEMORY_ALLOCATION_ERROR;
            }
        }
    }
    const char *failure = U_FAILURE(error) ? u_errorName(error) : append_icu_text(builder, text, length);
    if (text != local) {
        free(text);
    }
    unumf_closeResult(number);
    unumf_close(format);
    return failure;
}

const char *localization_number(const LocaleTag *language, Value value, int digits, bool grouping, Value *result)
{
    StringBuilder builder = {0};
    const char *failure = append_number(&builder, language, value, digits, grouping);
    if (failure) {
        string_builder_destroy(&builder);
    } else {
        *result = string_builder_finish(&builder);
    }
    return failure;
}

static const char *select_plural(const UPluralRules *rules, const UNumberFormatter *format, Value count, LocalePluralForm *plural)
{
    if (!numeric_value(count)) {
        return "plural count needs a finite number";
    }
    UErrorCode error = U_ZERO_ERROR;
    UFormattedNumber *number = unumf_openResult(&error);
    UChar keyword[12];
    int32_t length = 0;
    if (U_SUCCESS(error)) {
        format_number(format, count, number, &error);
        length = uplrules_selectFormatted(rules, number, keyword, sizeof keyword / sizeof *keyword, &error);
    }
    unumf_closeResult(number);
    if (U_FAILURE(error)) {
        return u_errorName(error);
    }
    char ascii[12];
    for (int32_t i = 0; i < length; ++i) {
        ascii[i] = (char)keyword[i];
    }
    *plural = plural_index((Text){ascii, (size_t)length});
    return *plural == PLURAL_COUNT ? "ICU returned an unknown plural category" : NULL;
}

const char *localization_plural(const LocaleTag *language, Value count, LocalePluralForm *result)
{
    UErrorCode error = U_ZERO_ERROR;
    UPluralRules *rules = uplrules_open(language->id, &error);
    UNumberFormatter *format = U_SUCCESS(error) ? open_number_formatter("precision-unlimited", language, &error) : NULL;
    const char *failure = U_FAILURE(error) ? u_errorName(error) : select_plural(rules, format, count, result);
    unumf_close(format);
    uplrules_close(rules);
    return failure;
}

static const Translation *find_translation(const Localization *store, const LocaleTag *language, Text key,
                                            const LocaleCatalog **catalog)
{
    char id[sizeof language->id];
    memcpy(id, language->id, sizeof id);
    do {
        size_t index = catalog_index(store, id);
        if (index == store->catalog_count) {
            continue;
        }
        const LocaleCatalog *candidate = &store->catalogs[index];
        size_t low = 0, high = candidate->count;
        while (low < high) {
            size_t middle = low + (high - low) / 2;
            const Translation *translation = &candidate->translations[middle];
            int order = compare_keys(translation->key, key);
            if (order < 0) {
                low = middle + 1;
            } else if (order > 0) {
                high = middle;
            } else {
                if (catalog) {
                    *catalog = candidate;
                }
                return translation;
            }
        }
    } while (locale_parent(id));
    return NULL;
}

static const Translation *lookup_translation(const Localization *store, const LocaleTag *language,
                                             const LocaleTag *fallback, Text key, const LocaleCatalog **catalog)
{
    const Translation *translation = find_translation(store, language, key, catalog);
    return translation || strcmp(language->id, fallback->id) == 0 ? translation :
           find_translation(store, fallback, key, catalog);
}

Text localization_language_at(const Localization *store, size_t index)
{
    return index < store->catalog_count ? text_from_cstr(store->catalogs[index].language.tag) : (Text){0};
}

bool localization_has_text(const Localization *store, Text key)
{
    return has_key(key) && lookup_translation(store, &store->current, &store->fallback, key, NULL) != NULL;
}

static Value find_parameter(const LocaleParameters *parameters, Text name, Value count)
{
    if (count.kind != VALUE_NIL && text_equal(name, text_from_cstr("count"))) {
        return count;
    }
    for (size_t i = 0; i < parameters->count; ++i) {
        if (text_equal(value_string_text(parameters->items[i].key), name)) {
            return parameters->items[i].value;
        }
    }
    return (Value){.kind = VALUE_NIL};
}

static const char *render_phrase(StringBuilder *builder, Text pattern, const LocaleTag *language,
                                 const LocaleParameters *parameters, Value count)
{
    size_t start = 0, offset = 0;
    while (offset < pattern.length) {
        char c = pattern.data[offset];
        if (c != '{' && c != '}') {
            ++offset;
            continue;
        }
        size_t brace = offset;
        Text name = {0};
        bool escaped;
        const char *failure = next_placeholder(pattern, &offset, &name, &escaped);
        if (failure) {
            return failure;
        }
        size_t literal = brace - start + escaped;
        if (!string_builder_append(builder, (Text){pattern.data + start, literal})) {
            return "out of memory formatting translation";
        }
        if (!escaped) {
            Value argument = find_parameter(parameters, name, count);
            if (argument.kind == VALUE_NIL) {
                return "missing translation parameter";
            }
            if (numeric_value(argument)) {
                failure = append_number(builder, language, argument, -1, true);
                if (failure) {
                    return failure;
                }
            } else {
                char formatted[VALUE_FORMAT_CAPACITY];
                if (!string_builder_append(builder, value_format(argument, formatted))) {
                    return "out of memory formatting translation";
                }
            }
        }
        start = offset;
    }
    return string_builder_append(builder, (Text){pattern.data + start, pattern.length - start}) ? NULL :
                                 "out of memory formatting translation";
}

const char *localization_text(const Localization *store, const LocaleTag *language, const LocaleTag *fallback,
                              Text key, const LocaleParameters *parameters, Value count, Value *result,
                              const LocaleTag **resolved, bool *missing)
{
    if (!has_key(key)) {
        return "translation key must have 1..256 bytes without control characters";
    }
    const LocaleCatalog *catalog = NULL;
    const Translation *translation = lookup_translation(store, language, fallback, key, &catalog);
    *missing = !translation;
    if (resolved) {
        *resolved = catalog ? &catalog->language : language;
    }
    LocalePluralForm form = PLURAL_OTHER;
    if (translation && translation->plural) {
        const char *failure = select_plural(catalog->rules, catalog->formatter, count, &form);
        if (failure) {
            return failure;
        }
    }
    StringBuilder builder = {0};
    const char *failure = NULL;
    if (translation) {
        Text phrase = translation->phrases[form].data ? translation->phrases[form] : translation->phrases[PLURAL_OTHER];
        failure = render_phrase(&builder, phrase, &catalog->language, parameters, count);
    } else if (!string_builder_append(&builder, key)) {
        failure = "out of memory copying missing translation key";
    }
    if (failure) {
        string_builder_destroy(&builder);
    } else {
        *result = string_builder_finish(&builder);
    }
    return failure;
}
