#ifndef YAML_PRIVATE_H
#define YAML_PRIVATE_H

/* Shared YAML parser/writer state and the cross-unit contracts. These are
 * package-internal, not installed API. */

#include <stddef.h>
#include <stdint.h>

#include "../../core/data_document.h"

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_DATA_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_DATA_LOCAL
#endif

#define QW_YAML_MAX_INPUT ((size_t)256u * 1024u * 1024u)
#define QW_YAML_MAX_OUTPUT QWDATA_DOCUMENT_MAX_MEMORY

typedef struct QwYamlLine {
    const char *text;
    size_t size;
    size_t indent;
} QwYamlLine;

#define QW_YAML_MAX_ANCHORS 64u

typedef struct QwYamlAnchor {
    char *name;
    size_t name_size;
    QwDataValue value;
} QwYamlAnchor;

typedef struct QwYamlParser {
    const uint8_t *input;
    size_t input_size;
    QwYamlLine *lines;
    size_t line_count;
    size_t line_index;
    QwDataDocument *document;
    QwYamlAnchor anchors[QW_YAML_MAX_ANCHORS];
    size_t anchor_count;
    int error;
} QwYamlParser;

typedef struct QwYamlBuffer {
    char *data;
    size_t size;
    size_t capacity;
    size_t limit;
    int error;
} QwYamlBuffer;

QW_DATA_LOCAL void *yaml_allocate(QwYamlParser *parser, size_t size);
QW_DATA_LOCAL void yaml_release(QwYamlParser *parser, void *memory, size_t size);
QW_DATA_LOCAL int yaml_append_codepoint(char *output, size_t capacity, size_t *size, uint32_t codepoint);
QW_DATA_LOCAL char *yaml_decode_quoted(QwYamlParser *parser, const char *text, size_t size, size_t *out_size);
QW_DATA_LOCAL int yaml_hex_value(char ch);
QW_DATA_LOCAL int yaml_number_valid(const char *text, size_t size);
QW_DATA_LOCAL int yaml_parse_hex_escape(const char *text, size_t size, size_t *position, unsigned digits, uint32_t *out_value);
QW_DATA_LOCAL int yaml_text_equal(const char *text, size_t size, const char *word);
QW_DATA_LOCAL int yaml_buffer_append(QwYamlBuffer *buffer, const char *text, size_t size);
QW_DATA_LOCAL int yaml_buffer_indent(QwYamlBuffer *buffer, size_t indent);
QW_DATA_LOCAL int yaml_data_write_document(const QwDataDocument *document, QwOutputFormat output_format, const QwLegacyConvertOptions *options, uint8_t **out_data, size_t *out_size, QwConvertReport *report);
QW_DATA_LOCAL int yaml_is_empty_collection(const QwDataValue *value);
QW_DATA_LOCAL int yaml_write_block(QwYamlBuffer *buffer, const QwDataValue *value, size_t indent, size_t depth);
QW_DATA_LOCAL int yaml_write_inline_collection(QwYamlBuffer *buffer, const QwDataValue *value);
QW_DATA_LOCAL int yaml_write_scalar(QwYamlBuffer *buffer, const QwDataValue *value);
QW_DATA_LOCAL int yaml_write_string(QwYamlBuffer *buffer, const char *text, size_t size);

#endif /* YAML_PRIVATE_H */
