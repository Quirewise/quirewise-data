/* TOML scalar validation: JSON-compatible numbers, the underscore rules,
 * RFC 3339 dates and times, and number normalisation for the IR.
 *
 * <limits.h> and <errno.h> are required here: the overflow checks use
 * LLONG_MAX and strtoll's ERANGE, so these includes must stay with the unit. */

#include <stdint.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "toml_scalars_private.h"

QW_DATA_LOCAL int toml_json_number_valid(const char *text, size_t size)
{
    size_t i = 0u;
    size_t digits;
    if (!size) return 0;
    if (text[i] == '-') ++i;
    if (i >= size) return 0;
    if (text[i] == '0') {
        ++i;
        if (i < size && text[i] >= '0' && text[i] <= '9') return 0;
    } else {
        if (text[i] < '1' || text[i] > '9') return 0;
        while (i < size && text[i] >= '0' && text[i] <= '9') ++i;
    }
    if (i < size && text[i] == '.') {
        ++i; digits = 0u;
        while (i < size && text[i] >= '0' && text[i] <= '9') { ++i; ++digits; }
        if (!digits) return 0;
    }
    if (i < size && (text[i] == 'e' || text[i] == 'E')) {
        ++i;
        if (i < size && (text[i] == '+' || text[i] == '-')) ++i;
        digits = 0u;
        while (i < size && text[i] >= '0' && text[i] <= '9') { ++i; ++digits; }
        if (!digits) return 0;
    }
    return i == size;
}

QW_DATA_LOCAL int toml_digits(const char *text, size_t start, size_t count,
                       unsigned *out)
{
    size_t i;
    unsigned value = 0u;
    for (i = 0u; i < count; ++i) {
        char ch = text[start + i];
        if (ch < '0' || ch > '9') return 0;
        value = value * 10u + (unsigned)(ch - '0');
    }
    *out = value;
    return 1;
}

QW_DATA_LOCAL int toml_time_tail_valid(const char *text, size_t size, size_t start)
{
    unsigned hour, minute, second;
    size_t position = start;
    if (size - position < 8u || !toml_digits(text, position, 2u, &hour) ||
        text[position + 2u] != ':' ||
        !toml_digits(text, position + 3u, 2u, &minute) ||
        text[position + 5u] != ':' ||
        !toml_digits(text, position + 6u, 2u, &second) ||
        hour > 23u || minute > 59u || second > 60u) return 0;
    position += 8u;
    if (position < size && text[position] == '.') {
        ++position;
        if (position >= size || text[position] < '0' || text[position] > '9') return 0;
        while (position < size && text[position] >= '0' && text[position] <= '9')
            ++position;
    }
    if (position < size && (text[position] == 'Z' || text[position] == 'z'))
        ++position;
    else if (position < size && (text[position] == '+' || text[position] == '-')) {
        unsigned offset_hour, offset_minute;
        ++position;
        if (size - position < 5u || !toml_digits(text, position, 2u, &offset_hour) ||
            text[position + 2u] != ':' ||
            !toml_digits(text, position + 3u, 2u, &offset_minute) ||
            offset_hour > 23u || offset_minute > 59u) return 0;
        position += 5u;
    }
    return position == size;
}

QW_DATA_LOCAL int toml_temporal_valid(const char *text, size_t size)
{
    unsigned year, month, day;
    unsigned days_in_month;
    size_t position;
    if (size == 8u || (size > 8u && text[8] == '.' && text[0] >= '0' &&
                      text[0] <= '9'))
        return toml_time_tail_valid(text, size, 0u);
    if (size < 10u || !toml_digits(text, 0u, 4u, &year) || text[4] != '-' ||
        !toml_digits(text, 5u, 2u, &month) || text[7] != '-' ||
        !toml_digits(text, 8u, 2u, &day) || month < 1u || month > 12u ||
        day < 1u) return 0;
    switch (month) {
    case 2u:
        days_in_month = (year % 4u == 0u &&
                         (year % 100u != 0u || year % 400u == 0u)) ? 29u : 28u;
        break;
    case 4u: case 6u: case 9u: case 11u:
        days_in_month = 30u;
        break;
    default:
        days_in_month = 31u;
        break;
    }
    if (day > days_in_month) return 0;
    if (size == 10u) return 1;
    if (text[10] != 'T' && text[10] != 't' && text[10] != ' ') return 0;
    position = 11u;
    return toml_time_tail_valid(text, size, position);
}

QW_DATA_LOCAL int toml_number_underscores_valid(const char *text, size_t size,
                                         unsigned base)
{
    size_t i;
    for (i = 0u; i < size; ++i) {
        if (text[i] == '_') {
            int previous;
            int next;
            if (!i || i + 1u >= size) return 0;
            previous = toml_hex_value(text[i - 1u]);
            next = toml_hex_value(text[i + 1u]);
            if (previous < 0 || next < 0 || (unsigned)previous >= base ||
                (unsigned)next >= base) return 0;
        }
    }
    return 1;
}

QW_DATA_LOCAL int toml_normalize_number(QwTomlParser *parser, const char *text,
                                 size_t size, char *output, size_t capacity,
                                 size_t *out_size)
{
    size_t i;
    size_t used = 0u;
    int has_fraction = 0;
    int had_sign = 0;
    unsigned base = 10u;
    const char *digits;
    size_t digits_size;
    if (!size || size >= capacity) {
        parser->error = size ? QW_STATUS_ERR_RESOURCE_LIMIT : QW_STATUS_ERR_FORMAT;
        return 0;
    }
    if (text[0] == '+' || text[0] == '-') {
        had_sign = 1;
        if (text[0] == '-') output[used++] = '-';
        ++text; --size;
        if (!size) { parser->error = QW_STATUS_ERR_FORMAT; return 0; }
    }
    if (size >= 2u && text[0] == '0' &&
        (text[1] == 'x' || text[1] == 'o' || text[1] == 'b')) {
        unsigned long long value = 0u;
        if (had_sign) { parser->error = QW_STATUS_ERR_FORMAT; return 0; }
        base = text[1] == 'x' ? 16u : text[1] == 'o' ? 8u : 2u;
        digits = text + 2u;
        digits_size = size - 2u;
        if (!digits_size || !toml_number_underscores_valid(digits, digits_size, base)) {
            parser->error = QW_STATUS_ERR_FORMAT;
            return 0;
        }
        for (i = 0u; i < digits_size; ++i) if (digits[i] != '_') {
            int digit = toml_hex_value(digits[i]);
            if (digit < 0 || (unsigned)digit >= base) {
                parser->error = QW_STATUS_ERR_FORMAT;
                return 0;
            }
        }
        for (i = 0u; i < digits_size; ++i) {
            int digit;
            if (digits[i] == '_') continue;
            digit = toml_hex_value(digits[i]);
            if (digit < 0 || (unsigned)digit >= base ||
                value > ((unsigned long long)LLONG_MAX - (unsigned)digit) / base) {
                parser->error = QW_STATUS_ERR_FORMAT;
                return 0;
            }
            value = value * base + (unsigned)digit;
        }
        i = (size_t)snprintf(output + used, capacity - used, "%llu", value);
        if (i >= capacity - used) { parser->error = QW_STATUS_ERR_RESOURCE_LIMIT; return 0; }
        used += i;
    } else {
        if (!toml_number_underscores_valid(text, size, 10u)) {
            parser->error = QW_STATUS_ERR_FORMAT;
            return 0;
        }
        for (i = 0u; i < size; ++i) {
            char ch = text[i];
            if (ch == '_') continue;
            if (ch == '.' || ch == 'e' || ch == 'E') has_fraction = 1;
            if (used + 1u >= capacity) { parser->error = QW_STATUS_ERR_RESOURCE_LIMIT; return 0; }
            output[used++] = ch;
        }
        if (!toml_json_number_valid(output, used)) {
            parser->error = QW_STATUS_ERR_FORMAT;
            return 0;
        }
        if (!has_fraction) {
            errno = 0;
            {
                char *end;
                long long value = strtoll(output, &end, 10);
                if (errno == ERANGE || end != output + used) {
                    parser->error = QW_STATUS_ERR_FORMAT;
                    return 0;
                }
                i = (size_t)snprintf(output, capacity, "%lld", value);
                if (i >= capacity) { parser->error = QW_STATUS_ERR_RESOURCE_LIMIT; return 0; }
                used = i;
            }
        }
    }
    *out_size = used;
    return 1;
}

static int toml_parse_value(QwTomlParser *parser, QwDataValue *out_value,
                            size_t depth);
