#include "xml_parser.h"
#include "quirewise/charset/charset.h"
#include "xml_parser_private.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

QW_DATA_LOCAL int qwx_fail(QwXmlParser *parser, QwXmlErrorCode code,
                    const char *message)
{
    if (parser && parser->error && parser->error->code == QW_XML_ERROR_NONE) {
        parser->error->code = code;
        parser->error->byte_offset = parser->position;
        (void)snprintf(parser->error->message,
                       sizeof(parser->error->message), "%s", message);
    }
    return 0;
}

QW_DATA_LOCAL void *qwx_allocate(QwXmlParser *parser, size_t size)
{
    void *memory;
    if (!size) size = 1u;
    if (size > QW_XML_MAX_ALLOC_BYTES - parser->allocated_bytes) {
        qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                 "XML parser allocation limit exceeded");
        return NULL;
    }
    memory = malloc(size);
    if (!memory) {
        qwx_fail(parser, QW_XML_ERROR_OUT_OF_MEMORY,
                 "Could not allocate XML parser memory");
        return NULL;
    }
    parser->allocated_bytes += size;
    return memory;
}

QW_DATA_LOCAL void *qwx_reallocate(QwXmlParser *parser, void *memory,
                            size_t old_size, size_t new_size)
{
    void *grown;
    size_t retained;
    if (old_size > parser->allocated_bytes) {
        qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                 "XML parser allocation accounting failed");
        return NULL;
    }
    retained = parser->allocated_bytes - old_size;
    if (new_size > QW_XML_MAX_ALLOC_BYTES - retained) {
        qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                 "XML parser allocation limit exceeded");
        return NULL;
    }
    grown = realloc(memory, new_size ? new_size : 1u);
    if (!grown) {
        qwx_fail(parser, QW_XML_ERROR_OUT_OF_MEMORY,
                 "Could not grow XML parser memory");
        return NULL;
    }
    parser->allocated_bytes = retained + (new_size ? new_size : 1u);
    return grown;
}

QW_DATA_LOCAL void qwx_release(QwXmlParser *parser, void *memory, size_t size)
{
    if (!memory) return;
    free(memory);
    if (size <= parser->allocated_bytes) parser->allocated_bytes -= size;
}

QW_DATA_LOCAL int qwx_buffer_reserve(QwXmlParser *parser, QwXmlBuffer *buffer,
                              size_t needed)
{
    size_t capacity;
    char *grown;
    if (needed <= buffer->capacity) return 1;
    capacity = buffer->capacity ? buffer->capacity : 64u;
    while (capacity < needed) {
        if (capacity > SIZE_MAX / 2u) {
            capacity = needed;
            break;
        }
        capacity *= 2u;
    }
    grown = (char *)qwx_reallocate(parser, buffer->data, buffer->capacity,
                                   capacity);
    if (!grown) return 0;
    buffer->data = grown;
    buffer->capacity = capacity;
    return 1;
}

QW_DATA_LOCAL int qwx_buffer_append(QwXmlParser *parser, QwXmlBuffer *buffer,
                             const char *data, size_t size)
{
    if (size > SIZE_MAX - buffer->size - 1u ||
        !qwx_buffer_reserve(parser, buffer, buffer->size + size + 1u)) {
        return 0;
    }
    if (size) memcpy(buffer->data + buffer->size, data, size);
    buffer->size += size;
    buffer->data[buffer->size] = '\0';
    return 1;
}

QW_DATA_LOCAL uint32_t qwx_input_origin(const QwXmlParser *parser, size_t position)
{
    if (parser->input_origin_ids && position < parser->size)
        return parser->input_origin_ids[position];
    return parser->input_origin_id;
}

QW_DATA_LOCAL uint32_t qwx_next_parameter_entity_origin(QwXmlParser *parser)
{
    if (parser->next_origin_id == UINT32_MAX) {
        qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                 "XML parameter-entity origin limit exceeded");
        return 0u;
    }
    return ++parser->next_origin_id;
}

QW_DATA_LOCAL int qwx_require_origin(QwXmlParser *parser, uint32_t origin,
                              size_t position, size_t size,
                              const char *message)
{
    size_t i;
    if (!parser->validate_dtd) return 1;
    for (i = 0u; i < size; ++i) {
        if (qwx_input_origin(parser, position + i) != origin)
            return qwx_fail(parser, QW_XML_ERROR_VALIDITY, message);
    }
    return 1;
}

static int qwx_origin_map_reserve(QwXmlParser *parser,
                                  QwXmlOriginMap *origins, size_t needed)
{
    size_t capacity;
    uint32_t *grown;
    if (needed <= origins->capacity) return 1;
    if (needed > SIZE_MAX / sizeof(*origins->ids))
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML DTD origin map is too large");
    capacity = origins->capacity ? origins->capacity : 64u;
    while (capacity < needed) {
        if (capacity > SIZE_MAX / 2u) {
            capacity = needed;
            break;
        }
        capacity *= 2u;
    }
    if (capacity > SIZE_MAX / sizeof(*origins->ids)) capacity = needed;
    grown = (uint32_t *)qwx_reallocate(parser, origins->ids,
        origins->capacity * sizeof(*origins->ids),
        capacity * sizeof(*origins->ids));
    if (!grown) return 0;
    origins->ids = grown;
    origins->capacity = capacity;
    return 1;
}

QW_DATA_LOCAL int qwx_dtd_fragment_append(QwXmlParser *parser, QwXmlBuffer *output,
                                  QwXmlOriginMap *origins,
                                  const char *data, size_t size,
                                  const uint32_t *source_origins,
                                  uint32_t source_origin)
{
    size_t i;
    if (!qwx_buffer_append(parser, output, data, size)) return 0;
    if (!origins) return 1;
    if (size > SIZE_MAX - origins->size ||
        !qwx_origin_map_reserve(parser, origins, origins->size + size))
        return 0;
    if (source_origins) {
        for (i = 0u; i < size; ++i)
            origins->ids[origins->size + i] = source_origins[i];
    } else {
        for (i = 0u; i < size; ++i)
            origins->ids[origins->size + i] = source_origin;
    }
    origins->size += size;
    return 1;
}

QW_DATA_LOCAL char *qwx_duplicate(QwXmlParser *parser, const char *data, size_t size)
{
    char *copy;
    if (size == SIZE_MAX) {
        qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                 "XML string is too large");
        return NULL;
    }
    copy = (char *)qwx_allocate(parser, size + 1u);
    if (!copy) return NULL;
    if (size) memcpy(copy, data, size);
    copy[size] = '\0';
    return copy;
}

QW_DATA_LOCAL int qwx_decode_utf8(const uint8_t *data, size_t size,
                           size_t *position, uint32_t *codepoint)
{
    uint8_t first;
    size_t needed;
    uint32_t value;
    uint32_t minimum;
    size_t i;
    if (!data || !position || !codepoint || *position >= size) return 0;
    first = data[(*position)++];
    if (first < 0x80u) {
        *codepoint = first;
        return 1;
    }
    if ((first & 0xe0u) == 0xc0u) {
        needed = 1u; value = first & 0x1fu; minimum = 0x80u;
    } else if ((first & 0xf0u) == 0xe0u) {
        needed = 2u; value = first & 0x0fu; minimum = 0x800u;
    } else if ((first & 0xf8u) == 0xf0u) {
        needed = 3u; value = first & 0x07u; minimum = 0x10000u;
    } else {
        return 0;
    }
    if (needed > size - *position) return 0;
    for (i = 0u; i < needed; ++i) {
        uint8_t next = data[(*position)++];
        if ((next & 0xc0u) != 0x80u) return 0;
        value = (value << 6) | (uint32_t)(next & 0x3fu);
    }
    if (value < minimum || value > 0x10ffffu ||
        (value >= 0xd800u && value <= 0xdfffu)) return 0;
    *codepoint = value;
    return 1;
}

QW_DATA_LOCAL int qwx_xml_character(uint32_t cp)
{
    return cp == 0x09u || cp == 0x0au || cp == 0x0du ||
           (cp >= 0x20u && cp <= 0xd7ffu) ||
           (cp >= 0xe000u && cp <= 0xfffdu) ||
           (cp >= 0x10000u && cp <= 0x10ffffu);
}

QW_DATA_LOCAL int qwx_name_start(uint32_t cp)
{
    return cp == ':' || cp == '_' || (cp >= 'A' && cp <= 'Z') ||
           (cp >= 'a' && cp <= 'z') ||
           (cp >= 0xc0u && cp <= 0xd6u) ||
           (cp >= 0xd8u && cp <= 0xf6u) ||
           (cp >= 0xf8u && cp <= 0x2ffu) ||
           (cp >= 0x370u && cp <= 0x37du) ||
           (cp >= 0x37fu && cp <= 0x1fffu) ||
           (cp >= 0x200cu && cp <= 0x200du) ||
           (cp >= 0x2070u && cp <= 0x218fu) ||
           (cp >= 0x2c00u && cp <= 0x2fefu) ||
           (cp >= 0x3001u && cp <= 0xd7ffu) ||
           (cp >= 0xf900u && cp <= 0xfdcfu) ||
           (cp >= 0xfdf0u && cp <= 0xfffdu) ||
           (cp >= 0x10000u && cp <= 0xeffffu);
}

QW_DATA_LOCAL int qwx_name_char(uint32_t cp)
{
    return qwx_name_start(cp) || cp == '-' || cp == '.' ||
           (cp >= '0' && cp <= '9') || cp == 0xb7u ||
           (cp >= 0x300u && cp <= 0x36fu) ||
           (cp >= 0x203fu && cp <= 0x2040u);
}

QW_DATA_LOCAL int qwx_append_codepoint(QwXmlParser *parser, QwXmlBuffer *buffer,
                                uint32_t cp)
{
    char bytes[4];
    size_t count;
    if (!qwx_xml_character(cp)) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML contains an invalid character reference");
    }
    if (cp < 0x80u) {
        bytes[0] = (char)cp; count = 1u;
    } else if (cp < 0x800u) {
        bytes[0] = (char)(0xc0u | (cp >> 6));
        bytes[1] = (char)(0x80u | (cp & 0x3fu)); count = 2u;
    } else if (cp < 0x10000u) {
        bytes[0] = (char)(0xe0u | (cp >> 12));
        bytes[1] = (char)(0x80u | ((cp >> 6) & 0x3fu));
        bytes[2] = (char)(0x80u | (cp & 0x3fu)); count = 3u;
    } else {
        bytes[0] = (char)(0xf0u | (cp >> 18));
        bytes[1] = (char)(0x80u | ((cp >> 12) & 0x3fu));
        bytes[2] = (char)(0x80u | ((cp >> 6) & 0x3fu));
        bytes[3] = (char)(0x80u | (cp & 0x3fu)); count = 4u;
    }
    return qwx_buffer_append(parser, buffer, bytes, count);
}

QW_DATA_LOCAL int qwx_named_entity(const char *name, size_t size, uint32_t *cp)
{
    if (size == 3u && memcmp(name, "amp", 3u) == 0) *cp = '&';
    else if (size == 2u && memcmp(name, "lt", 2u) == 0) *cp = '<';
    else if (size == 2u && memcmp(name, "gt", 2u) == 0) *cp = '>';
    else if (size == 4u && memcmp(name, "apos", 4u) == 0) *cp = '\'';
    else if (size == 4u && memcmp(name, "quot", 4u) == 0) *cp = '"';
    else return 0;
    return 1;
}

QW_DATA_LOCAL void qwx_skip_space(QwXmlParser *parser)
{
    while (parser->position < parser->size) {
        uint8_t c = parser->input[parser->position];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') break;
        ++parser->position;
    }
}

QW_DATA_LOCAL int qwx_starts(const QwXmlParser *parser, const char *text)
{
    size_t size = strlen(text);
    return size <= parser->size - parser->position &&
           memcmp(parser->input + parser->position, text, size) == 0;
}

QW_DATA_LOCAL int qwx_parse_processing_instruction(QwXmlParser *parser, int preserve);
QW_DATA_LOCAL int qwx_parse_dtd_subset(QwXmlParser *parser, int allow_closing_bracket);

int qwx_ascii_case_equal(const char *left, const char *right)
{
    size_t i;
    if (!left || !right || strlen(left) != strlen(right)) return 0;
    for (i = 0u; left[i]; ++i) {
        unsigned char a = (unsigned char)left[i];
        unsigned char b = (unsigned char)right[i];
        if (a >= 'A' && a <= 'Z') a = (unsigned char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = (unsigned char)(b + ('a' - 'A'));
        if (a != b) return 0;
    }
    return 1;
}

QW_DATA_LOCAL int qwx_encoding_name_valid(const char *name)
{
    size_t i;
    if (!name || !((name[0] >= 'A' && name[0] <= 'Z') ||
                   (name[0] >= 'a' && name[0] <= 'z'))) return 0;
    for (i = 1u; name[i]; ++i) {
        char c = name[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

QW_DATA_LOCAL int qwx_read_xml_pseudo_attribute(QwXmlParser *parser,
                                         char *name, size_t name_capacity,
                                         char *value, size_t value_capacity)
{
    char *parsed_name = NULL;
    size_t name_size;
    size_t value_start;
    size_t value_size;
    uint8_t quote;
    if (!qwx_parse_name(parser, &parsed_name)) return 0;
    name_size = strlen(parsed_name);
    if (!name_size || name_size >= name_capacity) {
        qwx_release(parser, parsed_name, name_size + 1u);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML declaration attribute name is too long");
    }
    memcpy(name, parsed_name, name_size + 1u);
    qwx_release(parser, parsed_name, name_size + 1u);
    qwx_skip_space(parser);
    if (parser->position >= parser->size ||
        parser->input[parser->position++] != '=') {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML declaration attribute is missing '='");
    }
    qwx_skip_space(parser);
    if (parser->position >= parser->size ||
        (parser->input[parser->position] != '\'' &&
         parser->input[parser->position] != '"')) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML declaration attribute value must be quoted");
    }
    quote = parser->input[parser->position++];
    value_start = parser->position;
    while (parser->position < parser->size &&
           parser->input[parser->position] != quote) {
        uint8_t c = parser->input[parser->position];
        if (c >= 0x80u || c == '&' || c == '<' ||
            c == '\t' || c == '\r' || c == '\n') {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML declaration contains an invalid pseudo-attribute value");
        }
        ++parser->position;
    }
    if (parser->position >= parser->size) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML declaration attribute value is not terminated");
    }
    value_size = parser->position - value_start;
    if (!value_size || value_size >= value_capacity) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML declaration attribute value is empty or too long");
    }
    memcpy(value, parser->input + value_start, value_size);
    value[value_size] = '\0';
    ++parser->position;
    return 1;
}

QW_DATA_LOCAL int qwx_xml_version_number_valid(const char *version)
{
    const unsigned char *cursor = (const unsigned char *)version;
    if (!cursor || cursor[0] != '1' || cursor[1] != '.') return 0;
    cursor += 2u;
    if (*cursor < '0' || *cursor > '9') return 0;
    for (; *cursor; ++cursor)
        if (*cursor < '0' || *cursor > '9') return 0;
    return 1;
}

static int qwx_parse_xml_declaration(QwXmlParser *parser)
{
    char name[16];
    char value[64];
    size_t before_space;
    int encoding_seen = 0;
    int standalone_seen = 0;
    QwXmlEncoding encoding;

    before_space = parser->position;
    qwx_skip_space(parser);
    if (parser->position == before_space ||
        !qwx_read_xml_pseudo_attribute(parser, name, sizeof(name),
                                       value, sizeof(value)) ||
        strcmp(name, "version") != 0) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML declaration must begin with a version attribute");
    }
    if (!qwx_xml_version_number_valid(value)) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML version number must have the form 1.x");
    }
    for (;;) {
        before_space = parser->position;
        qwx_skip_space(parser);
        if (qwx_starts(parser, "?>")) {
            parser->position += 2u;
            parser->xml_declaration_seen = 1;
            return 1;
        }
        if (parser->position == before_space) {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML declaration attributes must be separated by whitespace");
        }
        if (!qwx_read_xml_pseudo_attribute(parser, name, sizeof(name),
                                           value, sizeof(value))) return 0;
        if (strcmp(name, "encoding") == 0) {
            int compatible;
            if (encoding_seen || standalone_seen ||
                !qwx_encoding_name_valid(value) ||
                !qwx_encoding_from_name(value, &encoding)) {
                return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                                "XML encoding declaration is invalid or unsupported");
            }
            compatible = encoding.generic_utf16
                ? (parser->source_code_page == 1200u ||
                   parser->source_code_page == 1201u)
                : encoding.generic_utf32
                    ? (parser->source_code_page == 12000u ||
                       parser->source_code_page == 12001u)
                    : encoding.windows_code_page == parser->source_code_page;
            if (!compatible) {
                return qwx_fail(parser, QW_XML_ERROR_ENCODING,
                                "XML encoding declaration does not match the input bytes");
            }
            encoding_seen = 1;
        } else if (strcmp(name, "standalone") == 0) {
            if (standalone_seen ||
                (strcmp(value, "yes") != 0 && strcmp(value, "no") != 0)) {
                return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                                "XML standalone declaration must be 'yes' or 'no'");
            }
            standalone_seen = 1;
            parser->standalone_declared = 1;
            parser->standalone_yes = strcmp(value, "yes") == 0;
        } else {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML declaration contains an unknown attribute");
        }
    }
}

QW_DATA_LOCAL int qwx_parse_processing_instruction(QwXmlParser *parser, int preserve)
{
    size_t start = parser->position;
    size_t data_start;
    size_t data_end;
    char *target = NULL;
    int xml_target;
    parser->position += 2u;
    if (!qwx_parse_name(parser, &target)) return 0;
    xml_target = qwx_ascii_case_equal(target, "xml");
    if (xml_target) {
        int exact_xml = strcmp(target, "xml") == 0;
        qwx_release(parser, target, strlen(target) + 1u);
        if (!exact_xml) {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "Processing instruction target 'xml' is reserved");
        }
        if (start != 0u || parser->xml_declaration_seen ||
            parser->document_type_seen || parser->document_element_count ||
            parser->current) {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML declaration is not at the start of the document");
        }
        return qwx_parse_xml_declaration(parser);
    }
    if (parser->position < parser->size &&
        parser->input[parser->position] != '?' &&
        parser->input[parser->position] != ' ' &&
        parser->input[parser->position] != '\t' &&
        parser->input[parser->position] != '\r' &&
        parser->input[parser->position] != '\n') {
        qwx_release(parser, target, strlen(target) + 1u);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "Processing instruction target must be separated from its data");
    }
    if (parser->position < parser->size &&
        parser->input[parser->position] == '?' &&
        !qwx_starts(parser, "?>")) {
        qwx_release(parser, target, strlen(target) + 1u);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "Processing instruction data must be separated from its target");
    }
    if (!preserve) {
        qwx_release(parser, target, strlen(target) + 1u);
        return qwx_skip_until(parser, "?>",
                              "XML processing instruction is not terminated");
    }
    qwx_skip_space(parser);
    data_start = parser->position;
    while (parser->position + 1u < parser->size &&
           !qwx_starts(parser, "?>")) ++parser->position;
    if (parser->position + 1u >= parser->size) {
        qwx_release(parser, target, strlen(target) + 1u);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML processing instruction is not terminated");
    }
    data_end = parser->position;
    parser->position += 2u;
    {
        char *data = NULL;
        size_t data_size = 0u;
        if (!qwx_copy_normalized_range(parser, data_start, data_end,
                                       &data, &data_size)) {
            qwx_release(parser, target, strlen(target) + 1u);
            return 0;
        }
        return qwx_add_misc_node(parser,
            QW_XML_NODE_PROCESSING_INSTRUCTION,
            target, data, data_size);
    }
}

QW_DATA_LOCAL int qwx_parse_content(QwXmlParser *parser);

static int qwx_parse_content_text(QwXmlParser *parser)
{
    QwXmlBuffer text = {0};
    int whitespace_only = 1;
    size_t start = parser->position;
    while (parser->position < parser->size &&
           parser->input[parser->position] != '<' &&
           parser->input[parser->position] != '&') {
        if (qwx_starts(parser, "]]>")) {
            qwx_fail(parser, QW_XML_ERROR_FORMAT,
                     "XML character data contains ']]>'");
            goto failure;
        }
        size_t cursor;
        uint32_t cp;
        if (parser->input[parser->position] == '\r') {
            ++parser->position;
            if (parser->position < parser->size &&
                parser->input[parser->position] == '\n') ++parser->position;
            if (!qwx_buffer_append(parser, &text, "\n", 1u)) goto failure;
            continue;
        }
        cursor = parser->position;
        if (!qwx_decode_utf8(parser->input, parser->size, &cursor, &cp) ||
            !qwx_xml_character(cp)) {
            qwx_fail(parser, QW_XML_ERROR_ENCODING,
                     "XML text contains invalid UTF-8 or a forbidden character");
            goto failure;
        }
        if (cp != ' ' && cp != '\t' && cp != '\n' && cp != '\r')
            whitespace_only = 0;
        if (!qwx_buffer_append(parser, &text,
                (const char *)parser->input + parser->position,
                cursor - parser->position)) goto failure;
        parser->position = cursor;
    }
    if (parser->position == start) {
        qwx_fail(parser, QW_XML_ERROR_FORMAT,
                 "XML text parser did not consume any input");
        goto failure;
    }
    if (text.size > QW_XML_MAX_ENTITY_BYTES - parser->text_bytes) {
        qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                 "XML decoded text limit exceeded");
        goto failure;
    }
    parser->text_bytes += text.size;
    if (!text.data) {
        text.data = (char *)qwx_allocate(parser, 1u);
        if (!text.data) goto failure;
        text.data[0] = '\0';
        text.capacity = 1u;
    }
    if (text.capacity != text.size + 1u) {
        char *exact = (char *)qwx_reallocate(parser, text.data,
            text.capacity, text.size + 1u);
        if (!exact) goto failure;
        text.data = exact;
        text.capacity = text.size + 1u;
    }
    return qwx_add_text(parser, text.data, whitespace_only, 0);

failure:
    qwx_release(parser, text.data, text.capacity);
    return 0;
}

static int qwx_parse_content_reference(QwXmlParser *parser)
{
    size_t reference_start = parser->position;
    size_t name_start;
    size_t name_size;
    QwXmlEntity *entity;
    uint32_t predefined;
    if (parser->input[parser->position] != '&') return 0;
    ++parser->position;
    name_start = parser->position;
    while (parser->position < parser->size &&
           parser->input[parser->position] != ';') ++parser->position;
    if (parser->position >= parser->size ||
        parser->input[parser->position] != ';' ||
        parser->position == name_start) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML entity reference is not terminated");
    }
    name_size = parser->position - name_start;
    if (parser->input[name_start] == '#' ||
        qwx_named_entity((const char *)parser->input + name_start,
                         name_size, &predefined)) {
        QwXmlBuffer text = {0};
        char *value;
        size_t value_size;
        parser->position = reference_start;
        if (!qwx_append_reference(parser, &text, 0u, 0)) {
            qwx_release(parser, text.data, text.capacity);
            return 0;
        }
        if (text.capacity != text.size + 1u) {
            char *exact = (char *)qwx_reallocate(parser, text.data,
                text.capacity, text.size + 1u);
            if (!exact) {
                qwx_release(parser, text.data, text.capacity);
                return 0;
            }
            text.data = exact;
            text.capacity = text.size + 1u;
        }
        value = text.data;
        value_size = text.size;
        if (value_size > QW_XML_MAX_ENTITY_BYTES - parser->text_bytes) {
            qwx_release(parser, value, text.capacity);
            return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                            "XML decoded text limit exceeded");
        }
        parser->text_bytes += value_size;
        return qwx_add_text(parser, value, 0, 0);
    }
    entity = qwx_find_entity(parser,
        (const char *)parser->input + name_start, name_size, 0);
    if (!entity) {
        return qwx_fail(parser,
                        parser->external_subset_unread
                            ? QW_XML_ERROR_UNSUPPORTED
                            : QW_XML_ERROR_FORMAT,
                        "XML entity reference is undeclared");
    }
    if (entity->unparsed) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "Unparsed XML entity cannot be referenced here");
    }
    if (parser->in_document_content) entity->referenced = 1;
    if (entity->external) {
        if (!parser->current)
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "XML entity references are not allowed outside the root element");
        if (!parser->options || !parser->options->resolve_entity)
            return qwx_fail(parser, QW_XML_ERROR_UNSUPPORTED,
                            "External XML entities require a resolver");
        ++parser->position;
        return qwx_parse_external_resource(parser, entity->public_id,
            entity->system_id, entity->base_uri,
            QW_XML_EXTERNAL_CONTENT);
    }
    if (!parser->current) {
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML entity references are not allowed outside the root element");
    }
    if (parser->entity_expansion_depth >= QW_XML_MAX_ENTITY_DEPTH ||
        entity->value_size > QW_XML_MAX_ENTITY_BYTES -
                             parser->entity_expanded_bytes) {
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "XML entity expansion limit exceeded");
    }
    ++parser->position;
    {
        const uint8_t *saved_input = parser->input;
        size_t saved_size = parser->size;
        size_t saved_position = parser->position;
        QwXmlNode *saved_current = parser->current;
        size_t saved_depth = parser->depth;
        QwXmlNode *expanded_current;
        size_t expanded_depth;
        int ok;
        parser->entity_expanded_bytes += entity->value_size;
        ++parser->entity_expansion_depth;
        parser->input = (const uint8_t *)entity->value;
        parser->size = entity->value_size;
        parser->position = 0u;
        ok = qwx_parse_content(parser);
        expanded_current = parser->current;
        expanded_depth = parser->depth;
        parser->input = saved_input;
        parser->size = saved_size;
        parser->position = saved_position;
        parser->current = saved_current;
        parser->depth = saved_depth;
        --parser->entity_expansion_depth;
        if (!ok) return 0;
        if (expanded_current != saved_current || expanded_depth != saved_depth) {
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "Internal XML entity replacement is not balanced");
        }
    }
    return 1;
}

QW_DATA_LOCAL int qwx_parse_content(QwXmlParser *parser)
{
    while (parser->position < parser->size) {
        if (parser->input[parser->position] == '<') {
            if (!qwx_parse_markup(parser)) return 0;
        } else if (parser->input[parser->position] == '&') {
            if (!qwx_parse_content_reference(parser)) return 0;
        } else if (!qwx_parse_content_text(parser)) {
            return 0;
        }
    }
    return 1;
}

static int qwx_parse_document(QwXmlParser *parser)
{
    parser->in_document_content = 1;
    if (!qwx_parse_content(parser)) return 0;
    if (parser->current || parser->depth != 0u)
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML document has unclosed elements");
    if (parser->document_element_count != 1u)
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "XML document must contain exactly one root element");
    return 1;
}

QwXmlNode *qwdata_generic_xml_parse_with_options(const void *data, size_t size,
                                     const QwXmlParseOptions *options,
                                     QwXmlError *error)
{
    QwXmlParser parser;
    if (error) memset(error, 0, sizeof(*error));
    memset(&parser, 0, sizeof(parser));
    parser.error = error;
    parser.options = options;
    parser.validate_dtd = options ? !!options->validate_dtd : 0;
    parser.current_base_uri = options ? options->base_uri : NULL;
    parser.root = qwx_new_node(&parser, NULL, NULL, 1);
    if (!parser.root || !qwx_prepare_input(&parser, data, size) ||
        !qwx_parse_document(&parser) ||
        !qwx_resolve_node_namespaces(&parser, parser.root) ||
        (parser.validate_dtd && !qwx_validate_dtd(&parser))) {
        qwx_drop_nodes(parser.root);
        qwx_drop_entities(&parser);
        qwx_release(&parser, parser.doctype_name,
            parser.doctype_name ? strlen(parser.doctype_name) + 1u : 0u);
        free(parser.normalized_input);
        return NULL;
    }
    qwx_drop_entities(&parser);
    qwx_release(&parser, parser.doctype_name,
        parser.doctype_name ? strlen(parser.doctype_name) + 1u : 0u);
    free(parser.normalized_input);
    return parser.root;
}

QwXmlNode *qwdata_generic_xml_parse(const void *data, size_t size, QwXmlError *error)
{
    return qwdata_generic_xml_parse_with_options(data, size, NULL, error);
}

void qwdata_generic_xml_drop(QwXmlNode *root)
{
    while (root && root->parent) root = root->parent;
    qwx_drop_nodes(root);
}

QwXmlNodeKind qwdata_generic_xml_node_kind(const QwXmlNode *node)
{
    return node ? node->kind : QW_XML_NODE_INVALID;
}

QwXmlNode *qwdata_generic_xml_root(QwXmlNode *node)
{
    QwXmlNode *top = node;
    while (top && top->parent) top = top->parent;
    if (!top || !top->is_document) return top;
    for (node = top->first_child; node; node = node->next) {
        if (node->tag) return node;
    }
    return NULL;
}

QwXmlNode *qwdata_generic_xml_down(QwXmlNode *node)
{
    return node ? node->first_child : NULL;
}

QwXmlNode *qwdata_generic_xml_next(QwXmlNode *node)
{
    return node ? node->next : NULL;
}

QwXmlNode *qwdata_generic_xml_prev(QwXmlNode *node)
{
    return node ? node->previous : NULL;
}

QwXmlNode *qwdata_generic_xml_up(QwXmlNode *node)
{
    QwXmlNode *parent = node ? node->parent : NULL;
    return parent && !parent->is_document ? parent : NULL;
}

int qwdata_generic_xml_is_tag(const QwXmlNode *node, const char *name)
{
    return node && node->tag && name && strcmp(node->tag, name) == 0;
}

const char *qwdata_generic_xml_tag(const QwXmlNode *node)
{
    return node && node->kind == QW_XML_NODE_ELEMENT ? node->tag : NULL;
}

const char *qwdata_generic_xml_qualified_tag(const QwXmlNode *node)
{
    return node && node->kind == QW_XML_NODE_ELEMENT
        ? node->qualified_tag : NULL;
}

const char *qwdata_generic_xml_local_name(const QwXmlNode *node)
{
    return qwdata_generic_xml_tag(node);
}

const char *qwdata_generic_xml_namespace_uri(const QwXmlNode *node)
{
    return node && node->kind == QW_XML_NODE_ELEMENT
        ? node->namespace_uri : NULL;
}

const char *qwdata_generic_xml_text(const QwXmlNode *node)
{
    return node && node->kind == QW_XML_NODE_TEXT ? node->text : NULL;
}

const char *qwdata_generic_xml_comment(const QwXmlNode *node)
{
    return node && node->kind == QW_XML_NODE_COMMENT ? node->text : NULL;
}

const char *qwdata_generic_xml_pi_target(const QwXmlNode *node)
{
    return node && node->kind == QW_XML_NODE_PROCESSING_INSTRUCTION
        ? node->processing_instruction_target : NULL;
}

const char *qwdata_generic_xml_pi_data(const QwXmlNode *node)
{
    return node && node->kind == QW_XML_NODE_PROCESSING_INSTRUCTION
        ? node->text : NULL;
}

const char *qwdata_generic_xml_att(const QwXmlNode *node, const char *qualified_name)
{
    size_t i;
    if (!node || !node->tag || !qualified_name) return NULL;
    for (i = node->attribute_count; i > 0u; --i) {
        if (strcmp(node->attributes[i - 1u].name, qualified_name) == 0)
            return node->attributes[i - 1u].value;
    }
    return NULL;
}

size_t qwdata_generic_xml_attribute_count(const QwXmlNode *node)
{
    return node && node->kind == QW_XML_NODE_ELEMENT
        ? node->attribute_count : 0u;
}

const char *qwdata_generic_xml_attribute_name(const QwXmlNode *node, size_t index)
{
    return node && index < node->attribute_count
        ? node->attributes[index].name : NULL;
}

const char *qwdata_generic_xml_attribute_local_name(const QwXmlNode *node, size_t index)
{
    return node && index < node->attribute_count
        ? node->attributes[index].local_name : NULL;
}

const char *qwdata_generic_xml_attribute_namespace_uri(const QwXmlNode *node,
                                           size_t index)
{
    return node && index < node->attribute_count
        ? node->attributes[index].namespace_uri : NULL;
}

const char *qwdata_generic_xml_attribute_value(const QwXmlNode *node, size_t index)
{
    return node && index < node->attribute_count
        ? node->attributes[index].value : NULL;
}

const char *qwdata_generic_xml_att_ns(const QwXmlNode *node, const char *namespace_uri,
                          const char *local_name)
{
    size_t i;
    if (!node || node->kind != QW_XML_NODE_ELEMENT || !local_name) return NULL;
    for (i = 0u; i < node->attribute_count; ++i) {
        const QwXmlAttribute *attribute = &node->attributes[i];
        if ((!namespace_uri && !attribute->namespace_uri) ||
            (namespace_uri && attribute->namespace_uri &&
             strcmp(namespace_uri, attribute->namespace_uri) == 0)) {
            if (attribute->local_name &&
                strcmp(attribute->local_name, local_name) == 0)
                return attribute->value;
        }
    }
    return NULL;
}

const char *qwdata_generic_xml_att_alt(const QwXmlNode *node, const char *first_name,
                           const char *second_name)
{
    const char *value = qwdata_generic_xml_att(node, first_name);
    return value ? value : qwdata_generic_xml_att(node, second_name);
}

int qwdata_generic_xml_att_eq(const QwXmlNode *node, const char *name, const char *value)
{
    const char *attribute = qwdata_generic_xml_att(node, name);
    return attribute && value && strcmp(attribute, value) == 0;
}

static int qwx_node_matches(const QwXmlNode *node, const char *tag,
                            const char *attribute, const char *value)
{
    const char *actual;
    if (!node || !node->tag || (tag && !qwdata_generic_xml_is_tag(node, tag))) return 0;
    if (!attribute) return 1;
    actual = qwdata_generic_xml_att(node, attribute);
    return actual && (!value || strcmp(actual, value) == 0);
}

static QwXmlNode *qwx_find_siblings(QwXmlNode *item, const char *tag,
                                    const char *attribute, const char *value)
{
    if (item && item->is_document) item = item->first_child;
    for (; item; item = item->next) {
        if (qwx_node_matches(item, tag, attribute, value)) return item;
    }
    return NULL;
}

QwXmlNode *qwdata_generic_xml_find(QwXmlNode *item, const char *tag)
{
    return qwx_find_siblings(item, tag, NULL, NULL);
}

QwXmlNode *qwdata_generic_xml_find_next(QwXmlNode *item, const char *tag)
{
    if (item && item->is_document) item = item->first_child;
    return qwx_find_siblings(item ? item->next : NULL, tag, NULL, NULL);
}

QwXmlNode *qwdata_generic_xml_find_down(QwXmlNode *item, const char *tag)
{
    return qwx_find_siblings(item ? item->first_child : NULL,
                             tag, NULL, NULL);
}

QwXmlNode *qwdata_generic_xml_find_match(QwXmlNode *item, const char *tag,
                             const char *attribute, const char *value)
{
    return qwx_find_siblings(item, tag, attribute, value);
}

QwXmlNode *qwdata_generic_xml_find_next_match(QwXmlNode *item, const char *tag,
                                  const char *attribute, const char *value)
{
    if (item && item->is_document) item = item->first_child;
    return qwx_find_siblings(item ? item->next : NULL, tag,
                             attribute, value);
}

QwXmlNode *qwdata_generic_xml_find_down_match(QwXmlNode *item, const char *tag,
                                  const char *attribute, const char *value)
{
    return qwx_find_siblings(item ? item->first_child : NULL, tag,
                             attribute, value);
}

static QwXmlNode *qwx_find_dfs_range(QwXmlNode *item, const char *tag,
                                     const char *attribute, const char *value,
                                     QwXmlNode *top)
{
    QwXmlNode *node = item;
    if (node && node->is_document) node = node->first_child;
    while (node) {
        if (qwx_node_matches(node, tag, attribute, value)) return node;
        if (node->tag && node->first_child) {
            node = node->first_child;
            continue;
        }
        if (node->next) {
            node = node->next;
            continue;
        }
        for (;;) {
            node = node->parent;
            if (!node || node == top || node->is_document) return NULL;
            if (node->next) {
                node = node->next;
                break;
            }
        }
    }
    return NULL;
}

QwXmlNode *qwdata_generic_xml_find_dfs(QwXmlNode *item, const char *tag,
                           const char *attribute, const char *value)
{
    return qwx_find_dfs_range(item, tag, attribute, value, NULL);
}

QwXmlNode *qwdata_generic_xml_find_dfs_top(QwXmlNode *item, const char *tag,
                               const char *attribute, const char *value,
                               QwXmlNode *top)
{
    return qwx_find_dfs_range(item, tag, attribute, value, top);
}

static QwXmlNode *qwx_next_dfs_node(QwXmlNode *item, QwXmlNode *top)
{
    QwXmlNode *node = item;
    if (node && node->is_document) node = node->first_child;
    if (!node) return NULL;
    if (node->first_child) return node->first_child;
    if (node->next) return node->next;
    while (node && node != top) {
        node = node->parent;
        if (!node || node == top || node->is_document) return NULL;
        if (node->next) return node->next;
    }
    return NULL;
}

QwXmlNode *qwdata_generic_xml_find_next_dfs_top(QwXmlNode *item, const char *tag,
                                    const char *attribute, const char *value,
                                    QwXmlNode *top)
{
    QwXmlNode *node = item;
    while ((node = qwx_next_dfs_node(node, top)) != NULL) {
        if (qwx_node_matches(node, tag, attribute, value)) return node;
    }
    return NULL;
}

QwXmlNode *qwdata_generic_xml_find_next_dfs(QwXmlNode *item, const char *tag,
                                const char *attribute, const char *value)
{
    return qwdata_generic_xml_find_next_dfs_top(item, tag, attribute, value, NULL);
}
