#ifndef XML_PARSER_PRIVATE_H
#define XML_PARSER_PRIVATE_H

/* Shared XML parser state and the contracts between the parser units.
 * Package-internal, not installed API. */

#include <stddef.h>
#include <stdint.h>

#include "xml_parser.h"

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_DATA_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_DATA_LOCAL
#endif

enum {
    QW_XML_MAX_DEPTH = 4096,
    QW_XML_MAX_NODES = 1000000,
    QW_XML_MAX_ATTRIBUTES = 4096,
    QW_XML_MAX_ATTRIBUTE_DECLS = 65536,
    QW_XML_MAX_ELEMENT_DECLS = 65536,
    QW_XML_MAX_NOTATION_DECLS = 16384,
    QW_XML_MAX_ENTITIES = 4096,
    QW_XML_MAX_ENTITY_DEPTH = 16
};

typedef enum QwXmlAttributeType {
    QW_XML_ATTR_CDATA = 0,
    QW_XML_ATTR_ID,
    QW_XML_ATTR_IDREF,
    QW_XML_ATTR_IDREFS,
    QW_XML_ATTR_ENTITY,
    QW_XML_ATTR_ENTITIES,
    QW_XML_ATTR_NMTOKEN,
    QW_XML_ATTR_NMTOKENS,
    QW_XML_ATTR_ENUMERATION,
    QW_XML_ATTR_NOTATION
} QwXmlAttributeType;

typedef enum QwXmlContentKind {
    QW_XML_CONTENT_EMPTY = 0,
    QW_XML_CONTENT_ANY,
    QW_XML_CONTENT_MIXED,
    QW_XML_CONTENT_CHILDREN
} QwXmlContentKind;

typedef enum QwXmlDefaultKind {
    QW_XML_DEFAULT_VALUE = 0,
    QW_XML_DEFAULT_REQUIRED,
    QW_XML_DEFAULT_IMPLIED,
    QW_XML_DEFAULT_FIXED
} QwXmlDefaultKind;

#define QW_XML_MAX_INPUT_BYTES ((size_t)256u * 1024u * 1024u)
#define QW_XML_MAX_ALLOC_BYTES ((size_t)256u * 1024u * 1024u)
#define QW_XML_MAX_ENTITY_BYTES ((size_t)256u * 1024u * 1024u)
#define QW_XML_MAX_ENTITY_TABLE_BYTES ((size_t)16u * 1024u * 1024u)

#define QW_XML_NS_XML "http://www.w3.org/XML/1998/namespace"
#define QW_XML_NS_XMLNS "http://www.w3.org/2000/xmlns/"

typedef struct QwXmlAttribute {
    char *name;
    char *value;
    char *local_name;
    char *namespace_uri;
    int specified;
} QwXmlAttribute;

struct QwXmlNode {
    QwXmlNodeKind kind;
    char *tag;
    char *qualified_tag;
    char *namespace_uri;
    char *text;
    char *processing_instruction_target;
    QwXmlAttribute *attributes;
    size_t attribute_count;
    size_t attribute_capacity;
    struct QwXmlNode *parent;
    struct QwXmlNode *previous;
    struct QwXmlNode *first_child;
    struct QwXmlNode *last_child;
    struct QwXmlNode *next;
    int is_document;
    int is_whitespace;
    int is_cdata;
};

typedef struct QwXmlBuffer {
    char *data;
    size_t size;
    size_t capacity;
} QwXmlBuffer;

typedef struct QwXmlOriginMap {
    uint32_t *ids;
    size_t size;
    size_t capacity;
} QwXmlOriginMap;

typedef struct QwXmlEntity {
    char *name;
    char *value;
    size_t value_size;
    char *public_id;
    char *system_id;
    char *base_uri;
    char *notation_name;
    int parameter;
    int external;
    int unparsed;
    int external_markup;
    int referenced;
} QwXmlEntity;

typedef struct QwXmlAttributeDecl {
    char *element_name;
    char *name;
    char *default_value;
    char *enumeration;
    int tokenized;
    QwXmlAttributeType type;
    QwXmlDefaultKind default_kind;
    int external_markup;
} QwXmlAttributeDecl;

typedef struct QwXmlElementDecl {
    char *name;
    char *content_model;
    QwXmlContentKind content_kind;
    int external_markup;
} QwXmlElementDecl;

typedef struct QwXmlNotationDecl {
    char *name;
} QwXmlNotationDecl;

typedef struct QwXmlParser {
    const uint8_t *input;
    size_t size;
    size_t position;
    size_t allocated_bytes;
    size_t node_count;
    size_t text_bytes;
    size_t entity_value_bytes;
    size_t entity_expanded_bytes;
    size_t external_loaded_bytes;
    unsigned entity_expansion_depth;
    uint32_t input_origin_id;
    uint32_t next_origin_id;
    const uint32_t *input_origin_ids;
    size_t conditional_origin_depth;
    uint32_t conditional_origin_stack[QW_XML_MAX_DEPTH];
    size_t depth;
    size_t document_element_count;
    int document_type_seen;
    int external_subset_unread;
    int external_subset_present;
    int in_external_subset;
    int in_parameter_entity;
    int in_document_content;
    int in_document_attribute_value;
    int xml_declaration_seen;
    int standalone_declared;
    int standalone_yes;
    int validate_dtd;
    unsigned int source_code_page;
    const QwXmlParseOptions *options;
    const char *current_base_uri;
    char *doctype_name;
    QwXmlEntity *entities;
    size_t entity_count;
    size_t entity_capacity;
    QwXmlAttributeDecl *attribute_decls;
    size_t attribute_decl_count;
    size_t attribute_decl_capacity;
    QwXmlElementDecl *element_decls;
    size_t element_decl_count;
    size_t element_decl_capacity;
    QwXmlNotationDecl *notation_decls;
    size_t notation_decl_count;
    size_t notation_decl_capacity;
    QwXmlNode *root;
    QwXmlNode *current;
    QwXmlError *error;
    uint8_t *normalized_input;
} QwXmlParser;

enum {
    QW_XML_EXTERNAL_DTD = 0,
    QW_XML_EXTERNAL_CONTENT = 1
};

typedef struct QwXmlEncoding {
    const char *charset_name;
    unsigned int windows_code_page;
    int generic_utf16;
    int generic_utf32;
} QwXmlEncoding;

QW_DATA_LOCAL void *qwx_allocate(QwXmlParser *parser, size_t size);
QW_DATA_LOCAL int qwx_append_codepoint(QwXmlParser *parser, QwXmlBuffer *buffer, uint32_t cp);
QW_DATA_LOCAL int qwx_decode_utf8(const uint8_t *data, size_t size, size_t *position, uint32_t *codepoint);
QW_DATA_LOCAL char *qwx_duplicate(QwXmlParser *parser, const char *data, size_t size);
QW_DATA_LOCAL int qwx_encoding_from_name(const char *name, QwXmlEncoding *encoding);
QW_DATA_LOCAL int qwx_encoding_name_valid(const char *name);
QW_DATA_LOCAL int qwx_fail(QwXmlParser *parser, QwXmlErrorCode code, const char *message);
QW_DATA_LOCAL int qwx_get_external_text(QwXmlParser *parser, const QwXmlEntity *entity, char **out_text, size_t *out_size, const char **out_base_uri);
QW_DATA_LOCAL uint32_t qwx_next_parameter_entity_origin(QwXmlParser *parser);
QW_DATA_LOCAL int qwx_parse_content(QwXmlParser *parser);
QW_DATA_LOCAL int qwx_parse_dtd_subset(QwXmlParser *parser, int close_mode);
QW_DATA_LOCAL int qwx_parse_external_resource(QwXmlParser *parser, const char *public_id, const char *system_id, const char *base_uri, int content_entity);
QW_DATA_LOCAL int qwx_prepare_input(QwXmlParser *parser, const void *data, size_t size);
QW_DATA_LOCAL int qwx_read_xml_pseudo_attribute(QwXmlParser *parser, char *name, size_t name_capacity, char *value, size_t value_capacity);
QW_DATA_LOCAL void qwx_release(QwXmlParser *parser, void *memory, size_t size);
QW_DATA_LOCAL void qwx_skip_space(QwXmlParser *parser);
QW_DATA_LOCAL int qwx_starts(const QwXmlParser *parser, const char *text);
QW_DATA_LOCAL int qwx_xml_character(uint32_t cp);
QW_DATA_LOCAL int qwx_xml_version_number_valid(const char *version);
QW_DATA_LOCAL int qwx_qname_parts(const char *name, size_t *prefix_size, size_t *local_start);
QW_DATA_LOCAL int qwx_resolve_node_namespaces(QwXmlParser *parser, QwXmlNode *node);
QW_DATA_LOCAL int qwx_validate_dtd(QwXmlParser *parser);
QW_DATA_LOCAL int qwx_entity_name_valid(const uint8_t *name, size_t size);
QW_DATA_LOCAL QwXmlElementDecl *qwx_find_element_decl(QwXmlParser *parser, const char *name);
QW_DATA_LOCAL QwXmlEntity *qwx_find_entity(QwXmlParser *parser, const char *name, size_t name_size, int parameter);
QW_DATA_LOCAL int qwx_name_char(uint32_t cp);
QW_DATA_LOCAL int qwx_name_start(uint32_t cp);
QW_DATA_LOCAL void qwx_drop_nodes(QwXmlNode *node);
QW_DATA_LOCAL void qwx_drop_entities(QwXmlParser *parser);
QW_DATA_LOCAL int qwx_ascii_case_equal(const char *left, const char *right);
QW_DATA_LOCAL int qwx_buffer_append(QwXmlParser *parser, QwXmlBuffer *buffer, const char *data, size_t size);
QW_DATA_LOCAL int qwx_buffer_reserve(QwXmlParser *parser, QwXmlBuffer *buffer, size_t needed);
QW_DATA_LOCAL int qwx_add_misc_node(QwXmlParser *parser, QwXmlNodeKind kind, char *target, char *text, size_t text_size);
QW_DATA_LOCAL int qwx_add_text(QwXmlParser *parser, char *text, int raw_whitespace_only, int is_cdata);
QW_DATA_LOCAL int qwx_append_reference(QwXmlParser *parser, QwXmlBuffer *buffer, unsigned depth, int attribute);
QW_DATA_LOCAL int qwx_copy_normalized_range(QwXmlParser *parser, size_t start, size_t end, char **out_text, size_t *out_size);
QW_DATA_LOCAL QwXmlNode *qwx_new_node(QwXmlParser *parser, char *tag, char *text, int is_document);
QW_DATA_LOCAL int qwx_parse_comment(QwXmlParser *parser, int preserve);
QW_DATA_LOCAL int qwx_parse_markup(QwXmlParser *parser);
QW_DATA_LOCAL int qwx_parse_name(QwXmlParser *parser, char **out_name);
QW_DATA_LOCAL int qwx_parse_value(QwXmlParser *parser, uint8_t terminator, int attribute, char **out_value);
QW_DATA_LOCAL int qwx_skip_until(QwXmlParser *parser, const char *terminator, const char *error_message);
QW_DATA_LOCAL int qwx_append_entity_value(QwXmlParser *parser, QwXmlBuffer *buffer, const char *value, size_t value_size, unsigned depth, int attribute);
QW_DATA_LOCAL QwXmlAttributeDecl *qwx_find_attribute_decl(QwXmlParser *parser, const char *element_name, const char *name);
QW_DATA_LOCAL int qwx_named_entity(const char *name, size_t size, uint32_t *cp);
QW_DATA_LOCAL int qwx_normalize_tokenized_attribute(QwXmlParser *parser, char **value);
QW_DATA_LOCAL int qwx_parse_processing_instruction(QwXmlParser *parser, int preserve);
QW_DATA_LOCAL int qwx_read_dtd_literal(QwXmlParser *parser, int public_identifier, char **out_value);
QW_DATA_LOCAL void *qwx_reallocate(QwXmlParser *parser, void *memory, size_t old_size, size_t new_size);
QW_DATA_LOCAL int qwx_parse_entity_declaration(QwXmlParser *parser);
QW_DATA_LOCAL int qwx_parse_parameter_entity_reference(QwXmlParser *parser);
QW_DATA_LOCAL int qwx_skip_dtd_literal(QwXmlParser *parser, int public_identifier);
QW_DATA_LOCAL int qwx_dtd_fragment_append(QwXmlParser *parser, QwXmlBuffer *output, QwXmlOriginMap *origins, const char *data, size_t size, const uint32_t *source_origins, uint32_t source_origin);
QW_DATA_LOCAL uint32_t qwx_input_origin(const QwXmlParser *parser, size_t position);
QW_DATA_LOCAL int qwx_require_origin(QwXmlParser *parser, uint32_t origin, size_t position, size_t size, const char *message);

#endif /* XML_PARSER_PRIVATE_H */
