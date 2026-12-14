/* XML document construction: name/value parsing, element and attribute
 * handling, comments, CDATA and DOCTYPE skipping. */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xml_parser_private.h"

QW_DATA_LOCAL int qwx_append_reference(QwXmlParser *parser, QwXmlBuffer *buffer,
                                unsigned depth, int attribute)
{
    size_t start;
    uint32_t cp = 0u;
    QwXmlEntity *entity;
    if (parser->position >= parser->size ||
        parser->input[parser->position] != '&') return 0;
    ++parser->position;
    start = parser->position;
    while (parser->position < parser->size &&
           parser->input[parser->position] != ';') ++parser->position;
    if (parser->position >= parser->size ||
        parser->input[parser->position] != ';' || parser->position == start)
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML entity reference is not terminated");
    if (parser->input[start] == '#') {
        size_t cursor = start + 1u;
        unsigned base = 10u;
        if (cursor < parser->position &&
            parser->input[cursor] == 'x') {
            base = 16u;
            ++cursor;
        }
        if (cursor == parser->position) {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML character reference has no digits");
        }
        for (; cursor < parser->position; ++cursor) {
            uint8_t c = parser->input[cursor];
            unsigned digit;
            if (c >= '0' && c <= '9') digit = c - '0';
            else if (base == 16u && c >= 'a' && c <= 'f') digit = c - 'a' + 10u;
            else if (base == 16u && c >= 'A' && c <= 'F') digit = c - 'A' + 10u;
            else return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                 "XML character reference is invalid");
            if (digit >= base || cp > (UINT32_MAX - digit) / base) {
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "XML character reference is out of range");
            }
            cp = cp * base + digit;
        }
        if (!qwx_append_codepoint(parser, buffer, cp)) return 0;
        ++parser->position;
        return 1;
    } else if (!qwx_named_entity((const char *)parser->input + start,
                                 parser->position - start, &cp)) {
        entity = qwx_find_entity(parser,
            (const char *)parser->input + start, parser->position - start, 0);
        if (!entity)
            return qwx_fail(parser,
                            parser->external_subset_unread
                                ? QW_XML_ERROR_UNSUPPORTED
                                : QW_XML_ERROR_FORMAT,
                            "XML entity reference is undeclared");
        if (parser->in_document_attribute_value)
            entity->referenced = 1;
        if (entity->unparsed)
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "Unparsed XML entity cannot be referenced here");
        if (entity->external)
            return qwx_fail(parser,
                attribute ? QW_XML_ERROR_FORMAT : QW_XML_ERROR_UNSUPPORTED,
                attribute
                    ? "External entity references are forbidden in XML attributes"
                    : "External XML entities are not resolved");
        ++parser->position;
        return qwx_append_entity_value(parser, buffer, entity->value,
                                       entity->value_size, depth + 1u,
                                       attribute);
    } else {
        ++parser->position;
        return qwx_append_codepoint(parser, buffer, cp);
    }
}

QW_DATA_LOCAL int qwx_parse_name(QwXmlParser *parser, char **out_name)
{
    size_t start = parser->position;
    size_t cursor = parser->position;
    int first = 1;
    if (out_name) *out_name = NULL;
    while (cursor < parser->size) {
        uint32_t cp;
        size_t next = cursor;
        if (!qwx_decode_utf8(parser->input, parser->size, &next, &cp)) {
            return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                            "XML name contains invalid UTF-8");
        }
        if (first ? !qwx_name_start(cp) : !qwx_name_char(cp)) break;
        cursor = next;
        first = 0;
    }
    if (cursor == start) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML name is missing or invalid");
    }
    if (out_name) {
        *out_name = qwx_duplicate(parser,
            (const char *)parser->input + start, cursor - start);
        if (!*out_name) return 0;
    }
    parser->position = cursor;
    return 1;
}

static const char *qwx_local_name(const char *qualified_name)
{
    const char *colon;
    if (!qualified_name) return NULL;
    colon = strrchr(qualified_name, ':');
    return colon ? colon + 1u : qualified_name;
}

QW_DATA_LOCAL int qwx_parse_value(QwXmlParser *parser, uint8_t terminator,
                           int attribute, char **out_value)
{
    QwXmlBuffer buffer = {0};
    if (out_value) *out_value = NULL;
    while (parser->position < parser->size &&
           parser->input[parser->position] != terminator) {
        uint8_t c = parser->input[parser->position];
        if (!attribute && qwx_starts(parser, "]]>"))
        {
            qwx_fail(parser, QW_XML_ERROR_FORMAT,
                     "XML character data contains ']]>'");
            goto failure;
        }
        if (attribute && c == '<') {
            qwx_fail(parser, QW_XML_ERROR_FORMAT,
                     "XML attribute value contains an unescaped '<'");
            goto failure;
        }
        if (c == '&') {
            if (!qwx_append_reference(parser, &buffer, 0u, attribute))
                goto failure;
            continue;
        }
        if (c == '\r') {
            char normalized = attribute ? ' ' : '\n';
            ++parser->position;
            if (parser->position < parser->size &&
                parser->input[parser->position] == '\n') ++parser->position;
            if (!qwx_append_codepoint(parser, &buffer, (uint8_t)normalized))
                goto failure;
            continue;
        }
        if (attribute && (c == '\n' || c == '\t')) {
            ++parser->position;
            if (!qwx_append_codepoint(parser, &buffer, ' ')) goto failure;
            continue;
        }
        {
            size_t cursor = parser->position;
            uint32_t cp;
            if (!qwx_decode_utf8(parser->input, parser->size, &cursor, &cp) ||
                !qwx_xml_character(cp)) {
                qwx_fail(parser, QW_XML_ERROR_ENCODING,
                         "XML text contains an invalid character");
                goto failure;
            }
            {
                size_t byte_count = cursor - parser->position;
                if (!qwx_buffer_append(parser, &buffer,
                        (const char *)parser->input + parser->position,
                        byte_count)) goto failure;
                parser->position = cursor;
            }
        }
    }
    if (parser->position >= parser->size && terminator != '<') {
        qwx_fail(parser, QW_XML_ERROR_FORMAT,
                 "XML quoted value or text is not terminated");
        goto failure;
    }
    if (!buffer.data) {
        buffer.data = (char *)qwx_allocate(parser, 1u);
        if (!buffer.data) goto failure;
        buffer.data[0] = '\0';
        buffer.capacity = 1u;
    }
    if (buffer.size > QW_XML_MAX_ENTITY_BYTES - parser->text_bytes) {
        qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                 "XML decoded text limit exceeded");
        goto failure;
    }
    parser->text_bytes += buffer.size;
    if (parser->position < parser->size && terminator != '<')
        ++parser->position;
    if (buffer.capacity != buffer.size + 1u) {
        char *exact = (char *)qwx_reallocate(parser, buffer.data,
                                             buffer.capacity,
                                             buffer.size + 1u);
        if (!exact) goto failure;
        buffer.data = exact;
        buffer.capacity = buffer.size + 1u;
    }
    *out_value = buffer.data;
    return 1;

failure:
    qwx_release(parser, buffer.data, buffer.capacity);
    return 0;
}

QW_DATA_LOCAL QwXmlNode *qwx_new_node(QwXmlParser *parser, char *tag, char *text,
                               int is_document)
{
    QwXmlNode *node;
    if (parser->node_count >= QW_XML_MAX_NODES) {
        qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                 "XML node limit exceeded");
        free(tag);
        free(text);
        return NULL;
    }
    node = (QwXmlNode *)qwx_allocate(parser, sizeof(*node));
    if (!node) {
        free(tag);
        free(text);
        return NULL;
    }
    memset(node, 0, sizeof(*node));
    node->kind = is_document ? QW_XML_NODE_DOCUMENT
        : tag ? QW_XML_NODE_ELEMENT : QW_XML_NODE_TEXT;
    node->tag = tag;
    node->text = text;
    node->is_document = is_document;
    ++parser->node_count;
    return node;
}

static void qwx_append_child(QwXmlParser *parser, QwXmlNode *parent,
                             QwXmlNode *child)
{
    child->parent = parent;
    if (parent) {
        if (parent->last_child) {
            parent->last_child->next = child;
            child->previous = parent->last_child;
        }
        else parent->first_child = child;
        parent->last_child = child;
    } else {
        parser->root = child;
    }
}

QW_DATA_LOCAL int qwx_add_text(QwXmlParser *parser, char *text,
                        int raw_whitespace_only, int is_cdata)
{
    QwXmlNode *node;
    if (!parser->current) {
        if (is_cdata || !raw_whitespace_only) {
            qwx_release(parser, text, strlen(text) + 1u);
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML document has character data outside its root element");
        }
        qwx_release(parser, text, strlen(text) + 1u);
        return 1;
    }
    node = qwx_new_node(parser, NULL, text, 0);
    if (!node) return 0;
    node->is_whitespace = raw_whitespace_only;
    node->is_cdata = is_cdata;
    qwx_append_child(parser, parser->current, node);
    return 1;
}

QW_DATA_LOCAL int qwx_skip_until(QwXmlParser *parser, const char *terminator,
                          const char *error_message)
{
    size_t length = strlen(terminator);
    while (parser->position + length <= parser->size) {
        if (memcmp(parser->input + parser->position, terminator, length) == 0) {
            parser->position += length;
            return 1;
        }
        ++parser->position;
    }
    return qwx_fail(parser, QW_XML_ERROR_FORMAT, error_message);
}

QW_DATA_LOCAL int qwx_copy_normalized_range(QwXmlParser *parser, size_t start,
                                    size_t end, char **out_text,
                                    size_t *out_size)
{
    QwXmlBuffer text = {0};
    if (out_text) *out_text = NULL;
    if (out_size) *out_size = 0u;
    while (start < end) {
        if (parser->input[start] == '\r') {
            if (!qwx_buffer_append(parser, &text, "\n", 1u)) goto failure;
            ++start;
            if (start < end && parser->input[start] == '\n') ++start;
            continue;
        }
        {
            size_t next = start;
            uint32_t cp;
            if (!qwx_decode_utf8(parser->input, end, &next, &cp) ||
                !qwx_xml_character(cp) ||
                !qwx_buffer_append(parser, &text,
                    (const char *)parser->input + start, next - start)) {
                qwx_fail(parser, QW_XML_ERROR_ENCODING,
                         "XML miscellaneous content contains invalid characters");
                goto failure;
            }
            start = next;
        }
    }
    if (!text.data) {
        text.data = (char *)qwx_allocate(parser, 1u);
        if (!text.data) goto failure;
        text.data[0] = '\0';
        text.capacity = 1u;
    }
    if (text.capacity != text.size + 1u) {
        char *exact = (char *)qwx_reallocate(parser, text.data,
            text.capacity, text.size + 1u);
        if (!exact) goto failure;
        text.data = exact;
        text.capacity = text.size + 1u;
    }
    if (out_size) *out_size = text.size;
    if (out_text) *out_text = text.data;
    return 1;

failure:
    qwx_release(parser, text.data, text.capacity);
    return 0;
}

QW_DATA_LOCAL int qwx_add_misc_node(QwXmlParser *parser, QwXmlNodeKind kind,
                             char *target, char *text, size_t text_size)
{
    QwXmlNode *node;
    if (text_size > QW_XML_MAX_ENTITY_BYTES - parser->text_bytes) {
        qwx_release(parser, target,
            target ? strlen(target) + 1u : 0u);
        qwx_release(parser, text, text_size + 1u);
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML miscellaneous content limit exceeded");
    }
    parser->text_bytes += text_size;
    node = qwx_new_node(parser, NULL, text, 0);
    if (!node) {
        qwx_release(parser, target,
            target ? strlen(target) + 1u : 0u);
        return 0;
    }
    node->kind = kind;
    node->processing_instruction_target = target;
    qwx_append_child(parser, parser->current ? parser->current : parser->root,
                     node);
    return 1;
}

QW_DATA_LOCAL int qwx_parse_comment(QwXmlParser *parser, int preserve)
{
    size_t content_start;
    size_t content_end;
    parser->position += 4u;
    content_start = parser->position;
    while (parser->position + 2u < parser->size) {
        if (parser->input[parser->position] == '-' &&
            parser->input[parser->position + 1u] == '-' &&
            parser->input[parser->position + 2u] == '>') {
            content_end = parser->position;
            parser->position += 3u;
            if (preserve) {
                char *text = NULL;
                size_t text_size = 0u;
                if (!qwx_copy_normalized_range(parser, content_start,
                        content_end, &text, &text_size)) return 0;
                return qwx_add_misc_node(parser, QW_XML_NODE_COMMENT,
                                         NULL, text, text_size);
            }
            return 1;
        }
        if (parser->input[parser->position] == '-' &&
            parser->input[parser->position + 1u] == '-') {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML comment contains an invalid '--'");
        }
        ++parser->position;
    }
    return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                    "XML comment is not terminated");
}

static int qwx_skip_doctype(QwXmlParser *parser)
{
    char *root_name = NULL;
    char *public_id = NULL;
    char *system_id = NULL;
    size_t before_space;
    int has_space;
    int ok = 0;
    parser->position += 9u;
    before_space = parser->position;
    qwx_skip_space(parser);
    if (parser->position == before_space ||
        !qwx_parse_name(parser, &root_name)) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML document type declaration requires a root name");
    }
    if (!qwx_qname_parts(root_name, NULL, NULL)) {
        qwx_release(parser, root_name, strlen(root_name) + 1u);
        return qwx_fail(parser, QW_XML_ERROR_NAMESPACE,
                        "DOCTYPE root name is not a namespace QName");
    }
    parser->doctype_name = qwx_duplicate(parser, root_name, strlen(root_name));
    qwx_release(parser, root_name, strlen(root_name) + 1u);
    if (!parser->doctype_name) return 0;

    before_space = parser->position;
    qwx_skip_space(parser);
    has_space = parser->position != before_space;
    if (qwx_starts(parser, "SYSTEM")) {
        if (!has_space) {
            qwx_fail(parser, QW_XML_ERROR_FORMAT,
                     "XML SYSTEM identifier must be separated from the root name");
            goto cleanup;
        }
        parser->position += 6u;
        before_space = parser->position;
        qwx_skip_space(parser);
        if (parser->position == before_space) {
            qwx_fail(parser, QW_XML_ERROR_FORMAT,
                     "XML SYSTEM identifier requires whitespace before its literal");
            goto cleanup;
        }
        if (!qwx_read_dtd_literal(parser, 0, &system_id)) goto cleanup;
        parser->external_subset_present = 1;
    } else if (qwx_starts(parser, "PUBLIC")) {
        if (!has_space) {
            qwx_fail(parser, QW_XML_ERROR_FORMAT,
                     "XML PUBLIC identifier must be separated from the root name");
            goto cleanup;
        }
        parser->position += 6u;
        before_space = parser->position;
        qwx_skip_space(parser);
        if (parser->position == before_space) {
            qwx_fail(parser, QW_XML_ERROR_FORMAT,
                     "XML PUBLIC identifier requires whitespace before its literal");
            goto cleanup;
        }
        if (!qwx_read_dtd_literal(parser, 1, &public_id)) goto cleanup;
        before_space = parser->position;
        qwx_skip_space(parser);
        if (parser->position == before_space) {
            qwx_fail(parser, QW_XML_ERROR_FORMAT,
                     "XML PUBLIC identifier requires whitespace before its system literal");
            goto cleanup;
        }
        if (!qwx_read_dtd_literal(parser, 0, &system_id)) {
            goto cleanup;
        }
        parser->external_subset_present = 1;
    }

    before_space = parser->position;
    qwx_skip_space(parser);
    has_space = parser->position != before_space;
    if (parser->position < parser->size &&
        parser->input[parser->position] == '[') {
        /* XML 1.0 allows the internal subset directly after the doctype name
         * (the separating S is optional). */
        (void)has_space;
        ++parser->position;
        if (!qwx_parse_dtd_subset(parser, 1)) goto cleanup;
        ok = 1;
    } else {
        if (parser->position >= parser->size ||
            parser->input[parser->position++] != '>') {
            qwx_fail(parser, QW_XML_ERROR_FORMAT,
                     "XML document type declaration is not terminated");
            goto cleanup;
        }
        ok = 1;
    }

    if (ok && parser->external_subset_present) {
        parser->external_subset_unread = 1;
        if (parser->options && parser->options->resolve_entity) {
            if (!qwx_parse_external_resource(parser, public_id, system_id,
                    parser->current_base_uri, QW_XML_EXTERNAL_DTD))
                ok = 0;
            else
                parser->external_subset_unread = 0;
        } else if (parser->validate_dtd || parser->standalone_yes) {
            qwx_fail(parser, QW_XML_ERROR_UNSUPPORTED,
                     "The external subset is required but no resolver is configured");
            ok = 0;
        }
    }
cleanup:
    qwx_release(parser, public_id, public_id ? strlen(public_id) + 1u : 0u);
    qwx_release(parser, system_id, system_id ? strlen(system_id) + 1u : 0u);
    return ok;
}

static int qwx_append_node_attribute(QwXmlParser *parser, QwXmlNode *node,
                                    char *name, char *value)
{
    if (node->attribute_count >= QW_XML_MAX_ATTRIBUTES) {
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML attribute count limit exceeded");
    }
    if (node->attribute_count == node->attribute_capacity) {
        size_t capacity = node->attribute_capacity
            ? node->attribute_capacity * 2u : 4u;
        QwXmlAttribute *attributes;
        if (capacity > QW_XML_MAX_ATTRIBUTES) capacity = QW_XML_MAX_ATTRIBUTES;
        attributes = (QwXmlAttribute *)qwx_reallocate(
            parser, node->attributes,
            node->attribute_capacity * sizeof(*node->attributes),
            capacity * sizeof(*node->attributes));
        if (!attributes) return 0;
        node->attributes = attributes;
        node->attribute_capacity = capacity;
    }
    node->attributes[node->attribute_count].name = name;
    node->attributes[node->attribute_count].value = value;
    node->attributes[node->attribute_count].local_name = NULL;
    node->attributes[node->attribute_count].namespace_uri = NULL;
    node->attributes[node->attribute_count].specified = 1;
    ++node->attribute_count;
    return 1;
}

static int qwx_tokenized_value_would_change(const char *value)
{
    size_t read = 0u;
    size_t write = 0u;
    size_t size = strlen(value);
    int pending_space = 0;
    int has_content = 0;
    while (read < size) {
        unsigned char c = (unsigned char)value[read++];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (!has_content) return 1;
            pending_space = 1;
            continue;
        }
        if (pending_space) {
            if (value[write++] != ' ') return 1;
            pending_space = 0;
        }
        if (value[write++] != (char)c) return 1;
        has_content = 1;
    }
    return pending_space || write != size;
}

static int qwx_apply_declared_attribute_type(QwXmlParser *parser,
                                            QwXmlNode *node,
                                            const char *name, char **value)
{
    QwXmlAttributeDecl *decl = qwx_find_attribute_decl(parser,
        node->qualified_tag, name);
    if (decl && decl->tokenized) {
        if (parser->validate_dtd && parser->standalone_yes &&
            decl->external_markup &&
            qwx_tokenized_value_would_change(*value))
            return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                            "Standalone document uses external tokenized attribute normalization");
        return qwx_normalize_tokenized_attribute(parser, value);
    }
    return 1;
}

static int qwx_apply_default_attributes(QwXmlParser *parser, QwXmlNode *node)
{
    size_t i;
    for (i = 0u; i < parser->attribute_decl_count; ++i) {
        QwXmlAttributeDecl *decl = &parser->attribute_decls[i];
        size_t j;
        char *name;
        char *value;
        if (!decl->default_value ||
            strcmp(decl->element_name, node->qualified_tag) != 0) continue;
        for (j = 0u; j < node->attribute_count; ++j) {
            if (strcmp(node->attributes[j].name, decl->name) == 0) break;
        }
        if (j < node->attribute_count) continue;
        name = qwx_duplicate(parser, decl->name, strlen(decl->name));
        if (!name) return 0;
        value = qwx_duplicate(parser, decl->default_value,
                              strlen(decl->default_value));
        if (!value) {
            qwx_release(parser, name, strlen(name) + 1u);
            return 0;
        }
        if (!qwx_append_node_attribute(parser, node, name, value)) {
            qwx_release(parser, name, strlen(name) + 1u);
            qwx_release(parser, value, strlen(value) + 1u);
            return 0;
        }
        node->attributes[node->attribute_count - 1u].specified = 0;
    }
    return 1;
}

static int qwx_parse_start_element(QwXmlParser *parser)
{
    QwXmlNode *node;
    char *qualified_tag = NULL;
    char *tag = NULL;
    int self_closing = 0;
    ++parser->position;
    if (!qwx_parse_name(parser, &qualified_tag)) return 0;
    if (!parser->current && parser->document_element_count != 0u) {
        qwx_release(parser, qualified_tag, strlen(qualified_tag) + 1u);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML document contains more than one root element");
    }
    tag = qwx_duplicate(parser, qwx_local_name(qualified_tag),
                        strlen(qwx_local_name(qualified_tag)));
    if (!tag) {
        free(qualified_tag);
        return 0;
    }
    if (parser->depth >= QW_XML_MAX_DEPTH) {
        free(tag);
        free(qualified_tag);
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML nesting depth limit exceeded");
    }
    node = qwx_new_node(parser, tag, NULL, 0);
    if (!node) {
        free(qualified_tag);
        return 0;
    }
    node->qualified_tag = qualified_tag;
    qwx_append_child(parser, parser->current ? parser->current : parser->root,
                     node);
    if (!parser->current) ++parser->document_element_count;
    for (;;) {
        size_t before_space = parser->position;
        size_t i;
        int has_space;
        char *name = NULL;
        char *value = NULL;
        qwx_skip_space(parser);
        has_space = parser->position != before_space;
        if (parser->position >= parser->size) {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML start tag is not terminated");
        }
        if (qwx_starts(parser, "/>")) {
            parser->position += 2u;
            self_closing = 1;
            break;
        }
        if (parser->input[parser->position] == '>') {
            ++parser->position;
            break;
        }
        if (!has_space) {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML attributes must be separated by whitespace");
        }
        if (node->attribute_count >= QW_XML_MAX_ATTRIBUTES) {
            return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                            "XML attribute count limit exceeded");
        }
        if (!qwx_parse_name(parser, &name)) return 0;
        for (i = 0u; i < node->attribute_count; ++i) {
            if (strcmp(node->attributes[i].name, name) == 0) {
                qwx_release(parser, name, strlen(name) + 1u);
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "XML start tag contains a duplicate attribute");
            }
        }
        qwx_skip_space(parser);
        if (parser->position >= parser->size ||
            parser->input[parser->position] != '=') {
            qwx_release(parser, name, strlen(name) + 1u);
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML attribute is missing '='");
        }
        ++parser->position;
        qwx_skip_space(parser);
        if (parser->position >= parser->size ||
            (parser->input[parser->position] != '\'' &&
             parser->input[parser->position] != '"')) {
            qwx_release(parser, name, strlen(name) + 1u);
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML attribute values must be quoted");
        }
        {
            uint8_t quote = parser->input[parser->position++];
            int saved_document_attribute_value =
                parser->in_document_attribute_value;
            parser->in_document_attribute_value = parser->in_document_content;
            if (!qwx_parse_value(parser, quote, 1, &value)) {
                parser->in_document_attribute_value =
                    saved_document_attribute_value;
                qwx_release(parser, name, strlen(name) + 1u);
                return 0;
            }
            parser->in_document_attribute_value =
                saved_document_attribute_value;
        }
        if (!qwx_apply_declared_attribute_type(parser, node, name, &value)) {
            qwx_release(parser, name, strlen(name) + 1u);
            qwx_release(parser, value, value ? strlen(value) + 1u : 0u);
            return 0;
        }
        if (!qwx_append_node_attribute(parser, node, name, value)) {
            qwx_release(parser, name, strlen(name) + 1u);
            qwx_release(parser, value, strlen(value) + 1u);
            return 0;
        }
    }
    if (!qwx_apply_default_attributes(parser, node)) return 0;
    if (!self_closing) {
        parser->current = node;
        ++parser->depth;
    }
    return 1;
}

static int qwx_parse_end_element(QwXmlParser *parser)
{
    char *tag = NULL;
    QwXmlNode *current = parser->current;
    ++parser->position;
    ++parser->position;
    if (!current || !qwx_parse_name(parser, &tag)) {
        free(tag);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML closing tag has no matching start tag");
    }
    qwx_skip_space(parser);
    if (parser->position >= parser->size ||
        parser->input[parser->position] != '>' ||
        strcmp(tag, current->qualified_tag) != 0) {
        free(tag);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML closing tag does not match its start tag");
    }
    free(tag);
    ++parser->position;
    parser->current = current->parent;
    if (parser->current && parser->current->is_document)
        parser->current = NULL;
    --parser->depth;
    return 1;
}

static int qwx_parse_cdata(QwXmlParser *parser)
{
    size_t start;
    size_t end;
    size_t raw_size;
    int raw_whitespace_only = 1;
    QwXmlBuffer text = {0};
    parser->position += 9u;
    start = parser->position;
    while (parser->position + 2u < parser->size &&
           !qwx_starts(parser, "]]>")) ++parser->position;
    if (parser->position + 2u >= parser->size) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "CDATA section is not terminated");
    }
    end = parser->position;
    raw_size = end - start;
    {
        size_t i;
        for (i = start; i < end; ++i) {
            uint8_t c = parser->input[i];
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
                raw_whitespace_only = 0;
                break;
            }
        }
    }
    if (raw_size > QW_XML_MAX_ENTITY_BYTES - parser->text_bytes) {
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML decoded text limit exceeded");
    }
    while (start < end) {
        if (parser->input[start] == '\r') {
            if (!qwx_buffer_append(parser, &text, "\n", 1u)) {
                qwx_release(parser, text.data, text.capacity);
                return 0;
            }
            ++start;
            if (start < end && parser->input[start] == '\n') ++start;
            continue;
        }
        size_t next = start;
        uint32_t cp;
        if (!qwx_decode_utf8(parser->input, end, &next, &cp) ||
            !qwx_xml_character(cp) ||
            !qwx_buffer_append(parser, &text,
                (const char *)parser->input + start, next - start)) {
            qwx_release(parser, text.data, text.capacity);
            return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                            "CDATA contains invalid UTF-8");
        }
        start = next;
    }
    if (!text.data) {
        text.data = (char *)qwx_allocate(parser, 1u);
        if (!text.data) return 0;
        text.data[0] = '\0';
        text.capacity = 1u;
    }
    if (text.capacity != text.size + 1u) {
        char *exact = (char *)qwx_reallocate(parser, text.data,
                                             text.capacity, text.size + 1u);
        if (!exact) {
            qwx_release(parser, text.data, text.capacity);
            return 0;
        }
        text.data = exact;
        text.capacity = text.size + 1u;
    }
    parser->text_bytes += raw_size;
    parser->position += 3u;
    return qwx_add_text(parser, text.data, raw_whitespace_only, 1);
}

QW_DATA_LOCAL int qwx_parse_markup(QwXmlParser *parser)
{
    if (qwx_starts(parser, "<!--")) return qwx_parse_comment(parser, 1);
    if (qwx_starts(parser, "<![CDATA[")) return qwx_parse_cdata(parser);
    if (qwx_starts(parser, "<?"))
        return qwx_parse_processing_instruction(parser, 1);
    if (qwx_starts(parser, "<!DOCTYPE")) {
        if (parser->current || parser->document_element_count ||
            parser->document_type_seen) {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML document type declaration is misplaced or duplicated");
        }
        parser->document_type_seen = 1;
        return qwx_skip_doctype(parser);
    }
    if (qwx_starts(parser, "</")) return qwx_parse_end_element(parser);
    if (qwx_starts(parser, "<!")) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "Unsupported XML declaration inside document content");
    }
    return qwx_parse_start_element(parser);
}









QW_DATA_LOCAL int qwx_encoding_name_valid(const char *name);
QW_DATA_LOCAL int qwx_xml_version_number_valid(const char *version);
QW_DATA_LOCAL int qwx_read_xml_pseudo_attribute(QwXmlParser *parser,
                                         char *name, size_t name_capacity,
                                         char *value, size_t value_capacity);




QW_DATA_LOCAL
