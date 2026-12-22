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
enum terrikon_import_result {
    TerrikonImportReady = 0,
    TerrikonImportSettingsPending = 1 << 0,
    TerrikonImportLibraryPending = 1 << 1,
    TerrikonImportFailed = 1 << 2,
};

/* Keep pending settings/library destinations absent until the next attempt. */
unsigned terrikon_ImportPortableProfile(const wchar_t *profile,
                                        terrikon_import_question, void *);

#define TERRIKON_PENDING_CONFIG L"vlcrc-import-pending"

#endif
