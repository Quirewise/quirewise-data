/* XML entity declarations and expansion: general and parameter entities,
 * DTD literals and entity value expansion. */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xml_parser_private.h"

static int qwx_entity_append(QwXmlParser *parser, QwXmlBuffer *buffer,
                             const char *data, size_t size)
{
    if (size > QW_XML_MAX_ENTITY_BYTES - parser->entity_expanded_bytes) {
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML entity expansion limit exceeded");
    }
    if (!qwx_buffer_append(parser, buffer, data, size)) return 0;
    parser->entity_expanded_bytes += size;
    return 1;
}

static int qwx_entity_append_codepoint(QwXmlParser *parser,
                                       QwXmlBuffer *buffer, uint32_t cp)
{
    size_t encoded_size = cp < 0x80u ? 1u :
        (cp < 0x800u ? 2u : (cp < 0x10000u ? 3u : 4u));
    size_t before = buffer->size;
    if (!qwx_append_codepoint(parser, buffer, cp)) return 0;
    if (buffer->size - before >
        QW_XML_MAX_ENTITY_BYTES - parser->entity_expanded_bytes) {
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML entity expansion limit exceeded");
    }
    parser->entity_expanded_bytes += encoded_size;
    return 1;
}

QW_DATA_LOCAL QwXmlEntity *qwx_find_entity(QwXmlParser *parser,
                                   const char *name, size_t name_size,
                                   int parameter)
{
    size_t i;
    for (i = 0u; i < parser->entity_count; ++i) {
        if (parser->entities[i].parameter == parameter &&
            strlen(parser->entities[i].name) == name_size &&
            memcmp(parser->entities[i].name, name, name_size) == 0)
            return &parser->entities[i];
    }
    return NULL;
}

static int qwx_add_entity(QwXmlParser *parser, const char *name,
                          size_t name_size, const char *value,
                          size_t value_size, int parameter, int external,
                          int unparsed, const char *public_id,
                          const char *system_id, const char *base_uri,
                          const char *notation_name)
{
    QwXmlEntity *grown;
    char *entity_name;
    char *entity_value;
    size_t capacity;
    QwXmlEntity *existing = qwx_find_entity(parser, name, name_size,
                                            parameter);
    if (existing) return 1;
    if (parser->entity_count >= QW_XML_MAX_ENTITIES ||
        value_size > QW_XML_MAX_ENTITY_TABLE_BYTES - parser->entity_value_bytes) {
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML entity declaration limit exceeded");
    }
    if (parser->entity_count == parser->entity_capacity) {
        capacity = parser->entity_capacity
            ? parser->entity_capacity * 2u : 16u;
        if (capacity > QW_XML_MAX_ENTITIES) capacity = QW_XML_MAX_ENTITIES;
        grown = (QwXmlEntity *)qwx_reallocate(parser, parser->entities,
            parser->entity_capacity * sizeof(*parser->entities),
            capacity * sizeof(*parser->entities));
        if (!grown) return 0;
        parser->entities = grown;
        parser->entity_capacity = capacity;
    }
    entity_name = qwx_duplicate(parser, name, name_size);
    if (!entity_name) return 0;
    entity_value = qwx_duplicate(parser, value ? value : "", value_size);
    if (!entity_value) {
        qwx_release(parser, entity_name, name_size + 1u);
        return 0;
    }
    memset(&parser->entities[parser->entity_count], 0,
           sizeof(parser->entities[parser->entity_count]));
    parser->entities[parser->entity_count].name = entity_name;
    parser->entities[parser->entity_count].value = entity_value;
    parser->entities[parser->entity_count].value_size = value_size;
    parser->entities[parser->entity_count].parameter = parameter;
    parser->entities[parser->entity_count].external = external;
    parser->entities[parser->entity_count].unparsed = unparsed;
    parser->entities[parser->entity_count].external_markup =
        parser->in_external_subset || parser->in_parameter_entity;
    if (public_id) {
        parser->entities[parser->entity_count].public_id =
            qwx_duplicate(parser, public_id, strlen(public_id));
        if (!parser->entities[parser->entity_count].public_id) goto entity_failure;
    }
    if (system_id) {
        parser->entities[parser->entity_count].system_id =
            qwx_duplicate(parser, system_id, strlen(system_id));
        if (!parser->entities[parser->entity_count].system_id) goto entity_failure;
    }
    if (base_uri) {
        parser->entities[parser->entity_count].base_uri =
            qwx_duplicate(parser, base_uri, strlen(base_uri));
        if (!parser->entities[parser->entity_count].base_uri) goto entity_failure;
    }
    if (notation_name) {
        parser->entities[parser->entity_count].notation_name =
            qwx_duplicate(parser, notation_name, strlen(notation_name));
        if (!parser->entities[parser->entity_count].notation_name) goto entity_failure;
    }
    parser->entity_value_bytes += value_size;
    ++parser->entity_count;
    return 1;

entity_failure:
    qwx_release(parser, parser->entities[parser->entity_count].name,
                name_size + 1u);
    qwx_release(parser, parser->entities[parser->entity_count].value,
                value_size + 1u);
    qwx_release(parser, parser->entities[parser->entity_count].public_id,
        public_id ? strlen(public_id) + 1u : 0u);
    qwx_release(parser, parser->entities[parser->entity_count].system_id,
        system_id ? strlen(system_id) + 1u : 0u);
    qwx_release(parser, parser->entities[parser->entity_count].base_uri,
        base_uri ? strlen(base_uri) + 1u : 0u);
    qwx_release(parser, parser->entities[parser->entity_count].notation_name,
        notation_name ? strlen(notation_name) + 1u : 0u);
    memset(&parser->entities[parser->entity_count], 0,
           sizeof(parser->entities[parser->entity_count]));
    return 0;
}

QW_DATA_LOCAL int qwx_append_entity_value(QwXmlParser *parser, QwXmlBuffer *buffer,
                                   const char *value, size_t value_size,
                                   unsigned depth, int attribute)
{
    size_t position = 0u;
    if (depth > QW_XML_MAX_ENTITY_DEPTH) {
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML entity nesting limit exceeded");
    }
    while (position < value_size) {
        uint8_t c = (uint8_t)value[position];
        if (c == '&') {
            size_t start = ++position;
            size_t end;
            uint32_t cp = 0u;
            if (position >= value_size) {
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "XML entity declaration contains an incomplete reference");
            }
            while (position < value_size && value[position] != ';') ++position;
            if (position >= value_size || value[position] != ';' ||
                position == start)
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "XML entity declaration has an invalid reference");
            end = position;
            if (value[start] == '#') {
                size_t cursor = start + 1u;
                unsigned base = 10u;
                if (cursor < end &&
                    value[cursor] == 'x') {
                    base = 16u;
                    ++cursor;
                }
                if (cursor == end) {
                    return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                    "XML entity contains an empty character reference");
                }
                for (; cursor < end; ++cursor) {
                    uint8_t digit_char = (uint8_t)value[cursor];
                    unsigned digit;
                    if (digit_char >= '0' && digit_char <= '9')
                        digit = digit_char - '0';
                    else if (base == 16u && digit_char >= 'a' && digit_char <= 'f')
                        digit = digit_char - 'a' + 10u;
                    else if (base == 16u && digit_char >= 'A' && digit_char <= 'F')
                        digit = digit_char - 'A' + 10u;
                    else return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                         "XML entity has an invalid character reference");
                    if (digit >= base || cp > (UINT32_MAX - digit) / base) {
                        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                        "XML entity character reference is out of range");
                    }
                    cp = cp * base + digit;
                }
                if (!qwx_entity_append_codepoint(parser, buffer, cp)) return 0;
            } else if (qwx_named_entity(value + start, end - start, &cp)) {
                if (!qwx_entity_append_codepoint(parser, buffer, cp)) return 0;
            } else {
                QwXmlEntity *entity = qwx_find_entity(parser,
                    value + start, end - start, 0);
                if (!entity)
                    return qwx_fail(parser,
                                    parser->external_subset_unread
                                        ? QW_XML_ERROR_UNSUPPORTED
                                        : QW_XML_ERROR_FORMAT,
                                    "XML entity reference is undeclared");
                if (entity->unparsed)
                    return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                    "Unparsed XML entity cannot be used in an attribute value");
                if (entity->external)
                    return qwx_fail(parser,
                        attribute ? QW_XML_ERROR_FORMAT : QW_XML_ERROR_UNSUPPORTED,
                        attribute
                            ? "External entity references are forbidden in XML attributes"
                            : "External XML entities require a resolver");
                if (!qwx_append_entity_value(parser, buffer, entity->value,
                        entity->value_size, depth + 1u, attribute)) return 0;
            }
            position = end + 1u;
            continue;
        }
        {
            size_t next = position;
            uint32_t cp;
            size_t count;
            if (!qwx_decode_utf8((const uint8_t *)value, value_size,
                                &next, &cp) || !qwx_xml_character(cp)) {
                return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                                "XML entity declaration contains invalid text");
            }
            if (cp == '<' && attribute) {
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "Internal XML entity inserts '<' into an attribute");
            }
            if (cp == '<') {
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "Markup in internal XML entities is unsupported");
            }
            if (cp == '\r') {
                if (next < value_size && value[next] == '\n') ++next;
                if (!qwx_entity_append_codepoint(parser, buffer,
                        attribute ? ' ' : '\n')) return 0;
                position = next;
                continue;
            } else if (attribute && (cp == '\n' || cp == '\t')) {
                if (!qwx_entity_append_codepoint(parser, buffer, ' ')) return 0;
                position = next;
                continue;
            } else {
                count = next - position;
            }
            if (!qwx_entity_append(parser, buffer, value + position, count))
                return 0;
            position = next;
        }
    }
    return 1;
}

QW_DATA_LOCAL int qwx_read_dtd_literal(QwXmlParser *parser, int public_identifier,
                                char **out_value)
{
    size_t start;
    uint8_t quote;
    if (out_value) *out_value = NULL;
    if (parser->position >= parser->size ||
        (parser->input[parser->position] != '\'' &&
         parser->input[parser->position] != '"')) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML external identifier requires a quoted literal");
    }
    quote = parser->input[parser->position++];
    start = parser->position;
    while (parser->position < parser->size &&
           parser->input[parser->position] != quote) {
        uint8_t c = parser->input[parser->position];
        if (public_identifier &&
            !(c == ' ' || c == '\r' || c == '\n' ||
              (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '\'' ||
              c == '(' || c == ')' || c == '+' || c == ',' || c == '.' ||
              c == '/' || c == ':' || c == '=' || c == '?' || c == ';' ||
              c == '!' || c == '*' || c == '#' || c == '@' || c == '$' ||
              c == '_' || c == '%')) {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML public identifier contains an invalid character");
        }
        if (public_identifier && c >= 0x80u) {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML public identifier must use PubidChar characters");
        }
        ++parser->position;
    }
    if (parser->position >= parser->size) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML external identifier is not terminated");
    }
    if (out_value && public_identifier) {
        size_t end = parser->position;
        size_t cursor;
        size_t normalized_size = 0u;
        size_t written = 0u;
        int pending_space = 0;
        char *normalized;
        while (start < end && (parser->input[start] == ' ' ||
               parser->input[start] == '\r' || parser->input[start] == '\n'))
            ++start;
        while (end > start && (parser->input[end - 1u] == ' ' ||
               parser->input[end - 1u] == '\r' || parser->input[end - 1u] == '\n'))
            --end;
        for (cursor = start; cursor < end; ++cursor) {
            uint8_t c = parser->input[cursor];
            if (c == ' ' || c == '\r' || c == '\n') {
                pending_space = normalized_size != 0u;
                continue;
            }
            if (pending_space) ++normalized_size;
            ++normalized_size;
            pending_space = 0;
        }
        normalized = (char *)qwx_allocate(parser, normalized_size + 1u);
        if (!normalized) return 0;
        for (cursor = start; cursor < end; ++cursor) {
            uint8_t c = parser->input[cursor];
            if (c == ' ' || c == '\r' || c == '\n') {
                pending_space = written != 0u;
                continue;
            }
            if (pending_space) normalized[written++] = ' ';
            normalized[written++] = (char)c;
            pending_space = 0;
        }
        normalized[written] = '\0';
        *out_value = normalized;
    } else if (out_value) {
        size_t end = parser->position;
        size_t cursor = start;
        size_t normalized_size = 0u;
        size_t written = 0u;
        char *normalized;
        while (cursor < end) {
            if (parser->input[cursor++] == '\r') {
                if (cursor < end && parser->input[cursor] == '\n') ++cursor;
            }
            ++normalized_size;
        }
        normalized = (char *)qwx_allocate(parser, normalized_size + 1u);
        if (!normalized) return 0;
        for (cursor = start; cursor < end;) {
            uint8_t c = parser->input[cursor++];
            if (c == '\r') {
                if (cursor < end && parser->input[cursor] == '\n') ++cursor;
                normalized[written++] = '\n';
            } else {
                normalized[written++] = (char)c;
            }
        }
        normalized[written] = '\0';
        *out_value = normalized;
    }
    ++parser->position;
    return 1;
}

QW_DATA_LOCAL int qwx_skip_dtd_literal(QwXmlParser *parser, int public_identifier)
{
    return qwx_read_dtd_literal(parser, public_identifier, NULL);
}

QW_DATA_LOCAL int qwx_entity_name_valid(const uint8_t *name, size_t size)
{
    size_t position = 0u;
    int first = 1;
    if (!name || !size) return 0;
    while (position < size) {
        uint32_t cp;
        size_t next = position;
        if (!qwx_decode_utf8(name, size, &next, &cp) ||
            (first ? !qwx_name_start(cp) : !qwx_name_char(cp))) return 0;
        position = next;
        first = 0;
    }
    return 1;
}

static int qwx_expand_entity_literal(QwXmlParser *parser,
                                     const uint8_t *value, size_t value_size,
                                     QwXmlBuffer *expanded)
{
    size_t position = 0u;
    while (position < value_size) {
        uint8_t c = value[position];
        if (c == '&') {
            size_t start = ++position;
            size_t end;
            if (position >= value_size) {
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "XML entity declaration has an incomplete reference");
            }
            while (position < value_size && value[position] != ';') ++position;
            if (position >= value_size || value[position] != ';' ||
                position == start) {
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "XML entity declaration has an invalid reference");
            }
            end = position;
            if (value[start] == '#') {
                size_t cursor = start + 1u;
                unsigned base = 10u;
                uint32_t cp = 0u;
                if (cursor < end && value[cursor] == 'x') {
                    base = 16u;
                    ++cursor;
                }
                if (cursor == end) {
                    return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                    "XML entity has an empty character reference");
                }
                for (; cursor < end; ++cursor) {
                    uint8_t digit_char = value[cursor];
                    unsigned digit;
                    if (digit_char >= '0' && digit_char <= '9')
                        digit = digit_char - '0';
                    else if (base == 16u && digit_char >= 'a' && digit_char <= 'f')
                        digit = digit_char - 'a' + 10u;
                    else if (base == 16u && digit_char >= 'A' && digit_char <= 'F')
                        digit = digit_char - 'A' + 10u;
                    else return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                         "XML entity has an invalid character reference");
                    if (digit >= base || cp > (UINT32_MAX - digit) / base) {
                        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                        "XML entity character reference is out of range");
                    }
                    cp = cp * base + digit;
                }
                if (!qwx_append_codepoint(parser, expanded, cp)) return 0;
            } else {
                QwXmlEntity *entity;
                if (!qwx_entity_name_valid(value + start, end - start)) {
                    return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                    "XML entity reference has an invalid name");
                }
                entity = qwx_find_entity(parser,
                    (const char *)value + start, end - start, 0);
                if (entity && entity->unparsed) {
                    return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                    "EntityValue cannot reference an unparsed XML entity");
                }
                if (!qwx_buffer_append(parser, expanded,
                        (const char *)value + start - 1u, end - start + 2u))
                    return 0;
            }
            position = end + 1u;
            continue;
        }
    if (c == '%') {
            size_t start = position + 1u;
            size_t end = start;
            QwXmlEntity *entity;
        if (!parser->in_external_subset) {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "Parameter entity references are not allowed inside internal-subset declarations");
        }
            while (end < value_size && value[end] != ';') ++end;
            if (end >= value_size || value[end] != ';' || end == start ||
                !qwx_entity_name_valid(value + start, end - start)) {
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "XML parameter entity reference is malformed");
            }
            entity = qwx_find_entity(parser,
                (const char *)value + start, end - start, 1);
            if (!entity) {
                return qwx_fail(parser,
                                parser->external_subset_unread
                                    ? QW_XML_ERROR_UNSUPPORTED
                                    : QW_XML_ERROR_FORMAT,
                                "XML parameter entity reference is undeclared");
            }
            if (entity->external) {
                char *external_text = NULL;
                size_t external_size = 0u;
                int expanded_ok;
                if (parser->entity_expansion_depth >= QW_XML_MAX_ENTITY_DEPTH)
                    return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                                    "XML parameter entity nesting limit exceeded");
                ++parser->entity_expansion_depth;
                if (!qwx_get_external_text(parser, entity,
                        &external_text, &external_size, NULL)) {
                    --parser->entity_expansion_depth;
                    return 0;
                }
                if (external_size > QW_XML_MAX_ENTITY_BYTES -
                                    parser->entity_expanded_bytes) {
                    qwx_release(parser, external_text, external_size + 1u);
                    --parser->entity_expansion_depth;
                    return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                                    "XML parameter entity expansion limit exceeded");
                }
                parser->entity_expanded_bytes += external_size;
                expanded_ok = qwx_expand_entity_literal(parser,
                    (const uint8_t *)external_text, external_size, expanded);
                --parser->entity_expansion_depth;
                qwx_release(parser, external_text, external_size + 1u);
                if (!expanded_ok) return 0;
                position = end + 1u;
                continue;
            }
            if (parser->entity_expansion_depth >= QW_XML_MAX_ENTITY_DEPTH ||
                entity->value_size > QW_XML_MAX_ENTITY_BYTES -
                                     parser->entity_expanded_bytes) {
                return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                                "XML parameter entity expansion limit exceeded");
            }
            parser->entity_expanded_bytes += entity->value_size;
            ++parser->entity_expansion_depth;
            if (!qwx_expand_entity_literal(parser,
                    (const uint8_t *)entity->value, entity->value_size,
                    expanded)) {
                --parser->entity_expansion_depth;
                return 0;
            }
            --parser->entity_expansion_depth;
            position = end + 1u;
            continue;
        }
        if (c == '\r') {
            ++position;
            if (position < value_size && value[position] == '\n') ++position;
            if (!qwx_buffer_append(parser, expanded, "\n", 1u)) return 0;
            continue;
        }
        {
            size_t next = position;
            uint32_t cp;
            if (!qwx_decode_utf8(value, value_size, &next, &cp) ||
                !qwx_xml_character(cp)) {
                return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                                "XML entity declaration contains invalid text");
            }
            if (!qwx_buffer_append(parser, expanded,
                    (const char *)value + position, next - position)) return 0;
            position = next;
        }
    }
    return 1;
}

QW_DATA_LOCAL int qwx_parse_entity_declaration(QwXmlParser *parser)
{
    char *name = NULL;
    char *public_id = NULL;
    char *system_id = NULL;
    char *notation_name = NULL;
    size_t value_start;
    size_t value_size;
    uint8_t quote;
    int parameter = 0;
    int unparsed = 0;
    int ok;
    size_t before_space;
    QwXmlBuffer expanded = {0};
    parser->position += 8u; /* <!ENTITY */
    if (parser->position >= parser->size ||
        (parser->input[parser->position] != ' ' &&
         parser->input[parser->position] != '\t' &&
         parser->input[parser->position] != '\r' &&
         parser->input[parser->position] != '\n')) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML entity declaration requires whitespace after ENTITY");
    }
    qwx_skip_space(parser);
    if (parser->position < parser->size &&
        parser->input[parser->position] == '%') {
        parameter = 1;
        ++parser->position;
        if (parser->position >= parser->size ||
            (parser->input[parser->position] != ' ' &&
             parser->input[parser->position] != '\t' &&
             parser->input[parser->position] != '\r' &&
             parser->input[parser->position] != '\n')) {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML parameter entity name requires whitespace after '%' ");
        }
        qwx_skip_space(parser);
    }
    if (!qwx_parse_name(parser, &name)) return 0;
    before_space = parser->position;
    qwx_skip_space(parser);
    if (parser->position == before_space) {
        qwx_release(parser, name, strlen(name) + 1u);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML entity declaration requires whitespace before its value");
    }
    if (qwx_starts(parser, "SYSTEM") || qwx_starts(parser, "PUBLIC")) {
        int is_public = qwx_starts(parser, "PUBLIC");
        parser->position += 6u;
        before_space = parser->position;
        qwx_skip_space(parser);
        if (parser->position == before_space) {
            qwx_release(parser, name, strlen(name) + 1u);
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "External XML identifier requires whitespace before its literal");
        }
        if (!qwx_read_dtd_literal(parser, is_public,
                                  is_public ? &public_id : &system_id)) {
            qwx_release(parser, name, strlen(name) + 1u);
            return 0;
        }
        if (is_public) {
            before_space = parser->position;
            qwx_skip_space(parser);
            if (parser->position == before_space) {
                qwx_release(parser, public_id,
                    public_id ? strlen(public_id) + 1u : 0u);
                qwx_release(parser, name, strlen(name) + 1u);
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "PUBLIC XML entity identifier requires a system literal");
            }
            if (!qwx_read_dtd_literal(parser, 0, &system_id)) {
                qwx_release(parser, public_id, public_id ? strlen(public_id) + 1u : 0u);
                qwx_release(parser, name, strlen(name) + 1u);
                return 0;
            }
        }
        before_space = parser->position;
        qwx_skip_space(parser);
        if (!parameter && qwx_starts(parser, "NDATA")) {
            if (parser->position == before_space) {
                qwx_release(parser, public_id, public_id ? strlen(public_id) + 1u : 0u);
                qwx_release(parser, system_id, system_id ? strlen(system_id) + 1u : 0u);
                qwx_release(parser, name, strlen(name) + 1u);
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "NDATA must be separated from the external identifier");
            }
            parser->position += 5u;
            before_space = parser->position;
            qwx_skip_space(parser);
            if (parser->position == before_space ||
                !qwx_parse_name(parser, &notation_name)) {
                qwx_release(parser, public_id, public_id ? strlen(public_id) + 1u : 0u);
                qwx_release(parser, system_id, system_id ? strlen(system_id) + 1u : 0u);
                qwx_release(parser, name, strlen(name) + 1u);
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "XML NDATA declaration requires a notation name");
            }
            unparsed = 1;
            before_space = parser->position;
            qwx_skip_space(parser);
        }
        if (parser->position >= parser->size ||
            parser->input[parser->position++] != '>') {
            qwx_release(parser, public_id, public_id ? strlen(public_id) + 1u : 0u);
            qwx_release(parser, system_id, system_id ? strlen(system_id) + 1u : 0u);
            qwx_release(parser, notation_name, notation_name ? strlen(notation_name) + 1u : 0u);
            qwx_release(parser, name, strlen(name) + 1u);
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "External XML entity declaration is malformed");
        }
        ok = qwx_add_entity(parser, name, strlen(name), "", 0u,
                            parameter, 1, unparsed, public_id, system_id,
                            parser->current_base_uri, notation_name);
        qwx_release(parser, public_id, public_id ? strlen(public_id) + 1u : 0u);
        qwx_release(parser, system_id, system_id ? strlen(system_id) + 1u : 0u);
        qwx_release(parser, notation_name, notation_name ? strlen(notation_name) + 1u : 0u);
        qwx_release(parser, name, strlen(name) + 1u);
        return ok;
    }
    if (parser->position >= parser->size ||
        (parser->input[parser->position] != '\'' &&
         parser->input[parser->position] != '"')) {
        qwx_release(parser, name, strlen(name) + 1u);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "Internal XML entity declaration has no quoted value");
    }
    quote = parser->input[parser->position++];
    value_start = parser->position;
    while (parser->position < parser->size &&
           parser->input[parser->position] != quote) ++parser->position;
    if (parser->position >= parser->size) {
        qwx_release(parser, name, strlen(name) + 1u);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "Internal XML entity declaration is not terminated");
    }
    value_size = parser->position - value_start;
    ++parser->position;
    qwx_skip_space(parser);
    if (parser->position >= parser->size ||
        parser->input[parser->position] != '>') {
        qwx_release(parser, name, strlen(name) + 1u);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "Internal XML entity declaration has trailing syntax");
    }
    ++parser->position;
    if (!qwx_expand_entity_literal(parser,
            parser->input + value_start, value_size, &expanded)) {
        qwx_release(parser, name, strlen(name) + 1u);
        qwx_release(parser, expanded.data, expanded.capacity);
        return 0;
    }
    ok = qwx_add_entity(parser, name, strlen(name), expanded.data,
                        expanded.size, parameter, 0, 0, NULL, NULL,
                        parser->current_base_uri, NULL);
    qwx_release(parser, name, strlen(name) + 1u);
    qwx_release(parser, expanded.data, expanded.capacity);
    return ok;
}

QW_DATA_LOCAL int qwx_parse_parameter_entity_reference(QwXmlParser *parser)
{
    char *name = NULL;
    QwXmlEntity *entity;
    size_t name_size;
    if (parser->input[parser->position] != '%') return 0;
    ++parser->position;
    if (!qwx_parse_name(parser, &name)) return 0;
    name_size = strlen(name);
    if (parser->position >= parser->size ||
        parser->input[parser->position] != ';') {
        qwx_release(parser, name, name_size + 1u);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML parameter entity reference is missing ';'");
    }
    entity = qwx_find_entity(parser, name, name_size, 1);
    qwx_release(parser, name, name_size + 1u);
    if (!entity) {
        return qwx_fail(parser,
                        parser->external_subset_unread
                            ? QW_XML_ERROR_UNSUPPORTED
                            : QW_XML_ERROR_FORMAT,
                        "XML parameter entity reference is undeclared");
    }
    if (entity->external) {
        ++parser->position;
        if (parser->options && parser->options->resolve_entity) {
            int saved_in_parameter_entity = parser->in_parameter_entity;
            int ok;
            parser->in_parameter_entity = 1;
            ok = qwx_parse_external_resource(parser, entity->public_id,
                entity->system_id, entity->base_uri,
                QW_XML_EXTERNAL_DTD);
            parser->in_parameter_entity = saved_in_parameter_entity;
            return ok;
        }
        return qwx_fail(parser, QW_XML_ERROR_UNSUPPORTED,
                        "External XML parameter entities require a resolver");
    }
    if (parser->entity_expansion_depth >= QW_XML_MAX_ENTITY_DEPTH ||
        parser->entity_expanded_bytes > QW_XML_MAX_ENTITY_BYTES - 2u ||
        entity->value_size > QW_XML_MAX_ENTITY_BYTES - 2u -
                             parser->entity_expanded_bytes ||
        entity->value_size > SIZE_MAX - 2u) {
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML parameter entity expansion limit exceeded");
    }
    ++parser->position;
    {
        size_t expanded_size = entity->value_size + 2u;
        uint8_t *expanded_input = (uint8_t *)qwx_allocate(parser,
                                                          expanded_size);
        const uint8_t *saved_input = parser->input;
        const uint32_t *saved_input_origins = parser->input_origin_ids;
        size_t saved_size = parser->size;
        size_t saved_position = parser->position;
        uint32_t saved_input_origin_id = parser->input_origin_id;
        int saved_in_parameter_entity = parser->in_parameter_entity;
        int ok;
        if (!expanded_input) return 0;
        expanded_input[0] = ' ';
        if (entity->value_size)
            memcpy(expanded_input + 1u, entity->value, entity->value_size);
        expanded_input[expanded_size - 1u] = ' ';
        parser->entity_expanded_bytes += expanded_size;
        ++parser->entity_expansion_depth;
        parser->input_origin_ids = NULL;
        parser->input_origin_id = qwx_next_parameter_entity_origin(parser);
        if (!parser->input_origin_id) {
            parser->input_origin_id = saved_input_origin_id;
            parser->input_origin_ids = saved_input_origins;
            --parser->entity_expansion_depth;
            qwx_release(parser, expanded_input, expanded_size);
            return 0;
        }
        parser->input = expanded_input;
        parser->size = expanded_size;
        parser->position = 0u;
        parser->in_parameter_entity = 1;
        ok = qwx_parse_dtd_subset(parser, 0);
        parser->input = saved_input;
        parser->input_origin_ids = saved_input_origins;
        parser->input_origin_id = saved_input_origin_id;
        parser->size = saved_size;
        parser->position = saved_position;
        parser->in_parameter_entity = saved_in_parameter_entity;
        --parser->entity_expansion_depth;
        qwx_release(parser, expanded_input, expanded_size);
        if (!ok) return 0;
    }
    return 1;
}
