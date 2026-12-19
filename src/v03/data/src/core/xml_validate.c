/* XML document validation: DTD content-model checking, attribute
 * validation, namespace resolution and the NFA used for content models. */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xml_parser_private.h"

typedef struct QwXmlModelCursor {
    const char *data;
    size_t size;
    size_t position;
} QwXmlModelCursor;

typedef struct QwXmlNfaState {
    int first_edge;
} QwXmlNfaState;

typedef struct QwXmlNfaEdge {
    int to;
    int next;
    size_t label_start;
    size_t label_size;
} QwXmlNfaEdge;

typedef struct QwXmlNfa {
    const char *model;
    size_t model_size;
    QwXmlNfaState *states;
    QwXmlNfaEdge *edges;
    size_t state_count;
    size_t state_capacity;
    size_t edge_count;
    size_t edge_capacity;
} QwXmlNfa;

typedef struct QwXmlValueSet {
    const char **values;
    size_t count;
    size_t capacity;
} QwXmlValueSet;

static void qwx_model_skip_space(QwXmlModelCursor *cursor)
{
    while (cursor->position < cursor->size &&
           (cursor->data[cursor->position] == ' ' ||
            cursor->data[cursor->position] == '\t' ||
            cursor->data[cursor->position] == '\r' ||
            cursor->data[cursor->position] == '\n')) ++cursor->position;
}

static int qwx_model_read_name(QwXmlModelCursor *cursor,
                               size_t *start, size_t *size)
{
    size_t position = cursor->position;
    size_t next = position;
    uint32_t cp;
    int first = 1;
    while (position < cursor->size) {
        next = position;
        if (!qwx_decode_utf8((const uint8_t *)cursor->data, cursor->size,
                             &next, &cp)) return 0;
        if (!(first ? qwx_name_start(cp) : qwx_name_char(cp))) break;
        first = 0;
        position = next;
    }
    if (first) return 0;
    *start = cursor->position;
    *size = position - cursor->position;
    cursor->position = position;
    return 1;
}

static int qwx_nfa_new_state(QwXmlParser *parser, QwXmlNfa *nfa)
{
    size_t index = nfa->state_count++;
    if (index >= nfa->state_capacity || index > (size_t)INT_MAX) {
        --nfa->state_count;
        qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                 "DTD content model is too large to validate");
        return -1;
    }
    nfa->states[index].first_edge = -1;
    return (int)index;
}

static int qwx_nfa_add_edge(QwXmlParser *parser, QwXmlNfa *nfa,
                            int from, int to, size_t label_start,
                            size_t label_size)
{
    QwXmlNfaEdge *edge;
    if (nfa->edge_count >= nfa->edge_capacity || from < 0 || to < 0) {
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "DTD content model edge limit exceeded");
    }
    edge = &nfa->edges[nfa->edge_count];
    edge->to = to;
    edge->label_start = label_start;
    edge->label_size = label_size;
    edge->next = nfa->states[from].first_edge;
    nfa->states[from].first_edge = (int)nfa->edge_count++;
    return 1;
}

static int qwx_nfa_parse_particle(QwXmlParser *parser, QwXmlNfa *nfa,
                                  QwXmlModelCursor *cursor,
                                  int *out_start, int *out_end);

static int qwx_nfa_parse_group(QwXmlParser *parser, QwXmlNfa *nfa,
                               QwXmlModelCursor *cursor,
                               int *out_start, int *out_end)
{
    int group_start;
    int group_end;
    int first_start;
    int first_end;
    int previous_end;
    int choice;
    size_t count = 1u;
    uint8_t separator;
    if (cursor->position >= cursor->size ||
        cursor->data[cursor->position++] != '(')
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "Stored DTD content model is malformed");
    group_start = qwx_nfa_new_state(parser, nfa);
    group_end = qwx_nfa_new_state(parser, nfa);
    if (group_start < 0 || group_end < 0) return 0;
    qwx_model_skip_space(cursor);
    if (!qwx_nfa_parse_particle(parser, nfa, cursor,
                                &first_start, &first_end)) return 0;
    qwx_model_skip_space(cursor);
    if (cursor->position >= cursor->size ||
        (cursor->data[cursor->position] != ',' &&
         cursor->data[cursor->position] != '|'))
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "Stored DTD content group has no separator");
    separator = (uint8_t)cursor->data[cursor->position++];
    choice = separator == '|';
    if (!qwx_nfa_add_edge(parser, nfa, group_start, first_start, 0u, 0u))
        return 0;
    if (choice && !qwx_nfa_add_edge(parser, nfa, first_end,
                                    group_end, 0u, 0u)) return 0;
    previous_end = first_end;
    for (;;) {
        int child_start;
        int child_end;
        qwx_model_skip_space(cursor);
        if (!qwx_nfa_parse_particle(parser, nfa, cursor,
                                    &child_start, &child_end)) return 0;
        ++count;
        if (choice) {
            if (!qwx_nfa_add_edge(parser, nfa, group_start,
                                  child_start, 0u, 0u) ||
                !qwx_nfa_add_edge(parser, nfa, child_end,
                                  group_end, 0u, 0u)) return 0;
        } else {
            if (!qwx_nfa_add_edge(parser, nfa, previous_end,
                                  child_start, 0u, 0u)) return 0;
            previous_end = child_end;
        }
        qwx_model_skip_space(cursor);
        if (cursor->position >= cursor->size)
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "Stored DTD content group is unterminated");
        if (cursor->data[cursor->position] == ')') {
            ++cursor->position;
            break;
        }
        if ((uint8_t)cursor->data[cursor->position++] != separator)
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "Stored DTD content group mixes separators");
    }
    if (count < 2u)
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "Stored DTD content group is incomplete");
    if (!choice && !qwx_nfa_add_edge(parser, nfa, previous_end,
                                     group_end, 0u, 0u)) return 0;
    *out_start = group_start;
    *out_end = group_end;
    return 1;
}

static int qwx_nfa_parse_particle(QwXmlParser *parser, QwXmlNfa *nfa,
                                  QwXmlModelCursor *cursor,
                                  int *out_start, int *out_end)
{
    int start = 0;
    int end = 0;
    if (cursor->position < cursor->size &&
        cursor->data[cursor->position] == '(') {
        if (!qwx_nfa_parse_group(parser, nfa, cursor, &start, &end)) return 0;
    } else {
        size_t label_start;
        size_t label_size;
        if (!qwx_model_read_name(cursor, &label_start, &label_size))
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "Stored DTD content particle is not a name");
        start = qwx_nfa_new_state(parser, nfa);
        end = qwx_nfa_new_state(parser, nfa);
        if (start < 0 || end < 0 ||
            !qwx_nfa_add_edge(parser, nfa, start, end,
                              label_start, label_size)) return 0;
    }
    qwx_model_skip_space(cursor);
    if (cursor->position < cursor->size &&
        (cursor->data[cursor->position] == '?' ||
         cursor->data[cursor->position] == '*' ||
         cursor->data[cursor->position] == '+')) {
        char suffix = cursor->data[cursor->position++];
        int wrapped_start = qwx_nfa_new_state(parser, nfa);
        int wrapped_end = qwx_nfa_new_state(parser, nfa);
        if (wrapped_start < 0 || wrapped_end < 0) return 0;
        if (!qwx_nfa_add_edge(parser, nfa, wrapped_start,
                              start, 0u, 0u) ||
            !qwx_nfa_add_edge(parser, nfa, end,
                              wrapped_end, 0u, 0u)) return 0;
        if (suffix == '?' || suffix == '*') {
            if (!qwx_nfa_add_edge(parser, nfa, wrapped_start,
                                  wrapped_end, 0u, 0u)) return 0;
        }
        if (suffix == '*' || suffix == '+') {
            if (!qwx_nfa_add_edge(parser, nfa, end,
                                  start, 0u, 0u)) return 0;
        }
        start = wrapped_start;
        end = wrapped_end;
    }
    *out_start = start;
    *out_end = end;
    return 1;
}

static int qwx_nfa_compile(QwXmlParser *parser, const char *model,
                           QwXmlNfa *nfa, int *start, int *accept)
{
    QwXmlModelCursor cursor;
    size_t size = strlen(model);
    if (size > 262144u || size > (SIZE_MAX - 8u) / 4u)
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "DTD content model exceeds the validation limit");
    memset(nfa, 0, sizeof(*nfa));
    nfa->model = model;
    nfa->model_size = size;
    nfa->state_capacity = size * 2u + 4u;
    nfa->edge_capacity = size * 4u + 8u;
    nfa->states = (QwXmlNfaState *)calloc(nfa->state_capacity,
                                         sizeof(*nfa->states));
    nfa->edges = (QwXmlNfaEdge *)calloc(nfa->edge_capacity,
                                       sizeof(*nfa->edges));
    if (!nfa->states || !nfa->edges) {
        free(nfa->states);
        free(nfa->edges);
        memset(nfa, 0, sizeof(*nfa));
        return qwx_fail(parser, QW_XML_ERROR_OUT_OF_MEMORY,
                        "Could not allocate DTD content model state");
    }
    cursor.data = model;
    cursor.size = size;
    cursor.position = 0u;
    qwx_model_skip_space(&cursor);
    if (!qwx_nfa_parse_particle(parser, nfa, &cursor, start, accept))
        goto failure;
    qwx_model_skip_space(&cursor);
    if (cursor.position != cursor.size) {
        qwx_fail(parser, QW_XML_ERROR_FORMAT,
                 "Stored DTD content model has trailing data");
        goto failure;
    }
    return 1;

failure:
    free(nfa->states);
    free(nfa->edges);
    memset(nfa, 0, sizeof(*nfa));
    return 0;
}

static int qwx_nfa_epsilon_closure(QwXmlParser *parser, const QwXmlNfa *nfa,
                                   uint8_t *active, int *queue,
                                   size_t *steps, size_t *out_count)
{
    size_t head = 0u;
    size_t tail = 0u;
    size_t i;
    for (i = 0u; i < nfa->state_count; ++i)
        if (active[i]) queue[tail++] = (int)i;
    while (head < tail) {
        int state = queue[head++];
        int edge_index;
        for (edge_index = nfa->states[state].first_edge; edge_index >= 0;
             edge_index = nfa->edges[edge_index].next) {
            const QwXmlNfaEdge *edge = &nfa->edges[edge_index];
            if (++*steps > 10000000u)
                return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                                "DTD validation operation limit exceeded");
            if (!edge->label_size && !active[edge->to]) {
                active[edge->to] = 1u;
                queue[tail++] = edge->to;
            }
        }
    }
    if (out_count) *out_count = tail;
    return 1;
}

static int qwx_validate_deterministic_content_model(
    QwXmlParser *parser, const QwXmlElementDecl *declaration)
{
    QwXmlNfa nfa;
    uint8_t *active = NULL;
    int *queue = NULL;
    int start;
    int accept;
    size_t state;
    size_t closure_count;
    size_t steps = 0u;
    int ok = 0;
    if (!qwx_nfa_compile(parser, declaration->content_model,
                         &nfa, &start, &accept)) return 0;
    (void)start;
    (void)accept;
    active = (uint8_t *)calloc(nfa.state_count, 1u);
    queue = (int *)malloc(nfa.state_count * sizeof(*queue));
    if (!active || !queue) {
        qwx_fail(parser, QW_XML_ERROR_OUT_OF_MEMORY,
                 "Could not allocate DTD determinism state");
        goto cleanup;
    }
    for (state = 0u; state < nfa.state_count; ++state) {
        size_t head = 0u;
        int left_state;
        active[state] = 1u;
        queue[0] = (int)state;
        closure_count = 1u;
        while (head < closure_count) {
            int closure_state = queue[head++];
            int edge_index;
            for (edge_index = nfa.states[closure_state].first_edge;
                 edge_index >= 0;
                 edge_index = nfa.edges[edge_index].next) {
                const QwXmlNfaEdge *edge = &nfa.edges[edge_index];
                if (++steps > 10000000u) {
                    qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                             "DTD determinism operation limit exceeded");
                    goto cleanup;
                }
                if (!edge->label_size && !active[edge->to]) {
                    active[edge->to] = 1u;
                    queue[closure_count++] = edge->to;
                }
            }
        }
        for (size_t left_index = 0u; left_index < closure_count; ++left_index) {
            int left_edge_index;
            left_state = queue[left_index];
            if (!active[left_state]) continue;
            for (left_edge_index = nfa.states[left_state].first_edge;
                 left_edge_index >= 0;
                 left_edge_index = nfa.edges[left_edge_index].next) {
                const QwXmlNfaEdge *left = &nfa.edges[left_edge_index];
                size_t right_index;
                if (!left->label_size) continue;
                for (right_index = left_index;
                     right_index < closure_count; ++right_index) {
                    int right_edge_index;
                    int right_state = queue[right_index];
                    if (!active[right_state]) continue;
                    for (right_edge_index = nfa.states[right_state].first_edge;
                         right_edge_index >= 0;
                         right_edge_index = nfa.edges[right_edge_index].next) {
                        const QwXmlNfaEdge *right =
                            &nfa.edges[right_edge_index];
                        if (right_state == left_state &&
                            right_edge_index == left_edge_index) continue;
                        if (++steps > 10000000u) {
                            qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                                     "DTD determinism operation limit exceeded");
                            goto cleanup;
                        }
                        if (right->label_size == left->label_size &&
                            memcmp(nfa.model + right->label_start,
                                   nfa.model + left->label_start,
                                   left->label_size) == 0) {
                            qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                                     "DTD content model is nondeterministic");
                            goto cleanup;
                        }
                    }
                }
            }
        }
        for (head = 0u; head < closure_count; ++head)
            active[queue[head]] = 0u;
    }
    ok = 1;

cleanup:
    free(active);
    free(queue);
    free(nfa.states);
    free(nfa.edges);
    return ok;
}

static int qwx_validate_children_model(QwXmlParser *parser,
                                      const QwXmlElementDecl *declaration,
                                      const QwXmlNode *element)
{
    QwXmlNfa nfa;
    uint8_t *active = NULL;
    uint8_t *next = NULL;
    int *queue = NULL;
    int start;
    int accept;
    size_t steps = 0u;
    const QwXmlNode *child;
    int valid = 0;
    if (!qwx_nfa_compile(parser, declaration->content_model,
                         &nfa, &start, &accept)) return 0;
    active = (uint8_t *)calloc(nfa.state_count, 1u);
    next = (uint8_t *)calloc(nfa.state_count, 1u);
    queue = (int *)malloc(nfa.state_count * sizeof(*queue));
    if (!active || !next || !queue) {
        qwx_fail(parser, QW_XML_ERROR_OUT_OF_MEMORY,
                 "Could not allocate DTD validation state");
        goto cleanup;
    }
    active[start] = 1u;
    if (!qwx_nfa_epsilon_closure(parser, &nfa, active, queue, &steps, NULL))
        goto cleanup;
    for (child = element->first_child; child; child = child->next) {
        int state;
        if (child->kind != QW_XML_NODE_ELEMENT) continue;
        memset(next, 0, nfa.state_count);
        for (state = 0; (size_t)state < nfa.state_count; ++state) {
            int edge_index;
            if (!active[state]) continue;
            for (edge_index = nfa.states[state].first_edge; edge_index >= 0;
                 edge_index = nfa.edges[edge_index].next) {
                const QwXmlNfaEdge *edge = &nfa.edges[edge_index];
                const char *child_name = child->qualified_tag;
                if (++steps > 10000000u) {
                    qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                             "DTD validation operation limit exceeded");
                    goto cleanup;
                }
                if (edge->label_size && child_name &&
                    strlen(child_name) == edge->label_size &&
                    memcmp(nfa.model + edge->label_start, child_name,
                           edge->label_size) == 0)
                    next[edge->to] = 1u;
            }
        }
        {
            uint8_t *swap = active;
            active = next;
            next = swap;
        }
            if (!qwx_nfa_epsilon_closure(parser, &nfa, active,
                                         queue, &steps, NULL)) goto cleanup;
    }
    valid = active[accept] != 0u;

cleanup:
    free(active);
    free(next);
    free(queue);
    free(nfa.states);
    free(nfa.edges);
    if (!valid && parser->error && parser->error->code == QW_XML_ERROR_NONE)
        qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                 "Element children do not match the declared DTD content model");
    return valid;
}

static int qwx_xml_space(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int qwx_valid_name_slice(const char *value, size_t size, int nmtoken)
{
    size_t position = 0u;
    int first = 1;
    if (!value || !size) return 0;
    while (position < size) {
        size_t next = position;
        uint32_t cp;
        if (!qwx_decode_utf8((const uint8_t *)value, size, &next, &cp) ||
            !(first && !nmtoken ? qwx_name_start(cp) : qwx_name_char(cp)))
            return 0;
        first = 0;
        position = next;
    }
    return 1;
}

static int qwx_enum_contains(const char *enumeration, const char *value,
                             size_t value_size)
{
    const char *cursor = enumeration;
    if (!enumeration) return 0;
    while (*cursor) {
        const char *start;
        const char *end;
        while (*cursor == '|') ++cursor;
        start = cursor;
        while (*cursor && *cursor != '|') ++cursor;
        end = cursor;
        if ((size_t)(end - start) == value_size &&
            memcmp(start, value, value_size) == 0) return 1;
        if (*cursor == '|') ++cursor;
    }
    return 0;
}

static int qwx_has_notation(const QwXmlParser *parser,
                            const char *name, size_t size)
{
    size_t i;
    for (i = 0u; i < parser->notation_decl_count; ++i)
        if (strlen(parser->notation_decls[i].name) == size &&
            memcmp(parser->notation_decls[i].name, name, size) == 0) return 1;
    return 0;
}

static int qwx_value_set_add(QwXmlParser *parser, QwXmlValueSet *set,
                             const char *value, size_t size)
{
    const char **grown;
    size_t capacity;
    char *copy = qwx_duplicate(parser, value, size);
    if (!copy) return 0;
    if (set->count == set->capacity) {
        capacity = set->capacity ? set->capacity * 2u : 16u;
        if (capacity > QW_XML_MAX_NODES) capacity = QW_XML_MAX_NODES;
        if (capacity <= set->capacity) {
            qwx_release(parser, copy, size + 1u);
            return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                            "DTD ID and IDREF value limit exceeded");
        }
        grown = (const char **)realloc(set->values,
                                       capacity * sizeof(*set->values));
        if (!grown) {
            qwx_release(parser, copy, size + 1u);
            return qwx_fail(parser, QW_XML_ERROR_OUT_OF_MEMORY,
                            "Could not grow DTD ID and IDREF table");
        }
        set->values = grown;
        set->capacity = capacity;
    }
    set->values[set->count++] = copy;
    return 1;
}

static int qwx_validate_attribute_value(QwXmlParser *parser,
                                        const QwXmlAttributeDecl *declaration,
                                        const char *value, int instance_value,
                                        int collect_ids,
                                        QwXmlValueSet *ids,
                                        QwXmlValueSet *idrefs)
{
    size_t position = 0u;
    size_t token_count = 0u;
    int plural = declaration->type == QW_XML_ATTR_IDREFS ||
                 declaration->type == QW_XML_ATTR_ENTITIES ||
                 declaration->type == QW_XML_ATTR_NMTOKENS;
    if (declaration->type == QW_XML_ATTR_CDATA) return 1;
    while (value[position]) {
        size_t start;
        size_t size;
        int is_name = declaration->type == QW_XML_ATTR_ID ||
                      declaration->type == QW_XML_ATTR_IDREF ||
                      declaration->type == QW_XML_ATTR_IDREFS ||
                      declaration->type == QW_XML_ATTR_ENTITY ||
                      declaration->type == QW_XML_ATTR_ENTITIES ||
                      declaration->type == QW_XML_ATTR_NOTATION;
        while (qwx_xml_space((unsigned char)value[position])) ++position;
        if (!value[position]) break;
        start = position;
        while (value[position] && !qwx_xml_space((unsigned char)value[position]))
            ++position;
        size = position - start;
        if (!qwx_valid_name_slice(value + start, size, !is_name))
            return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                            "DTD attribute value contains an invalid token");
        ++token_count;
        if (!plural && token_count > 1u)
            return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                            "DTD attribute value requires exactly one token");
        switch (declaration->type) {
        case QW_XML_ATTR_ID:
            if (collect_ids && !qwx_value_set_add(parser, ids,
                    value + start, size)) return 0;
            break;
        case QW_XML_ATTR_IDREF:
        case QW_XML_ATTR_IDREFS:
            if (collect_ids && !qwx_value_set_add(parser, idrefs,
                    value + start, size)) return 0;
            break;
        case QW_XML_ATTR_ENTITY:
        case QW_XML_ATTR_ENTITIES: {
            if (instance_value) {
                QwXmlEntity *entity = qwx_find_entity(parser, value + start,
                                                      size, 0);
                if (!entity || !entity->unparsed)
                    return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                                    "ENTITY attribute does not name an unparsed entity");
            }
            break;
        }
        case QW_XML_ATTR_ENUMERATION:
            if (!qwx_enum_contains(declaration->enumeration,
                                   value + start, size))
                return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                                "Attribute value is outside its DTD enumeration");
            break;
        case QW_XML_ATTR_NOTATION:
            if (!qwx_enum_contains(declaration->enumeration,
                                   value + start, size) ||
                !qwx_has_notation(parser, value + start, size))
                return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                                "NOTATION attribute value is not a declared notation");
            break;
        default:
            break;
        }
    }
    if (!token_count)
        return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                        "DTD tokenized attribute value is empty");
    return 1;
}

static int qwx_mixed_model_has(const char *model, const char *name)
{
    QwXmlModelCursor cursor;
    cursor.data = model;
    cursor.size = strlen(model);
    cursor.position = 0u;
    qwx_model_skip_space(&cursor);
    if (cursor.position >= cursor.size ||
        cursor.data[cursor.position++] != '(') return 0;
    qwx_model_skip_space(&cursor);
    if (cursor.position + 7u > cursor.size ||
        memcmp(cursor.data + cursor.position, "#PCDATA", 7u) != 0) return 0;
    cursor.position += 7u;
    qwx_model_skip_space(&cursor);
    while (cursor.position < cursor.size &&
           cursor.data[cursor.position] == '|') {
        size_t start;
        size_t size;
        ++cursor.position;
        qwx_model_skip_space(&cursor);
        if (!qwx_model_read_name(&cursor, &start, &size)) return 0;
        if (strlen(name) == size && memcmp(cursor.data + start, name, size) == 0)
            return 1;
        qwx_model_skip_space(&cursor);
    }
    return 0;
}

typedef struct QwXmlNameHashEntry {
    const char *name;
    size_t size;
    uint64_t hash;
} QwXmlNameHashEntry;

static int qwx_validate_mixed_model(QwXmlParser *parser, const char *model)
{
    QwXmlModelCursor cursor;
    QwXmlNameHashEntry *entries;
    size_t capacity = 8u;
    size_t model_size = strlen(model);
    cursor.data = model;
    cursor.size = model_size;
    cursor.position = 0u;
    if (model_size > 262144u)
        return qwx_fail(parser, QW_XML_ERROR_RESOURCE_LIMIT,
                        "DTD mixed content model exceeds the validation limit");
    while (capacity < model_size * 2u) capacity *= 2u;
    entries = (QwXmlNameHashEntry *)calloc(capacity, sizeof(*entries));
    if (!entries)
        return qwx_fail(parser, QW_XML_ERROR_OUT_OF_MEMORY,
                        "Could not allocate mixed content validation state");
    qwx_model_skip_space(&cursor);
    if (cursor.position >= cursor.size || cursor.data[cursor.position++] != '(') {
        free(entries);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "Stored mixed content model is malformed");
    }
    qwx_model_skip_space(&cursor);
    if (cursor.position + 7u > cursor.size ||
        memcmp(cursor.data + cursor.position, "#PCDATA", 7u) != 0) {
        free(entries);
        return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                        "Stored mixed content model lacks #PCDATA");
    }
    cursor.position += 7u;
    qwx_model_skip_space(&cursor);
    while (cursor.position < cursor.size &&
           cursor.data[cursor.position] == '|') {
        size_t start;
        size_t size;
        size_t i;
        uint64_t hash = UINT64_C(1469598103934665603);
        ++cursor.position;
        qwx_model_skip_space(&cursor);
        if (!qwx_model_read_name(&cursor, &start, &size)) {
            free(entries);
            return qwx_fail(parser, QW_XML_ERROR_FORMAT,
                            "Stored mixed content model has an invalid name");
        }
        for (i = 0u; i < size; ++i) {
            hash ^= (uint8_t)cursor.data[start + i];
            hash *= UINT64_C(1099511628211);
        }
        i = (size_t)hash & (capacity - 1u);
        while (entries[i].name) {
            if (entries[i].hash == hash && entries[i].size == size &&
                memcmp(entries[i].name, cursor.data + start, size) == 0) {
                free(entries);
                return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                                "Mixed DTD content model repeats an element type");
            }
            i = (i + 1u) & (capacity - 1u);
        }
        entries[i].name = cursor.data + start;
        entries[i].size = size;
        entries[i].hash = hash;
        qwx_model_skip_space(&cursor);
    }
    free(entries);
    return 1;
}

static int qwx_validate_dtd_element(QwXmlParser *parser, QwXmlNode *node,
                                    QwXmlValueSet *ids,
                                    QwXmlValueSet *idrefs)
{
    QwXmlElementDecl *declaration = qwx_find_element_decl(parser,
                                                          node->qualified_tag);
    size_t i;
    QwXmlNode *child;
    if (!declaration)
        return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                        "Document contains an element type not declared in the DTD");
    for (i = 0u; i < parser->attribute_decl_count; ++i) {
        QwXmlAttributeDecl *attribute_decl = &parser->attribute_decls[i];
        const char *value = NULL;
        int specified = 0;
        if (strcmp(attribute_decl->element_name, node->qualified_tag) != 0)
            continue;
        for (size_t j = 0u; j < node->attribute_count; ++j) {
            if (strcmp(node->attributes[j].name, attribute_decl->name) == 0) {
                value = node->attributes[j].value;
                specified = node->attributes[j].specified;
                break;
            }
        }
        if (parser->standalone_yes && attribute_decl->external_markup &&
            attribute_decl->default_value && !specified)
            return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                            "Standalone document depends on an external default attribute");
        if (!value && attribute_decl->default_kind == QW_XML_DEFAULT_REQUIRED)
            return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                            "Required DTD attribute is missing");
        if (value && attribute_decl->default_kind == QW_XML_DEFAULT_FIXED &&
            attribute_decl->default_value &&
            strcmp(value, attribute_decl->default_value) != 0)
            return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                            "DTD #FIXED attribute value differs from its default");
        if (value && !qwx_validate_attribute_value(parser, attribute_decl,
                value, 1, 1, ids, idrefs)) return 0;
    }

    if (declaration->content_kind == QW_XML_CONTENT_EMPTY) {
        if (node->first_child)
            return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                            "Element declared EMPTY contains content");
    } else if (declaration->content_kind == QW_XML_CONTENT_MIXED) {
        for (child = node->first_child; child; child = child->next)
            if (child->kind == QW_XML_NODE_ELEMENT &&
                !qwx_mixed_model_has(declaration->content_model,
                                     child->qualified_tag))
                return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                                "Element child is not allowed by the mixed content model");
    } else if (declaration->content_kind == QW_XML_CONTENT_CHILDREN) {
        for (child = node->first_child; child; child = child->next) {
            if (child->kind != QW_XML_NODE_TEXT || !child->text) continue;
            if (parser->standalone_yes && declaration->external_markup &&
                child->is_whitespace)
                return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                                "Standalone document has whitespace governed by an external element declaration");
            if (!child->is_whitespace || child->is_cdata)
                return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                                "Element-only content contains character data outside ignorable whitespace");
        }
        if (!qwx_validate_children_model(parser, declaration, node)) return 0;
    }
    for (child = node->first_child; child; child = child->next)
        if (child->kind == QW_XML_NODE_ELEMENT &&
            !qwx_validate_dtd_element(parser, child, ids, idrefs)) return 0;
    return 1;
}

static int qwx_value_pointer_compare(const void *left, const void *right)
{
    const char *const *a = (const char *const *)left;
    const char *const *b = (const char *const *)right;
    return strcmp(*a, *b);
}

static int qwx_value_set_contains(const QwXmlValueSet *set, const char *value)
{
    size_t low = 0u;
    size_t high = set->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2u;
        int order = strcmp(set->values[middle], value);
        if (!order) return 1;
        if (order < 0) low = middle + 1u;
        else high = middle;
    }
    return 0;
}

QW_DATA_LOCAL int qwx_validate_dtd(QwXmlParser *parser)
{
    QwXmlNode *root;
    QwXmlValueSet ids = {0};
    QwXmlValueSet idrefs = {0};
    size_t i;
    int ok = 0;
    if (!parser->document_type_seen || !parser->doctype_name)
        return qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                        "DTD validation was requested for a document without a DOCTYPE");
    root = qwdata_generic_xml_root(parser->root);
    if (!root || strcmp(parser->doctype_name, root->qualified_tag) != 0) {
        qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                 "DOCTYPE root name does not match the document element");
        goto cleanup;
    }
    for (i = 0u; i < parser->element_decl_count; ++i) {
        if (parser->element_decls[i].content_kind == QW_XML_CONTENT_CHILDREN &&
            !qwx_validate_deterministic_content_model(parser,
                &parser->element_decls[i])) goto cleanup;
        if (parser->element_decls[i].content_kind == QW_XML_CONTENT_MIXED &&
            !qwx_validate_mixed_model(parser,
                parser->element_decls[i].content_model)) goto cleanup;
    }
    for (i = 0u; i < parser->attribute_decl_count; ++i) {
        QwXmlAttributeDecl *decl = &parser->attribute_decls[i];
        size_t j;
        size_t id_count = 0u;
        size_t notation_count = 0u;
        for (j = 0u; j < parser->attribute_decl_count; ++j) {
            QwXmlAttributeDecl *other = &parser->attribute_decls[j];
            if (strcmp(decl->element_name, other->element_name) != 0) continue;
            if (other->type == QW_XML_ATTR_ID) ++id_count;
            if (other->type == QW_XML_ATTR_NOTATION) ++notation_count;
        }
        if (id_count > 1u) {
            qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                     "An element type has more than one ID attribute");
            goto cleanup;
        }
        if (notation_count > 1u) {
            qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                     "An element type has more than one NOTATION attribute");
            goto cleanup;
        }
        if (decl->type == QW_XML_ATTR_NOTATION) {
            QwXmlElementDecl *element_decl = qwx_find_element_decl(parser,
                                            decl->element_name);
            if (element_decl &&
                element_decl->content_kind == QW_XML_CONTENT_EMPTY) {
                qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                         "NOTATION attribute cannot be declared on an EMPTY element");
                goto cleanup;
            }
        }
        if (decl->type == QW_XML_ATTR_ID &&
            decl->default_kind != QW_XML_DEFAULT_REQUIRED &&
            decl->default_kind != QW_XML_DEFAULT_IMPLIED) {
            qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                     "An ID attribute must be #REQUIRED or #IMPLIED");
            goto cleanup;
        }
        if (decl->type == QW_XML_ATTR_NOTATION && decl->enumeration) {
            const char *cursor = decl->enumeration;
            while (*cursor) {
                const char *start;
                const char *end;
                while (*cursor == '|') ++cursor;
                start = cursor;
                while (*cursor && *cursor != '|') ++cursor;
                end = cursor;
                if (end > start && !qwx_has_notation(parser, start,
                                                     (size_t)(end - start))) {
                    qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                             "NOTATION attribute names an undeclared notation");
                    goto cleanup;
                }
            }
        }
        if (decl->default_value &&
            !qwx_validate_attribute_value(parser, decl,
                decl->default_value, 0, 0, NULL, NULL)) goto cleanup;
    }
    for (i = 0u; i < parser->entity_count; ++i) {
        QwXmlEntity *entity = &parser->entities[i];
        if (parser->standalone_yes && !entity->parameter &&
            entity->external_markup && entity->referenced) {
            qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                     "Standalone document references an externally declared entity");
            goto cleanup;
        }
        if (entity->unparsed && entity->notation_name &&
            !qwx_has_notation(parser, entity->notation_name,
                              strlen(entity->notation_name))) {
            qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                     "Unparsed entity refers to an undeclared notation");
            goto cleanup;
        }
    }
    if (!qwx_validate_dtd_element(parser, root, &ids, &idrefs)) goto cleanup;
    if (ids.count > 1u)
        qsort(ids.values, ids.count, sizeof(*ids.values), qwx_value_pointer_compare);
    if (idrefs.count > 1u)
        qsort(idrefs.values, idrefs.count, sizeof(*idrefs.values), qwx_value_pointer_compare);
    for (i = 1u; i < ids.count; ++i) {
        if (strcmp(ids.values[i - 1u], ids.values[i]) == 0) {
            qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                     "ID attribute values must be unique");
            goto cleanup;
        }
    }
    for (i = 0u; i < idrefs.count; ++i) {
        if (!qwx_value_set_contains(&ids, idrefs.values[i])) {
            qwx_fail(parser, QW_XML_ERROR_VALIDITY,
                     "IDREF value does not match an ID attribute");
            goto cleanup;
        }
    }
    ok = 1;

cleanup:
    for (i = 0u; i < ids.count; ++i)
        qwx_release(parser, (void *)ids.values[i], strlen(ids.values[i]) + 1u);
    for (i = 0u; i < idrefs.count; ++i)
        qwx_release(parser, (void *)idrefs.values[i], strlen(idrefs.values[i]) + 1u);
    free(ids.values);
    free(idrefs.values);
    return ok;
}

static int qwx_ncname_part(const char *name, size_t size)
{
    size_t position = 0u;
    int first = 1;
    if (!name || !size) return 0;
    while (position < size) {
        size_t next = position;
        uint32_t cp;
        if (!qwx_decode_utf8((const uint8_t *)name, size, &next, &cp) ||
            cp == ':' || !(first ? qwx_name_start(cp) : qwx_name_char(cp)))
            return 0;
        first = 0;
        position = next;
    }
    return 1;
}

QW_DATA_LOCAL int qwx_qname_parts(const char *name, size_t *prefix_size,
                           size_t *local_start)
{
    const char *colon;
    size_t size;
    if (!name) return 0;
    size = strlen(name);
    colon = strchr(name, ':');
    if (!colon) {
        if (!qwx_ncname_part(name, size)) return 0;
        if (prefix_size) *prefix_size = 0u;
        if (local_start) *local_start = 0u;
        return 1;
    }
    if (strchr(colon + 1, ':') || colon == name || !colon[1]) return 0;
    if (!qwx_ncname_part(name, (size_t)(colon - name)) ||
        !qwx_ncname_part(colon + 1, strlen(colon + 1))) return 0;
    if (prefix_size) *prefix_size = (size_t)(colon - name);
    if (local_start) *local_start = (size_t)(colon - name) + 1u;
    return 1;
}

static const char *qwx_namespace_binding(const QwXmlNode *node,
                                         const char *prefix,
                                         size_t prefix_size,
                                         int *found)
{
    const QwXmlNode *scope;
    if (found) *found = 0;
    for (scope = node; scope; scope = scope->parent) {
        size_t i;
        for (i = 0u; i < scope->attribute_count; ++i) {
            const char *name = scope->attributes[i].name;
            if (!prefix_size) {
                if (strcmp(name, "xmlns") == 0) {
                    if (found) *found = 1;
                    return scope->attributes[i].value;
                }
            } else if (strncmp(name, "xmlns:", 6u) == 0 &&
                       strlen(name + 6u) == prefix_size &&
                       memcmp(name + 6u, prefix, prefix_size) == 0) {
                if (found) *found = 1;
                return scope->attributes[i].value;
            }
        }
    }
    return NULL;
}

QW_DATA_LOCAL int qwx_resolve_node_namespaces(QwXmlParser *parser, QwXmlNode *node)
{
    QwXmlNode *child;
    size_t i;
    if (node->kind == QW_XML_NODE_ELEMENT) {
        size_t prefix_size = 0u;
        size_t local_start = 0u;
        const char *binding;
        int found = 0;
        if (!qwx_qname_parts(node->qualified_tag, &prefix_size, &local_start))
            return qwx_fail(parser, QW_XML_ERROR_NAMESPACE,
                            "XML element name is not a namespace QName");
        if (prefix_size && prefix_size == 5u &&
            memcmp(node->qualified_tag, "xmlns", 5u) == 0)
            return qwx_fail(parser, QW_XML_ERROR_NAMESPACE,
                            "The xmlns prefix cannot be used on an element");
        if (prefix_size && prefix_size == 3u &&
            memcmp(node->qualified_tag, "xml", 3u) == 0) {
            binding = QW_XML_NS_XML;
            found = 1;
        } else {
            binding = qwx_namespace_binding(node,
                prefix_size ? node->qualified_tag : "", prefix_size, &found);
        }
        if (prefix_size && !found)
            return qwx_fail(parser, QW_XML_ERROR_NAMESPACE,
                            "XML element uses an undeclared namespace prefix");
        if (binding && *binding) {
            node->namespace_uri = qwx_duplicate(parser, binding, strlen(binding));
            if (!node->namespace_uri) return 0;
        }
        if (strcmp(node->tag, node->qualified_tag + local_start) != 0) {
            char *local = qwx_duplicate(parser,
                node->qualified_tag + local_start,
                strlen(node->qualified_tag + local_start));
            if (!local) return 0;
            qwx_release(parser, node->tag, strlen(node->tag) + 1u);
            node->tag = local;
        }

        /* Namespace declarations are attributes in the reserved XMLNS URI. */
        for (i = 0u; i < node->attribute_count; ++i) {
            QwXmlAttribute *attribute = &node->attributes[i];
            size_t attr_prefix_size = 0u;
            size_t attr_local_start = 0u;
            const char *uri = NULL;
            if (!qwx_qname_parts(attribute->name, &attr_prefix_size,
                                 &attr_local_start))
                return qwx_fail(parser, QW_XML_ERROR_NAMESPACE,
                                "XML attribute name is not a namespace QName");
            attribute->local_name = qwx_duplicate(parser,
                attribute->name + attr_local_start,
                strlen(attribute->name + attr_local_start));
            if (!attribute->local_name) return 0;
            if (attr_prefix_size == 5u &&
                memcmp(attribute->name, "xmlns", 5u) == 0) {
                const char *declared_prefix = attribute->name + 6u;
                size_t declared_size = strlen(declared_prefix);
                const char *value = attribute->value;
                if (strcmp(declared_prefix, "xmlns") == 0 ||
                    strcmp(value, QW_XML_NS_XMLNS) == 0 ||
                    (strcmp(value, QW_XML_NS_XML) == 0 &&
                     strcmp(declared_prefix, "xml") != 0) ||
                    (strcmp(declared_prefix, "xml") == 0 &&
                     strcmp(value, QW_XML_NS_XML) != 0) ||
                    (declared_size && !*value))
                    return qwx_fail(parser, QW_XML_ERROR_NAMESPACE,
                                    "XML namespace declaration violates a reserved binding");
                uri = QW_XML_NS_XMLNS;
            } else if (strcmp(attribute->name, "xmlns") == 0) {
                const char *value = attribute->value;
                if (strcmp(value, QW_XML_NS_XMLNS) == 0 ||
                    strcmp(value, QW_XML_NS_XML) == 0)
                    return qwx_fail(parser, QW_XML_ERROR_NAMESPACE,
                                    "Default namespace cannot bind a reserved XML URI");
                uri = QW_XML_NS_XMLNS;
            } else if (attr_prefix_size) {
                if (attr_prefix_size == 3u &&
                    memcmp(attribute->name, "xml", 3u) == 0) {
                    uri = QW_XML_NS_XML;
                } else {
                    binding = qwx_namespace_binding(node, attribute->name,
                                                    attr_prefix_size, &found);
                    if (!found || !binding || !*binding)
                        return qwx_fail(parser, QW_XML_ERROR_NAMESPACE,
                                        "XML attribute uses an undeclared namespace prefix");
                    uri = binding;
                }
            }
            if (uri) {
                attribute->namespace_uri = qwx_duplicate(parser, uri,
                                                         strlen(uri));
                if (!attribute->namespace_uri) return 0;
            }
        }
        for (i = 0u; i < node->attribute_count; ++i) {
            size_t j;
            QwXmlAttribute *left = &node->attributes[i];
            for (j = 0u; j < i; ++j) {
                QwXmlAttribute *right = &node->attributes[j];
                if ((!left->namespace_uri && !right->namespace_uri) ||
                    (left->namespace_uri && right->namespace_uri &&
                     strcmp(left->namespace_uri, right->namespace_uri) == 0)) {
                    if (strcmp(left->local_name, right->local_name) == 0)
                        return qwx_fail(parser, QW_XML_ERROR_NAMESPACE,
                                        "XML start tag has duplicate expanded attribute names");
                }
            }
        }
    }
    for (child = node->first_child; child; child = child->next)
        if (!qwx_resolve_node_namespaces(parser, child)) return 0;
    return 1;
}
