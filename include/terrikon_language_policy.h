/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_LANGUAGE_POLICY_H
#define TERRIKON_LANGUAGE_POLICY_H

#include <stdbool.h>
#include <wchar.h>

#define TERRIKON_LANGUAGE_CAPACITY 12

enum terrikon_language_result {
    TerrikonLanguageValid,
    TerrikonLanguageMissing,
    TerrikonLanguageInvalid,
    TerrikonLanguageUnreadable,
};

static inline bool terrikon_valid_language(const wchar_t *language)
{
    if (wcscmp(language, L"auto") == 0)
        return true;
    unsigned letters = 0;
    while (language[letters] >= L'a' && language[letters] <= L'z')
        ++letters;
    if (letters < 2 || letters > 3)
        return false;
    language += letters;
    if (*language == L'\0')
        return true;
    return language[0] == L'_' && language[1] >= L'A' && language[1] <= L'Z'
           && language[2] >= L'A' && language[2] <= L'Z' && language[3] == L'\0';
}

typedef enum terrikon_language_result (*terrikon_read_language)(void *opaque, bool legacy,
                                                               wchar_t *language);
typedef bool (*terrikon_write_language)(void *opaque, const wchar_t *language);

// "auto" is a real saved choice, not absence. Never consult the legacy
// store for a portable copy or over any existing Terrikon choice.
static inline void terrikon_choose_language(bool installed, terrikon_read_language read,
                                           terrikon_write_language write, void *opaque,
                                           wchar_t *language)
{
    const enum terrikon_language_result current = read(opaque, false, language);
    if (current == TerrikonLanguageValid)
        return;
    wcscpy(language, L"auto");
    if (!installed || current != TerrikonLanguageMissing)
        return;

    const enum terrikon_language_result legacy = read(opaque, true, language);
    if (legacy != TerrikonLanguageValid)
        wcscpy(language, L"auto");
    // A temporarily inaccessible legacy store can be retried next time.
    if (legacy != TerrikonLanguageUnreadable)
        write(opaque, language);
}

#endif
