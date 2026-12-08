#ifndef QUIREWISE_DATA_DATA_DOCUMENT_INTERNAL_H
#define QUIREWISE_DATA_DATA_DOCUMENT_INTERNAL_H

#include "quirewise/types/format.h"

#include <stddef.h>

#define QWDATA_DOCUMENT_MAX_DEPTH 256u
#define QWDATA_DOCUMENT_MAX_NODES 1000000u
#define QWDATA_DOCUMENT_MAX_MEMORY ((size_t)256u * 1024u * 1024u)

typedef enum QwDataValueKind {
    QWDATA_VALUE_NULL = 0,
    QWDATA_VALUE_BOOLEAN,
    QWDATA_VALUE_NUMBER,
    QWDATA_VALUE_STRING,
    QWDATA_VALUE_ARRAY,
    QWDATA_VALUE_OBJECT,
    /* TOML date/time scalars retain their lexical type in the shared tree. */
    QWDATA_VALUE_TEMPORAL
} QwDataValueKind;

typedef struct QwDataValue QwDataValue;
typedef struct QwDataMember QwDataMember;

struct QwDataValue {
    QwDataValueKind kind;
    union {
        int boolean;
        struct {
            char *data;
            size_t size;
        } text;
        struct {
            QwDataValue *items;
            size_t count;
            size_t capacity;
        } array;
        struct {
            QwDataMember *items;
            size_t count;
            size_t capacity;
        } object;
    } value;
};

struct QwDataMember {
    char *key;
    size_t key_size;
    QwDataValue value;
};

typedef struct QwDataDocument {
    QwInputFormat input_format;
    QwDataValue root;
    size_t node_count;
    size_t allocation_bytes;
} QwDataDocument;

void qwdata_document_init(QwDataDocument *document,
                           QwInputFormat input_format);
void qwdata_document_dispose(QwDataDocument *document);
int qwdata_document_validate(const QwDataDocument *document);
void qwdata_value_dispose(QwDataValue *value);

#endif
