#include "heap.h"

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
    adoption();
    replacements();
    packed();
    unwinding();
    deep_tree();
    record_shape();
    return 0;
}
