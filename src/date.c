#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "date.h"
#include "string_value.h"

#include <errno.h>
#include <string.h>
#include <time.h>

enum { EPOCH_DAY = 719162, LAST_DAY = 3652058, DAY_SECONDS = 86400 };
#define FIRST_TIMESTAMP (-INT64_C(62135596800))
#define LAST_TIMESTAMP INT64_C(253402300799)

typedef struct {
    int32_t offset;
    bool local;
} Zone;

typedef enum { LITERAL, YEAR, MONTH, MONTH_NAME, DAY, HOUR, MINUTE, SECOND, OFFSET } DateToken;

static const char *const month_names[] = {
    "January", "February", "March", "April", "May", "June", "July", "August", "September",
    "October", "November", "December",
};

bool date_leap_year(int64_t year)
{
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

int date_month_days(int64_t year, int64_t month)
{
    static const int lengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return month >= 1 && month <= 12 ? lengths[month - 1] + (month == 2 && date_leap_year(year)) : 0;
}

static bool valid_parts(DateParts p)
{
    return p.year >= 1 && p.year <= 9999 && p.day >= 1 && p.day <= date_month_days(p.year, p.month) &&
           p.hour >= 0 && p.hour <= 23 && p.minute >= 0 && p.minute <= 59 && p.second >= 0 && p.second <= 59;
}

static int64_t day_number(DateParts p)
{
    static const unsigned starts[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    int64_t years = p.year - 1;
    return years * 365 + years / 4 - years / 100 + years / 400 + starts[p.month - 1] +
           (p.month > 2 && date_leap_year(p.year)) + p.day - 1;
}

static int64_t wall_seconds(DateParts p)
{
    return (day_number(p) - EPOCH_DAY) * DAY_SECONDS + p.hour * 3600 + p.minute * 60 + p.second;
}

static DateParts parts_at(int64_t seconds)
{
    int64_t since_origin = seconds - FIRST_TIMESTAMP;
    int day = (int)(since_origin / DAY_SECONDS);
    int time = (int)(since_origin % DAY_SECONDS);
    int eras = day / 146097;
    day -= eras * 146097;
    int centuries = day / 36524;
    if (centuries == 4) {
        centuries = 3;
    }
    day -= centuries * 36524;
    int four_years = day / 1461;
    day -= four_years * 1461;
    int years = day / 365;
    if (years == 4) {
        years = 3;
    }
    day -= years * 365;
    int year = eras * 400 + centuries * 100 + four_years * 4 + years + 1;
    int month = 1;
    while (day >= date_month_days(year, month)) {
        day -= date_month_days(year, month);
        ++month;
    }
    return (DateParts){year, month, day + 1, time / 3600, time / 60 % 60, time % 60};
}

static DateParts from_tm(struct tm time)
{
    return (DateParts){(int64_t)time.tm_year + 1900, (int64_t)time.tm_mon + 1, time.tm_mday,
                       time.tm_hour, time.tm_min, time.tm_sec};
}

static bool local_parts(int64_t timestamp, DateParts *result)
{
    struct tm time;
#ifdef _WIN32
    __time64_t native = (__time64_t)timestamp;
    if (_localtime64_s(&time, &native) != 0) {
        return false;
    }
#else
    time_t native = (time_t)timestamp;
    if ((int64_t)native != timestamp || !localtime_r(&native, &time)) {
        return false;
    }
#endif
    *result = from_tm(time);
    return valid_parts(*result);
}

static bool local_instant(DateParts parts, int64_t *result)
{
    bool found = false;
    int64_t target = wall_seconds(parts);
    for (int daylight_setting = -1; daylight_setting <= 1; ++daylight_setting) {
        struct tm time = {.tm_year = (int)parts.year - 1900, .tm_mon = (int)parts.month - 1,
                          .tm_mday = (int)parts.day, .tm_hour = (int)parts.hour, .tm_min = (int)parts.minute,
                          .tm_sec = (int)parts.second, .tm_isdst = daylight_setting};
        errno = 0;
#ifdef _WIN32
        int64_t stamp = (int64_t)_mktime64(&time);
#else
        int64_t stamp = (int64_t)mktime(&time);
#endif
        DateParts roundtrip;
        if (!(stamp == -1 && errno) && local_parts(stamp, &roundtrip) && wall_seconds(roundtrip) == target &&
            (!found || stamp < *result)) {
            *result = stamp;
            found = true;
        }
    }
    return found;
}

static bool number(Text text, size_t *position, size_t width, int64_t *result)
{
    if (width > text.length - *position) {
        return false;
    }
    int64_t value = 0;
    for (size_t i = 0; i < width; ++i) {
        char c = text.data[*position + i];
        if (c < '0' || c > '9') {
            return false;
        }
        value = value * 10 + c - '0';
    }
    *position += width;
    *result = value;
    return true;
}

static bool take(Text input, size_t *position, char expected)
{
    if (*position == input.length || input.data[*position] != expected) {
        return false;
    }
    ++*position;
    return true;
}

static bool zone_offset(Text text, size_t *position, int32_t *offset)
{
    if (take(text, position, 'Z')) {
        *offset = 0;
        return true;
    }
    bool negative = take(text, position, '-');
    if (!negative && !take(text, position, '+')) {
        return false;
    }
    int64_t hour, minute, second = 0;
    if (!number(text, position, 2, &hour) || !take(text, position, ':') || !number(text, position, 2, &minute)) {
        return false;
    }
    if (text.length - *position >= 3 && text.data[*position] == ':' &&
        text.data[*position + 1] >= '0' && text.data[*position + 1] <= '9' &&
        text.data[*position + 2] >= '0' && text.data[*position + 2] <= '9') {
        ++*position;
        number(text, position, 2, &second);
    }
    if (hour > 23 || minute > 59 || second > 59) {
        return false;
    }
    int32_t total = (int32_t)(hour * 3600 + minute * 60 + second);
    *offset = negative ? -total : total;
    return true;
}

static bool parse_zone(Text name, Zone *result)
{
    *result = (Zone){0};
    if (text_equal(name, text_from_cstr("local"))) {
        result->local = true;
        return true;
    }
    if (text_equal(name, text_from_cstr("utc")) || text_equal(name, text_from_cstr("UTC"))) {
        return true;
    }
    size_t position = 0;
    return zone_offset(name, &position, &result->offset) && position == name.length;
}

static const char *in_zone(int64_t timestamp, Zone zone, DateValue *result)
{
    if (timestamp < FIRST_TIMESTAMP || timestamp > LAST_TIMESTAMP) {
        return "timestamp is outside calendar years 1..9999";
    }
    if (zone.local) {
        DateParts local;
        if (!local_parts(timestamp, &local)) {
            return "the host cannot represent this local timestamp";
        }
        int64_t offset = wall_seconds(local) - timestamp;
        if (offset <= -DAY_SECONDS || offset >= DAY_SECONDS) {
            return "the host returned an unsupported local time offset";
        }
        zone.offset = (int32_t)offset;
    }
    int64_t displayed = timestamp + zone.offset;
    if (displayed < FIRST_TIMESTAMP || displayed > LAST_TIMESTAMP) {
        return "time zone offset moves date outside calendar years 1..9999";
    }
    *result = (DateValue){timestamp, zone.offset, zone.local};
    return NULL;
}

const char *date_from_timestamp(int64_t timestamp, Text zone, DateValue *result)
{
    Zone resolved;
    return parse_zone(zone, &resolved) ? in_zone(timestamp, resolved, result) :
                                         "date zone must be utc, local or a signed HH:MM offset";
}

const char *date_now(Text zone, DateValue *result)
{
    time_t now = time(NULL);
    return now == (time_t)-1 ? "cannot read the wall clock" : date_from_timestamp((int64_t)now, zone, result);
}

static const char *from_parts(DateParts parts, Zone zone, DateValue *result)
{
    if (!valid_parts(parts)) {
        return "invalid Gregorian date or time";
    }
    int64_t stamp = wall_seconds(parts) - zone.offset;
    if (zone.local && !local_instant(parts, &stamp)) {
        return "local date or time does not exist or is outside the host range";
    }
    return in_zone(stamp, zone, result);
}

const char *date_create(DateParts parts, Text zone, DateValue *result)
{
    Zone resolved;
    return parse_zone(zone, &resolved) ? from_parts(parts, resolved, result) :
                                         "date zone must be utc, local or a signed HH:MM offset";
}

static DateToken pattern_token(Text pattern, size_t position, size_t *length)
{
    static const struct { const char *text; size_t length; DateToken token; } tokens[] = {
        {"MMMM", 4, MONTH_NAME}, {"YYYY", 4, YEAR}, {"MM", 2, MONTH}, {"DD", 2, DAY},
        {"HH", 2, HOUR}, {"mm", 2, MINUTE}, {"ss", 2, SECOND}, {"ZZ", 2, OFFSET},
    };
    for (size_t i = 0; i < sizeof tokens / sizeof *tokens; ++i) {
        if (tokens[i].length <= pattern.length - position &&
            memcmp(tokens[i].text, pattern.data + position, tokens[i].length) == 0) {
            *length = tokens[i].length;
            return tokens[i].token;
        }
    }
    *length = 1;
    return LITERAL;
}

static bool read_month(Text text, size_t *position, int64_t *month)
{
    for (unsigned i = 0; i < sizeof month_names / sizeof *month_names; ++i) {
        size_t length = strlen(month_names[i]);
        if (length <= text.length - *position && memcmp(month_names[i], text.data + *position, length) == 0) {
            *month = (int64_t)i + 1;
            *position += length;
            return true;
        }
    }
    return false;
}

const char *date_parse(Text text, Text format, Text zone, DateValue *result)
{
    Zone resolved;
    if (!parse_zone(zone, &resolved)) {
        return "date zone must be utc, local or a signed HH:MM offset";
    }
    DateParts parts = {.year = 1970, .month = 1, .day = 1};
    size_t position = 0;
    unsigned fields = 0;
    for (size_t i = 0; i < format.length;) {
        size_t width;
        DateToken token = pattern_token(format, i, &width);
        unsigned field = 1u << (token == MONTH_NAME ? MONTH : token);
        if (token != LITERAL && (fields & field)) {
            return "date parse pattern has a repeated field";
        }
        fields |= field;
        bool ok;
        switch (token) {
        case LITERAL: ok = take(text, &position, format.data[i]); break;
        case YEAR: ok = number(text, &position, width, &parts.year); break;
        case MONTH: ok = number(text, &position, width, &parts.month); break;
        case MONTH_NAME: ok = read_month(text, &position, &parts.month); break;
        case DAY: ok = number(text, &position, width, &parts.day); break;
        case HOUR: ok = number(text, &position, width, &parts.hour); break;
        case MINUTE: ok = number(text, &position, width, &parts.minute); break;
        case SECOND: ok = number(text, &position, width, &parts.second); break;
        default:
            resolved.local = false;
            ok = zone_offset(text, &position, &resolved.offset);
            break;
        }
        if (!ok) {
            return "date text does not match the pattern";
        }
        i += width;
    }
    if (position != text.length) {
        return "unexpected data after parsed date";
    }
    return from_parts(parts, resolved, result);
}

static Text display_offset(int32_t seconds, char buffer[16])
{
    int offset = seconds < 0 ? -seconds : seconds;
    char sign = seconds < 0 ? '-' : '+';
    int size = offset % 60 ? snprintf(buffer, 16, "%c%02d:%02d:%02d", sign, offset / 3600, offset / 60 % 60, offset % 60) :
                             snprintf(buffer, 16, "%c%02d:%02d", sign, offset / 3600, offset / 60 % 60);
    return (Text){buffer, (size_t)size};
}

const char *date_format(DateValue date, Text format, Value *result)
{
    DateParts p = parts_at(date.timestamp + date.offset);
    StringBuilder builder = {0};
    for (size_t i = 0; i < format.length;) {
        size_t width;
        DateToken token = pattern_token(format, i, &width);
        int64_t values[] = {[YEAR] = p.year, [MONTH] = p.month, [DAY] = p.day, [HOUR] = p.hour,
                            [MINUTE] = p.minute, [SECOND] = p.second};
        Text part;
        char buffer[16];
        if (token == LITERAL) {
            part = (Text){format.data + i, 1};
        } else if (token == MONTH_NAME) {
            part = text_from_cstr(month_names[p.month - 1]);
        } else if (token == OFFSET) {
            part = display_offset(date.offset, buffer);
        } else {
            int length = snprintf(buffer, sizeof buffer, "%0*d", (int)width, (int)values[token]);
            part = (Text){buffer, (size_t)length};
        }
        if (!string_builder_append(&builder, part)) {
            string_builder_destroy(&builder);
            return "out of memory formatting date";
        }
        i += width;
    }
    *result = string_builder_finish(&builder);
    return NULL;
}

const char *date_add(DateValue date, int64_t seconds, int64_t days, int64_t months, int64_t years, DateValue *result)
{
    int64_t span = LAST_TIMESTAMP - FIRST_TIMESTAMP;
    if (seconds < -span || seconds > span || days < -LAST_DAY || days > LAST_DAY ||
        months < -120000 || months > 120000 || years < -9999 || years > 9999) {
        return "date addition is outside calendar years 1..9999";
    }
    Zone zone = {date.offset, date.local};
    if (days || months || years) {
        DateParts part = parts_at(date.timestamp + date.offset);
        int64_t month = (part.year - 1) * 12 + part.month - 1 + months + years * 12;
        if (month < 0 || month >= 9999 * 12) {
            return "date addition is outside calendar years 1..9999";
        }
        part.year = month / 12 + 1;
        part.month = month % 12 + 1;
        int maximum = date_month_days(part.year, part.month);
        if (part.day > maximum) {
            part.day = maximum;
        }
        int64_t day = day_number(part) + days;
        if (day < 0 || day > LAST_DAY) {
            return "date addition is outside calendar years 1..9999";
        }
        DateParts moved = parts_at(FIRST_TIMESTAMP + day * DAY_SECONDS);
        part.year = moved.year;
        part.month = moved.month;
        part.day = moved.day;
        const char *failure = from_parts(part, zone, &date);
        if (failure) {
            return failure;
        }
    }
    return in_zone(date.timestamp + seconds, zone, result);
}

static const char *const component_names[] = {
    "year", "month", "day", "hour", "minute", "second", "offset_seconds", "timestamp",
};

Text date_component_name(size_t index)
{
    return index < sizeof component_names / sizeof *component_names ? text_from_cstr(component_names[index]) :
                                                                      (Text){0};
}

static size_t component_index(Text name)
{
    for (size_t i = 0; i < sizeof component_names / sizeof *component_names; ++i) {
        if (text_equal(name, date_component_name(i))) {
            return i;
        }
    }
    return SIZE_MAX;
}

bool date_component(DateValue date, Text name, int64_t *result)
{
    size_t index = component_index(name);
    if (index == SIZE_MAX) {
        return false;
    }
    DateParts p = parts_at(date.timestamp + date.offset);
    int64_t values[] = {p.year, p.month, p.day, p.hour, p.minute, p.second, date.offset, date.timestamp};
    *result = values[index];
    return true;
}

Text date_display(DateValue date, char buffer[VALUE_FORMAT_CAPACITY])
{
    DateParts p = parts_at(date.timestamp + date.offset);
    char zone[16];
    Text offset = display_offset(date.offset, zone);
    int size = snprintf(buffer, VALUE_FORMAT_CAPACITY, "%04d-%02d-%02dT%02d:%02d:%02d%.*s",
                        (int)p.year, (int)p.month, (int)p.day, (int)p.hour, (int)p.minute, (int)p.second,
                        (int)offset.length, offset.data);
    return (Text){buffer, (size_t)size};
}
