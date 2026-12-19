#ifndef TOML_SCALARS_PRIVATE_H
#define TOML_SCALARS_PRIVATE_H

/* Shared TOML parser state plus the scalar-validation contracts used by the
 * parser's value reading. Package-internal, not installed API. */

#include <stddef.h>
#include <stdint.h>

#include "../../core/data_document.h"

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_DATA_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_DATA_LOCAL
#endif

#define QW_TOML_MAX_INPUT ((size_t)256u * 1024u * 1024u)
#define QW_TOML_MAX_OUTPUT QWDATA_DOCUMENT_MAX_MEMORY
#define QW_TOML_MAX_PATH QWDATA_DOCUMENT_MAX_DEPTH

typedef struct QwTomlBuffer {
    char *data;
    size_t size;
    size_t capacity;
} QwTomlBuffer;

typedef struct QwTomlKeyPath {
    char *keys[QW_TOML_MAX_PATH];
    size_t sizes[QW_TOML_MAX_PATH];
    size_t allocations[QW_TOML_MAX_PATH];
    size_t count;
} QwTomlKeyPath;

typedef struct QwTomlSeenTable {
    char *text;
    size_t size;
} QwTomlSeenTable;

typedef struct QwTomlParser {
    const uint8_t *input;
    size_t size;
    size_t position;
    QwDataDocument *document;
    QwDataValue *current_table;
    size_t current_depth;
    QwTomlSeenTable *seen_tables;
    size_t seen_count;
    size_t seen_capacity;
    int error;
} QwTomlParser;

typedef struct QwTomlOutput {
    char *data;
    size_t size;
    size_t capacity;
    size_t limit;
    int error;
} QwTomlOutput;

QW_DATA_LOCAL int toml_hex_value(char ch);
QW_DATA_LOCAL int toml_digits(const char *text, size_t start, size_t count, unsigned *out);
QW_DATA_LOCAL int toml_json_number_valid(const char *text, size_t size);
QW_DATA_LOCAL int toml_normalize_number(QwTomlParser *parser, const char *text, size_t size, char *output, size_t capacity, size_t *out_size);
QW_DATA_LOCAL int toml_number_underscores_valid(const char *text, size_t size, unsigned base);
QW_DATA_LOCAL int toml_temporal_valid(const char *text, size_t size);
QW_DATA_LOCAL int toml_time_tail_valid(const char *text, size_t size, size_t start);

#endif /* TOML_SCALARS_PRIVATE_H */
