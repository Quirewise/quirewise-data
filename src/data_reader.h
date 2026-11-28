#ifndef QUIREWISE_DATA_DATA_READER_H
#define QUIREWISE_DATA_DATA_READER_H

#include <stddef.h>
#include <stdint.h>

/* Mirrors of the QwDataStatus values used by the internal reader. */
#define QWDATA_READER_OK 0
#define QWDATA_READER_ERR_INVALID_ARGUMENT (-1)
#define QWDATA_READER_ERR_OUT_OF_MEMORY (-2)
#define QWDATA_READER_ERR_FORMAT (-3)
#define QWDATA_READER_ERR_UNSUPPORTED (-4)
#define QWDATA_READER_ERR_RESOURCE_LIMIT (-5)
#define QWDATA_READER_ERR_TYPE (-6)

/* Validates `data` as `format`; returns an internal status. */
int qwdata_reader_validate(const void *data, size_t size, const char *format);

/* Parses `source` and writes it as `target`. The result is malloc-owned and
 * released with qwdata_reader_free_buffer(). */
int qwdata_reader_convert(const void *data, size_t size, const char *source,
                          const char *target, uint8_t **out,
                          size_t *out_size);
void qwdata_reader_free_buffer(void *buffer);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_DATA_READER_H */




