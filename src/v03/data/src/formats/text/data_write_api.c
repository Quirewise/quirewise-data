/* Public data writer entry points.
 *
 * The serializers live in the format modules behind QwDataWriterDescriptor;
 * this unit maps the shared status values and owns the buffer release helper.
 */

#include "quirewise/data/internal/data.h"

#include "../../core/writer_registry.h"

#include <stdlib.h>

static QwDataStatus data_write_status(int status)
{
    switch (status) {
    case QW_STATUS_OK: return QWDATA_OK;
    case QW_STATUS_ERR_INVALID_ARGUMENT: return QWDATA_ERR_INVALID_ARGUMENT;
    case QW_STATUS_ERR_OUT_OF_MEMORY: return QWDATA_ERR_OUT_OF_MEMORY;
    case QW_STATUS_ERR_RESOURCE_LIMIT: return QWDATA_ERR_RESOURCE_LIMIT;
    case QW_STATUS_ERR_UNSUPPORTED: return QWDATA_ERR_UNSUPPORTED;
    default: return QWDATA_ERR_FORMAT;
    }
}

QwDataStatus qwdata_write_document(const QwDataDocument *document,
                                    QwOutputFormat output_format,
                                    const QwLegacyConvertOptions *options,
                                    uint8_t **out_data, size_t *out_size,
                                    QwConvertReport *report)
{
    if (!document || !out_data || !out_size)
        return QWDATA_ERR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0u;
    return data_write_status(qwdata_generic_write_data_document_to_format(
        document, output_format, options, out_data, out_size, report));
}

void qwdata_buffer_free(void *buffer)
{
    free(buffer);
}
