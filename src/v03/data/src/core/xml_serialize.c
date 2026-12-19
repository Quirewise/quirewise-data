/* XML serialisation and release: escaping, node/entity teardown and the
 * public generic serialiser. */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xml_parser_private.h"

QW_DATA_LOCAL void qwx_drop_nodes(QwXmlNode *node)
{
    while (node) {
        QwXmlNode *next = node->next;
        size_t i;
        qwx_drop_nodes(node->first_child);
        free(node->tag);
        free(node->qualified_tag);
        free(node->namespace_uri);
        free(node->text);
        free(node->processing_instruction_target);
        for (i = 0u; i < node->attribute_count; ++i) {
            free(node->attributes[i].name);
            free(node->attributes[i].value);
            free(node->attributes[i].local_name);
            free(node->attributes[i].namespace_uri);
        }
        free(node->attributes);
        free(node);
        node = next;
    }
}

QW_DATA_LOCAL void qwx_drop_entities(QwXmlParser *parser)
{
    size_t i;
    for (i = 0u; i < parser->entity_count; ++i) {
        qwx_release(parser, parser->entities[i].name,
                    strlen(parser->entities[i].name) + 1u);
        qwx_release(parser, parser->entities[i].value,
                    parser->entities[i].value_size + 1u);
        qwx_release(parser, parser->entities[i].public_id,
            parser->entities[i].public_id
                ? strlen(parser->entities[i].public_id) + 1u : 0u);
        qwx_release(parser, parser->entities[i].system_id,
            parser->entities[i].system_id
                ? strlen(parser->entities[i].system_id) + 1u : 0u);
        qwx_release(parser, parser->entities[i].base_uri,
            parser->entities[i].base_uri
                ? strlen(parser->entities[i].base_uri) + 1u : 0u);
        qwx_release(parser, parser->entities[i].notation_name,
            parser->entities[i].notation_name
                ? strlen(parser->entities[i].notation_name) + 1u : 0u);
    }
    qwx_release(parser, parser->entities,
                parser->entity_capacity * sizeof(*parser->entities));
    parser->entities = NULL;
    parser->entity_count = 0u;
    parser->entity_capacity = 0u;
    for (i = 0u; i < parser->attribute_decl_count; ++i) {
        QwXmlAttributeDecl *decl = &parser->attribute_decls[i];
        qwx_release(parser, decl->element_name,
                    strlen(decl->element_name) + 1u);
        qwx_release(parser, decl->name, strlen(decl->name) + 1u);
        qwx_release(parser, decl->default_value,
            decl->default_value ? strlen(decl->default_value) + 1u : 0u);
        qwx_release(parser, decl->enumeration,
            decl->enumeration ? strlen(decl->enumeration) + 1u : 0u);
    }
    qwx_release(parser, parser->attribute_decls,
        parser->attribute_decl_capacity * sizeof(*parser->attribute_decls));
    parser->attribute_decls = NULL;
    parser->attribute_decl_count = 0u;
    parser->attribute_decl_capacity = 0u;
    for (i = 0u; i < parser->element_decl_count; ++i) {
        qwx_release(parser, parser->element_decls[i].name,
            strlen(parser->element_decls[i].name) + 1u);
        qwx_release(parser, parser->element_decls[i].content_model,
            strlen(parser->element_decls[i].content_model) + 1u);
    }
    qwx_release(parser, parser->element_decls,
        parser->element_decl_capacity * sizeof(*parser->element_decls));
    parser->element_decls = NULL;
    parser->element_decl_count = 0u;
    parser->element_decl_capacity = 0u;
    for (i = 0u; i < parser->notation_decl_count; ++i)
        qwx_release(parser, parser->notation_decls[i].name,
            strlen(parser->notation_decls[i].name) + 1u);
    qwx_release(parser, parser->notation_decls,
        parser->notation_decl_capacity * sizeof(*parser->notation_decls));
    parser->notation_decls = NULL;
    parser->notation_decl_count = 0u;
    parser->notation_decl_capacity = 0u;
}

static int qwx_validate_serialized_chars(QwXmlParser *parser,
                                        const char *text, size_t size)
{
    size_t position = 0u;
    while (position < size) {
        uint32_t cp;
        if (!qwx_decode_utf8((const uint8_t *)text, size, &position, &cp) ||
            !qwx_xml_character(cp))
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML serialization contains invalid UTF-8 or a forbidden character");
    }
    return 1;
}

static int qwx_validate_serialized_name(QwXmlParser *parser,
                                       const char *name)
{
    size_t size;
    if (!name || !(size = strlen(name)) ||
        !qwx_entity_name_valid((const uint8_t *)name, size) ||
        !qwx_qname_parts(name, NULL, NULL))
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML serialization contains an invalid namespace name");
    return 1;
}

static int qwx_serialize_append(QwXmlParser *parser, QwXmlBuffer *buffer,
                               const char *data, size_t size)
{
    parser->position = buffer->size;
    return qwx_buffer_append(parser, buffer, data, size);
}

static int qwx_serialize_escaped(QwXmlParser *parser, QwXmlBuffer *buffer,
                                 const char *text, size_t size, int attribute)
{
    size_t i;
    if (!qwx_validate_serialized_chars(parser, text, size)) return 0;
    for (i = 0u; i < size; ++i) {
        const char *escaped = NULL;
        size_t escaped_size = 0u;
        switch ((uint8_t)text[i]) {
        case '&': escaped = "&amp;"; escaped_size = 5u; break;
        case '<': escaped = "&lt;"; escaped_size = 4u; break;
        case '>': escaped = "&gt;"; escaped_size = 4u; break;
        case '"':
            if (attribute) { escaped = "&quot;"; escaped_size = 6u; }
            break;
        case '\'':
            if (attribute) { escaped = "&apos;"; escaped_size = 6u; }
            break;
        case '\r': escaped = "&#xD;"; escaped_size = 5u; break;
        case '\n':
            if (attribute) { escaped = "&#xA;"; escaped_size = 5u; }
            break;
        case '\t':
            if (attribute) { escaped = "&#x9;"; escaped_size = 5u; }
            break;
        default: break;
        }
        if (escaped) {
            if (!qwx_serialize_append(parser, buffer, escaped, escaped_size))
                return 0;
        } else if (!qwx_serialize_append(parser, buffer, text + i, 1u)) {
            return 0;
        }
    }
    return 1;
}

int qwdata_generic_xml_serialize(const QwXmlNode *node, uint8_t **out_data,
                     size_t *out_size, QwXmlError *error)
{
    QwXmlError local_error;
    QwXmlParser writer;
    QwXmlBuffer output;
    const QwXmlNode *open_elements[QW_XML_MAX_DEPTH];
    const QwXmlNode *scope;
    const QwXmlNode *current;
    size_t open_count = 0u;
    int done = 0;

    if (!error) error = &local_error;
    memset(error, 0, sizeof(*error));
    memset(&writer, 0, sizeof(writer));
    memset(&output, 0, sizeof(output));
    writer.error = error;
    if (out_data) *out_data = NULL;
    if (out_size) *out_size = 0u;
    if (!node || !out_data || !out_size) {
        qwx_fail(&writer, QW_XML_ERROR_ARGUMENT,
                 "XML serialization requires a node and output buffers");
        return 0;
    }

    if (node->is_document) {
        const QwXmlNode *child;
        size_t root_count = 0u;
        for (child = node->first_child; child; child = child->next) {
            if (child->kind == QW_XML_NODE_DOCUMENT) {
                qwx_fail(&writer, QW_XML_ERROR_FORMAT,
                         "XML document contains a nested document node");
                return 0;
            }
            if (child->kind == QW_XML_NODE_ELEMENT) {
                ++root_count;
            } else if (child->kind == QW_XML_NODE_TEXT && child->text) {
                const unsigned char *text = (const unsigned char *)child->text;
                while (*text == ' ' || *text == '\t' ||
                       *text == '\r' || *text == '\n') ++text;
                if (*text) {
                    qwx_fail(&writer, QW_XML_ERROR_FORMAT,
                             "XML document has text outside its root element");
                    return 0;
                }
            } else if (child->kind == QW_XML_NODE_COMMENT && child->text) {
                continue;
            } else if (child->kind == QW_XML_NODE_PROCESSING_INSTRUCTION &&
                       child->processing_instruction_target && child->text) {
                continue;
            } else {
                qwx_fail(&writer, QW_XML_ERROR_FORMAT,
                         "XML document contains an invalid top-level node");
                return 0;
            }
        }
        if (root_count != 1u) {
            qwx_fail(&writer, QW_XML_ERROR_FORMAT,
                     "XML document must contain exactly one root element");
            return 0;
        }
    }

    scope = node;
    current = node->is_document ? node->first_child : node;
    while (current && !done) {
        if (current->kind == QW_XML_NODE_DOCUMENT) {
            qwx_fail(&writer, QW_XML_ERROR_FORMAT,
                     "Unexpected document node inside an XML subtree");
            goto failure;
        }
        if (current->kind == QW_XML_NODE_ELEMENT) {
            size_t i;
            const char *name = current->qualified_tag;
            if (!qwx_validate_serialized_name(&writer, name) ||
                !qwx_serialize_append(&writer, &output, "<", 1u) ||
                !qwx_serialize_append(&writer, &output, name,
                                      strlen(name))) {
                if (error->code == QW_XML_ERROR_NONE)
                    qwx_fail(&writer, QW_XML_ERROR_FORMAT,
                             "XML element has no qualified name");
                goto failure;
            }
            for (i = 0u; i < current->attribute_count; ++i) {
                const QwXmlAttribute *attribute = &current->attributes[i];
                size_t j;
                if (!qwx_validate_serialized_name(&writer, attribute->name) ||
                    !attribute->value) {
                    qwx_fail(&writer, QW_XML_ERROR_FORMAT,
                             "XML attribute is incomplete or has an invalid name");
                    goto failure;
                }
                for (j = 0u; j < i; ++j) {
                    if (strcmp(current->attributes[j].name,
                               attribute->name) == 0) {
                        qwx_fail(&writer, QW_XML_ERROR_FORMAT,
                                 "XML serialization contains a duplicate attribute");
                        goto failure;
                    }
                }
                if (!qwx_serialize_append(&writer, &output, " ", 1u) ||
                    !qwx_serialize_append(&writer, &output, attribute->name,
                                          strlen(attribute->name)) ||
                    !qwx_serialize_append(&writer, &output, "=\"", 2u) ||
                    !qwx_serialize_escaped(&writer, &output, attribute->value,
                                           strlen(attribute->value), 1) ||
                    !qwx_serialize_append(&writer, &output, "\"", 1u))
                    goto failure;
            }
            if (current->first_child) {
                if (open_count >= QW_XML_MAX_DEPTH) {
                    qwx_fail(&writer, QW_XML_ERROR_RESOURCE_LIMIT,
                             "XML serialization depth limit exceeded");
                    goto failure;
                }
                if (!qwx_serialize_append(&writer, &output, ">", 1u))
                    goto failure;
                open_elements[open_count++] = current;
                current = current->first_child;
                continue;
            }
            if (!qwx_serialize_append(&writer, &output, "/>", 2u))
                goto failure;
        } else if (current->kind == QW_XML_NODE_TEXT && current->text) {
            if (!qwx_serialize_escaped(&writer, &output, current->text,
                                       strlen(current->text), 0)) goto failure;
        } else if (current->kind == QW_XML_NODE_COMMENT && current->text) {
            size_t comment_size = strlen(current->text);
            if (!qwx_validate_serialized_chars(&writer, current->text,
                                               comment_size) ||
                strstr(current->text, "--") ||
                (comment_size && current->text[comment_size - 1u] == '-')) {
                qwx_fail(&writer, QW_XML_ERROR_FORMAT,
                         "XML comment content cannot contain '--' or end in '-'");
                goto failure;
            }
            if (!qwx_serialize_append(&writer, &output, "<!--", 4u) ||
                !qwx_serialize_append(&writer, &output, current->text,
                                      strlen(current->text)) ||
                !qwx_serialize_append(&writer, &output, "-->", 3u))
                goto failure;
        } else if (current->kind == QW_XML_NODE_PROCESSING_INSTRUCTION &&
                   current->processing_instruction_target && current->text) {
            size_t data_size = strlen(current->text);
            if (!qwx_entity_name_valid(
                    (const uint8_t *)current->processing_instruction_target,
                    strlen(current->processing_instruction_target)) ||
                qwx_ascii_case_equal(current->processing_instruction_target,
                                     "xml") ||
                !qwx_validate_serialized_chars(&writer, current->text,
                                               data_size) ||
                strstr(current->text, "?>")) {
                qwx_fail(&writer, QW_XML_ERROR_FORMAT,
                         "XML processing instruction target or data is invalid");
                goto failure;
            }
            if (!qwx_serialize_append(&writer, &output, "<?", 2u) ||
                !qwx_serialize_append(&writer, &output,
                    current->processing_instruction_target,
                    strlen(current->processing_instruction_target)) ||
                (data_size &&
                 (!qwx_serialize_append(&writer, &output, " ", 1u) ||
                  !qwx_serialize_append(&writer, &output, current->text,
                                        data_size))) ||
                !qwx_serialize_append(&writer, &output, "?>", 2u))
                goto failure;
        } else {
            qwx_fail(&writer, QW_XML_ERROR_FORMAT,
                     "XML node is neither an element, text, nor document");
            goto failure;
        }

        if (current == scope) {
            done = 1;
            break;
        }
        for (;;) {
            if (current->next) {
                current = current->next;
                break;
            }
            current = current->parent;
            if (!current) {
                qwx_fail(&writer, QW_XML_ERROR_FORMAT,
                         "XML node has an incomplete parent chain");
                goto failure;
            }
            if (current->is_document) {
                current = NULL;
                done = 1;
                break;
            }
            if (!open_count || open_elements[open_count - 1u] != current) {
                qwx_fail(&writer, QW_XML_ERROR_FORMAT,
                         "XML element nesting is inconsistent");
                goto failure;
            }
            --open_count;
            if (!qwx_serialize_append(&writer, &output, "</", 2u) ||
                !qwx_serialize_append(&writer, &output,
                                      current->qualified_tag,
                                      strlen(current->qualified_tag)) ||
                !qwx_serialize_append(&writer, &output, ">", 1u))
                goto failure;
            if (current == scope) {
                done = 1;
                break;
            }
        }
    }

    if (!qwx_buffer_reserve(&writer, &output, output.size + 1u))
        goto failure;
    output.data[output.size] = '\0';
    *out_data = (uint8_t *)output.data;
    *out_size = output.size;
    return 1;

failure:
    qwx_release(&writer, output.data, output.capacity);
    return 0;
}
