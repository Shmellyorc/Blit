#include "binary.h"

#include <float.h>
#include <math.h>
#include <string.h>

_Static_assert(FLT_RADIX == 2 && FLT_MANT_DIG == 24 && FLT_MAX_EXP == 128 && sizeof(float) == 4,
               "binary requires IEEE 754 binary32 float");
_Static_assert(DBL_MANT_DIG == 53 && DBL_MAX_EXP == 1024 && sizeof(double) == 8,
               "binary requires IEEE 754 binary64 double");

typedef enum { BINARY_UNSIGNED, BINARY_SIGNED, BINARY_FLOAT } BinaryKind;

typedef struct {
    unsigned bytes;
    BinaryKind kind;
} Primitive;

static const Primitive primitives[BINARY_PRIMITIVE_COUNT] = {
    [BINARY_U8] = {1, BINARY_UNSIGNED}, [BINARY_U16] = {2, BINARY_UNSIGNED},
    [BINARY_U32] = {4, BINARY_UNSIGNED}, [BINARY_U64] = {8, BINARY_UNSIGNED},
    [BINARY_I8] = {1, BINARY_SIGNED}, [BINARY_I16] = {2, BINARY_SIGNED},
    [BINARY_I32] = {4, BINARY_SIGNED}, [BINARY_I64] = {8, BINARY_SIGNED},
    [BINARY_F32] = {4, BINARY_FLOAT}, [BINARY_F64] = {8, BINARY_FLOAT},
};

_Static_assert(NATIVE_BINARY_READ_F64 - NATIVE_BINARY_READ_U8 + 1 == BINARY_PRIMITIVE_COUNT &&
               NATIVE_BINARY_WRITE_F64 - NATIVE_BINARY_WRITE_U8 + 1 == BINARY_PRIMITIVE_COUNT,
               "raw binary operations must match the primitive codec");

unsigned binary_primitive_width(BinaryPrimitive primitive)
{
    return (unsigned)primitive < BINARY_PRIMITIVE_COUNT ? primitives[primitive].bytes : 0;
}

uint64_t binary_load_word(const uint8_t *data, unsigned bytes, bool little)
{
    uint64_t bits = 0;
    for (unsigned i = 0; i < bytes; ++i) {
        unsigned byte = little ? i : bytes - i - 1;
        bits |= (uint64_t)data[byte] << (i * 8);
    }
    return bits;
}

void binary_store_word(uint8_t *data, unsigned bytes, bool little, uint64_t value)
{
    for (unsigned i = 0; i < bytes; ++i) {
        unsigned byte = little ? i : bytes - i - 1;
        data[byte] = (uint8_t)(value >> (i * 8));
    }
}

int64_t binary_signed_word(uint64_t bits, unsigned bytes)
{
    unsigned width = bytes * 8;
    uint64_t sign = UINT64_C(1) << (width - 1);
    uint64_t mask = UINT64_MAX >> (64 - width);
    return (bits & sign) ? -1 - (int64_t)(mask - bits) : (int64_t)bits;
}

size_t binary_store_var_u32(uint8_t *data, uint32_t number)
{
    size_t length = 0;
    while (number >= 128) {
        data[length++] = (uint8_t)((number & 127) | 128);
        number >>= 7;
    }
    data[length++] = (uint8_t)number;
    return length;
}

bool binary_load_var_u32(const uint8_t *data, size_t limit, size_t *offset, uint32_t *result)
{
    uint32_t number = 0;
    for (unsigned shift = 0; shift <= 28 && *offset < limit; shift += 7) {
        uint8_t byte = data[(*offset)++];
        if (shift == 28 && byte > 15) {
            return false;
        }
        number |= (uint32_t)(byte & 127) << shift;
        if (!(byte & 128)) {
            *result = number;
            return shift == 0 || byte != 0;
        }
    }
    return false;
}

static const char *read_primitive(Primitive primitive, uint64_t word, Value *result)
{
    switch (primitive.kind) {
    case BINARY_UNSIGNED:
        if (word > INT64_MAX) {
            return "unsigned binary value is outside the signed 64-bit range";
        }
        *result = value_integer((int64_t)word);
        return NULL;
    case BINARY_SIGNED:
        *result = value_integer(binary_signed_word(word, primitive.bytes));
        return NULL;
    case BINARY_FLOAT: {
        double number;
        if (primitive.bytes == 4) {
            uint32_t bits = (uint32_t)word;
            if ((bits & UINT32_C(0x7f800000)) == UINT32_C(0x7f800000)) {
                return "binary float must be finite";
            }
            float decimal;
            memcpy(&decimal, &bits, sizeof decimal);
            number = decimal;
        } else {
            if ((word & UINT64_C(0x7ff0000000000000)) == UINT64_C(0x7ff0000000000000)) {
                return "binary float must be finite";
            }
            memcpy(&number, &word, sizeof number);
        }
        *result = (Value){VALUE_FLOAT, {.decimal = number}};
        return NULL;
    }
    }
    return "invalid binary primitive";
}

static const char *encode_primitive(Primitive primitive, Value input, uint64_t *word)
{
    if (primitive.kind != BINARY_FLOAT) {
        int64_t number = input.as.integer;
        unsigned width = primitive.bytes * 8;
        uint64_t limit = primitive.kind == BINARY_UNSIGNED ? UINT64_MAX >> (64 - width) :
                         (UINT64_C(1) << (width - 1)) - 1;
        int64_t minimum = primitive.kind == BINARY_UNSIGNED ? 0 : -1 - (int64_t)limit;
        if (number < minimum || (number >= 0 && (uint64_t)number > limit)) {
            return "integer is outside the requested binary width";
        }
        *word = (uint64_t)number;
    } else {
        double number = input.as.decimal;
        if (!isfinite(number)) {
            return "binary float must be finite";
        }
        if (primitive.bytes == 4) {
            if (fabs(number) > FLT_MAX) {
                return "float is outside the finite binary32 range";
            }
            uint32_t bits;
            float decimal = (float)number;
            memcpy(&bits, &decimal, sizeof bits);
            *word = bits;
        } else {
            memcpy(word, &number, sizeof number);
        }
    }
    return NULL;
}

const char *binary_access(NativeId operation, uint8_t *data, size_t size, int64_t offset,
                          bool little, Value input, Value *result)
{
    bool writing = operation >= NATIVE_BINARY_WRITE_U8;
    unsigned index = (unsigned)(operation - (writing ? NATIVE_BINARY_WRITE_U8 : NATIVE_BINARY_READ_U8));
    if (index >= BINARY_PRIMITIVE_COUNT) {
        return "invalid binary operation";
    }
    Primitive primitive = primitives[index];
    if (offset < 0 || (uint64_t)offset > size || primitive.bytes > size - (size_t)offset) {
        return "binary read or write exceeds the buffer bounds";
    }
    uint8_t *destination = data + (size_t)offset;
    if (!writing) {
        return read_primitive(primitive, binary_load_word(destination, primitive.bytes, little), result);
    }
    uint64_t word;
    const char *failure = encode_primitive(primitive, input, &word);
    if (!failure) {
        binary_store_word(destination, primitive.bytes, little, word);
    }
    return failure;
}
