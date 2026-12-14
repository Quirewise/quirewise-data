/* YAML scalar decoding: hex/unicode escapes, quoted-string decoding and the
 * plain-scalar number recogniser used by the value parser. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "yaml_private.h"

QW_DATA_LOCAL int yaml_hex_value(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

QW_DATA_LOCAL int yaml_append_codepoint(char *output, size_t capacity, size_t *size,
                                 uint32_t codepoint)
{
    uint8_t bytes[4];
    size_t count;
    if (codepoint <= 0x7fu) {
        bytes[0] = (uint8_t)codepoint; count = 1u;
    } else if (codepoint <= 0x7ffu) {
        bytes[0] = (uint8_t)(0xc0u | (codepoint >> 6));
        bytes[1] = (uint8_t)(0x80u | (codepoint & 0x3fu)); count = 2u;
    } else if (codepoint <= 0xffffu &&
               !(codepoint >= 0xd800u && codepoint <= 0xdfffu)) {
        bytes[0] = (uint8_t)(0xe0u | (codepoint >> 12));
        bytes[1] = (uint8_t)(0x80u | ((codepoint >> 6) & 0x3fu));
        bytes[2] = (uint8_t)(0x80u | (codepoint & 0x3fu)); count = 3u;
    } else if (codepoint <= 0x10ffffu) {
        bytes[0] = (uint8_t)(0xf0u | (codepoint >> 18));
        bytes[1] = (uint8_t)(0x80u | ((codepoint >> 12) & 0x3fu));
        bytes[2] = (uint8_t)(0x80u | ((codepoint >> 6) & 0x3fu));
        bytes[3] = (uint8_t)(0x80u | (codepoint & 0x3fu)); count = 4u;
    } else {
        return 0;
    }
    if (count > capacity - *size) return 0;
    memcpy(output + *size, bytes, count);
    *size += count;
    return 1;
}

QW_DATA_LOCAL int yaml_parse_hex_escape(const char *text, size_t size, size_t *position,
                                 unsigned digits, uint32_t *out_value)
{
    unsigned i;
    uint32_t value = 0u;
    if ((size_t)digits > size - *position) return 0;
    for (i = 0u; i < digits; ++i) {
        int digit = yaml_hex_value(text[(*position)++]);
        if (digit < 0) return 0;
        value = (value << 4) | (unsigned)digit;
    }
    *out_value = value;
    return 1;
}

QW_DATA_LOCAL char *yaml_decode_quoted(QwYamlParser *parser, const char *text,
                                size_t size, size_t *out_size)
{
    char quote;
    char *decoded;
    size_t position = 1u;
    size_t output_size = 0u;
    if (size < 2u || (text[0] != '\'' && text[0] != '"') ||
        text[size - 1u] != text[0]) {
        parser->error = QW_STATUS_ERR_FORMAT;
        return NULL;
    }
    quote = text[0];
    decoded = (char *)yaml_allocate(parser, size + 1u);
    if (!decoded) return NULL;
    while (position < size - 1u) {
        unsigned char ch = (unsigned char)text[position++];
        if (quote == '\'' && ch == '\'' && position < size - 1u &&
            text[position] == '\'') {
            decoded[output_size++] = '\'';
            ++position;
        } else if (quote == '"' && ch == '\\') {
            uint32_t codepoint;
            unsigned digits;
            if (position >= size - 1u) goto invalid;
            ch = (unsigned char)text[position++];
            switch (ch) {
            case '0': goto invalid;
            case 'a': decoded[output_size++] = '\a'; break;
            case 'b': decoded[output_size++] = '\b'; break;
            case 't': case '\t': decoded[output_size++] = '\t'; break;
            case 'n': decoded[output_size++] = '\n'; break;
            case 'v': decoded[output_size++] = '\v'; break;
            case 'f': decoded[output_size++] = '\f'; break;
            case 'r': decoded[output_size++] = '\r'; break;
            case 'e': decoded[output_size++] = 0x1bu; break;
            case ' ': decoded[output_size++] = ' '; break;
            case '"': decoded[output_size++] = '"'; break;
            case '/': decoded[output_size++] = '/'; break;
            case '\\': decoded[output_size++] = '\\'; break;
            case 'N': codepoint = 0x85u; goto append_codepoint;
            case '_': codepoint = 0xa0u; goto append_codepoint;
            case 'L': codepoint = 0x2028u; goto append_codepoint;
            case 'P': codepoint = 0x2029u; goto append_codepoint;
            case 'x': digits = 2u; break;
            case 'u': digits = 4u; break;
            case 'U': digits = 8u; break;
            default: goto invalid;
            }
            if (ch == 'x' || ch == 'u' || ch == 'U') {
                if (!yaml_parse_hex_escape(text, size - 1u, &position,
                                           digits, &codepoint)) goto invalid;
                if (codepoint >= 0xd800u && codepoint <= 0xdbffu) {
                    uint32_t low;
                    if (ch != 'u' || size - 1u - position < 6u ||
                        text[position] != '\\' || text[position + 1u] != 'u')
                        goto invalid;
                    position += 2u;
                    if (!yaml_parse_hex_escape(text, size - 1u, &position,
                                               4u, &low) ||
                        low < 0xdc00u || low > 0xdfffu) goto invalid;
                    codepoint = 0x10000u + ((codepoint - 0xd800u) << 10) +
                                (low - 0xdc00u);
                }
append_codepoint:
                if (!yaml_append_codepoint(decoded, size, &output_size,
                                           codepoint)) goto invalid;
            }
        } else {
            decoded[output_size++] = (char)ch;
        }
    }
    decoded[output_size] = '\0';
    *out_size = output_size;
    return decoded;
invalid:
    yaml_release(parser, decoded, size + 1u);
    parser->error = QW_STATUS_ERR_FORMAT;
    return NULL;
}

QW_DATA_LOCAL int yaml_number_valid(const char *text, size_t size)
{
    size_t i = 0u;
    size_t digits = 0u;
    if (i < size && text[i] == '-') ++i;
    if (i >= size) return 0;
    if (text[i] == '0') {
        ++i;
        if (i < size && text[i] >= '0' && text[i] <= '9') return 0;
    } else {
        if (text[i] < '1' || text[i] > '9') return 0;
        while (i < size && text[i] >= '0' && text[i] <= '9') { ++i; ++digits; }
        if (!digits) return 0;
    }
    if (i < size && text[i] == '.') {
        ++i;
        digits = 0u;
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

QW_DATA_LOCAL int yaml_text_equal(const char *text, size_t size, const char *word)
{
    size_t i;
    size_t word_size = strlen(word);
    if (size != word_size) return 0;
    for (i = 0u; i < size; ++i) {
        char left = text[i];
        char right = word[i];
        if (left >= 'A' && left <= 'Z') left = (char)(left + ('a' - 'A'));
        if (right >= 'A' && right <= 'Z') right = (char)(right + ('a' - 'A'));
        if (left != right) return 0;
    }
    return 1;
}
