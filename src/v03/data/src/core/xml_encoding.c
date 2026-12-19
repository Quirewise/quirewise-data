/* XML input encoding: byte-order normalisation, declared-encoding lookup,
 * conversion to UTF-8 and external-entity loading. */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/charset/charset.h"
#include "xml_parser_private.h"

static int qwx_normalize_utf32(QwXmlParser *parser, const uint8_t *data, size_t size, int little_endian, size_t offset);
static int qwx_skip_external_text_declaration(QwXmlParser *parser);
static int qwx_normalize_utf16(QwXmlParser *parser, const uint8_t *data, size_t size, int little_endian, size_t offset);
static int qwx_find_input_encoding(const uint8_t *data, size_t size, char *name, size_t name_capacity);
static int qwx_extract_encoding(const uint8_t *data, size_t start, size_t end, const char *key, char *name, size_t name_capacity);
static int qwx_convert_to_utf8(QwXmlParser *parser, const uint8_t *data, size_t size, const QwXmlEncoding *encoding);

static int qwx_normalize_utf32(QwXmlParser *parser, const uint8_t *data,
                               size_t size, int little_endian, size_t offset)
{
    QwXmlBuffer buffer = {0};
    size_t position = offset;
    if (offset > size || (size - offset) % 4u != 0u) {
        return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                        "UTF-32 XML has an incomplete code unit");
    }
    while (position < size) {
        uint32_t cp;
        if (little_endian) {
            cp = (uint32_t)data[position] |
                 ((uint32_t)data[position + 1u] << 8) |
                 ((uint32_t)data[position + 2u] << 16) |
                 ((uint32_t)data[position + 3u] << 24);
        } else {
            cp = ((uint32_t)data[position] << 24) |
                 ((uint32_t)data[position + 1u] << 16) |
                 ((uint32_t)data[position + 2u] << 8) |
                 (uint32_t)data[position + 3u];
        }
        position += 4u;
        if (!qwx_append_codepoint(parser, &buffer, cp)) {
            free(buffer.data);
            return 0;
        }
    }
    if (!buffer.data) {
        buffer.data = (char *)qwx_allocate(parser, 1u);
        if (!buffer.data) return 0;
        buffer.data[0] = '\0';
        buffer.capacity = 1u;
    }
    parser->normalized_input = (uint8_t *)buffer.data;
    parser->input = parser->normalized_input;
    parser->size = buffer.size;
    return 1;
}

QW_DATA_LOCAL int qwx_get_external_text(QwXmlParser *parser,
                                const QwXmlEntity *entity,
                                char **out_text, size_t *out_size,
                                const char **out_base_uri)
{
    static const uint8_t empty_resource[1] = {0u};
    const QwXmlParseOptions *options = parser->options;
    const uint8_t *resource = NULL;
    size_t resource_size = 0u;
    const char *resolved_base_uri = NULL;
    char *base_uri_copy = NULL;
    QwXmlParser input_parser;
    size_t text_size;
    int ok = 0;
    *out_text = NULL;
    *out_size = 0u;
    if (out_base_uri) *out_base_uri = NULL;
    if (!options || !options->resolve_entity)
        return qwx_fail(parser, QW_XML_ERROR_UNSUPPORTED,
                        "External XML parameter entities require a resolver");
    if (!options->resolve_entity(options->resolver_context,
            entity->public_id, entity->system_id, entity->base_uri,
            &resource, &resource_size, &resolved_base_uri) ||
        (resource_size && !resource))
        return qwx_fail(parser, QW_XML_ERROR_UNSUPPORTED,
                        "External XML parameter entity could not be resolved");
    if (resource_size > QW_XML_MAX_INPUT_BYTES ||
        resource_size > QW_XML_MAX_INPUT_BYTES - parser->external_loaded_bytes) {
        if (options->release_entity && resource)
            options->release_entity(options->resolver_context, resource,
                                    resource_size);
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML external resource budget exceeded");
    }
    parser->external_loaded_bytes += resource_size;
    memset(&input_parser, 0, sizeof(input_parser));
    input_parser.error = parser->error;
    if (!resource_size) {
        input_parser.input = empty_resource;
        input_parser.size = 0u;
        input_parser.source_code_page = 65001u;
    } else if (!qwx_prepare_input(&input_parser, resource, resource_size)) {
        free(input_parser.normalized_input);
        if (options->release_entity && resource)
            options->release_entity(options->resolver_context, resource,
                                    resource_size);
        return 0;
    }
    if (!qwx_skip_external_text_declaration(&input_parser)) goto cleanup;
    text_size = input_parser.size - input_parser.position;
    *out_text = qwx_duplicate(parser,
        (const char *)input_parser.input + input_parser.position, text_size);
    if (!*out_text) goto cleanup;
    if (out_base_uri && resolved_base_uri) {
        base_uri_copy = qwx_duplicate(parser, resolved_base_uri,
                                      strlen(resolved_base_uri));
        if (!base_uri_copy) {
            qwx_release(parser, *out_text, text_size + 1u);
            *out_text = NULL;
            goto cleanup;
        }
        *out_base_uri = base_uri_copy;
        base_uri_copy = NULL;
    }
    *out_size = text_size;
    ok = 1;

cleanup:
    qwx_release(parser, base_uri_copy,
                base_uri_copy ? strlen(base_uri_copy) + 1u : 0u);
    free(input_parser.normalized_input);
    if (options->release_entity && resource)
        options->release_entity(options->resolver_context, resource,
                                resource_size);
    return ok;
}

static int qwx_skip_external_text_declaration(QwXmlParser *parser)
{
    char name[16];
    char value[64];
    QwXmlEncoding encoding;
    size_t before_space;
    if (!qwx_starts(parser, "<?xml") || parser->size < 6u ||
        !(parser->input[5] == ' ' || parser->input[5] == '\t' ||
          parser->input[5] == '\r' || parser->input[5] == '\n')) return 1;
    parser->position += 5u;
    before_space = parser->position;
    qwx_skip_space(parser);
    if (parser->position == before_space ||
        !qwx_read_xml_pseudo_attribute(parser, name, sizeof(name),
                                       value, sizeof(value)))
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "External XML text declaration is malformed");
    if (strcmp(name, "version") == 0) {
        if (!qwx_xml_version_number_valid(value))
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "External XML text declaration has an invalid version");
        before_space = parser->position;
        qwx_skip_space(parser);
        if (parser->position == before_space ||
            !qwx_read_xml_pseudo_attribute(parser, name, sizeof(name),
                                           value, sizeof(value)))
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "External XML text declaration requires an encoding");
    }
    if (strcmp(name, "encoding") != 0 ||
        !qwx_encoding_name_valid(value) ||
        !qwx_encoding_from_name(value, &encoding))
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "External XML text declaration has an invalid encoding");
    if (encoding.windows_code_page != parser->source_code_page &&
        !(encoding.generic_utf16 &&
          (parser->source_code_page == 1200u ||
           parser->source_code_page == 1201u)) &&
        !(encoding.generic_utf32 &&
          (parser->source_code_page == 12000u ||
           parser->source_code_page == 12001u)))
        return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                        "External XML text declaration disagrees with its byte encoding");
    qwx_skip_space(parser);
    if (!qwx_starts(parser, "?>"))
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "External XML text declaration has trailing syntax");
    parser->position += 2u;
    return 1;
}

static int qwx_normalize_utf16(QwXmlParser *parser, const uint8_t *data,
                               size_t size, int little_endian, size_t offset)
{
    QwXmlBuffer buffer = {0};
    size_t position = offset;
    while (position + 1u < size) {
        uint32_t cp;
        uint16_t first = little_endian
            ? (uint16_t)(data[position] | ((uint16_t)data[position + 1u] << 8))
            : (uint16_t)(((uint16_t)data[position] << 8) | data[position + 1u]);
        position += 2u;
        cp = first;
        if (first >= 0xd800u && first <= 0xdbffu) {
            uint16_t second;
            if (position + 1u >= size) {
                free(buffer.data);
                return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                                "UTF-16 XML ends inside a surrogate pair");
            }
            second = little_endian
                ? (uint16_t)(data[position] | ((uint16_t)data[position + 1u] << 8))
                : (uint16_t)(((uint16_t)data[position] << 8) | data[position + 1u]);
            position += 2u;
            if (second < 0xdc00u || second > 0xdfffu) {
                free(buffer.data);
                return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                                "UTF-16 XML has an invalid surrogate pair");
            }
            cp = 0x10000u + (((uint32_t)first - 0xd800u) << 10) +
                 ((uint32_t)second - 0xdc00u);
        } else if (first >= 0xdc00u && first <= 0xdfffu) {
            free(buffer.data);
            return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                            "UTF-16 XML has an unpaired low surrogate");
        }
        if (!qwx_append_codepoint(parser, &buffer, cp)) {
            free(buffer.data);
            return 0;
        }
    }
    if (position != size) {
        free(buffer.data);
        return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                        "UTF-16 XML has an incomplete code unit");
    }
    parser->normalized_input = (uint8_t *)buffer.data;
    parser->input = parser->normalized_input;
    parser->size = buffer.size;
    return 1;
}

static int qwx_find_input_encoding(const uint8_t *data, size_t size,
                                   char *name, size_t name_capacity)
{
    size_t end = 6u;
    if (size < 6u || memcmp(data, "<?xml", 5u) != 0 ||
        (data[5] != ' ' && data[5] != '\t' &&
         data[5] != '\r' && data[5] != '\n')) return 0;
    while (end + 1u < size &&
           !(data[end] == '?' && data[end + 1u] == '>')) ++end;
    if (end + 1u >= size) return 0;
    if (qwx_extract_encoding(data, 6u, end, "encoding",
                             name, name_capacity)) return 1;
    return 0;
}

QW_DATA_LOCAL int qwx_prepare_input(QwXmlParser *parser, const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t position = 0u;
    char declared_name[64];
    QwXmlEncoding encoding;
    int has_declared_encoding;
    if (!data || !size) {
        return qwx_fail(parser, QW_XML_ERROR_ARGUMENT,
                        "XML input is empty");
    }
    if (size > QW_XML_MAX_INPUT_BYTES) {
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML input exceeds the parser limit");
    }
    if (size >= 4u && bytes[0] == 0x00u && bytes[1] == 0x00u &&
        bytes[2] == 0xfeu && bytes[3] == 0xffu) {
        parser->source_code_page = 12001u;
        if (!qwx_normalize_utf32(parser, bytes, size, 0, 4u)) return 0;
    } else if (size >= 4u && bytes[0] == 0xffu && bytes[1] == 0xfeu &&
               bytes[2] == 0x00u && bytes[3] == 0x00u) {
        parser->source_code_page = 12000u;
        if (!qwx_normalize_utf32(parser, bytes, size, 1, 4u)) return 0;
    } else if (size >= 4u && bytes[0] == 0x00u && bytes[1] == 0x00u &&
               bytes[2] == 0x00u && bytes[3] == '<') {
        parser->source_code_page = 12001u;
        if (!qwx_normalize_utf32(parser, bytes, size, 0, 0u)) return 0;
    } else if (size >= 4u && bytes[0] == '<' && bytes[1] == 0x00u &&
               bytes[2] == 0x00u && bytes[3] == 0x00u) {
        parser->source_code_page = 12000u;
        if (!qwx_normalize_utf32(parser, bytes, size, 1, 0u)) return 0;
    } else if (size >= 2u && bytes[0] == 0xffu && bytes[1] == 0xfeu) {
        parser->source_code_page = 1200u;
        if (!qwx_normalize_utf16(parser, bytes, size, 1, 2u)) return 0;
    } else if (size >= 2u && bytes[0] == 0xfeu && bytes[1] == 0xffu) {
        parser->source_code_page = 1201u;
        if (!qwx_normalize_utf16(parser, bytes, size, 0, 2u)) return 0;
    } else if (size >= 4u && bytes[0] == '<' && bytes[1] == 0u &&
               bytes[3] == 0u) {
        parser->source_code_page = 1200u;
        if (!qwx_normalize_utf16(parser, bytes, size, 1, 0u)) return 0;
    } else if (size >= 4u && bytes[0] == 0u && bytes[1] == '<' &&
               bytes[2] == 0u) {
        parser->source_code_page = 1201u;
        if (!qwx_normalize_utf16(parser, bytes, size, 0, 0u)) return 0;
    } else {
        if (size >= 3u && bytes[0] == 0xefu && bytes[1] == 0xbbu &&
            bytes[2] == 0xbfu) position = 3u;
        parser->source_code_page = 65001u;
        parser->input = bytes + position;
        parser->size = size - position;
        has_declared_encoding = position == 0u &&
            qwx_find_input_encoding(parser->input, parser->size,
                                    declared_name, sizeof(declared_name));
        if (has_declared_encoding) {
            if (!qwx_encoding_from_name(declared_name, &encoding)) {
                return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                                "XML encoding declaration is not supported");
            }
            parser->source_code_page = encoding.windows_code_page;
            if (encoding.windows_code_page == 1200u ||
                encoding.windows_code_page == 1201u) {
                if (!qwx_normalize_utf16(parser, parser->input, parser->size,
                        encoding.windows_code_page == 1200u, 0u)) return 0;
            } else if (encoding.windows_code_page == 12000u ||
                       encoding.windows_code_page == 12001u) {
                if (!qwx_normalize_utf32(parser, parser->input, parser->size,
                        encoding.windows_code_page == 12000u, 0u)) return 0;
            } else if (encoding.windows_code_page != 65001u) {
                if (!qwx_convert_to_utf8(parser, parser->input,
                                         parser->size, &encoding)) return 0;
            }
        }
    }
    position = 0u;
    while (position < parser->size) {
        size_t next = position;
        uint32_t cp;
        if (!qwx_decode_utf8(parser->input, parser->size, &next, &cp) ||
            !qwx_xml_character(cp)) {
            return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                            "XML input is not valid UTF-8 or contains invalid characters");
        }
        position = next;
    }
    return 1;
}

QW_DATA_LOCAL int qwx_parse_external_resource(QwXmlParser *parser,
                                       const char *public_id,
                                       const char *system_id,
                                       const char *base_uri,
                                       int content_entity)
{
    static const uint8_t empty_resource[1] = {0u};
    const QwXmlParseOptions *options = parser->options;
    const uint8_t *resource = NULL;
    size_t resource_size = 0u;
    const char *resolved_base_uri = NULL;
    QwXmlParser input_parser;
    const uint8_t *saved_input = parser->input;
    const uint32_t *saved_input_origins = parser->input_origin_ids;
    size_t saved_size = parser->size;
    size_t saved_position = parser->position;
    const char *saved_base_uri = parser->current_base_uri;
    QwXmlNode *saved_current = parser->current;
    size_t saved_depth = parser->depth;
    unsigned saved_entity_expansion_depth = parser->entity_expansion_depth;
    unsigned saved_source_code_page = parser->source_code_page;
    int saved_external_subset = parser->in_external_subset;
    uint32_t saved_input_origin_id = parser->input_origin_id;
    uint32_t external_origin_id;
    int ok = 0;
    if (!options || !options->resolve_entity)
        return qwx_fail(parser, QW_XML_ERROR_UNSUPPORTED,
                        "External XML resources require a resolver");
    if (parser->entity_expansion_depth >= QW_XML_MAX_ENTITY_DEPTH)
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML external entity nesting limit exceeded");
    if (!system_id)
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "External XML identifier has no system identifier");
    if (!options->resolve_entity(options->resolver_context, public_id,
            system_id, base_uri ? base_uri : options->base_uri,
            &resource, &resource_size, &resolved_base_uri) ||
        (resource_size && !resource)) {
        return qwx_fail(parser, QW_XML_ERROR_UNSUPPORTED,
                        "XML external resource could not be resolved");
    }
    if (resource_size > QW_XML_MAX_INPUT_BYTES ||
        resource_size > QW_XML_MAX_INPUT_BYTES - parser->external_loaded_bytes) {
        if (options->release_entity)
            options->release_entity(options->resolver_context, resource,
                                    resource_size);
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML external resource budget exceeded");
    }
    parser->external_loaded_bytes += resource_size;
    memset(&input_parser, 0, sizeof(input_parser));
    input_parser.error = parser->error;
    if (!resource_size) {
        input_parser.input = empty_resource;
        input_parser.size = 0u;
        input_parser.source_code_page = 65001u;
    } else if (!qwx_prepare_input(&input_parser, resource, resource_size)) {
        free(input_parser.normalized_input);
        if (options->release_entity)
            options->release_entity(options->resolver_context, resource,
                                    resource_size);
        return 0;
    }
    external_origin_id = parser->in_parameter_entity
        ? qwx_next_parameter_entity_origin(parser) : 0u;
    if (parser->in_parameter_entity && !external_origin_id) {
        free(input_parser.normalized_input);
        if (options->release_entity)
            options->release_entity(options->resolver_context, resource,
                                    resource_size);
        return 0;
    }
    parser->input = input_parser.input;
    parser->input_origin_ids = NULL;
    parser->input_origin_id = external_origin_id;
    parser->size = input_parser.size;
    parser->position = 0u;
    parser->source_code_page = input_parser.source_code_page;
    parser->current_base_uri = resolved_base_uri
        ? resolved_base_uri : (base_uri ? base_uri : options->base_uri);
    if (!content_entity) parser->in_external_subset = 1;
    ++parser->entity_expansion_depth;
    if (qwx_skip_external_text_declaration(parser)) {
        if (content_entity) {
            ok = qwx_parse_content(parser);
            if (ok && (parser->current != saved_current ||
                       parser->depth != saved_depth))
                ok = qwx_fail(parser, QW_XML_ERROR_FORMAT,
                              "External XML entity replacement is not balanced");
        } else {
            ok = qwx_parse_dtd_subset(parser, 0);
        }
    }
    parser->input = saved_input;
    parser->input_origin_ids = saved_input_origins;
    parser->input_origin_id = saved_input_origin_id;
    parser->size = saved_size;
    parser->position = saved_position;
    parser->current_base_uri = saved_base_uri;
    parser->current = saved_current;
    parser->depth = saved_depth;
    parser->source_code_page = saved_source_code_page;
    parser->in_external_subset = saved_external_subset;
    parser->entity_expansion_depth = saved_entity_expansion_depth;
    free(input_parser.normalized_input);
    if (options->release_entity)
        options->release_entity(options->resolver_context, resource,
                                resource_size);
    return ok;
}

static int qwx_extract_encoding(const uint8_t *data, size_t start, size_t end,
                                const char *key,
                                char *name,
                                size_t name_capacity)
{
    size_t i;
    for (i = start; i < end; ++i) {
        size_t cursor;
        size_t count;
        size_t key_size = strlen(key);
        if (i == start || (data[i - 1u] != ' ' && data[i - 1u] != '\t' &&
                           data[i - 1u] != '\r' && data[i - 1u] != '\n'))
            continue;
        if (key_size > end - i || memcmp(data + i, key, key_size) != 0)
            continue;
        cursor = i + key_size;
        while (cursor < end && (data[cursor] == ' ' || data[cursor] == '\t' ||
               data[cursor] == '\r' || data[cursor] == '\n')) ++cursor;
        if (cursor >= end || data[cursor++] != '=') continue;
        while (cursor < end && (data[cursor] == ' ' || data[cursor] == '\t' ||
               data[cursor] == '\r' || data[cursor] == '\n')) ++cursor;
        if (cursor >= end || (data[cursor] != '\'' && data[cursor] != '"'))
            continue;
        {
            uint8_t quote = data[cursor++];
            size_t value_start = cursor;
            while (cursor < end && data[cursor] != quote) ++cursor;
            count = cursor - value_start;
            if (cursor == end || count == 0u || count >= name_capacity)
                return 0;
            memcpy(name, data + value_start, count);
            name[count] = '\0';
            return 1;
        }
    }
    return 0;
}

static int qwx_convert_to_utf8(QwXmlParser *parser, const uint8_t *data,
                               size_t size, const QwXmlEncoding *encoding)
{
    const char *source_encoding = encoding->charset_name;
    QwStatus status;
    size_t output_size = 0u;
    size_t converted_size = 0u;
    uint8_t *output;
    if (encoding->generic_utf16) {
        source_encoding = parser->source_code_page == 1200u
            ? "UTF-16LE" : "UTF-16BE";
    } else if (encoding->generic_utf32) {
        source_encoding = parser->source_code_page == 12001u
            ? "UTF-32BE" : "UTF-32LE";
    }
    if (size > INT_MAX || !source_encoding) {
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "Encoded XML input is too large for conversion");
    }
    status = qwcharset_convert(source_encoding, "UTF-8", data, size,
                                NULL, 0u, &output_size);
    if (status == QW_STATUS_ERR_RESOURCE_LIMIT || output_size == SIZE_MAX) {
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "Encoded XML input is too large for conversion");
    }
    if (status != QW_STATUS_OK) {
        return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                        "XML encoding is unsupported or contains invalid bytes");
    }
    output = (uint8_t *)qwx_allocate(parser, output_size + 1u);
    if (!output) return 0;
    status = qwcharset_convert(source_encoding, "UTF-8", data, size,
                                output, output_size, &converted_size);
    if (status != QW_STATUS_OK || converted_size != output_size) {
        qwx_release(parser, output, output_size + 1u);
        return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                        "XML encoding conversion failed");
    }
    output[output_size] = '\0';
    parser->normalized_input = output;
    parser->input = parser->normalized_input;
    parser->size = output_size;
    return 1;
}

QW_DATA_LOCAL int qwx_encoding_from_name(const char *name, QwXmlEncoding *encoding)
{
    char normalized[64];
    size_t source = 0u;
    size_t target = 0u;
    if (!name || !encoding) return 0;
    encoding->charset_name = NULL;
    encoding->windows_code_page = 0u;
    encoding->generic_utf16 = 0;
    encoding->generic_utf32 = 0;
    while (name[source] && target + 1u < sizeof(normalized)) {
        unsigned char c = (unsigned char)name[source++];
        if (c == '-' || c == '_' || c == ' ' || c == '.') continue;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + ('a' - 'A'));
        normalized[target++] = (char)c;
    }
    if (name[source] || target == 0u) return 0;
    normalized[target] = '\0';
    if (strcmp(normalized, "utf8") == 0) {
        encoding->charset_name = "UTF-8";
        encoding->windows_code_page = 65001u;
    } else if (strcmp(normalized, "utf16") == 0) {
        encoding->charset_name = "UTF-16BE";
        encoding->windows_code_page = 1201u;
        encoding->generic_utf16 = 1;
    } else if (strcmp(normalized, "utf16be") == 0) {
        encoding->charset_name = "UTF-16BE";
        encoding->windows_code_page = 1201u;
    } else if (strcmp(normalized, "utf16le") == 0) {
        encoding->charset_name = "UTF-16LE";
        encoding->windows_code_page = 1200u;
    } else if (strcmp(normalized, "utf32") == 0) {
        encoding->charset_name = "UTF-32LE";
        encoding->windows_code_page = 12000u;
        encoding->generic_utf32 = 1;
    } else if (strcmp(normalized, "utf32be") == 0) {
        encoding->charset_name = "UTF-32BE";
        encoding->windows_code_page = 12001u;
    } else if (strcmp(normalized, "utf32le") == 0) {
        encoding->charset_name = "UTF-32LE";
        encoding->windows_code_page = 12000u;
    } else if (strcmp(normalized, "big5") == 0 ||
               strcmp(normalized, "cnbig5") == 0 ||
               strcmp(normalized, "csbig5") == 0 ||
               strcmp(normalized, "xxbig5") == 0 ||
               strcmp(normalized, "big5hkscs") == 0) {
        encoding->charset_name = "BIG5";
        encoding->windows_code_page = 950u;
    } else if (strcmp(normalized, "euccn") == 0) {
        encoding->charset_name = "GB2312";
        encoding->windows_code_page = 51936u;
    } else if (strcmp(normalized, "eucjp") == 0 ||
               strcmp(normalized, "xeucjp") == 0 ||
               strcmp(normalized, "cseucpkdfmtjapanese") == 0) {
        encoding->charset_name = "EUC-JP";
        encoding->windows_code_page = 51932u;
    } else if (strcmp(normalized, "euckr") == 0 ||
               strcmp(normalized, "cseuckr") == 0 ||
               strcmp(normalized, "csksc56011987") == 0 ||
               strcmp(normalized, "isoir149") == 0 ||
               strcmp(normalized, "korean") == 0 ||
               strcmp(normalized, "ksc5601") == 0 ||
               strcmp(normalized, "windows949") == 0) {
        encoding->charset_name = "EUC-KR";
        encoding->windows_code_page = 51949u;
    } else if (strcmp(normalized, "euctw") == 0) {
        encoding->charset_name = "EUC-TW";
        encoding->windows_code_page = 51950u;
    } else if (strcmp(normalized, "gb18030") == 0 ||
               strcmp(normalized, "gb180302000") == 0 ||
               strcmp(normalized, "gbk") == 0 ||
               strcmp(normalized, "gb2312") == 0 ||
               strcmp(normalized, "chinese") == 0 ||
               strcmp(normalized, "csgb2312") == 0 ||
               strcmp(normalized, "csiso58gb231280") == 0 ||
               strcmp(normalized, "isoir58") == 0 ||
               strcmp(normalized, "xgbk") == 0) {
        encoding->charset_name = "GB18030";
        encoding->windows_code_page = 54936u;
    } else if (strcmp(normalized, "ascii") == 0 ||
               strcmp(normalized, "usascii") == 0 ||
               strcmp(normalized, "ansix341968") == 0) {
        encoding->charset_name = "US-ASCII";
        encoding->windows_code_page = 20127u;
    } else if (strcmp(normalized, "iso88591") == 0 ||
               strcmp(normalized, "latin1") == 0 ||
               strcmp(normalized, "latin") == 0 ||
               strcmp(normalized, "l1") == 0) {
        encoding->charset_name = "ISO-8859-1";
        encoding->windows_code_page = 28591u;
    } else if (strcmp(normalized, "iso88597") == 0 ||
               strcmp(normalized, "greek") == 0 ||
               strcmp(normalized, "greek8") == 0) {
        encoding->charset_name = "ISO-8859-7";
        encoding->windows_code_page = 28597u;
    } else if (strcmp(normalized, "koi8r") == 0) {
        encoding->charset_name = "KOI8-R";
        encoding->windows_code_page = 20866u;
    } else if (strcmp(normalized, "koi") == 0 ||
               strcmp(normalized, "koi8") == 0 ||
               strcmp(normalized, "koi8ru") == 0 ||
               strcmp(normalized, "koi8u") == 0) {
        encoding->charset_name = "KOI8-R";
        encoding->windows_code_page = 20866u;
    } else if (strcmp(normalized, "shiftjis") == 0 ||
               strcmp(normalized, "sjis") == 0 ||
               strcmp(normalized, "mskanji") == 0 ||
               strcmp(normalized, "cp932") == 0 ||
               strcmp(normalized, "ms932") == 0 ||
               strcmp(normalized, "csshiftjis") == 0 ||
               strcmp(normalized, "windows31j") == 0 ||
               strcmp(normalized, "xsjis") == 0) {
        encoding->charset_name = "SHIFT_JIS";
        encoding->windows_code_page = 932u;
    } else if (strcmp(normalized, "windows1250") == 0 ||
               strcmp(normalized, "cp1250") == 0 ||
               strcmp(normalized, "xcp1250") == 0) {
        encoding->charset_name = "WINDOWS-1250";
        encoding->windows_code_page = 1250u;
    } else if (strcmp(normalized, "windows1251") == 0 ||
               strcmp(normalized, "cp1251") == 0 ||
               strcmp(normalized, "xcp1251") == 0) {
        encoding->charset_name = "WINDOWS-1251";
        encoding->windows_code_page = 1251u;
    } else if (strcmp(normalized, "windows1252") == 0 ||
               strcmp(normalized, "cp1252") == 0 ||
               strcmp(normalized, "xcp1252") == 0 ||
               strcmp(normalized, "cp819") == 0) {
        encoding->charset_name = "WINDOWS-1252";
        encoding->windows_code_page = 1252u;
    } else {
        return 0;
    }
    return 1;
}
