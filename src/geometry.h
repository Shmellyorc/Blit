#ifndef BLIT_GEOMETRY_H
#define BLIT_GEOMETRY_H

#include "bytecode.h"
#include "heap.h"

bool geometry_point_in_rect(Vec2 point, Rect rect);
bool geometry_rects_intersect(Rect first, Rect second);
Rect geometry_rect_intersection(Rect first, Rect second);

const char *geometry_test(NativeId operation, Heap *heap, const Value *arguments, bool *result);

#endif
