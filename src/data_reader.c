/*
 * The only translation unit that includes the restored v0.3 data headers.
 */

#include <string.h>

#include "quirewise/data/internal/data.h"

#include "data_reader.h"

static int qwdata_reader_format(const char *format) {
    if (format == NULL) {
        return QWDATA_FORMAT_INVALID;
    }
    if (strcmp(format, "json") == 0) {
        return QWDATA_FORMAT_JSON;
    }
    if (strcmp(format, "jsonl") == 0) {
        return QWDATA_FORMAT_JSONL;
    }
    if (strcmp(format, "yaml") == 0 || strcmp(format, "yml") == 0) {
        return QWDATA_FORMAT_YAML;
    }
    if (strcmp(format, "toml") == 0) {
        return QWDATA_FORMAT_TOML;
    }
    if (strcmp(format, "vcf") == 0 || strcmp(format, "vcard") == 0) {
        return QWDATA_FORMAT_VCARD;
    }
    if (strcmp(format, "xml") == 0) {
        return QWDATA_FORMAT_XML;
    }
    if (strcmp(format, "opml") == 0) {
        return QWDATA_FORMAT_OPML;
    }
    if (strcmp(format, "ipynb") == 0) {
        return QWDATA_FORMAT_IPYNB;
    }
    return QWDATA_FORMAT_INVALID;
}

static int qwdata_reader_output_format(const char *target) {
    if (target == NULL) {
        return 0;
    }
    if (strcmp(target, "json") == 0) {
        return QW_FORMAT_JSON;
    }
    if (strcmp(target, "jsonl") == 0) {
        return QW_FORMAT_JSONL;
    }
    if (strcmp(target, "yaml") == 0) {
        return QW_FORMAT_YAML;
    }
    if (strcmp(target, "toml") == 0) {
        return QW_FORMAT_TOML;
    }
    if (strcmp(target, "vcf") == 0) {
        return QW_FORMAT_VCF;
    }
    if (strcmp(target, "xml") == 0) {
        return QW_FORMAT_XML;
    }
    return 0;
}

int qwdata_reader_validate(const void *data, size_t size, const char *format) {
    QwDataDocument *document = NULL;
    QwDataStatus status;
    int input_format;

    if (data == NULL || size == 0 || format == NULL) {
        return QWDATA_READER_ERR_INVALID_ARGUMENT;
    }
    input_format = qwdata_reader_format(format);
    if (input_format == QWDATA_FORMAT_INVALID) {
        return QWDATA_READER_ERR_UNSUPPORTED;
    }
    status = qwdata_parse((QwDataFormat)input_format, data, size, &document);
    if (status != QWDATA_OK) {
        return (int)status;
    }
    qwdata_document_free(document);
    return QWDATA_READER_OK;
}

int qwdata_reader_convert(const void *data, size_t size, const char *source,
                          const char *target, uint8_t **out,
                          size_t *out_size) {
    QwDataDocument *document = NULL;
    QwDataStatus status;
    int input_format;
    int output_format;

    if (data == NULL || size == 0 || source == NULL || target == NULL ||
        out == NULL || out_size == NULL) {
        return QWDATA_READER_ERR_INVALID_ARGUMENT;
    }
    input_format = qwdata_reader_format(source);
    output_format = qwdata_reader_output_format(target);
    if (input_format == QWDATA_FORMAT_INVALID ||
        output_format == 0) {
        return QWDATA_READER_ERR_UNSUPPORTED;
    }
    status = qwdata_parse((QwDataFormat)input_format, data, size, &document);
    if (status != QWDATA_OK) {
        return (int)status;
    }
    *out = NULL;
    *out_size = 0u;
    status = qwdata_write_document(document, (QwOutputFormat)output_format,
                                    NULL, out, out_size, NULL);
    qwdata_document_free(document);
    return (int)status;
}

void qwdata_reader_free_buffer(void *buffer) {
    qwdata_buffer_free(buffer);
}


