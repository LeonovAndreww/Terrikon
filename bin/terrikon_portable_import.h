/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_PORTABLE_IMPORT_H
#define TERRIKON_PORTABLE_IMPORT_H

#include <stdbool.h>
#include <wchar.h>

enum terrikon_profile_choice {
    TerrikonImportCancel,
    TerrikonImportSkip,
    TerrikonImportConfirm,
};

typedef enum terrikon_profile_choice (*terrikon_import_question)(bool config,
                                                                 bool library,
                                                                 void *);
bool terrikon_ImportPortableProfile(const wchar_t *profile,
                                    terrikon_import_question, void *);

#endif
