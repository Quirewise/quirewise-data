#ifndef QUIREWISE_DATA_PAGE_DOCUMENT_INTERNAL_H
#define QUIREWISE_DATA_PAGE_DOCUMENT_INTERNAL_H

#include "quirewise/types/page.h"

int qwdata_generic_page_document_from_document(const QwPageDocument *source,
                                      QwPageDocument *out_page_document);
int qwdata_generic_page_document_validate(const QwPageDocument *document);
void qwdata_generic_page_document_dispose(QwPageDocument *document);
int qwdata_generic_page_document_acquire(const QwPageDocument *document,
                             size_t index,
                             QwPageImage *out_page);
void qwdata_generic_page_document_release(const QwPageDocument *document,
                              QwPageImage *page);

#endif
