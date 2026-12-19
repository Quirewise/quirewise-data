/* YAML serialisation: block/inline emission, scalar quoting and the
 * document-to-YAML mapping used by the writer. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "yaml_private.h"

#ifndef QUIREWISE_DATA_STANDALONE_DATA_PARSER
QW_DATA_LOCAL int yaml_buffer_append(QwYamlBuffer *buffer, const char *text, size_t size)
{
    size_t needed;
    size_t capacity;
    char *grown;
    if (size > buffer->limit - buffer->size ||
        buffer->size > SIZE_MAX - size - 1u) {
        buffer->error = QW_STATUS_ERR_RESOURCE_LIMIT;
        return 0;
    }
    needed = buffer->size + size + 1u;
    if (needed > buffer->capacity) {
        capacity = buffer->capacity ? buffer->capacity : 256u;
        while (capacity < needed) {
            if (capacity > buffer->limit / 2u) { capacity = buffer->limit + 1u; break; }
            capacity *= 2u;
        }
        if (capacity < needed || capacity <= buffer->capacity) {
            buffer->error = QW_STATUS_ERR_RESOURCE_LIMIT;
            return 0;
        }
        grown = (char *)realloc(buffer->data, capacity);
        if (!grown) { buffer->error = QW_STATUS_ERR_OUT_OF_MEMORY; return 0; }
        buffer->data = grown;
        buffer->capacity = capacity;
    }
    if (size) memcpy(buffer->data + buffer->size, text, size);
    buffer->size += size;
    buffer->data[buffer->size] = '\0';
    return 1;
}

QW_DATA_LOCAL int yaml_buffer_indent(QwYamlBuffer *buffer, size_t indent)
{
    static const char spaces[] = "                                                                ";
    while (indent >= sizeof(spaces) - 1u) {
        if (!yaml_buffer_append(buffer, spaces, sizeof(spaces) - 1u)) return 0;
        indent -= sizeof(spaces) - 1u;
    }
    return !indent || yaml_buffer_append(buffer, spaces, indent);
}

QW_DATA_LOCAL int yaml_write_string(QwYamlBuffer *buffer, const char *text, size_t size)
{
    size_t i;
    if (!yaml_buffer_append(buffer, "\"", 1u)) return 0;
    for (i = 0u; i < size; ++i) {
        unsigned char ch = (unsigned char)text[i];
        const char *escape = NULL;
        size_t escape_size = 0u;
        char unicode_escape[6];
        static const char hex[] = "0123456789abcdef";
        if (ch == '"') { escape = "\\\""; escape_size = 2u; }
        else if (ch == '\\') { escape = "\\\\"; escape_size = 2u; }
        else if (ch == '\b') { escape = "\\b"; escape_size = 2u; }
        else if (ch == '\f') { escape = "\\f"; escape_size = 2u; }
        else if (ch == '\n') { escape = "\\n"; escape_size = 2u; }
        else if (ch == '\r') { escape = "\\r"; escape_size = 2u; }
        else if (ch == '\t') { escape = "\\t"; escape_size = 2u; }
        if (escape) {
            if (!yaml_buffer_append(buffer, escape, escape_size)) return 0;
        } else if (ch < 0x20u) {
            unicode_escape[0] = '\\'; unicode_escape[1] = 'u';
            unicode_escape[2] = '0'; unicode_escape[3] = '0';
            unicode_escape[4] = hex[ch >> 4]; unicode_escape[5] = hex[ch & 0x0fu];
            if (!yaml_buffer_append(buffer, unicode_escape, sizeof(unicode_escape)))
                return 0;
        } else if (!yaml_buffer_append(buffer, text + i, 1u)) {
            return 0;
        }
    }
    return yaml_buffer_append(buffer, "\"", 1u);
}

QW_DATA_LOCAL int yaml_write_scalar(QwYamlBuffer *buffer, const QwDataValue *value)
{
    switch (value->kind) {
    case QWDATA_VALUE_NULL:
        return yaml_buffer_append(buffer, "null", 4u);
    case QWDATA_VALUE_BOOLEAN:
        return value->value.boolean
            ? yaml_buffer_append(buffer, "true", 4u)
            : yaml_buffer_append(buffer, "false", 5u);
    case QWDATA_VALUE_NUMBER:
        return yaml_buffer_append(buffer, value->value.text.data,
                                  value->value.text.size);
    case QWDATA_VALUE_STRING:
    case QWDATA_VALUE_TEMPORAL:
        return yaml_write_string(buffer, value->value.text.data,
                                 value->value.text.size);
    default:
        return 0;
    }
}

QW_DATA_LOCAL int yaml_is_empty_collection(const QwDataValue *value)
{
    return (value->kind == QWDATA_VALUE_ARRAY && !value->value.array.count) ||
           (value->kind == QWDATA_VALUE_OBJECT && !value->value.object.count);
}

QW_DATA_LOCAL int yaml_write_inline_collection(QwYamlBuffer *buffer,
                                        const QwDataValue *value)
{
    return value->kind == QWDATA_VALUE_ARRAY
        ? yaml_buffer_append(buffer, "[]", 2u)
        : yaml_buffer_append(buffer, "{}", 2u);
}

QW_DATA_LOCAL int yaml_write_block(QwYamlBuffer *buffer, const QwDataValue *value,
                            size_t indent, size_t depth)
{
    size_t i;
    if (!value || depth > QWDATA_DOCUMENT_MAX_DEPTH) return 0;
    if (value->kind != QWDATA_VALUE_ARRAY &&
        value->kind != QWDATA_VALUE_OBJECT) {
        return yaml_buffer_indent(buffer, indent) &&
               yaml_write_scalar(buffer, value) &&
               yaml_buffer_append(buffer, "\n", 1u);
    }
    if (yaml_is_empty_collection(value)) {
        return yaml_buffer_indent(buffer, indent) &&
               yaml_write_inline_collection(buffer, value) &&
               yaml_buffer_append(buffer, "\n", 1u);
    }
    if (value->kind == QWDATA_VALUE_ARRAY) {
        for (i = 0u; i < value->value.array.count; ++i) {
            const QwDataValue *item = &value->value.array.items[i];
            if (!yaml_buffer_indent(buffer, indent) ||
                !yaml_buffer_append(buffer, "-", 1u)) return 0;
            if (item->kind == QWDATA_VALUE_ARRAY ||
                item->kind == QWDATA_VALUE_OBJECT) {
                if (yaml_is_empty_collection(item)) {
                    if (!yaml_buffer_append(buffer, " ", 1u) ||
                        !yaml_write_inline_collection(buffer, item) ||
                        !yaml_buffer_append(buffer, "\n", 1u)) return 0;
                } else if (!yaml_buffer_append(buffer, "\n", 1u) ||
                           !yaml_write_block(buffer, item, indent + 2u,
                                             depth + 1u)) return 0;
            } else if (!yaml_buffer_append(buffer, " ", 1u) ||
                       !yaml_write_scalar(buffer, item) ||
                       !yaml_buffer_append(buffer, "\n", 1u)) return 0;
        }
        return 1;
    }
    for (i = 0u; i < value->value.object.count; ++i) {
        const QwDataMember *member = &value->value.object.items[i];
        const QwDataValue *member_value = &member->value;
        if (!yaml_buffer_indent(buffer, indent) ||
            !yaml_write_string(buffer, member->key, member->key_size) ||
            !yaml_buffer_append(buffer, ":", 1u)) return 0;
        if (member_value->kind == QWDATA_VALUE_ARRAY ||
            member_value->kind == QWDATA_VALUE_OBJECT) {
            if (yaml_is_empty_collection(member_value)) {
                if (!yaml_buffer_append(buffer, " ", 1u) ||
                    !yaml_write_inline_collection(buffer, member_value) ||
                    !yaml_buffer_append(buffer, "\n", 1u)) return 0;
            } else if (!yaml_buffer_append(buffer, "\n", 1u) ||
                       !yaml_write_block(buffer, member_value, indent + 2u,
                                         depth + 1u)) return 0;
        } else if (!yaml_buffer_append(buffer, " ", 1u) ||
                   !yaml_write_scalar(buffer, member_value) ||
                   !yaml_buffer_append(buffer, "\n", 1u)) return 0;
    }
    return 1;
}

QW_DATA_LOCAL int yaml_data_write_document(const QwDataDocument *document,
                                    QwOutputFormat output_format,
                                    const QwLegacyConvertOptions *options,
                                    uint8_t **out_data, size_t *out_size,
                                    QwConvertReport *report)
{
    QwYamlBuffer buffer;
    (void)options;
    if (!document || !out_data || !out_size || output_format != QW_FORMAT_YAML)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0u;
    memset(&buffer, 0, sizeof(buffer));
    buffer.limit = QW_YAML_MAX_OUTPUT;
    if (!yaml_write_block(&buffer, &document->root, 0u, 0u)) {
        int rc = buffer.error ? buffer.error : QW_STATUS_ERR_OUT_OF_MEMORY;
        free(buffer.data);
        return rc;
    }
    *out_data = (uint8_t *)buffer.data;
    *out_size = buffer.size;
    if (report) {
        report->format = document->input_format;
        report->output_format = output_format;
        report->output_size = buffer.size;
        (void)snprintf(report->note, sizeof(report->note),
                       "YAML 1.2 block document written with quoted string scalars");
    }
    return QW_STATUS_OK;
}
#endif
