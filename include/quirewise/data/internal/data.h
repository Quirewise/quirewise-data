#ifndef QUIREWISE_DATA_DATA_H
#define QUIREWISE_DATA_DATA_H

#include "quirewise/types/format.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum QwDataStatus {
    QWDATA_OK = 0,
    QWDATA_ERR_INVALID_ARGUMENT = -1,
    QWDATA_ERR_OUT_OF_MEMORY = -2,
    QWDATA_ERR_FORMAT = -3,
    QWDATA_ERR_UNSUPPORTED = -4,
    QWDATA_ERR_RESOURCE_LIMIT = -5,
    QWDATA_ERR_TYPE = -6
} QwDataStatus;

typedef enum QwDataFormat {
    QWDATA_FORMAT_INVALID = -1,
    QWDATA_FORMAT_JSON = 0,
    QWDATA_FORMAT_JSONL,
    QWDATA_FORMAT_YAML,
    QWDATA_FORMAT_TOML,
    QWDATA_FORMAT_VCARD,
    QWDATA_FORMAT_XML,
    QWDATA_FORMAT_OPML,
    QWDATA_FORMAT_IPYNB
} QwDataFormat;

typedef enum QwDataKind {
    QWDATA_KIND_NULL = 0,
    QWDATA_KIND_BOOLEAN,
    QWDATA_KIND_NUMBER,
    QWDATA_KIND_STRING,
    QWDATA_KIND_ARRAY,
    QWDATA_KIND_OBJECT,
    QWDATA_KIND_TEMPORAL
} QwDataKind;

typedef struct QwDataDocument QwDataDocument;
typedef struct QwDataValue QwDataValue;

/* Input bytes are borrowed only for the duration of this call. */
QwDataStatus qwdata_parse(QwDataFormat format, const void *data, size_t size,
                           QwDataDocument **out_document);
/*! Release a document returned by qw_data_parse(); NULL is accepted. */
void qwdata_document_free(QwDataDocument *document);
/*! Return the format a document was parsed from. */
QwDataFormat qwdata_document_format(const QwDataDocument *document);
/*! Return the root value of a parsed document. */
const QwDataValue *qwdata_document_root(const QwDataDocument *document);

/*! Return the JSON-like kind of a value. */
QwDataKind qwdata_value_kind(const QwDataValue *value);
/*! Return the element count of an array or object; 0 for other kinds. */
size_t qwdata_value_count(const QwDataValue *value);
/*! Return the boolean value; other kinds yield QW_DATA_ERR_TYPE. */
QwDataStatus qwdata_value_boolean(const QwDataValue *value, int *out_boolean);
/* Number, string, and temporal text is borrowed until the document is freed. */
QwDataStatus qwdata_value_text(const QwDataValue *value,
                                const char **out_text,
                                size_t *out_size);
/*! Return the array element at index, or NULL. */
const QwDataValue *qwdata_array_at(const QwDataValue *value, size_t index);
/*! Return the object member value at index together with its key. */
const QwDataValue *qwdata_object_at(const QwDataValue *value, size_t index,
                                     const char **out_key,
                                     size_t *out_key_size);
/*! Return the object member named key, or NULL. */
const QwDataValue *qwdata_object_find(const QwDataValue *value,
                                       const char *key, size_t key_size);

/*
 * Write the parsed tree in another supported data format: JSON, JSON Lines,
 * YAML, TOML, vCard (QW_FORMAT_VCF) or XML. The result is malloc-owned and
 * must be released with qwdata_buffer_free(); it is never NUL-terminated.
 * Formats without a writer return QWDATA_ERR_UNSUPPORTED.
 */
QwDataStatus qwdata_write_document(const QwDataDocument *document,
                                    QwOutputFormat output_format,
                                    const QwLegacyConvertOptions *options,
                                    uint8_t **out_data, size_t *out_size,
                                    QwConvertReport *report);

/* Release a buffer returned by qw_data_write_document(). NULL is accepted. */
void qwdata_buffer_free(void *buffer);

#ifdef __cplusplus
}
#endif

#endif
