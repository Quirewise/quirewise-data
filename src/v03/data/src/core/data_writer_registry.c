/* Data writer dispatch.
 *
 * The data format modules own the serializers; this unit keeps the ordered
 * writer table, maps an output format to its writer and exposes the internal
 * entry point the document composition layer calls.
 */

#include "writer_registry.h"

#include <stddef.h>
#include <stdio.h>

static const QwDataWriterDescriptor *const qwdata_writer_table[] = {
    &qwdata_json_writer,
    &qwdata_jsonl_writer,
    &qwdata_yaml_writer,
    &qwdata_toml_writer,
    &qwdata_xml_writer,
    &qwdata_vcard_writer
};

#define QWDATA_WRITER_COUNT \
    (sizeof(qwdata_writer_table) / sizeof(qwdata_writer_table[0]))

const QwDataWriterDescriptor *qwdata_writer_find(QwOutputFormat output_format)
{
    size_t index;

    for (index = 0u; index < QWDATA_WRITER_COUNT; ++index) {
        if (qwdata_writer_table[index]->output_format == output_format)
            return qwdata_writer_table[index];
    }
    return NULL;
}

int qwdata_writer_registry_validate(char *error, size_t error_capacity)
{
    size_t outer;

    if (error && error_capacity) error[0] = '\0';
    for (outer = 0u; outer < QWDATA_WRITER_COUNT; ++outer) {
        const QwDataWriterDescriptor *writer = qwdata_writer_table[outer];
        size_t inner;

        if (!writer->name || !writer->name[0]) {
            if (error && error_capacity)
                snprintf(error, error_capacity, "data writer %zu has no name",
                         outer);
            return 0;
        }
        if (!writer->write_document) {
            if (error && error_capacity)
                snprintf(error, error_capacity,
                         "%s has no write function", writer->name);
            return 0;
        }
        if (!writer->max_output_bytes) {
            if (error && error_capacity)
                snprintf(error, error_capacity,
                         "%s has no output limit", writer->name);
            return 0;
        }
        for (inner = outer + 1u; inner < QWDATA_WRITER_COUNT; ++inner) {
            if (qwdata_writer_table[inner]->output_format ==
                writer->output_format) {
                if (error && error_capacity)
                    snprintf(error, error_capacity, "%s is registered twice",
                             writer->name);
                return 0;
            }
        }
    }
    return 1;
}

int qwdata_generic_write_data_document_to_format(const QwDataDocument *document,
                                     QwOutputFormat output_format,
                                     const QwLegacyConvertOptions *options,
                                     uint8_t **out_data, size_t *out_size,
                                     QwConvertReport *report)
{
    const QwDataWriterDescriptor *writer;

    if (!document || !out_data || !out_size)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0u;
    writer = qwdata_writer_find(output_format);
    if (!writer || !writer->write_document)
        return QW_STATUS_ERR_UNSUPPORTED;
    return writer->write_document(document, output_format, options, out_data,
                                  out_size, report);
}
