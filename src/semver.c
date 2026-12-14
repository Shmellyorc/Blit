#include "semver.h"

#include <string.h>

static bool is_digit(char code)
{
    return code >= '0' && code <= '9';
}

static bool component(Text text, size_t *at, uint32_t *value)
{
    size_t start = *at;
    uint32_t number = 0;
    while (*at < text.length && is_digit(text.data[*at])) {
        uint32_t digit = (uint32_t)(text.data[(*at)++] - '0');
        if (number > (UINT32_MAX - digit) / 10) {
            return false;
        }
        number = number * 10 + digit;
    }
    *value = number;
    return *at > start && (*at - start == 1 || text.data[start] != '0');
}

static bool take(Text text, size_t *at, char code)
{
    if (*at == text.length || text.data[*at] != code) {
        return false;
    }
    ++*at;
    return true;
}

static bool identifiers(Text text, size_t *at, bool prerelease)
{
    do {
        size_t start = *at;
        bool numeric = true;
        while (*at < text.length) {
            char code = text.data[*at];
            bool digit = is_digit(code);
            if (!digit && code != '-' && !(code >= 'A' && code <= 'Z') &&
                !(code >= 'a' && code <= 'z')) {
                break;
            }
            numeric &= digit;
            ++*at;
        }
        if (*at == start || (prerelease && numeric && *at - start > 1 && text.data[start] == '0')) {
            return false;
        }
    } while (take(text, at, '.'));
    return true;
}

bool semver_parse(Text text, Semver *version)
{
    size_t at = 0;
    Semver result = {0};
    if (text.length > 120 || !component(text, &at, &result.major) || !take(text, &at, '.') ||
        !component(text, &at, &result.minor) || !take(text, &at, '.') ||
        !component(text, &at, &result.patch)) {
        return false;
    }
    if (take(text, &at, '-')) {
        size_t start = at;
        if (!identifiers(text, &at, true)) {
            return false;
        }
        result.prerelease = (Text){text.data + start, at - start};
    }
    if ((take(text, &at, '+') && !identifiers(text, &at, false)) || at != text.length) {
        return false;
    }
    *version = result;
    return true;
}

static Text next_identifier(Text *text)
{
    const char *dot = memchr(text->data, '.', text->length);
    size_t length = dot ? (size_t)(dot - text->data) : text->length;
    Text result = {text->data, length};
    size_t advance = length + (dot != NULL);
    text->data += advance;
    text->length -= advance;
    return result;
}

static bool numeric_identifier(Text id)
{
    for (size_t i = 0; i < id.length; ++i) {
        if (!is_digit(id.data[i])) {
            return false;
        }
    }
    return true;
}

static int compare_size(size_t a, size_t b)
{
    return (a > b) - (a < b);
}

static int compare_identifiers(Text left, Text right)
{
    bool a = numeric_identifier(left), b = numeric_identifier(right);
    if (a != b) {
        return a ? -1 : 1;
    }
    if (a && left.length != right.length) {
        return compare_size(left.length, right.length);
    }
    size_t common = left.length < right.length ? left.length : right.length;
    int order = memcmp(left.data, right.data, common);
    return order ? order : compare_size(left.length, right.length);
}

int semver_compare(Semver left, Semver right)
{
    if (left.major != right.major) {
        return compare_size(left.major, right.major);
    }
    if (left.minor != right.minor) {
        return compare_size(left.minor, right.minor);
    }
    if (left.patch != right.patch) {
        return compare_size(left.patch, right.patch);
    }
    Text a = left.prerelease, b = right.prerelease;
    if (!a.length || !b.length) {
        return compare_size(b.length, a.length);
    }
    while (a.length && b.length) {
        Text first = next_identifier(&a), second = next_identifier(&b);
        int order = compare_identifiers(first, second);
        if (order) {
            return order;
        }
    }
    return compare_size(a.length, b.length);
}

static bool spaces(Text text, size_t *at)
{
    size_t start = *at;
    while (*at < text.length && (text.data[*at] == ' ' || text.data[*at] == '\t')) {
        ++*at;
    }
    return *at != start;
}

bool semver_range(Text expression, const Semver *version, bool *matches)
{
    *matches = true;
    if (!expression.length || expression.length > 512) {
        return false;
    }
    size_t at = 0;
    spaces(expression, &at);
    if (take(expression, &at, '*')) {
        spaces(expression, &at);
        return at == expression.length;
    }
    if (at == expression.length) {
        return false;
    }
    while (at < expression.length) {
        char relation = '=';
        bool inclusive = true;
        if (take(expression, &at, '<')) {
            relation = '<';
            inclusive = take(expression, &at, '=');
        } else if (take(expression, &at, '>')) {
            relation = '>';
            inclusive = take(expression, &at, '=');
        } else {
            take(expression, &at, '=');
        }
        spaces(expression, &at);
        size_t start = at;
        while (at < expression.length && expression.data[at] != ' ' && expression.data[at] != '\t') {
            ++at;
        }
        Semver boundary;
        if (!semver_parse((Text){expression.data + start, at - start}, &boundary)) {
            return false;
        }
        if (version) {
            int order = semver_compare(*version, boundary);
            *matches &= (inclusive && order == 0) || (relation == '<' && order < 0) ||
                        (relation == '>' && order > 0);
        }
        spaces(expression, &at);
    }
    return true;
}
