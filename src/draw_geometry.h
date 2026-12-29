#ifndef BLIT_DRAW_GEOMETRY_H
#define BLIT_DRAW_GEOMETRY_H

#include "graphics.h"

const char *draw_pixel(Graphics *graphics, Vec2 position, uint32_t color);
const char *draw_line(Graphics *graphics, Vec2 start, Vec2 finish, double width, uint32_t color);
const char *draw_outline(Graphics *graphics, const Vec2 *points, size_t count, uint32_t color);
const char *draw_rect(Graphics *graphics, Rect bounds, bool filled, double thickness, uint32_t color);
const char *draw_rounded_rect(Graphics *graphics, Rect bounds, double radius, bool filled, double thickness,
                              uint32_t color);
const char *draw_triangle(Graphics *graphics, Vec2 a, Vec2 b, Vec2 c, bool filled, double thickness, uint32_t color);
const char *draw_polygon(Graphics *graphics, const Vec2 *points, size_t count, bool filled, double thickness,
                         uint32_t color);
enum { DRAW_MAX_CIRCLE_SEGMENTS = 512 };
unsigned draw_circle_segments(double pixel_radius);
const char *draw_circle(Graphics *graphics, Vec2 center, double radius, bool filled, double thickness, uint32_t color);

#endif
