#ifndef BLIT_DATE_H
#define BLIT_DATE_H

#include "value.h"

typedef struct {
    int64_t year, month, day, hour, minute, second;
} DateParts;

bool date_leap_year(int64_t year);
int date_month_days(int64_t year, int64_t month);
const char *date_from_timestamp(int64_t timestamp, Text zone, DateValue *result);
const char *date_now(Text zone, DateValue *result);
const char *date_create(DateParts parts, Text zone, DateValue *result);
const char *date_parse(Text text, Text format, Text zone, DateValue *result);
const char *date_format(DateValue date, Text format, Value *result);
const char *date_add(DateValue date, int64_t seconds, int64_t days, int64_t months, int64_t years, DateValue *result);
bool date_component(DateValue value, Text name, int64_t *result);
Text date_component_name(size_t index);
Text date_display(DateValue value, char buffer[VALUE_FORMAT_CAPACITY]);

#endif
