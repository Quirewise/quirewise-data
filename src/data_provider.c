#include <stdio.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/data/data.h"

#include "data_reader.h"

/* --------------------------------------------------------------- formats --- */

static const char *const qw_data_formats[] = {
    "json", "jsonl", "yaml", "toml", "vcf", "xml", "opml", "ipynb"};

static const QwExtension qw_data_extensions[] = {
    {".json", "json"},   {".jsonl", "jsonl"}, {".ndjson", "jsonl"},
    {".yaml", "yaml"},   {".yml", "yaml"},    {".toml", "toml"},
    {".vcf", "vcf"},     {".vcard", "vcf"},   {".xml", "xml"},
    {".opml", "opml"},   {".ipynb", "ipynb"}};

static const char *const qw_data_targets[] = {
    "json", "jsonl", "yaml", "toml"};

/*
 * No magic rules: JSON/YAML/XML prefixes are shared with markup and ebook
 * formats (Markdown front matter, FB2, OPML), and a broad magic match would
 * steal those inputs from their dedicated providers. The file extension or an
 * explicit --format hint selects the data provider.
 */

/* ---------------------------------------------------------------- helpers --- */

static const char *qw_data_basename(const char *path) {
    const char *slash;
    const char *backslash;
    const char *base;
    if (path == NULL) {
        return "data";
    }
    slash = strrchr(path, '/');
    backslash = strrchr(path, '\\');
    base = path;
    if (slash != NULL && slash + 1 > base) {
        base = slash + 1;
    }
    if (backslash != NULL && backslash + 1 > base) {
        base = backslash + 1;
    }
    return base[0] != '\0' ? base : "data";
}

static int qw_data_is_format(const char *format) {
    size_t i;
    if (format == NULL) {
        return 0;
    }
    for (i = 0; i < sizeof(qw_data_formats) / sizeof(qw_data_formats[0]);
         i++) {
        if (strcmp(qw_data_formats[i], format) == 0) {
            return 1;
        }
    }
    return 0;
}

static int qw_data_is_target(const char *target) {
    size_t i;
    if (target == NULL) {
        return 0;
    }
    for (i = 0; i < sizeof(qw_data_targets) / sizeof(qw_data_targets[0]);
         i++) {
        if (strcmp(qw_data_targets[i], target) == 0) {
            return 1;
        }
    }
    return 0;
}

static int qw_data_status_to_core(int reader_status, QwReport *report,
                                  const char *code) {
    QwStatus status;
    switch (reader_status) {
    case QWDATA_READER_ERR_INVALID_ARGUMENT:
        status = QW_STATUS_ERR_INVALID_ARGUMENT;
        break;
    case QWDATA_READER_ERR_OUT_OF_MEMORY:
        status = QW_STATUS_ERR_OUT_OF_MEMORY;
        break;
    case QWDATA_READER_ERR_FORMAT:
        status = QW_STATUS_ERR_FORMAT;
        break;
    case QWDATA_READER_ERR_UNSUPPORTED:
        status = QW_STATUS_ERR_UNSUPPORTED;
        break;
    case QWDATA_READER_ERR_RESOURCE_LIMIT:
        status = QW_STATUS_ERR_RESOURCE_LIMIT;
        break;
    case QWDATA_READER_ERR_TYPE:
        status = QW_STATUS_ERR_FORMAT;
        break;
    default:
        status = QW_STATUS_ERR_INTERNAL;
        break;
    }
    if (report != NULL) {
        qw_report_add_error(report, status, code,
                            "the data codec rejected the input");
    }
    return status;
}

/* ------------------------------------------------------------------ read --- */

static int qw_data_read(const QwProvider *provider, QwSource *source,
                        const QwReadOptions *options,
                        QwDocumentBuilder *builder, QwReport *report) {
    QwBuffer raw;
    QwLimits limits;
    QwError error;
    QwArena *arena;
    QwSection *section;
    QwBlock *block;
    QwRun *run;
    QwMetadata *metadata;
    char *text;
    const char *format;
    const char *path;
    int status;

    (void)provider;
    if (options != NULL && options->has_page_range) {
        if (report != NULL) {
            qw_report_add_error(report, QW_STATUS_ERR_UNSUPPORTED,
                                "data/page_range_unsupported",
                                "structured data has no pages; a page range does not apply");
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    format = options != NULL && options->format_hint != NULL
                 ? options->format_hint
                 : "json";
    path = options != NULL ? options->source_path : NULL;

    qw_limits_init(&limits);
    if (options != NULL) {
        limits = options->limits;
    }
    qw_limits_apply_defaults(&limits);
    qw_buffer_init(&raw);
    qw_error_clear(&error);
    status = qw_source_read_all(source, &raw, &limits, &error);
    if (status != QW_STATUS_OK) {
        if (report != NULL) {
            qw_report_set_error(report, &error);
        }
        qw_buffer_free(&raw);
        return status;
    }
    status = qwdata_reader_validate(raw.data, raw.size, format);
    if (status != QWDATA_READER_OK) {
        qw_buffer_free(&raw);
        return qw_data_status_to_core(status, report, "data/parse_failed");
    }

    status = qw_document_builder_set_source(builder, format, raw.size, path);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&raw);
        return status;
    }
    status = qw_document_builder_enable_view(builder, QW_VIEW_FLOW);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&raw);
        return status;
    }
    arena = qw_document_builder_arena(builder);
    metadata = qw_document_builder_metadata(builder);
    if (metadata != NULL) {
        metadata->title = qw_arena_strdup(arena, qw_data_basename(path));
    }
    section = qw_builder_add_flow_section(builder);
    if (section == NULL) {
        qw_buffer_free(&raw);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    block = qw_flow_section_add_block(section, QW_BLOCK_CODE);
    if (block == NULL) {
        qw_buffer_free(&raw);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    block->language = qw_arena_strdup(arena, format);
    block->confidence = 0.95;
    block->has_confidence = 1;
    text = (char *)qw_arena_alloc(arena, raw.size + 1u, 1);
    if (text == NULL || block->language == NULL) {
        qw_buffer_free(&raw);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memcpy(text, raw.data, raw.size);
    text[raw.size] = '\0';
    run = qw_block_add_run(block);
    if (run == NULL) {
        qw_buffer_free(&raw);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    run->text = text;
    run->confidence = 0.95;
    run->has_confidence = 1;

    (void)qw_document_builder_add_warning(
        builder, "data/textual_projection",
        "structured data is projected as a typed code block", NULL);
    if (report != NULL) {
        QwMetrics *metrics = qw_report_metrics(report);
        metrics->bytes_read = raw.size;
        metrics->blocks = 1u;
        metrics->runs = 1u;
    }
    qw_buffer_free(&raw);
    return QW_STATUS_OK;
}

/* ----------------------------------------------------------------- write --- */

static const QwBlock *qw_data_find_block(const QwDocument *document) {
    const QwFlowView *flow = qw_document_flow(document);
    size_t section_index;
    size_t block_index;
    if (flow == NULL) {
        return NULL;
    }
    for (section_index = 0; section_index < flow->section_count;
         section_index++) {
        const QwSection *section = &flow->sections[section_index];
        for (block_index = 0; block_index < section->block_count;
             block_index++) {
            const QwBlock *block = &section->blocks[block_index];
            if (block->kind == QW_BLOCK_CODE && block->language != NULL &&
                qw_data_is_format(block->language) && block->run_count > 0u &&
                block->runs[0].text != NULL) {
                return block;
            }
        }
    }
    return NULL;
}

static int qw_data_write_as(const QwDocument *document,
                            const QwWriteOptions *options, QwSink *sink,
                            QwReport *report, const char *target) {
    const QwBlock *block;
    uint8_t *encoded = NULL;
    size_t encoded_size = 0u;
    int status;

    if (document == NULL || sink == NULL || target == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (options != NULL && options->profile != NULL) {
        if (report != NULL) {
            qw_report_add_error(report, QW_STATUS_ERR_UNSUPPORTED,
                                "data/profile_unsupported",
                                "data targets do not support writer profiles");
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (!qw_data_is_target(target)) {
        if (report != NULL) {
            qw_report_add_error(report, QW_STATUS_ERR_UNSUPPORTED,
                                "data/unsupported_target",
                                "the data provider cannot write this target");
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    block = qw_data_find_block(document);
    if (block == NULL) {
        if (report != NULL) {
            qw_report_add_error(report, QW_STATUS_ERR_UNSUPPORTED,
                                "data/no_data_block",
                                "the Flow view has no typed data code block");
        }
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    status = qwdata_reader_convert(block->runs[0].text,
                                   strlen(block->runs[0].text),
                                   block->language, target, &encoded,
                                   &encoded_size);
    if (status != QWDATA_READER_OK) {
        return qw_data_status_to_core(status, report, "data/convert_failed");
    }
    status = qw_sink_write_all(sink, encoded, encoded_size);
    qwdata_reader_free_buffer(encoded);
    if (status == QW_STATUS_OK && report != NULL) {
        qw_report_metrics(report)->bytes_written = encoded_size;
    }
    return status;
}

#define QW_DATA_WRITE_PROVIDER(name, target_id, target_text)                   \
    static const char *const qw_data_##name##_formats[] = {target_text};      \
    static const char *const qw_data_##name##_targets[] = {target_text};      \
    static int qw_data_write_##name(const QwProvider *provider,               \
                                    const QwDocument *document,               \
                                    const QwWriteOptions *options,            \
                                    QwSink *sink, QwReport *report) {         \
        (void)provider;                                                       \
        return qw_data_write_as(document, options, sink, report, target_text);\
    }                                                                         \
    static const QwProvider qw_data_##name##_provider = {                     \
        "data-" target_id, "1", qw_data_##name##_formats, 1, NULL, 0,         \
        {0, QW_TIER_T3, QW_QUALITY_C, 0, NULL},                               \
        {qw_data_##name##_targets, 1, QW_VIEW_MASK(QW_VIEW_FLOW),             \
         QW_VIEW_MASK(QW_VIEW_FLOW), QW_FEATURE_TEXT, QW_TIER_T2,             \
         QW_QUALITY_B, qw_data_write_##name},                                 \
        {0, 0, 0, 0, 0, 0, 0},                                                \
        {"corpus/quirewise-data/data@1.0", NULL, 0, "reports/quirewise-data/data.json"}, NULL, 0};

QW_DATA_WRITE_PROVIDER(json, "json", "json")
QW_DATA_WRITE_PROVIDER(jsonl, "jsonl", "jsonl")
QW_DATA_WRITE_PROVIDER(yaml, "yaml", "yaml")
QW_DATA_WRITE_PROVIDER(toml, "toml", "toml")

/* -------------------------------------------------------------- provider --- */

static const QwProvider qw_data_provider_descriptor = {
    "data",
    "1",
    qw_data_formats,
    sizeof(qw_data_formats) / sizeof(qw_data_formats[0]),
    qw_data_extensions,
    sizeof(qw_data_extensions) / sizeof(qw_data_extensions[0]),
    {QW_VIEW_MASK(QW_VIEW_FLOW), QW_TIER_T2, QW_QUALITY_B, 0, qw_data_read},
    {NULL, 0, QW_VIEW_MASK(QW_VIEW_FLOW), QW_VIEW_MASK(QW_VIEW_FLOW), 0,
     QW_TIER_T3, QW_QUALITY_C, NULL},
    {0, 0, 0, 0, 0, 0, 0},
    {"corpus/quirewise-data/data@1.0", NULL, 0, "reports/quirewise-data/data.json"},
    NULL,
    0};

static const QwProvider *const qw_data_write_providers[] = {
    &qw_data_json_provider, &qw_data_jsonl_provider, &qw_data_yaml_provider,
    &qw_data_toml_provider};

const QwProvider *quirewise_data_provider(void) {
    return &qw_data_provider_descriptor;
}

QwStatus quirewise_data_register(QwError *error) {
    size_t i;
    int status = qw_registry_register(&qw_data_provider_descriptor, error);
    if (status != QW_STATUS_OK) {
        return status;
    }
    for (i = 0; i < sizeof(qw_data_write_providers) /
                        sizeof(qw_data_write_providers[0]);
         i++) {
        status = qw_registry_register(qw_data_write_providers[i], error);
        if (status != QW_STATUS_OK) {
            return status;
        }
    }
    return QW_STATUS_OK;
}




