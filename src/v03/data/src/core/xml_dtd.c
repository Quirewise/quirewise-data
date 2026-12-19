/* XML DTD parsing: markup declarations, element and attribute declaration
 * lists, notation declarations and conditional sections. */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xml_parser_private.h"

static int qwx_require_dtd_space(QwXmlParser *parser, const char *message)
{
    size_t before = parser->position;
    qwx_skip_space(parser);
    if (parser->position == before)
        return qwx_fail(parser, QW_XML_ERROR_FORMAT, message);
    return 1;
}

static int qwx_parse_dtd_nmtoken(QwXmlParser *parser)
{
    size_t start = parser->position;
    while (parser->position < parser->size) {
        size_t next = parser->position;
        uint32_t cp;
        if (!qwx_decode_utf8(parser->input, parser->size, &next, &cp)) {
            return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                            "DTD Nmtoken contains invalid UTF-8");
        }
        if (!qwx_name_char(cp)) break;
        parser->position = next;
    }
    if (parser->position == start)
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "DTD Nmtoken is missing or invalid");
    return 1;
}

static int qwx_parse_dtd_enumeration(QwXmlParser *parser, int names_only,
                                     char **out_values)
{
    size_t count = 0u;
    QwXmlBuffer values = {0};
    if (out_values) *out_values = NULL;
    if (parser->position >= parser->size ||
        parser->input[parser->position++] != '(') {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "DTD enumeration must begin with '('");
    }
    qwx_skip_space(parser);
    for (;;) {
        size_t item_start = parser->position;
        size_t item_size;
        if (names_only ? !qwx_parse_name(parser, NULL)
                       : !qwx_parse_dtd_nmtoken(parser)) {
            qwx_release(parser, values.data, values.capacity);
            return 0;
        }
        item_size = parser->position - item_start;
        if (out_values) {
            size_t cursor = 0u;
            while (cursor < values.size) {
                size_t start;
                size_t end;
                while (cursor < values.size && values.data[cursor] != '|') ++cursor;
                if (cursor >= values.size) break;
                start = ++cursor;
                while (cursor < values.size && values.data[cursor] != '|') ++cursor;
                end = cursor;
                if (end - start == item_size &&
                    memcmp(values.data + start, parser->input + item_start,
                           item_size) == 0 && parser->validate_dtd) {
                    qwx_release(parser, values.data, values.capacity);
                    return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                                    "DTD enumeration contains a duplicate token");
                }
            }
            if (!qwx_buffer_append(parser, &values, "|", 1u) ||
                !qwx_buffer_append(parser, &values,
                    (const char *)parser->input + item_start, item_size) ||
                !qwx_buffer_append(parser, &values, "|", 1u)) {
                qwx_release(parser, values.data, values.capacity);
                return 0;
            }
        }
        ++count;
        qwx_skip_space(parser);
        if (parser->position >= parser->size)
            goto unterminated;
        if (parser->input[parser->position] == ')') {
            ++parser->position;
            if (!count) {
                qwx_release(parser, values.data, values.capacity);
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "DTD enumeration cannot be empty");
            }
            if (out_values) *out_values = values.data;
            else qwx_release(parser, values.data, values.capacity);
            return 1;
        }
        if (parser->input[parser->position++] != '|') {
            qwx_release(parser, values.data, values.capacity);
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "DTD enumeration items must be separated by '|'");
        }
        qwx_skip_space(parser);
    }

unterminated:
    qwx_release(parser, values.data, values.capacity);
    return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                    "DTD enumeration is not terminated");
}

static int qwx_parse_dtd_attribute_type(QwXmlParser *parser,
                                        QwXmlAttributeType *out_type,
                                        char **out_enumeration)
{
    char *type = NULL;
    size_t start = parser->position;
    if (out_enumeration) *out_enumeration = NULL;
    if (parser->position >= parser->size) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "DTD attribute type is missing");
    }
    if (parser->input[parser->position] == '(') {
        *out_type = QW_XML_ATTR_ENUMERATION;
        return qwx_parse_dtd_enumeration(parser, 0, out_enumeration);
    }
    if (!qwx_parse_name(parser, &type)) return 0;
    if (strcmp(type, "CDATA") == 0) {
        *out_type = QW_XML_ATTR_CDATA;
    } else if (strcmp(type, "ID") == 0) {
        *out_type = QW_XML_ATTR_ID;
    } else if (strcmp(type, "IDREF") == 0) {
        *out_type = QW_XML_ATTR_IDREF;
    } else if (strcmp(type, "IDREFS") == 0) {
        *out_type = QW_XML_ATTR_IDREFS;
    } else if (strcmp(type, "ENTITY") == 0) {
        *out_type = QW_XML_ATTR_ENTITY;
    } else if (strcmp(type, "ENTITIES") == 0) {
        *out_type = QW_XML_ATTR_ENTITIES;
    } else if (strcmp(type, "NMTOKEN") == 0) {
        *out_type = QW_XML_ATTR_NMTOKEN;
    } else if (strcmp(type, "NMTOKENS") == 0) {
        *out_type = QW_XML_ATTR_NMTOKENS;
    } else if (strcmp(type, "NOTATION") == 0) {
        qwx_release(parser, type, strlen(type) + 1u);
        if (!qwx_require_dtd_space(parser,
                "DTD NOTATION type requires whitespace before its enumeration"))
            return 0;
        *out_type = QW_XML_ATTR_NOTATION;
        return qwx_parse_dtd_enumeration(parser, 1, out_enumeration);
    } else {
        qwx_release(parser, type, strlen(type) + 1u);
        parser->position = start;
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "DTD attribute type is unknown");
    }
    qwx_release(parser, type, strlen(type) + 1u);
    return 1;
}

static int qwx_parse_dtd_qname(QwXmlParser *parser)
{
    char *name = NULL;
    int valid;
    if (!qwx_parse_name(parser, &name)) return 0;
    valid = qwx_qname_parts(name, NULL, NULL);
    qwx_release(parser, name, strlen(name) + 1u);
    if (!valid)
        return qwx_fail(parser, QW_XML_ERROR_NAMESPACE,
                        "DTD content model name is not a namespace QName");
    return 1;
}

static int qwx_parse_dtd_particle(QwXmlParser *parser, unsigned depth);

static int qwx_parse_dtd_group(QwXmlParser *parser, unsigned depth)
{
    uint8_t separator = 0u;
    size_t count = 0u;
    uint32_t opening_origin;
    if (depth >= QW_XML_MAX_DEPTH || parser->position >= parser->size ||
        parser->input[parser->position] != '(') {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "DTD content model group is invalid or too deep");
    }
    opening_origin = qwx_input_origin(parser, parser->position++);
    qwx_skip_space(parser);
    if (!qwx_parse_dtd_particle(parser, depth + 1u)) return 0;
    ++count;
    qwx_skip_space(parser);
    while (parser->position < parser->size &&
           (parser->input[parser->position] == ',' ||
            parser->input[parser->position] == '|')) {
        uint8_t current_separator = parser->input[parser->position++];
        if (separator && current_separator != separator)
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "DTD content model mixes ',' and '|' in one group");
        separator = current_separator;
        qwx_skip_space(parser);
        if (!qwx_parse_dtd_particle(parser, depth + 1u)) return 0;
        ++count;
        qwx_skip_space(parser);
    }
    if (count < 2u || parser->position >= parser->size ||
        parser->input[parser->position] != ')') {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "DTD choice or sequence requires at least two particles and a closing ')'");
    }
    if (parser->validate_dtd && opening_origin !=
        qwx_input_origin(parser, parser->position))
        return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                        "DTD content group crosses a parameter-entity boundary");
    ++parser->position;
    return 1;
}

static int qwx_parse_dtd_particle(QwXmlParser *parser, unsigned depth)
{
    if (depth >= QW_XML_MAX_DEPTH)
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "DTD content model nesting limit exceeded");
    if (parser->position < parser->size &&
        parser->input[parser->position] == '(') {
        if (!qwx_parse_dtd_group(parser, depth + 1u)) return 0;
    } else if (!qwx_parse_dtd_qname(parser)) {
        return 0;
    }
    if (parser->position < parser->size &&
        (parser->input[parser->position] == '?' ||
         parser->input[parser->position] == '*' ||
         parser->input[parser->position] == '+')) ++parser->position;
    return 1;
}

static int qwx_parse_dtd_content_spec(QwXmlParser *parser)
{
    if (qwx_starts(parser, "EMPTY") &&
        (parser->position + 5u == parser->size ||
         parser->input[parser->position + 5u] == ' ' ||
         parser->input[parser->position + 5u] == '\t' ||
         parser->input[parser->position + 5u] == '\r' ||
         parser->input[parser->position + 5u] == '\n' ||
         parser->input[parser->position + 5u] == '>')) {
        parser->position += 5u;
        return 1;
    }
    if (qwx_starts(parser, "ANY") &&
        (parser->position + 3u == parser->size ||
         parser->input[parser->position + 3u] == ' ' ||
         parser->input[parser->position + 3u] == '\t' ||
         parser->input[parser->position + 3u] == '\r' ||
         parser->input[parser->position + 3u] == '\n' ||
         parser->input[parser->position + 3u] == '>')) {
        parser->position += 3u;
        return 1;
    }
    if (parser->position < parser->size &&
        parser->input[parser->position] == '(') {
        size_t start = parser->position;
        uint32_t opening_origin = qwx_input_origin(parser, start);
        ++parser->position;
        qwx_skip_space(parser);
        if (qwx_starts(parser, "#PCDATA")) {
            int has_names = 0;
            parser->position += 7u;
            qwx_skip_space(parser);
            while (parser->position < parser->size &&
                   parser->input[parser->position] == '|') {
                ++parser->position;
                qwx_skip_space(parser);
                if (!qwx_parse_dtd_qname(parser)) return 0;
                has_names = 1;
                qwx_skip_space(parser);
            }
            if (parser->position >= parser->size ||
                parser->input[parser->position] != ')') {
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "DTD mixed content model is not terminated");
            }
            if (parser->validate_dtd && opening_origin !=
                qwx_input_origin(parser, parser->position))
                return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                                "DTD mixed content model crosses a parameter-entity boundary");
            ++parser->position;
            if (has_names) {
                if (parser->position >= parser->size ||
                    parser->input[parser->position++] != '*') {
                    return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                    "DTD mixed content with names must end in '*'");
                }
            } else if (parser->position < parser->size &&
                       (parser->input[parser->position] == '?' ||
                        parser->input[parser->position] == '*' ||
                        parser->input[parser->position] == '+')) {
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "DTD (#PCDATA) content model cannot have an occurrence suffix");
            }
            return 1;
        }
        parser->position = start;
        if (!qwx_parse_dtd_group(parser, 0u)) return 0;
        if (parser->position < parser->size &&
            (parser->input[parser->position] == '?' ||
             parser->input[parser->position] == '*' ||
             parser->input[parser->position] == '+')) ++parser->position;
        return 1;
    }
    return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                    "DTD element declaration has an invalid content specification");
}

QW_DATA_LOCAL QwXmlElementDecl *qwx_find_element_decl(QwXmlParser *parser,
                                               const char *name)
{
    size_t i;
    for (i = 0u; i < parser->element_decl_count; ++i)
        if (strcmp(parser->element_decls[i].name, name) == 0)
            return &parser->element_decls[i];
    return NULL;
}

static int qwx_add_element_decl(QwXmlParser *parser, const char *name,
                                const char *model, size_t model_size,
                                QwXmlContentKind kind)
{
    QwXmlElementDecl *grown;
    size_t capacity;
    QwXmlElementDecl *existing = qwx_find_element_decl(parser, name);
    if (existing) {
        if (parser->validate_dtd)
            return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                            "DTD declares an element type more than once");
        return 1;
    }
    if (parser->element_decl_count >= QW_XML_MAX_ELEMENT_DECLS ||
        model_size > QW_XML_MAX_ENTITY_TABLE_BYTES) {
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML element declaration limit exceeded");
    }
    if (parser->element_decl_count == parser->element_decl_capacity) {
        capacity = parser->element_decl_capacity
            ? parser->element_decl_capacity * 2u : 16u;
        if (capacity > QW_XML_MAX_ELEMENT_DECLS)
            capacity = QW_XML_MAX_ELEMENT_DECLS;
        grown = (QwXmlElementDecl *)qwx_reallocate(parser,
            parser->element_decls,
            parser->element_decl_capacity * sizeof(*parser->element_decls),
            capacity * sizeof(*parser->element_decls));
        if (!grown) return 0;
        parser->element_decls = grown;
        parser->element_decl_capacity = capacity;
    }
    grown = &parser->element_decls[parser->element_decl_count];
    memset(grown, 0, sizeof(*grown));
    grown->name = qwx_duplicate(parser, name, strlen(name));
    grown->content_model = qwx_duplicate(parser, model, model_size);
    if (!grown->name || !grown->content_model) {
        qwx_release(parser, grown->name,
                    grown->name ? strlen(name) + 1u : 0u);
        qwx_release(parser, grown->content_model,
                    grown->content_model ? model_size + 1u : 0u);
        memset(grown, 0, sizeof(*grown));
        return 0;
    }
    grown->content_kind = kind;
    grown->external_markup =
        parser->in_external_subset || parser->in_parameter_entity;
    ++parser->element_decl_count;
    return 1;
}

static int qwx_parse_element_declaration(QwXmlParser *parser)
{
    char *name = NULL;
    size_t model_start;
    QwXmlContentKind kind;
    parser->position += 9u; /* <!ELEMENT */
    if (!qwx_require_dtd_space(parser,
            "DTD ELEMENT declaration requires whitespace after its keyword") ||
        !qwx_parse_name(parser, &name)) {
        qwx_release(parser, name, name ? strlen(name) + 1u : 0u);
        return 0;
    }
    if (!qwx_qname_parts(name, NULL, NULL)) {
        qwx_release(parser, name, strlen(name) + 1u);
        return qwx_fail(parser, QW_XML_ERROR_NAMESPACE,
                        "DTD element type name is not a namespace QName");
    }
    if (!qwx_require_dtd_space(parser,
            "DTD element name must be separated from its content model")) {
        qwx_release(parser, name, strlen(name) + 1u);
        return 0;
    }
    model_start = parser->position;
    if (qwx_starts(parser, "EMPTY")) kind = QW_XML_CONTENT_EMPTY;
    else if (qwx_starts(parser, "ANY")) kind = QW_XML_CONTENT_ANY;
    else {
        size_t cursor = parser->position;
        if (cursor < parser->size && parser->input[cursor] == '(') {
            ++cursor;
            while (cursor < parser->size &&
                   (parser->input[cursor] == ' ' || parser->input[cursor] == '\t' ||
                    parser->input[cursor] == '\r' || parser->input[cursor] == '\n'))
                ++cursor;
        }
        kind = cursor + 7u <= parser->size &&
               memcmp(parser->input + cursor, "#PCDATA", 7u) == 0
            ? QW_XML_CONTENT_MIXED : QW_XML_CONTENT_CHILDREN;
    }
    if (!qwx_parse_dtd_content_spec(parser)) {
        qwx_release(parser, name, strlen(name) + 1u);
        return 0;
    }
    if (!qwx_add_element_decl(parser, name,
            (const char *)parser->input + model_start,
            parser->position - model_start, kind)) {
        qwx_release(parser, name, strlen(name) + 1u);
        return 0;
    }
    qwx_skip_space(parser);
    if (parser->position >= parser->size ||
        parser->input[parser->position++] != '>') {
        qwx_release(parser, name, strlen(name) + 1u);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "DTD ELEMENT declaration is malformed");
    }
    qwx_release(parser, name, strlen(name) + 1u);
    return 1;
}

QW_DATA_LOCAL QwXmlAttributeDecl *qwx_find_attribute_decl(QwXmlParser *parser,
                                                   const char *element_name,
                                                   const char *name)
{
    size_t i;
    for (i = 0u; i < parser->attribute_decl_count; ++i) {
        QwXmlAttributeDecl *decl = &parser->attribute_decls[i];
        if (strcmp(decl->element_name, element_name) == 0 &&
            strcmp(decl->name, name) == 0) return decl;
    }
    return NULL;
}

static int qwx_add_attribute_decl(QwXmlParser *parser,
                                  const char *element_name,
                                  const char *name, char *default_value,
                                  QwXmlAttributeType type,
                                  char *enumeration,
                                  QwXmlDefaultKind default_kind)
{
    QwXmlAttributeDecl *grown;
    QwXmlAttributeDecl *existing = qwx_find_attribute_decl(parser,
        element_name, name);
    size_t capacity;
    size_t element_size = strlen(element_name) + 1u;
    size_t name_size = strlen(name) + 1u;
    if (existing) {
        qwx_release(parser, default_value,
            default_value ? strlen(default_value) + 1u : 0u);
        qwx_release(parser, enumeration,
            enumeration ? strlen(enumeration) + 1u : 0u);
        return 1;
    }
    if (parser->attribute_decl_count >= QW_XML_MAX_ATTRIBUTE_DECLS) {
        qwx_release(parser, default_value,
            default_value ? strlen(default_value) + 1u : 0u);
        qwx_release(parser, enumeration,
            enumeration ? strlen(enumeration) + 1u : 0u);
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML attribute declaration limit exceeded");
    }
    if (parser->attribute_decl_count == parser->attribute_decl_capacity) {
        capacity = parser->attribute_decl_capacity
            ? parser->attribute_decl_capacity * 2u : 16u;
        if (capacity > QW_XML_MAX_ATTRIBUTE_DECLS)
            capacity = QW_XML_MAX_ATTRIBUTE_DECLS;
        grown = (QwXmlAttributeDecl *)qwx_reallocate(parser,
            parser->attribute_decls,
            parser->attribute_decl_capacity * sizeof(*parser->attribute_decls),
            capacity * sizeof(*parser->attribute_decls));
        if (!grown) {
            qwx_release(parser, default_value,
                default_value ? strlen(default_value) + 1u : 0u);
            qwx_release(parser, enumeration,
                enumeration ? strlen(enumeration) + 1u : 0u);
            return 0;
        }
        parser->attribute_decls = grown;
        parser->attribute_decl_capacity = capacity;
    }
    grown = &parser->attribute_decls[parser->attribute_decl_count];
    grown->element_name = qwx_duplicate(parser, element_name, element_size - 1u);
    grown->name = qwx_duplicate(parser, name, name_size - 1u);
    if (!grown->element_name || !grown->name) {
        qwx_release(parser, grown->element_name,
            grown->element_name ? element_size : 0u);
        qwx_release(parser, grown->name, grown->name ? name_size : 0u);
        qwx_release(parser, default_value,
            default_value ? strlen(default_value) + 1u : 0u);
        qwx_release(parser, enumeration,
            enumeration ? strlen(enumeration) + 1u : 0u);
        return 0;
    }
    grown->default_value = default_value;
    grown->enumeration = enumeration;
    grown->type = type;
    grown->tokenized = type != QW_XML_ATTR_CDATA;
    grown->default_kind = default_kind;
    grown->external_markup =
        parser->in_external_subset || parser->in_parameter_entity;
    ++parser->attribute_decl_count;
    return 1;
}

QW_DATA_LOCAL int qwx_normalize_tokenized_attribute(QwXmlParser *parser,
                                            char **value)
{
    char *original = *value;
    char *read = original;
    char *write = original;
    size_t original_size = strlen(original);
    size_t normalized_size;
    int pending_space = 0;
    int has_content = 0;
    while (*read) {
        unsigned char c = (unsigned char)*read++;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (has_content) pending_space = 1;
            continue;
        }
        if (pending_space) *write++ = ' ';
        pending_space = 0;
        has_content = 1;
        *write++ = (char)c;
    }
    *write = '\0';
    normalized_size = (size_t)(write - original);
    if (normalized_size != original_size) {
        char *exact = (char *)qwx_reallocate(parser, original,
            original_size + 1u, normalized_size + 1u);
        if (!exact) {
            qwx_release(parser, original, original_size + 1u);
            *value = NULL;
            return 0;
        }
        *value = exact;
    }
    return 1;
}

static int qwx_parse_attribute_list_declaration(QwXmlParser *parser)
{
    char *element_name = NULL;
    parser->position += 9u; /* <!ATTLIST */
    if (!qwx_require_dtd_space(parser,
            "DTD ATTLIST declaration requires whitespace after its keyword") ||
        !qwx_parse_name(parser, &element_name)) {
        qwx_release(parser, element_name,
            element_name ? strlen(element_name) + 1u : 0u);
        return 0;
    }
    if (!qwx_qname_parts(element_name, NULL, NULL)) {
        qwx_release(parser, element_name, strlen(element_name) + 1u);
        return qwx_fail(parser, QW_XML_ERROR_NAMESPACE,
                        "DTD attribute-list element name is not a namespace QName");
    }
    for (;;) {
        size_t before_space = parser->position;
        char *name = NULL;
        char *default_value = NULL;
        char *enumeration = NULL;
        QwXmlAttributeType type = QW_XML_ATTR_CDATA;
        QwXmlDefaultKind default_kind;
        qwx_skip_space(parser);
        if (parser->position >= parser->size) {
            qwx_release(parser, element_name, strlen(element_name) + 1u);
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "DTD ATTLIST declaration is not terminated");
        }
        if (parser->input[parser->position] == '>') {
            ++parser->position;
            qwx_release(parser, element_name, strlen(element_name) + 1u);
            return 1;
        }
        if (parser->position == before_space) {
            qwx_release(parser, element_name, strlen(element_name) + 1u);
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "DTD attribute definitions must be separated by whitespace");
        }
        if (!qwx_parse_name(parser, &name) ||
            !qwx_qname_parts(name, NULL, NULL) ||
            !qwx_require_dtd_space(parser,
                "DTD attribute name must be separated from its type") ||
            !qwx_parse_dtd_attribute_type(parser, &type, &enumeration) ||
            !qwx_require_dtd_space(parser,
                "DTD attribute type must be separated from its default declaration")) {
            qwx_release(parser, name, name ? strlen(name) + 1u : 0u);
            qwx_release(parser, enumeration,
                enumeration ? strlen(enumeration) + 1u : 0u);
            qwx_release(parser, element_name, strlen(element_name) + 1u);
            return 0;
        }
        if (qwx_starts(parser, "#REQUIRED") &&
            (parser->position + 9u == parser->size ||
             parser->input[parser->position + 9u] == ' ' ||
             parser->input[parser->position + 9u] == '\t' ||
             parser->input[parser->position + 9u] == '\r' ||
             parser->input[parser->position + 9u] == '\n' ||
             parser->input[parser->position + 9u] == '>')) {
            parser->position += 9u;
            default_kind = QW_XML_DEFAULT_REQUIRED;
        } else if (qwx_starts(parser, "#IMPLIED") &&
            (parser->position + 8u == parser->size ||
             parser->input[parser->position + 8u] == ' ' ||
             parser->input[parser->position + 8u] == '\t' ||
             parser->input[parser->position + 8u] == '\r' ||
             parser->input[parser->position + 8u] == '\n' ||
             parser->input[parser->position + 8u] == '>')) {
            parser->position += 8u;
            default_kind = QW_XML_DEFAULT_IMPLIED;
        } else if (qwx_starts(parser, "#FIXED")) {
            default_kind = QW_XML_DEFAULT_FIXED;
            parser->position += 6u;
            if (!qwx_require_dtd_space(parser,
                    "DTD #FIXED requires whitespace before its value") ||
                parser->position >= parser->size ||
                (parser->input[parser->position] != '\'' &&
                 parser->input[parser->position] != '"')) {
                qwx_release(parser, name, strlen(name) + 1u);
                qwx_release(parser, enumeration,
                    enumeration ? strlen(enumeration) + 1u : 0u);
                qwx_release(parser, element_name, strlen(element_name) + 1u);
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "DTD #FIXED declaration requires a quoted value");
            }
            {
                uint8_t quote = parser->input[parser->position++];
                if (!qwx_parse_value(parser, quote, 1, &default_value)) {
                    qwx_release(parser, name, strlen(name) + 1u);
                    qwx_release(parser, enumeration,
                        enumeration ? strlen(enumeration) + 1u : 0u);
                    qwx_release(parser, element_name, strlen(element_name) + 1u);
                    return 0;
                }
            }
        } else if (parser->position < parser->size &&
                   (parser->input[parser->position] == '\'' ||
                    parser->input[parser->position] == '"')) {
            default_kind = QW_XML_DEFAULT_VALUE;
            uint8_t quote = parser->input[parser->position++];
            if (!qwx_parse_value(parser, quote, 1, &default_value)) {
                qwx_release(parser, name, strlen(name) + 1u);
                qwx_release(parser, enumeration,
                    enumeration ? strlen(enumeration) + 1u : 0u);
                qwx_release(parser, element_name, strlen(element_name) + 1u);
                return 0;
            }
        } else {
            qwx_release(parser, name, strlen(name) + 1u);
            qwx_release(parser, enumeration,
                enumeration ? strlen(enumeration) + 1u : 0u);
            qwx_release(parser, element_name, strlen(element_name) + 1u);
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "DTD attribute default declaration is invalid");
        }
        if (default_value && type != QW_XML_ATTR_CDATA &&
            !qwx_normalize_tokenized_attribute(parser, &default_value)) {
            qwx_release(parser, name, strlen(name) + 1u);
            qwx_release(parser, enumeration,
                enumeration ? strlen(enumeration) + 1u : 0u);
            qwx_release(parser, element_name, strlen(element_name) + 1u);
            return 0;
        }
        if (!qwx_add_attribute_decl(parser, element_name, name,
                                    default_value, type, enumeration,
                                    default_kind)) {
            qwx_release(parser, name, strlen(name) + 1u);
            qwx_release(parser, element_name, strlen(element_name) + 1u);
            return 0;
        }
        qwx_release(parser, name, strlen(name) + 1u);
    }
}

static int qwx_add_notation_decl(QwXmlParser *parser, const char *name)
{
    QwXmlNotationDecl *grown;
    size_t i;
    size_t capacity;
    for (i = 0u; i < parser->notation_decl_count; ++i) {
        if (strcmp(parser->notation_decls[i].name, name) == 0) {
            if (parser->validate_dtd)
                return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                                "DTD declares a notation more than once");
            return 1;
        }
    }
    if (parser->notation_decl_count >= QW_XML_MAX_NOTATION_DECLS)
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML notation declaration limit exceeded");
    if (parser->notation_decl_count == parser->notation_decl_capacity) {
        capacity = parser->notation_decl_capacity
            ? parser->notation_decl_capacity * 2u : 8u;
        if (capacity > QW_XML_MAX_NOTATION_DECLS)
            capacity = QW_XML_MAX_NOTATION_DECLS;
        grown = (QwXmlNotationDecl *)qwx_reallocate(parser,
            parser->notation_decls,
            parser->notation_decl_capacity * sizeof(*parser->notation_decls),
            capacity * sizeof(*parser->notation_decls));
        if (!grown) return 0;
        parser->notation_decls = grown;
        parser->notation_decl_capacity = capacity;
    }
    grown = &parser->notation_decls[parser->notation_decl_count];
    grown->name = qwx_duplicate(parser, name, strlen(name));
    if (!grown->name) return 0;
    ++parser->notation_decl_count;
    return 1;
}

static int qwx_parse_notation_declaration(QwXmlParser *parser)
{
    char *notation_name = NULL;
    parser->position += 10u; /* <!NOTATION */
    if (!qwx_require_dtd_space(parser,
            "DTD NOTATION declaration requires whitespace after its keyword") ||
        !qwx_parse_name(parser, &notation_name) ||
        !qwx_require_dtd_space(parser,
            "DTD notation name must be separated from its identifier")) {
        qwx_release(parser, notation_name,
            notation_name ? strlen(notation_name) + 1u : 0u);
        return 0;
    }
    if (qwx_starts(parser, "SYSTEM")) {
        parser->position += 6u;
        if (!qwx_require_dtd_space(parser,
                "SYSTEM identifier requires whitespace before its literal") ||
            !qwx_skip_dtd_literal(parser, 0)) goto failure;
    } else if (qwx_starts(parser, "PUBLIC")) {
        parser->position += 6u;
        if (!qwx_require_dtd_space(parser,
                "PUBLIC identifier requires whitespace before its literal") ||
            !qwx_skip_dtd_literal(parser, 1)) goto failure;
        {
            size_t before_space = parser->position;
            qwx_skip_space(parser);
            if (parser->position != before_space &&
                parser->position < parser->size &&
                (parser->input[parser->position] == '\'' ||
                 parser->input[parser->position] == '"')) {
                if (!qwx_skip_dtd_literal(parser, 0)) goto failure;
            }
        }
    } else {
        qwx_fail(parser, QW_XML_ERROR_FORMAT,
                 "DTD NOTATION declaration requires an external identifier");
        goto failure;
    }
    qwx_skip_space(parser);
    if (parser->position >= parser->size ||
        parser->input[parser->position++] != '>') {
        qwx_fail(parser, QW_XML_ERROR_FORMAT,
                 "DTD NOTATION declaration is malformed");
        goto failure;
    }
    if (!qwx_add_notation_decl(parser, notation_name)) goto failure;
    qwx_release(parser, notation_name, strlen(notation_name) + 1u);
    return 1;

failure:
    qwx_release(parser, notation_name,
                notation_name ? strlen(notation_name) + 1u : 0u);
    return 0;
}

static int qwx_skip_conditional_ignore_body(QwXmlParser *parser,
                                           uint32_t opening_origin)
{
    size_t nesting = 1u;
    uint32_t origins[QW_XML_MAX_DEPTH];
    qwx_skip_space(parser);
    if (parser->position >= parser->size ||
        parser->input[parser->position] != '[')
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "IGNORE conditional section is missing '['");
    if (!qwx_require_origin(parser, opening_origin, parser->position, 1u,
            "Conditional-section delimiters cross a parameter-entity boundary"))
        return 0;
    origins[0] = opening_origin;
    ++parser->position;
    while (parser->position < parser->size) {
        if (qwx_starts(parser, "<![")) {
            uint32_t nested_origin = qwx_input_origin(parser, parser->position);
            if (nesting >= QW_XML_MAX_DEPTH)
                return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                                "XML conditional-section nesting limit exceeded");
            if (!qwx_require_origin(parser, nested_origin, parser->position,
                    3u, "Conditional-section delimiter crosses a parameter-entity boundary"))
                return 0;
            origins[nesting] = nested_origin;
            ++nesting;
            parser->position += 3u;
        } else if (qwx_starts(parser, "]]>")) {
            uint32_t closing_origin = origins[nesting - 1u];
            if (!qwx_require_origin(parser, closing_origin, parser->position,
                    3u, "Conditional-section delimiters cross a parameter-entity boundary"))
                return 0;
            parser->position += 3u;
            if (--nesting == 0u) return 1;
        } else {
            ++parser->position;
        }
    }
    return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                    "IGNORE conditional section is not terminated");
}

static int qwx_skip_conditional_ignore(QwXmlParser *parser,
                                      uint32_t opening_origin)
{
    if (!qwx_starts(parser, "IGNORE") ||
        (parser->position + 6u < parser->size &&
         qwx_name_char(parser->input[parser->position + 6u])))
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "Conditional section keyword is invalid");
    parser->position += 6u;
    return qwx_skip_conditional_ignore_body(parser, opening_origin);
}

static int qwx_expand_dtd_fragment(QwXmlParser *parser,
                                   const uint8_t *data, size_t size,
                                   QwXmlBuffer *output,
                                   QwXmlOriginMap *origins,
                                   const uint32_t *data_origins,
                                   uint32_t data_origin_id, unsigned depth,
                                   const char **out_base_uri);

static int qwx_parse_conditional_keyword_pe(QwXmlParser *parser,
                                            int *out_include)
{
    char *name = NULL;
    char *external_text = NULL;
    size_t external_size = 0u;
    QwXmlEntity *entity;
    const char *replacement;
    size_t replacement_size;
    QwXmlBuffer expanded = {0};
    size_t start;
    size_t end;
    int ok = 0;
    if (parser->input[parser->position++] != '%' ||
        !qwx_parse_name(parser, &name)) goto malformed;
    if (parser->position >= parser->size || parser->input[parser->position] != ';')
        goto malformed;
    ++parser->position;
    entity = qwx_find_entity(parser, name, strlen(name), 1);
    if (!entity) {
        qwx_fail(parser,
            parser->external_subset_unread
                ? QW_XML_ERROR_UNSUPPORTED : QW_XML_ERROR_FORMAT,
            "Conditional-section parameter entity is undeclared");
        goto cleanup;
    }
    if (parser->entity_expansion_depth >= QW_XML_MAX_ENTITY_DEPTH) {
        qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                 "DTD parameter entity nesting limit exceeded");
        goto cleanup;
    }
    if (entity->external) {
        if (!qwx_get_external_text(parser, entity, &external_text,
                                  &external_size, NULL)) goto cleanup;
        replacement = external_text;
        replacement_size = external_size;
    } else {
        replacement = entity->value;
        replacement_size = entity->value_size;
    }
    if (replacement_size > QW_XML_MAX_ENTITY_BYTES -
                          parser->entity_expanded_bytes) {
        qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                 "DTD parameter entity expansion limit exceeded");
        goto cleanup;
    }
    ++parser->entity_expansion_depth;
    parser->entity_expanded_bytes += replacement_size;
    if (!qwx_buffer_append(parser, &expanded, " ", 1u) ||
        !qwx_expand_dtd_fragment(parser, (const uint8_t *)replacement,
                                 replacement_size, &expanded, NULL, NULL, 0u,
                                 0u, NULL) ||
        !qwx_buffer_append(parser, &expanded, " ", 1u)) {
        --parser->entity_expansion_depth;
        goto cleanup;
    }
    --parser->entity_expansion_depth;
    start = 0u;
    end = expanded.size;
    while (start < end && (expanded.data[start] == ' ' ||
           expanded.data[start] == '\t' || expanded.data[start] == '\r' ||
           expanded.data[start] == '\n'))
        ++start;
    while (end > start && (expanded.data[end - 1u] == ' ' ||
           expanded.data[end - 1u] == '\t' || expanded.data[end - 1u] == '\r' ||
           expanded.data[end - 1u] == '\n'))
        --end;
    if (end - start == 7u && memcmp(expanded.data + start, "INCLUDE", 7u) == 0) {
        *out_include = 1;
        ok = 1;
    } else if (end - start == 6u &&
               memcmp(expanded.data + start, "IGNORE", 6u) == 0) {
        *out_include = 0;
        ok = 1;
    } else {
        qwx_fail(parser, QW_XML_ERROR_FORMAT,
                 "Conditional-section parameter entity must expand to INCLUDE or IGNORE");
    }
    goto cleanup;

malformed:
    qwx_fail(parser, QW_XML_ERROR_FORMAT,
             "Conditional-section parameter entity reference is malformed");
cleanup:
    qwx_release(parser, name, name ? strlen(name) + 1u : 0u);
    qwx_release(parser, external_text,
                external_text ? external_size + 1u : 0u);
    qwx_release(parser, expanded.data, expanded.capacity);
    return ok;
}

static int qwx_parse_conditional_section(QwXmlParser *parser)
{
    size_t opener_position = parser->position;
    uint32_t opening_origin = qwx_input_origin(parser, opener_position);
    int include;
    int ok;
    if (!qwx_require_origin(parser, opening_origin, opener_position, 3u,
            "Conditional-section delimiter crosses a parameter-entity boundary"))
        return 0;
    parser->position += 3u; /* <![ */
    qwx_skip_space(parser);
    if (parser->position < parser->size &&
        parser->input[parser->position] == '%') {
        if (!qwx_parse_conditional_keyword_pe(parser, &include)) return 0;
        if (include) {
            qwx_skip_space(parser);
            if (parser->position >= parser->size ||
                parser->input[parser->position] != '[')
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "INCLUDE conditional section is missing '['");
            if (!qwx_require_origin(parser, opening_origin, parser->position,
                    1u, "Conditional-section delimiters cross a parameter-entity boundary"))
                return 0;
            ++parser->position;
            if (parser->conditional_origin_depth >= QW_XML_MAX_DEPTH)
                return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                                "XML conditional-section nesting limit exceeded");
            parser->conditional_origin_stack[
                parser->conditional_origin_depth++] = opening_origin;
            ok = qwx_parse_dtd_subset(parser, 2);
            --parser->conditional_origin_depth;
            return ok;
        }
        return qwx_skip_conditional_ignore_body(parser, opening_origin);
    }
    if (qwx_starts(parser, "INCLUDE") &&
        (parser->position + 7u == parser->size ||
         !qwx_name_char(parser->input[parser->position + 7u]))) {
        parser->position += 7u;
        qwx_skip_space(parser);
        if (parser->position >= parser->size ||
            parser->input[parser->position] != '[')
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "INCLUDE conditional section is missing '['");
        if (!qwx_require_origin(parser, opening_origin, parser->position, 1u,
                "Conditional-section delimiters cross a parameter-entity boundary"))
            return 0;
        ++parser->position;
        if (parser->conditional_origin_depth >= QW_XML_MAX_DEPTH)
            return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                            "XML conditional-section nesting limit exceeded");
        parser->conditional_origin_stack[
            parser->conditional_origin_depth++] = opening_origin;
        ok = qwx_parse_dtd_subset(parser, 2);
        --parser->conditional_origin_depth;
        return ok;
    }
    if (qwx_starts(parser, "IGNORE") &&
        (parser->position + 6u == parser->size ||
         !qwx_name_char(parser->input[parser->position + 6u]))) {
        return qwx_skip_conditional_ignore(parser, opening_origin);
    }
    return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                    "Conditional section keyword must be INCLUDE or IGNORE");
}

static int qwx_expand_dtd_fragment(QwXmlParser *parser,
                                   const uint8_t *data, size_t size,
                                   QwXmlBuffer *output,
                                   QwXmlOriginMap *origins,
                                   const uint32_t *data_origins,
                                   uint32_t data_origin_id, unsigned depth,
                                   const char **out_base_uri)
{
    size_t position = 0u;
    uint8_t quote = 0u;
    if (depth > QW_XML_MAX_ENTITY_DEPTH)
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "DTD parameter entity nesting limit exceeded");
    while (position < size) {
        uint8_t c = data[position];
        if (quote) {
            if (!qwx_dtd_fragment_append(parser, output, origins,
                    (const char *)data + position, 1u,
                    data_origins ? data_origins + position : NULL,
                    data_origin_id)) return 0;
            if (c == quote) quote = 0u;
            ++position;
            continue;
        }
        if (c == '\'' || c == '"') {
            quote = c;
            if (!qwx_dtd_fragment_append(parser, output, origins,
                    (const char *)data + position, 1u,
                    data_origins ? data_origins + position : NULL,
                    data_origin_id)) return 0;
            ++position;
            continue;
        }
        if (c != '%') {
            size_t next = position;
            uint32_t cp;
            if (!qwx_decode_utf8(data, size, &next, &cp) ||
                !qwx_dtd_fragment_append(parser, output, origins,
                    (const char *)data + position, next - position,
                    data_origins ? data_origins + position : NULL,
                    data_origin_id)) return 0;
            position = next;
            continue;
        }
        {
            size_t name_start = position + 1u;
            size_t name_end = name_start;
            size_t cursor = name_start;
            uint32_t cp;
            QwXmlEntity *entity;
            const char *replacement;
            const char *replacement_base = NULL;
            char *external_text = NULL;
            size_t replacement_size;
            uint32_t replacement_origin;
            if (cursor >= size) {
                if (!qwx_dtd_fragment_append(parser, output, origins, "%", 1u,
                        data_origins ? data_origins + position : NULL,
                        data_origin_id)) return 0;
                ++position;
                continue;
            }
            {
                size_t next = cursor;
                if (!qwx_decode_utf8(data, size, &next, &cp))
                    return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                                    "DTD parameter entity name is invalid UTF-8");
                if (!qwx_name_start(cp)) {
                    if (!qwx_dtd_fragment_append(parser, output, origins, "%", 1u,
                            data_origins ? data_origins + position : NULL,
                            data_origin_id)) return 0;
                    ++position;
                    continue;
                }
            }
            while (cursor < size) {
                size_t next = cursor;
                if (!qwx_decode_utf8(data, size, &next, &cp))
                    return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                                    "DTD parameter entity name is invalid UTF-8");
                if (!(cursor == name_start ? qwx_name_start(cp)
                                           : qwx_name_char(cp))) break;
                cursor = next;
            }
            name_end = cursor;
            if (name_end == name_start || cursor >= size || data[cursor] != ';')
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "DTD parameter entity reference is malformed");
            entity = qwx_find_entity(parser,
                (const char *)data + name_start, name_end - name_start, 1);
            if (!entity)
                return qwx_fail(parser,
                    parser->external_subset_unread
                        ? QW_XML_ERROR_UNSUPPORTED : QW_XML_ERROR_FORMAT,
                    "DTD parameter entity reference is undeclared");
            if (parser->entity_expansion_depth >= QW_XML_MAX_ENTITY_DEPTH ||
                entity->value_size > QW_XML_MAX_ENTITY_BYTES -
                                     parser->entity_expanded_bytes)
                return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                                "DTD parameter entity expansion limit exceeded");
            if (entity->external) {
                if (!qwx_get_external_text(parser, entity, &external_text,
                        &replacement_size, &replacement_base)) return 0;
                replacement = external_text;
            } else {
                replacement = entity->value;
                replacement_size = entity->value_size;
            }
            if (replacement_size > QW_XML_MAX_ENTITY_BYTES -
                                   parser->entity_expanded_bytes) {
                qwx_release(parser, external_text,
                    external_text ? replacement_size + 1u : 0u);
                qwx_release(parser, (void *)replacement_base,
                    replacement_base ? strlen(replacement_base) + 1u : 0u);
                return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                                "DTD parameter entity expansion limit exceeded");
            }
            if (!qwx_dtd_fragment_append(parser, output, origins, " ", 1u,
                    NULL, data_origin_id)) {
                qwx_release(parser, external_text,
                    external_text ? replacement_size + 1u : 0u);
                qwx_release(parser, (void *)replacement_base,
                    replacement_base ? strlen(replacement_base) + 1u : 0u);
                return 0;
            }
            replacement_origin = qwx_next_parameter_entity_origin(parser);
            if (!replacement_origin) {
                qwx_release(parser, external_text,
                    external_text ? replacement_size + 1u : 0u);
                qwx_release(parser, (void *)replacement_base,
                    replacement_base ? strlen(replacement_base) + 1u : 0u);
                return 0;
            }
            ++parser->entity_expansion_depth;
            parser->entity_expanded_bytes += replacement_size;
            if (!qwx_expand_dtd_fragment(parser,
                    (const uint8_t *)replacement, replacement_size,
                    output, origins, NULL, replacement_origin, depth + 1u,
                    out_base_uri)) {
                --parser->entity_expansion_depth;
                qwx_release(parser, external_text,
                    external_text ? replacement_size + 1u : 0u);
                qwx_release(parser, (void *)replacement_base,
                    replacement_base ? strlen(replacement_base) + 1u : 0u);
                return 0;
            }
            --parser->entity_expansion_depth;
            if (replacement_base && out_base_uri) {
                qwx_release(parser, (void *)*out_base_uri,
                    *out_base_uri ? strlen(*out_base_uri) + 1u : 0u);
                *out_base_uri = replacement_base;
                replacement_base = NULL;
            }
            qwx_release(parser, external_text,
                external_text ? replacement_size + 1u : 0u);
            qwx_release(parser, (void *)replacement_base,
                replacement_base ? strlen(replacement_base) + 1u : 0u);
            if (!qwx_dtd_fragment_append(parser, output, origins, " ", 1u,
                    NULL, data_origin_id)) return 0;
            position = cursor + 1u;
        }
    }
    return 1;
}

typedef int (*QwXmlDtdDeclarationParser)(QwXmlParser *parser);

static int qwx_parse_dtd_markup_declaration(QwXmlParser *parser,
                                            QwXmlDtdDeclarationParser parse)
{
    size_t start = parser->position;
    size_t end = start;
    uint8_t quote = 0u;
    int has_parameter_reference = 0;
    QwXmlBuffer expanded = {0};
    QwXmlOriginMap origins = {0};
    const char *replacement_base = NULL;
    const uint8_t *saved_input;
    const uint32_t *saved_input_origins;
    size_t saved_size;
    size_t saved_position;
    const char *saved_base_uri;
    uint32_t saved_input_origin_id;
    int ok;
    while (end < parser->size) {
        uint8_t c = parser->input[end];
        if (quote) {
            if (c == quote) quote = 0u;
        } else if (c == '\'' || c == '"') {
            quote = c;
        } else if (c == '%') {
            size_t cursor = end + 1u;
            uint32_t cp;
            if (cursor < parser->size) {
                size_t next = cursor;
                if (qwx_decode_utf8(parser->input, parser->size, &next, &cp) &&
                    qwx_name_start(cp)) {
                    cursor = next;
                    while (cursor < parser->size) {
                        next = cursor;
                        if (!qwx_decode_utf8(parser->input, parser->size,
                                             &next, &cp) || !qwx_name_char(cp))
                            break;
                        cursor = next;
                    }
                    if (cursor < parser->size && parser->input[cursor] == ';')
                        has_parameter_reference = 1;
                }
            }
        } else if (c == '>') {
            ++end;
            break;
        }
        ++end;
    }
    if (end == parser->size &&
        (end == start || parser->input[end - 1u] != '>'))
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "DTD markup declaration is not terminated");
    if (!has_parameter_reference) {
        if (parser->validate_dtd && end > start &&
            qwx_input_origin(parser, start) !=
                qwx_input_origin(parser, end - 1u))
            return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                            "DTD markup declaration crosses a parameter-entity boundary");
        return parse(parser);
    }
    if (!qwx_expand_dtd_fragment(parser, parser->input + start,
            end - start, &expanded, &origins,
            parser->input_origin_ids ? parser->input_origin_ids + start : NULL,
            parser->input_origin_id, 0u, &replacement_base)) {
        qwx_release(parser, expanded.data, expanded.capacity);
        qwx_release(parser, origins.ids,
                    origins.capacity * sizeof(*origins.ids));
        qwx_release(parser, (void *)replacement_base,
            replacement_base ? strlen(replacement_base) + 1u : 0u);
        return 0;
    }
    if (origins.size != expanded.size) {
        qwx_release(parser, expanded.data, expanded.capacity);
        qwx_release(parser, origins.ids,
                    origins.capacity * sizeof(*origins.ids));
        qwx_release(parser, (void *)replacement_base,
            replacement_base ? strlen(replacement_base) + 1u : 0u);
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML DTD origin map is inconsistent");
    }
    saved_input = parser->input;
    saved_input_origins = parser->input_origin_ids;
    saved_size = parser->size;
    saved_position = parser->position;
    saved_base_uri = parser->current_base_uri;
    saved_input_origin_id = parser->input_origin_id;
    parser->input = (const uint8_t *)expanded.data;
    parser->input_origin_ids = origins.ids;
    parser->input_origin_id = 0u;
    parser->size = expanded.size;
    parser->position = 0u;
    if (replacement_base) parser->current_base_uri = replacement_base;
    if (parser->validate_dtd && expanded.size &&
        origins.ids[0] != origins.ids[expanded.size - 1u])
        ok = qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                      "DTD markup declaration crosses a parameter-entity boundary");
    else
        ok = parse(parser);
    if (ok && parser->position != parser->size)
        ok = qwx_fail(parser, QW_XML_ERROR_FORMAT,
                      "Expanded DTD parameter entity leaves trailing declaration text");
    parser->input = saved_input;
    parser->input_origin_ids = saved_input_origins;
    parser->input_origin_id = saved_input_origin_id;
    parser->size = saved_size;
    parser->position = end;
    parser->current_base_uri = saved_base_uri;
    qwx_release(parser, expanded.data, expanded.capacity);
    qwx_release(parser, origins.ids,
                origins.capacity * sizeof(*origins.ids));
    qwx_release(parser, (void *)replacement_base,
        replacement_base ? strlen(replacement_base) + 1u : 0u);
    if (!ok) parser->position = saved_position;
    return ok;
}

QW_DATA_LOCAL int qwx_parse_dtd_subset(QwXmlParser *parser, int close_mode)
{
    for (;;) {
        qwx_skip_space(parser);
        if (parser->position >= parser->size) {
            if (close_mode) {
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "XML internal subset is not terminated");
            }
            return 1;
        }
        if (parser->input[parser->position] == ']') {
            if (close_mode == 2) {
                if (!qwx_starts(parser, "]]>"))
                    return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                    "INCLUDE conditional section is malformed");
                if (!parser->conditional_origin_depth ||
                    !qwx_require_origin(parser,
                        parser->conditional_origin_stack[
                            parser->conditional_origin_depth - 1u],
                        parser->position, 3u,
                        "Conditional-section delimiters cross a parameter-entity boundary"))
                    return parser->conditional_origin_depth
                        ? 0 : qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                       "Conditional-section stack is unbalanced");
                parser->position += 3u;
                return 1;
            }
            if (close_mode != 1) {
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "XML parameter entity replacement has unexpected ']' ");
            }
            ++parser->position;
            qwx_skip_space(parser);
            if (parser->position >= parser->size ||
                parser->input[parser->position++] != '>') {
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "XML document type declaration is malformed");
            }
            return 1;
        }
        if (qwx_starts(parser, "<![")) {
            if (!parser->in_external_subset)
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "Conditional sections are only allowed in external DTDs");
            if (!qwx_parse_conditional_section(parser)) return 0;
            continue;
        }
        if (qwx_starts(parser, "<!--")) {
            if (!qwx_parse_comment(parser, 0)) return 0;
            continue;
        }
        if (qwx_starts(parser, "<?")) {
            if (!qwx_parse_processing_instruction(parser, 0)) return 0;
            continue;
        }
        if (qwx_starts(parser, "<!ENTITY")) {
            if (!(parser->in_external_subset
                    ? qwx_parse_dtd_markup_declaration(parser,
                                                       qwx_parse_entity_declaration)
                    : qwx_parse_entity_declaration(parser))) return 0;
            continue;
        }
        if (parser->input[parser->position] == '%') {
            if (!qwx_parse_parameter_entity_reference(parser)) return 0;
            continue;
        }
        if (qwx_starts(parser, "<!DOCTYPE")) {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML DOCTYPE declaration cannot be nested");
        }
        if (qwx_starts(parser, "<!ELEMENT")) {
            if (!(parser->in_external_subset
                    ? qwx_parse_dtd_markup_declaration(parser,
                                                       qwx_parse_element_declaration)
                    : qwx_parse_element_declaration(parser))) return 0;
            continue;
        }
        if (qwx_starts(parser, "<!ATTLIST")) {
            if (!(parser->in_external_subset
                    ? qwx_parse_dtd_markup_declaration(parser,
                                             qwx_parse_attribute_list_declaration)
                    : qwx_parse_attribute_list_declaration(parser))) return 0;
            continue;
        }
        if (qwx_starts(parser, "<!NOTATION")) {
            if (!(parser->in_external_subset
                    ? qwx_parse_dtd_markup_declaration(parser,
                                                       qwx_parse_notation_declaration)
                    : qwx_parse_notation_declaration(parser))) return 0;
            continue;
        }
        if (qwx_starts(parser, "<!")) {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML internal subset contains an unknown declaration");
        }
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML internal subset contains unexpected text");
    }
}
