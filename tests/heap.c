#include "heap.h"
#include "closure.h"
#include "image.h"
#include "string_value.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>

#define REQUIRE(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

#define OK(call) REQUIRE((call) == HEAP_OK)

static Value array(Heap *heap, uint64_t frame)
{
    Value value;
    OK(heap_make_array(heap, TYPE_ANY, 0, frame, (AllocationSite){0}, &value));
    return value;
}

static void string_prefixes(void)
{
    Value part = value_string(text_from_cstr("abc"));
    Value prefix, longer, branch, alias;
    REQUIRE(string_concat(part, part, &prefix));
    REQUIRE(string_concat(prefix, prefix, &longer));
    REQUIRE(prefix.as.dynamic_string.storage == longer.as.dynamic_string.storage);
    REQUIRE(string_concat(prefix, part, &branch));
    REQUIRE(string_concat(value_string(text_from_cstr("")), prefix, &alias));
    value_release(prefix);
    REQUIRE(text_equal(value_string_text(longer), text_from_cstr("abcabcabcabc")));
    REQUIRE(text_equal(value_string_text(branch), text_from_cstr("abcabcabc")));
    value_release(longer);
    value_release(branch);

    Value oversized = value_string((Text){"", SIZE_MAX});
    Value result;
    REQUIRE(!string_concat(oversized, alias, &result));
    REQUIRE(!string_concat(alias, oversized, &result));
    REQUIRE(text_equal(value_string_text(alias), text_from_cstr("abcabc")));
    value_release(alias);
}

static void counted_values(void)
{
    Text text = text_from_cstr("gate 17");
    StringBuilder builder = {0};
    REQUIRE(string_builder_append(&builder, text));
    Value string = string_builder_finish(&builder);
    REQUIRE(string.kind == VALUE_DYNAMIC_STRING);
    value_retain(string);
    value_release(string);

    // A bound callback can outlive the variable holding its original text.
    Value method = {VALUE_STRING_METHOD, {.string_method = {
        .text = value_string_text(string), .storage = string.as.dynamic_string.storage}}};
    value_retain(method);
    value_release(string);
    REQUIRE(text_equal(method.as.string_method.text, text));

    Closure *closure = closure_create(0, 1);
    REQUIRE(closure);
    closure->cells[0] = cell_create(method, TYPE_FN, (RootLocation){0});
    REQUIRE(closure->cells[0]);
    cell_close(closure->cells[0]);
    value_release(method);
    Value callback = {VALUE_CLOSURE, {.closure = closure}};
    value_retain(callback);
    REQUIRE(closure->ref.references == 2);
    value_release(callback);
    REQUIRE(closure->ref.references == 1);
    REQUIRE(text_equal(closure->cells[0]->value.as.string_method.text, text));
    value_release(callback);

    // Literal text has no backing allocation to retain.
    Value literal = {VALUE_STRING_METHOD, {.string_method = {.text = text}}};
    value_retain(literal);
    value_release(literal);
}

static void dictionary_hashes(void)
{
    // Equality spans numeric storage types, string backing and both signs of zero.
    Value one[] = {
        {VALUE_BYTE, {.byte = 1}}, {VALUE_SHORT, {.short_int = 1}},
        value_integer(1), {VALUE_FLOAT, {.decimal = 1.0}},
    };
    for (size_t i = 1; i < sizeof one / sizeof *one; ++i) {
        REQUIRE(value_equal(one[0], one[i]));
        REQUIRE(value_key_hash(one[0]) == value_key_hash(one[i]));
    }
    Value left = {VALUE_VEC2, {.vec2 = {0.0, -0.0}}};
    Value right = {VALUE_VEC2, {.vec2 = {-0.0, 0.0}}};
    REQUIRE(value_equal(left, right) && value_key_hash(left) == value_key_hash(right));
    Text text = text_from_cstr("cell");
    StringBuilder builder = {0};
    REQUIRE(string_builder_append(&builder, text));
    Value dynamic = string_builder_finish(&builder);
    REQUIRE(value_key_hash(dynamic) == value_key_hash(value_string(text)));
    value_release(dynamic);

    // Keep this pair in sync with the forced collision in dictionary_identity_keys.bl.
    Value zero = value_integer(0), wide = value_integer(INT64_C(4294967297));
    REQUIRE(!value_equal(zero, wide) && value_key_hash(zero) == value_key_hash(wide));
}

static void temporary_images(void)
{
    Heap heap = {0};
    Image *pixels;
    Value original, next;
    REQUIRE(image_create(1, 1, 0, &pixels) == NULL);
    OK(heap_make_image(&heap, pixels, 1, (AllocationSite){0}, &original));
    heap_release_temporary_image(&heap, 1, heap_borrow(original));
    heap_release_temporary_image(&heap, 2, original);
    OK(heap_check(&heap, original));
    heap_release_temporary_image(&heap, 1, original);
    heap_release_temporary_image(&heap, 1, original);
    REQUIRE(heap.live == 0 && !heap.repeated_release);

    // A duplicate argument must also be harmless after the slot is reused.
    REQUIRE(image_create(1, 1, 0, &pixels) == NULL);
    OK(heap_make_image(&heap, pixels, 1, (AllocationSite){0}, &next));
    REQUIRE(next.as.object.handle.index == original.as.object.handle.index);
    heap_release_temporary_image(&heap, 1, original);
    OK(heap_free(&heap, next));
    REQUIRE(!heap.repeated_release);
    heap_destroy(&heap);
}

static void checked_values(void)
{
    Heap heap = {0};
    Value owned = array(&heap, 1);
    Value borrowed = heap_borrow(owned);
    OK(heap_check(&heap, borrowed));

    // The same live handle with a different kind is not a valid reference.
    Value wrong = borrowed;
    wrong.kind = VALUE_DICT;
    REQUIRE(heap_check(&heap, wrong) == HEAP_STALE);
    REQUIRE(heap.last_stale_kind == VALUE_DICT);
    REQUIRE(object_handle_equal(heap.last_stale, owned.as.object.handle));

    OK(heap_free(&heap, owned));
    REQUIRE(heap_check(&heap, borrowed) == HEAP_STALE);
    REQUIRE(heap.last_stale_kind == VALUE_ARRAY);
    OK(heap_check(&heap, value_integer(-1)));
    OK(heap_check(&heap, (Value){VALUE_VEC2, {.vec2 = {1.25, -2}}}));
    OK(heap_check(&heap, (Value){VALUE_RECT, {.rect = {1, 2, 3, 4}}}));
    OK(heap_check(&heap, value_string(text_from_cstr("label"))));
    REQUIRE(heap.last_stale_kind == VALUE_ARRAY);
    REQUIRE(object_handle_equal(heap.last_stale, borrowed.as.object.handle));
    heap_destroy(&heap);
}

static void adoption(void)
{
    Heap heap = {0};
    Value parent = array(&heap, 1);
    Value child = array(&heap, 1);
    Value next = array(&heap, 1);
    OK(heap_array_add(&heap, parent, child, true));
    OK(heap_array_add(&heap, parent, child, true));
    OK(heap_array_add(&heap, next, child, false));
    OK(heap_array_add(&heap, child, parent, true));
    REQUIRE(heap_free(&heap, child) == HEAP_BORROWED);

    Value detached;
    OK(heap_array_remove(&heap, parent, 0, 1, &detached));
    REQUIRE(heap_free(&heap, child) == HEAP_BORROWED);
    OK(heap_array_add(&heap, next, detached, true));
    REQUIRE(heap_free(&heap, detached) == HEAP_BORROWED);
    OK(heap_free(&heap, parent));
    OK(heap_check(&heap, child));
    OK(heap_free(&heap, next));
    REQUIRE(heap_check(&heap, child) == HEAP_STALE);
    REQUIRE(heap_free(&heap, next) == HEAP_STALE);

    Value reused = array(&heap, 1);
    REQUIRE(reused.as.object.handle.generation > 1);
    REQUIRE(heap_check(&heap, child) == HEAP_STALE);
    OK(heap_free(&heap, reused));
    REQUIRE(heap.live == 0);
    heap_destroy(&heap);
}

static void binding_transitions(void)
{
    Heap heap = {0};
    RootLocation root = {.frame = 1, .slot = 2};
    Value slot = value_integer(5);
    OK(heap_bind(&heap, root, slot, value_integer(17), &slot));
    REQUIRE(slot.kind == VALUE_BYTE && slot.as.byte == 17);

    Value vector = {VALUE_VEC2, {.vec2 = {-1, 2}}};
    OK(heap_bind(&heap, root, slot, vector, &slot));
    OK(heap_bind(&heap, root, slot, (Value){VALUE_VEC2, {.vec2 = {3, 4}}}, &slot));
    REQUIRE(slot.kind == VALUE_VEC2 && slot.as.vec2.x == 3 && slot.as.vec2.y == 4);

    Value live = array(&heap, 1);
    OK(heap_bind(&heap, root, slot, live, &slot));
    Value stale = array(&heap, 1);
    OK(heap_free(&heap, stale));
    REQUIRE(heap_bind(&heap, root, slot, stale, &slot) == HEAP_STALE);
    OK(heap_check(&heap, live));
    OK(heap_bind(&heap, root, slot, value_integer(23), &slot));
    REQUIRE(slot.kind == VALUE_BYTE && slot.as.byte == 23);
    REQUIRE(heap_check(&heap, live) == HEAP_STALE && heap.live == 0);
    heap_destroy(&heap);
}

static void replacements(void)
{
    Heap heap = {0};
    RootLocation first = {.frame = 1, .slot = 0};
    RootLocation second = {.frame = 1, .slot = 1};
    Value none = {.kind = VALUE_NIL};
    Value owning = array(&heap, 1);
    OK(heap_bind(&heap, first, none, owning, &owning));
    Value borrow;
    OK(heap_bind(&heap, second, none, owning, &borrow));
    REQUIRE(heap_free(&heap, borrow) == HEAP_BORROWED);
    OK(heap_bind(&heap, first, owning, borrow, &owning));

    Value child = array(&heap, 1);
    Value leaf = array(&heap, 1);
    OK(heap_array_add(&heap, child, leaf, true));
    OK(heap_array_add(&heap, owning, child, true));
    REQUIRE(heap_array_set(&heap, owning, 0, leaf) == HEAP_DEPENDENT);
    REQUIRE(heap_bind(&heap, first, owning, child, &borrow) == HEAP_DEPENDENT);
    OK(heap_array_set(&heap, owning, 0, child));
    OK(heap_array_set(&heap, owning, 0, value_integer(1)));
    REQUIRE(heap_check(&heap, child) == HEAP_STALE && heap_check(&heap, leaf) == HEAP_STALE);

    Value replacement = array(&heap, 1);
    OK(heap_bind(&heap, first, owning, replacement, &replacement));
    REQUIRE(heap_check(&heap, owning) == HEAP_STALE);
    OK(heap_bind(&heap, second, borrow, none, &borrow));
    OK(heap_check(&heap, replacement));
    OK(heap_free(&heap, replacement));
    REQUIRE(heap.live == 0);
    heap_destroy(&heap);
}

static void packed(void)
{
    Heap heap = {0};
    Value bytes, value;
    OK(heap_make_array(&heap, TYPE_BYTE, 2, 3, (AllocationSite){0}, &bytes));
    OK(heap_array_get(&heap, bytes, 0, &value));
    REQUIRE(value_equal(value, value_integer(0)));
    OK(heap_array_set(&heap, bytes, 0, value_integer(255)));
    REQUIRE(heap_array_set(&heap, bytes, 0, value_integer(256)) == HEAP_ELEMENT_TYPE);
    REQUIRE(heap_array_add(&heap, bytes, (Value){VALUE_FLOAT, {.decimal = 1.5}}, true) ==
            HEAP_ELEMENT_TYPE);
    OK(heap_array_add(&heap, bytes, value_integer(42), true));
    OK(heap_array_remove(&heap, bytes, 1, 3, &value));
    REQUIRE(value_equal(value, value_integer(0)));
    OK(heap_array_get(&heap, bytes, 1, &value));
    REQUIRE(value_equal(value, value_integer(42)));
    OK(heap_array_get(&heap, bytes, 0, &value));
    REQUIRE(value_equal(value, value_integer(255)));
    OK(heap_clear(&heap, bytes));
    REQUIRE(heap_array_get(&heap, bytes, 0, &value) == HEAP_BOUNDS);
    OK(heap_free(&heap, bytes));
    heap_destroy(&heap);
}

static void float_array(void)
{
    Heap heap = {0};
    float samples[] = {0.0f, -0.0f, 0.1f, -1.5f, FLT_MIN, FLT_MAX, INFINITY, -INFINITY, NAN};
    size_t count = sizeof samples / sizeof samples[0];
    Value values, item;
    OK(heap_make_float_array(&heap, samples, count, 3, (AllocationSite){0}, &values));
    for (size_t i = 0; i < count; ++i) {
        double expected = samples[i];
        samples[i] = 2.0f;
        OK(heap_array_get(&heap, values, i, &item));
        REQUIRE(item.kind == VALUE_FLOAT);
        REQUIRE(isnan(expected) ? isnan(item.as.decimal) :
                item.as.decimal == expected && signbit(item.as.decimal) == signbit(expected));
    }
    REQUIRE(heap_array_get(&heap, values, count, &item) == HEAP_BOUNDS);
    OK(heap_array_set(&heap, values, 0, value_integer(7)));
    REQUIRE(samples[0] == 2.0f);
    OK(heap_free(&heap, values));
    OK(heap_make_float_array(&heap, NULL, 0, 3, (AllocationSite){0}, &values));
    REQUIRE(heap_array_get(&heap, values, 0, &item) == HEAP_BOUNDS);
    OK(heap_free(&heap, values));
    REQUIRE(heap_make_float_array(&heap, samples, SIZE_MAX, 3, (AllocationSite){0}, &values) == HEAP_TOO_LARGE);
    REQUIRE(heap.live == 0);
    heap_destroy(&heap);
}

static void unwinding(void)
{
    Heap heap = {0};
    Value outer = array(&heap, 1);
    Value inner = array(&heap, 2);
    Value spare = array(&heap, 2);
    Value avoided = array(&heap, 2);
    OK(heap_array_add(&heap, outer, avoided, true));
    OK(heap_return(&heap, 2, 1, inner, &inner));
    heap_unwind(&heap, 2);
    OK(heap_check(&heap, inner));
    OK(heap_check(&heap, avoided));
    REQUIRE(heap_check(&heap, spare) == HEAP_STALE);
    OK(heap_clear(&heap, outer));
    REQUIRE(heap_check(&heap, avoided) == HEAP_STALE);
    heap_destroy(&heap);
}

static void scene_readers(void)
{
    Heap heap = {0};
    Value first = array(&heap, 1);
    Value second = array(&heap, 2);
    Value child = array(&heap, 3);
    Value leaf = array(&heap, 4);
    OK(heap_array_add(&heap, child, leaf, true));
    OK(heap_array_add(&heap, first, child, true));
    uint32_t forward, reverse;
    OK(heap_iterator_open(&heap, leaf, false, &forward));
    REQUIRE(heap_root_iterating(&heap, 1));
    REQUIRE(!heap_root_iterating(&heap, 4));
    OK(heap_iterator_open(&heap, leaf, true, &reverse));
    OK(heap_iterator_close(&heap, forward));
    REQUIRE(heap_root_iterating(&heap, 1));

    // A reader follows its collection through removal and adoption.
    Value detached;
    OK(heap_array_remove(&heap, first, 0, 5, &detached));
    REQUIRE(!heap_root_iterating(&heap, 1));
    REQUIRE(heap_root_iterating(&heap, 5));
    OK(heap_array_add(&heap, second, detached, true));
    REQUIRE(!heap_root_iterating(&heap, 5));
    REQUIRE(heap_root_iterating(&heap, 2));
    OK(heap_iterator_close(&heap, reverse));
    REQUIRE(!heap_root_iterating(&heap, 2));

    HeapMutationGuard guard;
    OK(heap_guard_collection(&heap, leaf, &guard));
    REQUIRE(heap_root_iterating(&heap, 2));
    REQUIRE(!heap_root_iterating(&heap, 1));
    heap_unguard_collection(&heap, &guard);
    REQUIRE(!heap_root_iterating(&heap, 2));

    // More simultaneous readers than heap objects, then reuse a closed token.
    uint32_t tokens[8];
    for (size_t i = 0; i < 8; ++i) {
        OK(heap_iterator_open(&heap, leaf, false, &tokens[i]));
        REQUIRE(!heap_root_iterating(&heap, 1));
    }
    REQUIRE(heap_root_iterating(&heap, 2));
    REQUIRE(!heap_root_iterating(&heap, 1));
    for (size_t i = 0; i < 8; ++i) OK(heap_iterator_close(&heap, tokens[i]));
    OK(heap_free(&heap, second));
    OK(heap_iterator_open(&heap, first, true, &reverse));
    REQUIRE(heap_root_iterating(&heap, 1));
    REQUIRE(!heap_root_iterating(&heap, 2));
    OK(heap_iterator_close(&heap, reverse));
    OK(heap_free(&heap, first));
    REQUIRE(heap.live == 0);
    heap_destroy(&heap);
}

static void journal_unwinding(void)
{
    Heap heap = {0};
    Value parent = array(&heap, 1);
    Value child = array(&heap, 1);
    Value transferred = array(&heap, 1);
    OK(heap_array_add(&heap, parent, child, true));

    HeapRootJournal outer, inner;
    heap_begin_root_journal(&heap, &outer, 10, 20);
    Value temporary[24];
    for (size_t i = 0; i < 24; ++i) {
        temporary[i] = array(&heap, 11);
        if (i < 12) heap_root_scope(&heap, temporary[i], 21);
    }
    OK(heap_free(&heap, temporary[0]));
    Value reused = array(&heap, 11);
    heap_unwind_scope(&heap, 21);
    for (size_t i = 0; i < 12; ++i) REQUIRE(heap_check(&heap, temporary[i]) == HEAP_STALE);
    for (size_t i = 12; i < 24; ++i) OK(heap_check(&heap, temporary[i]));
    OK(heap_check(&heap, reused));

    heap_begin_root_journal(&heap, &inner, 11, 21);
    Value detached, returned;
    OK(heap_array_remove(&heap, parent, 0, 12, &detached));
    OK(heap_return(&heap, 1, 12, transferred, &returned));
    heap_unwind(&heap, 12);
    REQUIRE(heap_check(&heap, detached) == HEAP_STALE && heap_check(&heap, returned) == HEAP_STALE);
    heap_unwind(&heap, 11);
    REQUIRE(heap_check(&heap, reused) == HEAP_STALE);
    for (size_t i = 12; i < 24; ++i) REQUIRE(heap_check(&heap, temporary[i]) == HEAP_STALE);
    OK(heap_check(&heap, parent));
    heap_end_root_journal(&heap, &inner);
    heap_end_root_journal(&heap, &outer);
    OK(heap_free(&heap, parent));
    REQUIRE(heap.live == 0);
    heap_destroy(&heap);
}

static void usage_matches_live_allocations(const Heap *heap, size_t count, size_t resources)
{
    size_t bytes = 0;
    for (size_t i = 0; i < heap->count; ++i) {
        HeapAllocation entry;
        if (heap_live_allocation(heap, i, &entry)) bytes += entry.tracked_bytes;
    }
    HeapUsage usage = heap_usage(heap);
    REQUIRE(usage.allocations == count && usage.resources == resources && usage.bytes == bytes);
}

static void sparse_usage(bool track_usage)
{
    Heap heap = {.track_usage = track_usage};
    Value parent = array(&heap, 1);
    Value scratch[96];
    for (size_t i = 0; i < sizeof scratch / sizeof *scratch; ++i) scratch[i] = array(&heap, 2);
    Value child = scratch[20];
    OK(heap_array_add(&heap, parent, child, true));
    Value generator;
    OK(heap_make_generator(&heap, (RandomState){0}, 3, (AllocationSite){0}, &generator));
    usage_matches_live_allocations(&heap, 98, 1);

    heap_unwind(&heap, 2);
    usage_matches_live_allocations(&heap, 3, 1);
    Value reused;
    OK(heap_make_array(&heap, TYPE_BYTE, 24, 4, (AllocationSite){0}, &reused));
    REQUIRE(reused.as.object.handle.generation > 1);
    usage_matches_live_allocations(&heap, 4, 1);
    OK(heap_free(&heap, generator));
    usage_matches_live_allocations(&heap, 3, 0);
    OK(heap_free(&heap, parent));
    REQUIRE(heap_check(&heap, child) == HEAP_STALE);
    usage_matches_live_allocations(&heap, 1, 0);
    OK(heap_free(&heap, reused));
    usage_matches_live_allocations(&heap, 0, 0);
    heap_destroy(&heap);
}

static void deep_tree(void)
{
    Heap heap = {0};
    Value root = array(&heap, 1);
    for (int i = 0; i < 20000; ++i) {
        Value parent = array(&heap, 1);
        OK(heap_array_add(&heap, parent, root, true));
        root = parent;
    }
    REQUIRE(heap.live == 20001);
    Value duplicate;
    OK(heap_copy(&heap, root, true, 1, (AllocationSite){0}, &duplicate));
    REQUIRE(heap.live == 40002);
    OK(heap_free(&heap, root));
    REQUIRE(heap.live == 20001);
    OK(heap_free(&heap, duplicate));
    REQUIRE(heap.live == 0);
    heap_destroy(&heap);
}

static void record_shape(void)
{
    Heap heap = {0};
    RecordField fields[] = {
        {.name = text_from_cstr("score"), .type = TYPE_BYTE},
        {.name = text_from_cstr("items"), .type = TYPE_ARRAY},
    };
    Type player = types_record(&heap.types, NULL, text_from_cstr("player"), fields, 2);
    Type other = types_record(&heap.types, NULL, text_from_cstr("other"), fields, 2);
    REQUIRE(player != TYPE_INFER && other != TYPE_INFER && player != other);
    Value values[] = {value_integer(8), array(&heap, 1)};
    Value first, copied, converted;
    OK(heap_make_record(&heap, player, values, 2, 1, (AllocationSite){0}, &first));
    REQUIRE(heap_coerce(&heap, first, other, &converted) != NULL);
    REQUIRE(heap_coerce(&heap, first, player, &converted) == NULL);
    Value score = value_string(text_from_cstr("score"));
    Value unknown = value_string(text_from_cstr("unknown"));
    REQUIRE(heap_dict_set(&heap, first, score, value_integer(256), TYPE_ANY) == HEAP_ELEMENT_TYPE);
    REQUIRE(heap_dict_set(&heap, first, unknown, value_integer(1), TYPE_ANY) == HEAP_FIXED_FIELDS);
    REQUIRE(heap_dict_get(&heap, first, unknown, &converted) == HEAP_UNKNOWN_FIELD);
    REQUIRE(heap_dict_remove(&heap, first, score, 1, &converted) == HEAP_FIXED_FIELDS);
    REQUIRE(heap_clear(&heap, first) == HEAP_FIXED_FIELDS);
    OK(heap_copy(&heap, first, true, 1, (AllocationSite){0}, &copied));
    REQUIRE(heap_coerce(&heap, copied, player, &converted) == NULL);
    REQUIRE(heap_clear(&heap, copied) == HEAP_FIXED_FIELDS);
    OK(heap_free(&heap, first));
    OK(heap_free(&heap, copied));
    REQUIRE(heap.live == 0);
    heap_destroy(&heap);
}

int main(void)
{
    dictionary_hashes();
    string_prefixes();
    counted_values();
    checked_values();
    temporary_images();
    adoption();
    binding_transitions();
    replacements();
    packed();
    float_array();
    unwinding();
    scene_readers();
    journal_unwinding();
    sparse_usage(false);
    sparse_usage(true);
    deep_tree();
    record_shape();
    return 0;
}
