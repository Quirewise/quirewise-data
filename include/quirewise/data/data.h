#ifndef QUIREWISE_DATA_DATA_H
#define QUIREWISE_DATA_DATA_H

/*
 * Quirewise::Data - structured-data provider for the v0.4 contract.
 *
 * The implementation bridges the restored v0.3 data codec. It is a T2/B
 * provider: structured text is projected into the Flow view as a code block
 * carrying the source language, and written back by parsing that block with the
 * legacy data model. No third-party runtime is used.
 */

#include "quirewise/core/core.h"

#ifdef __cplusplus
extern "C" {
#endif

QW_API const QwProvider *quirewise_data_provider(void);
QW_API QwStatus quirewise_data_register(QwError *error);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_DATA_DATA_H */
