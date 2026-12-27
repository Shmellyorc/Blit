#ifndef BLIT_GAME_VALUE_H
#define BLIT_GAME_VALUE_H

#include "value.h"

bool game_value_type(Type type);
Value value_vec2(double x, double y);
Value value_color(uint8_t r, uint8_t g, uint8_t b, uint8_t a);
const char *color_constructor_error(unsigned channels);
uint32_t color_lerp(uint32_t from, uint32_t to, double ratio);
uint32_t color_multiply(uint32_t first, uint32_t second);
Value color_literal(Text text);
NativeMember game_member_at(Type type, size_t index);
const struct ParameterInfo *game_vector_parameter(VectorMethod method);
size_t game_member_count(Type type);
double vec2_distance(Vec2 first, Vec2 second);
const char *game_member(Value receiver, Text name, Value *result);
const char *game_member_set(Value receiver, Text name, Value input, Value *result);
const char *vector_binary(TokenKind operation, Value left, Value right, Value *result);
const char *vector_method(BoundVectorMethod method, Value argument, Value *result);
const char *vector_method_with_args(VectorMethod method, Vec2 vector, const Value *arguments, Value *result);
const char *rect_method(ValueKind method, Rect rect, Value argument, Value *result);
uint32_t color_from_hsv(double hue, double saturation, double brightness, uint8_t alpha);
Vec2 color_hue_saturation(uint32_t color, double *brightness);

#endif
