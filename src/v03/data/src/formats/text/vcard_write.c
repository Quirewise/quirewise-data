/* vCard serialisation: property output, 75-octet line folding and the
 * document-to-vCard mapping used by the writer. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vcard_private.h"

QW_DATA_LOCAL int vcard_output_append(QwVCardOutput *output,
                               const char *text, size_t size)
{
    size_t needed;
    size_t capacity;
    char *grown;
    if (output->size > QW_VCARD_MAX_OUTPUT ||
        size > QW_VCARD_MAX_OUTPUT - output->size ||
        size > SIZE_MAX - output->size - 1u) {
        output->error = QW_STATUS_ERR_RESOURCE_LIMIT;
        return 0;
    }
    needed = output->size + size + 1u;
    if (needed > output->capacity) {
        capacity = output->capacity ? output->capacity : 256u;
        while (capacity < needed) {
            if (capacity > (QW_VCARD_MAX_OUTPUT + 1u) / 2u) {
                capacity = QW_VCARD_MAX_OUTPUT + 1u;
                break;
            }
            capacity *= 2u;
        }
        if (capacity < needed) {
            output->error = QW_STATUS_ERR_RESOURCE_LIMIT;
            return 0;
        }
        grown = (char *)realloc(output->data, capacity);
        if (!grown) { output->error = QW_STATUS_ERR_OUT_OF_MEMORY; return 0; }
        output->data = grown;
        output->capacity = capacity;
    }
    if (size) memcpy(output->data + output->size, text, size);
    output->size += size;
    output->data[output->size] = '\0';
    return 1;
}

QW_DATA_LOCAL int vcard_write_folded_line(QwVCardOutput *output,
                                   const char *line, size_t size)
{
    size_t position = 0u;
    size_t width = 0u;
    if (!size || !vcard_content_valid(line, size)) {
        output->error = QW_STATUS_ERR_FORMAT;
        return 0;
    }
    while (position < size) {
        size_t budget = width ? 74u : 75u;
        size_t count = size - position;
        if (count > budget) count = budget;
        while (count && position + count < size &&
               (((unsigned char)line[position + count] & 0xc0u) == 0x80u)) --count;
        if (!count) { output->error = QW_STATUS_ERR_FORMAT; return 0; }
        if (width && !vcard_output_append(output, " ", 1u)) return 0;
        if (!vcard_output_append(output, line + position, count)) return 0;
        position += count;
        width = position < size ? 1u : 0u;
        if (position < size && !vcard_output_append(output, "\r\n", 2u)) return 0;
    }
    return vcard_output_append(output, "\r\n", 2u);
}

QW_DATA_LOCAL const QwDataValue *vcard_schema_field(const QwDataValue *object,
                                             const char *key)
{
    return vcard_find_member(object, key, strlen(key));
}

QW_DATA_LOCAL int vcard_string_field(const QwDataValue *object, const char *key,
                              const QwDataValue **out_value)
{
    const QwDataValue *value = vcard_schema_field(object, key);
    if (!value || value->kind != QWDATA_VALUE_STRING ||
        !value->value.text.data ||
        !vcard_content_valid(value->value.text.data, value->value.text.size)) return 0;
    *out_value = value;
    return 1;
}

QW_DATA_LOCAL int vcard_write_property(QwVCardOutput *output,
                                const QwDataValue *property,
                                int version_21,
                                int *has_fn)
{
    const QwDataValue *group;
    const QwDataValue *name;
    const QwDataValue *parameters;
    const QwDataValue *value;
    QwVCardBuffer line;
    size_t i;
    memset(&line, 0, sizeof(line));
    if (!property || property->kind != QWDATA_VALUE_OBJECT ||
        property->value.object.count != 4u ||
        !vcard_string_field(property, QW_VCARD_GROUP_KEY, &group) ||
        !vcard_string_field(property, QW_VCARD_NAME_KEY, &name) ||
        !vcard_string_field(property, QW_VCARD_VALUE_KEY, &value) ||
        !vcard_ascii_token(name->value.text.data, name->value.text.size) ||
        vcard_ascii_equal(name->value.text.data, name->value.text.size, "BEGIN") ||
        vcard_ascii_equal(name->value.text.data, name->value.text.size, "END") ||
        vcard_ascii_equal(name->value.text.data, name->value.text.size, "VERSION") ||
        (group->value.text.size &&
         !vcard_ascii_token(group->value.text.data, group->value.text.size))) {
        output->error = QW_STATUS_ERR_UNSUPPORTED;
        return 0;
    }
    parameters = vcard_schema_field(property, QW_VCARD_PARAMS_KEY);
    if (!parameters || parameters->kind != QWDATA_VALUE_ARRAY) {
        output->error = QW_STATUS_ERR_UNSUPPORTED;
        return 0;
    }
    if (group->value.text.size &&
        (!vcard_buffer_append(&line, group->value.text.data, group->value.text.size) ||
         !vcard_buffer_append(&line, ".", 1u))) goto out_of_memory;
    if (!vcard_buffer_append(&line, name->value.text.data, name->value.text.size))
        goto out_of_memory;
    for (i = 0u; i < parameters->value.array.count; ++i) {
        const QwDataValue *parameter = &parameters->value.array.items[i];
        if (parameter->kind != QWDATA_VALUE_STRING ||
            !(version_21
                ? vcard_parameter_valid_21(parameter->value.text.data,
                                           parameter->value.text.size)
                : vcard_parameter_valid(parameter->value.text.data,
                                        parameter->value.text.size))) {
            output->error = QW_STATUS_ERR_UNSUPPORTED;
            goto failure;
        }
        if (!vcard_buffer_append(&line, ";", 1u) ||
            !vcard_buffer_append(&line, parameter->value.text.data,
                                 parameter->value.text.size)) goto out_of_memory;
    }
    if (!vcard_buffer_append(&line, ":", 1u) ||
        !vcard_buffer_append(&line, value->value.text.data,
                             value->value.text.size)) goto out_of_memory;
    if (!vcard_write_folded_line(output, line.data, line.size)) goto failure;
    if (vcard_ascii_equal(name->value.text.data, name->value.text.size, "FN"))
        *has_fn = 1;
    vcard_buffer_dispose(&line);
    return 1;
out_of_memory:
    output->error = QW_STATUS_ERR_OUT_OF_MEMORY;
failure:
    vcard_buffer_dispose(&line);
    return 0;
}

QW_DATA_LOCAL int vcard_write_document(const QwDataDocument *document,
                                QwOutputFormat output_format,
                                const QwLegacyConvertOptions *options,
                                uint8_t **out_data, size_t *out_size,
                                QwConvertReport *report)
{
    const QwDataValue *cards;
    QwVCardOutput output;
    size_t card_index;
    int rc = QW_STATUS_ERR_UNSUPPORTED;
    (void)options;
    if (!document || !out_data || !out_size || output_format != QW_FORMAT_VCF)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0u;
    if (document->root.kind != QWDATA_VALUE_OBJECT ||
        document->root.value.object.count != 1u) return QW_STATUS_ERR_UNSUPPORTED;
    cards = vcard_schema_field(&document->root, QW_VCARD_ROOT_KEY);
    if (!cards || cards->kind != QWDATA_VALUE_ARRAY || !cards->value.array.count) return QW_STATUS_ERR_UNSUPPORTED;
    memset(&output, 0, sizeof(output));
    for (card_index = 0u; card_index < cards->value.array.count; ++card_index) {
        const QwDataValue *card = &cards->value.array.items[card_index];
        const QwDataValue *version;
        const QwDataValue *properties;
        size_t property_index;
        int has_fn = 0;
        int version_21;
        if (!card || card->kind != QWDATA_VALUE_OBJECT ||
            card->value.object.count != 2u ||
            !vcard_string_field(card, QW_VCARD_VERSION_KEY, &version) ||
            (!vcard_ascii_equal(version->value.text.data,
                                version->value.text.size, "2.1") &&
             !vcard_ascii_equal(version->value.text.data,
                                version->value.text.size, "3.0") &&
             !vcard_ascii_equal(version->value.text.data,
                                version->value.text.size, "4.0"))) {
            output.error = QW_STATUS_ERR_UNSUPPORTED;
            goto cleanup;
        }
        version_21 = vcard_ascii_equal(version->value.text.data,
                                       version->value.text.size, "2.1");
        properties = vcard_schema_field(card, QW_VCARD_PROPERTIES_KEY);
        if (!properties || properties->kind != QWDATA_VALUE_ARRAY) {
            output.error = QW_STATUS_ERR_UNSUPPORTED;
            goto cleanup;
        }
        if (!vcard_write_folded_line(&output, "BEGIN:VCARD", 11u)) goto cleanup;
        {
            QwVCardBuffer version_line;
            memset(&version_line, 0, sizeof(version_line));
            if (!vcard_buffer_append(&version_line, "VERSION:", 8u) ||
                !vcard_buffer_append(&version_line, version->value.text.data,
                                     version->value.text.size) ||
                !vcard_write_folded_line(&output, version_line.data,
                                         version_line.size)) {
                vcard_buffer_dispose(&version_line);
                goto cleanup;
            }
            vcard_buffer_dispose(&version_line);
        }
        for (property_index = 0u; property_index < properties->value.array.count;
             ++property_index) {
            if (!vcard_write_property(&output,
                    &properties->value.array.items[property_index],
                    version_21, &has_fn)) goto cleanup;
        }
        if (!has_fn || !vcard_write_folded_line(&output, "END:VCARD", 9u)) {
            output.error = QW_STATUS_ERR_UNSUPPORTED;
            goto cleanup;
        }
    }
    *out_data = (uint8_t *)output.data;
    *out_size = output.size;
    if (report) {
        report->format = document->input_format;
        report->output_format = output_format;
        report->output_size = output.size;
        (void)snprintf(report->note, sizeof(report->note),
            "vCard 2.1/3.0/4.0 records preserve ordered properties and parameter values");
    }
    return QW_STATUS_OK;
cleanup:
    rc = output.error ? output.error : QW_STATUS_ERR_UNSUPPORTED;
    free(output.data);
    return rc;
}
