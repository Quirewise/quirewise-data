#include <stdio.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/data/data.h"

static const char qw_test_json[] = "{\"a\":1,\"b\":[true,\"x\"]}\n";

static int fail(const char *message) {
    fprintf(stderr, "data_test: %s\n", message);
    return 1;
}

static int contains(const QwBuffer *buffer, const char *needle) {
    if (buffer->data == NULL || buffer->size == 0u) {
        return 0;
    }
    return strstr((const char *)buffer->data, needle) != NULL;
}

int main(void) {
    QwError error;
    QwReadOptions read_options;
    QwWriteOptions write_options;
    QwSource source;
    QwSink sink;
    QwBuffer output;
    QwDocument *document = NULL;
    QwReport *report = NULL;
    const QwFlowView *flow;
    const QwBlock *block;
    int status;

    qw_error_clear(&error);
    status = quirewise_data_register(&error);
    if (status != QW_STATUS_OK) {
        return fail("registration failed");
    }

    qw_read_options_init(&read_options);
    read_options.format_hint = "json";
    read_options.source_path = "sample.json";
    status = qw_source_memory(qw_test_json, sizeof(qw_test_json) - 1u, &source);
    if (status != QW_STATUS_OK) {
        return fail("source_memory failed");
    }
    report = qw_report_create();
    if (report == NULL) {
        qw_source_close(&source);
        return fail("report allocation failed");
    }
    status = qw_read(&source, &read_options, &document, report);
    qw_source_close(&source);
    if (status != QW_STATUS_OK || document == NULL) {
        qw_report_destroy(report);
        return fail("read failed");
    }

    flow = qw_document_flow(document);
    if (flow == NULL || flow->section_count == 0u ||
        flow->sections[0].block_count == 0u) {
        qw_document_free(document);
        qw_report_destroy(report);
        return fail("the Flow view has no data block");
    }
    block = &flow->sections[0].blocks[0];
    if (block->kind != QW_BLOCK_CODE || block->language == NULL ||
        strcmp(block->language, "json") != 0 || block->run_count == 0u ||
        block->runs[0].text == NULL ||
        strstr(block->runs[0].text, "\"a\"") == NULL) {
        qw_document_free(document);
        qw_report_destroy(report);
        return fail("the data block does not preserve the JSON source");
    }

    qw_write_options_init(&write_options);
    qw_buffer_init(&output);
    status = qw_sink_memory(&output, &sink);
    if (status != QW_STATUS_OK) {
        qw_document_free(document);
        qw_report_destroy(report);
        return fail("sink_memory failed");
    }
    status = qw_write(document, "yaml", &write_options, &sink, report);
    qw_sink_close(&sink);
    (void)qw_buffer_terminate(&output);
    if (status != QW_STATUS_OK || !contains(&output, "\"a\":")) {
        qw_buffer_free(&output);
        qw_document_free(document);
        qw_report_destroy(report);
        return fail("JSON to YAML conversion failed");
    }
    qw_buffer_free(&output);

    qw_buffer_init(&output);
    status = qw_sink_memory(&output, &sink);
    if (status != QW_STATUS_OK) {
        qw_document_free(document);
        qw_report_destroy(report);
        return fail("sink_memory failed for JSON");
    }
    status = qw_write(document, "json", &write_options, &sink, report);
    qw_sink_close(&sink);
    (void)qw_buffer_terminate(&output);
    if (status != QW_STATUS_OK || !contains(&output, "\"a\"")) {
        qw_buffer_free(&output);
        qw_document_free(document);
        qw_report_destroy(report);
        return fail("JSON write failed");
    }
    qw_buffer_free(&output);

    qw_document_free(document);
    qw_report_destroy(report);
    puts("data_test: ok");
    return 0;
}
