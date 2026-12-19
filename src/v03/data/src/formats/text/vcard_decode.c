/* vCard inbound decoding: legacy charset parameters (CHARSET=), quoted
 * printable soft breaks and the UTF-8 append path for those values. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vcard_private.h"

QW_DATA_LOCAL int vcard_header_has_quoted_printable(
    const char *line, const QwVCardLineHeader *header)
{
    size_t i = header->params_start;
    while (i < header->header_size) {
        size_t start = i;
        size_t end;
        size_t equals;
        while (i < header->header_size && line[i] != ';') ++i;
        end = i;
        for (equals = start; equals < end && line[equals] != '='; ++equals) {}
        {
            size_t value_start = equals < end ? equals + 1u : end;
            size_t value_size = end - value_start;
            if (value_size >= 2u && line[value_start] == '"' &&
                line[end - 1u] == '"') {
                ++value_start;
                value_size -= 2u;
            }
        if (equals < end &&
            vcard_ascii_equal(line + start, equals - start, "ENCODING") &&
            vcard_ascii_equal(line + value_start, value_size,
                              "QUOTED-PRINTABLE")) return 1;
        }
        if (i < header->header_size) ++i;
    }
    return 0;
}



QW_DATA_LOCAL int vcard_legacy_charset_parameter(const char *text, size_t size)
{
    size_t equals = 0u;
    size_t value_start;
    size_t value_size;
    while (equals < size && text[equals] != '=') ++equals;
    if (equals == size || !vcard_ascii_equal(text, equals, "CHARSET"))
        return VCARD_CHARSET_NONE;
    value_start = equals + 1u;
    value_size = size - value_start;
    if (value_size >= 2u && text[value_start] == '"' &&
        text[size - 1u] == '"') {
        ++value_start;
        value_size -= 2u;
    }
    if (vcard_ascii_equal(text + value_start, value_size, "ISO-8859-1") ||
        vcard_ascii_equal(text + value_start, value_size, "LATIN1"))
        return VCARD_CHARSET_ISO_8859_1;
    if (vcard_ascii_equal(text + value_start, value_size, "WINDOWS-1252") ||
        vcard_ascii_equal(text + value_start, value_size, "CP1252"))
        return VCARD_CHARSET_WINDOWS_1252;
    return VCARD_CHARSET_NONE;
}

QW_DATA_LOCAL int vcard_header_legacy_charset(const char *line,
                                       const QwVCardLineHeader *header)
{
    size_t i = header->params_start;
    int charset = VCARD_CHARSET_NONE;
    while (i < header->header_size) {
        size_t start = i;
        size_t end;
        int candidate;
        while (i < header->header_size && line[i] != ';') ++i;
        end = i;
        candidate = vcard_legacy_charset_parameter(line + start, end - start);
        if (candidate != VCARD_CHARSET_NONE) {
            if (charset != VCARD_CHARSET_NONE && charset != candidate) return -1;
            charset = candidate;
        }
        if (i < header->header_size) ++i;
    }
    return charset;
}

QW_DATA_LOCAL int vcard_append_utf8_codepoint(QwVCardBuffer *buffer,
                                      uint32_t codepoint)
{
    char encoded[4];
    size_t size;
    if (codepoint <= 0x7fu) {
        encoded[0] = (char)codepoint;
        size = 1u;
    } else if (codepoint <= 0x7ffu) {
        encoded[0] = (char)(0xc0u | (codepoint >> 6u));
        encoded[1] = (char)(0x80u | (codepoint & 0x3fu));
        size = 2u;
    } else {
        encoded[0] = (char)(0xe0u | (codepoint >> 12u));
        encoded[1] = (char)(0x80u | ((codepoint >> 6u) & 0x3fu));
        encoded[2] = (char)(0x80u | (codepoint & 0x3fu));
        size = 3u;
    }
    if (buffer->size > QW_VCARD_MAX_LINE ||
        size > QW_VCARD_MAX_LINE - buffer->size)
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    return vcard_buffer_append(buffer, encoded, size)
        ? QW_STATUS_OK : QW_STATUS_ERR_OUT_OF_MEMORY;
}

QW_DATA_LOCAL int vcard_decode_legacy_value(const char *text, size_t size,
                                     int charset, QwVCardBuffer *decoded)
{
    static const uint16_t windows_1252_high[32] = {
        0x20acu, 0u, 0x201au, 0x0192u, 0x201eu, 0x2026u, 0x2020u, 0x2021u,
        0x02c6u, 0x2030u, 0x0160u, 0x2039u, 0x0152u, 0u, 0x017du, 0u,
        0u, 0x2018u, 0x2019u, 0x201cu, 0x201du, 0x2022u, 0x2013u, 0x2014u,
        0x02dcu, 0x2122u, 0x0161u, 0x203au, 0x0153u, 0u, 0x017eu, 0x0178u
    };
    size_t i;
    for (i = 0u; i < size; ++i) {
        uint32_t codepoint = (uint8_t)text[i];
        int rc;
        if (charset == VCARD_CHARSET_WINDOWS_1252 &&
            codepoint >= 0x80u && codepoint <= 0x9fu) {
            codepoint = windows_1252_high[codepoint - 0x80u];
            if (!codepoint) return QW_STATUS_ERR_FORMAT;
        }
        rc = vcard_append_utf8_codepoint(decoded, codepoint);
        if (rc != QW_STATUS_OK) return rc;
    }
    return QW_STATUS_OK;
}

QW_DATA_LOCAL int vcard_qp_soft_break(const QwVCardParser *parser,
                               const QwVCardBuffer *line)
{
    QwVCardLineHeader header;
    if (!parser->version_21 || !line || !line->size ||
        line->data[line->size - 1u] != '=' ||
        !vcard_parse_header(line->data, line->size, &header, 1)) return 0;
    return vcard_header_has_quoted_printable(line->data, &header);
}
