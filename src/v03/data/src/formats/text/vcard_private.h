#ifndef VCARD_PRIVATE_H
#define VCARD_PRIVATE_H

/* Shared vCard parser/writer state and the cross-unit contracts. These are
 * package-internal, not installed API. */

#include <stddef.h>
#include <stdint.h>

#include "../../core/data_document.h"

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_DATA_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_DATA_LOCAL
#endif

#define QW_VCARD_MAX_INPUT ((size_t)256u * 1024u * 1024u)
#define QW_VCARD_MAX_OUTPUT QWDATA_DOCUMENT_MAX_MEMORY
#define QW_VCARD_MAX_LINE ((size_t)16u * 1024u * 1024u)

#define QW_VCARD_ROOT_KEY "$vcard"
#define QW_VCARD_VERSION_KEY "$version"
#define QW_VCARD_PROPERTIES_KEY "$properties"
#define QW_VCARD_GROUP_KEY "$group"
#define QW_VCARD_NAME_KEY "$name"
#define QW_VCARD_PARAMS_KEY "$params"
#define QW_VCARD_VALUE_KEY "$value"

typedef struct QwVCardBuffer {
    char *data;
    size_t size;
    size_t capacity;
} QwVCardBuffer;

typedef struct QwVCardOutput {
    char *data;
    size_t size;
    size_t capacity;
    int error;
} QwVCardOutput;

typedef struct QwVCardParser {
    const uint8_t *input;
    size_t size;
    QwDataDocument *document;
    QwDataValue *cards;
    QwDataValue current_card;
    QwDataValue *current_properties;
    int in_card;
    int expect_version;
    int version_21;
    int has_fn;
    int error;
} QwVCardParser;

typedef struct QwVCardLineHeader {
    size_t group_start;
    size_t group_size;
    size_t name_start;
    size_t name_size;
    size_t params_start;
    size_t header_size;
    size_t value_start;
    size_t param_count;
} QwVCardLineHeader;

QW_DATA_LOCAL int vcard_array_append(QwVCardParser *parser, QwDataValue *array, QwDataValue *value);
QW_DATA_LOCAL int vcard_ascii_equal(const char *left, size_t left_size, const char *right);
QW_DATA_LOCAL int vcard_ascii_token(const char *text, size_t size);
QW_DATA_LOCAL int vcard_buffer_append(QwVCardBuffer *buffer, const char *text, size_t size);
QW_DATA_LOCAL void vcard_buffer_dispose(QwVCardBuffer *buffer);
QW_DATA_LOCAL int vcard_content_valid(const char *text, size_t size);
QW_DATA_LOCAL const QwDataValue *vcard_find_member(const QwDataValue *object, const char *key, size_t key_size);
QW_DATA_LOCAL int vcard_new_value(QwVCardParser *parser, QwDataValue *value, QwDataValueKind kind, size_t depth);
QW_DATA_LOCAL int vcard_parameter_valid(const char *text, size_t size);
QW_DATA_LOCAL int vcard_parameter_valid_21(const char *text, size_t size);
QW_DATA_LOCAL int vcard_parse_header(const char *line, size_t size, QwVCardLineHeader *header, int allow_legacy_parameters);
QW_DATA_LOCAL int vcard_set_string(QwVCardParser *parser, QwDataValue *value, const char *text, size_t size, size_t depth);
QW_DATA_LOCAL int vcard_output_append(QwVCardOutput *output, const char *text, size_t size);
QW_DATA_LOCAL const QwDataValue *vcard_schema_field(const QwDataValue *object, const char *key);
QW_DATA_LOCAL int vcard_string_field(const QwDataValue *object, const char *key, const QwDataValue **out_value);
QW_DATA_LOCAL int vcard_write_document(const QwDataDocument *document, QwOutputFormat output_format, const QwLegacyConvertOptions *options, uint8_t **out_data, size_t *out_size, QwConvertReport *report);
QW_DATA_LOCAL int vcard_write_folded_line(QwVCardOutput *output, const char *line, size_t size);
QW_DATA_LOCAL int vcard_write_property(QwVCardOutput *output, const QwDataValue *property, int version_21, int *has_fn);
QW_DATA_LOCAL int vcard_append_utf8_codepoint(QwVCardBuffer *buffer, uint32_t codepoint);
QW_DATA_LOCAL int vcard_decode_legacy_value(const char *text, size_t size, int charset, QwVCardBuffer *decoded);
QW_DATA_LOCAL int vcard_header_has_quoted_printable( const char *line, const QwVCardLineHeader *header);
QW_DATA_LOCAL int vcard_header_legacy_charset(const char *line, const QwVCardLineHeader *header);
QW_DATA_LOCAL int vcard_legacy_charset_parameter(const char *text, size_t size);
QW_DATA_LOCAL int vcard_qp_soft_break(const QwVCardParser *parser, const QwVCardBuffer *line);

enum {
    VCARD_CHARSET_NONE,
    VCARD_CHARSET_ISO_8859_1,
    VCARD_CHARSET_WINDOWS_1252
};

#endif /* VCARD_PRIVATE_H */
