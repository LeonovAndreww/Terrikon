/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon_language_policy.h"

#include <assert.h>

struct Stores {
    enum terrikon_language_result own, legacy;
    wchar_t saved[TERRIKON_LANGUAGE_CAPACITY];
    unsigned legacyReads, writes;
};

static enum terrikon_language_result read_language(void *opaque, bool legacy, wchar_t *out)
{
    struct Stores *stores = opaque;
    if (legacy)
    {
        ++stores->legacyReads;
        if (stores->legacy == TerrikonLanguageValid)
            wcscpy(out, L"ru");
        return stores->legacy;
    }
    if (stores->own == TerrikonLanguageValid)
        wcscpy(out, stores->saved);
    return stores->own;
}

static bool write_language(void *opaque, const wchar_t *value)
{
    struct Stores *stores = opaque;
    assert(stores->own == TerrikonLanguageMissing);
    ++stores->writes;
    wcscpy(stores->saved, value);
    stores->own = TerrikonLanguageValid;
    return true;
}

int main(void)
{
    wchar_t result[TERRIKON_LANGUAGE_CAPACITY];
    struct Stores stores = {.own = TerrikonLanguageMissing, .legacy = TerrikonLanguageValid};
    terrikon_choose_language(true, read_language, write_language, &stores, result);
    assert(wcscmp(result, L"ru") == 0 && stores.legacyReads == 1 && stores.writes == 1);

    wcscpy(stores.saved, L"auto"); // an explicit reset
    terrikon_choose_language(true, read_language, write_language, &stores, result);
    assert(wcscmp(result, L"auto") == 0 && stores.legacyReads == 1 && stores.writes == 1);

    stores = (struct Stores){.own = TerrikonLanguageMissing, .legacy = TerrikonLanguageValid};
    terrikon_choose_language(false, read_language, write_language, &stores, result);
    assert(wcscmp(result, L"auto") == 0 && stores.legacyReads == 0 && stores.writes == 0);

    stores = (struct Stores){.own = TerrikonLanguageValid, .legacy = TerrikonLanguageValid, .saved = L"zh_TW"};
    terrikon_choose_language(false, read_language, write_language, &stores, result);
    assert(wcscmp(result, L"zh_TW") == 0 && stores.legacyReads == 0 && stores.writes == 0);

    stores = (struct Stores){.own = TerrikonLanguageMissing, .legacy = TerrikonLanguageMissing};
    terrikon_choose_language(true, read_language, write_language, &stores, result);
    assert(wcscmp(result, L"auto") == 0 && stores.legacyReads == 1 && stores.writes == 1);
    terrikon_choose_language(true, read_language, write_language, &stores, result);
    assert(stores.legacyReads == 1 && stores.writes == 1);

    stores = (struct Stores){.own = TerrikonLanguageMissing, .legacy = TerrikonLanguageUnreadable};
    terrikon_choose_language(true, read_language, write_language, &stores, result);
    assert(wcscmp(result, L"auto") == 0 && stores.legacyReads == 1 && stores.writes == 0);
    stores.legacy = TerrikonLanguageInvalid;
    terrikon_choose_language(true, read_language, write_language, &stores, result);
    assert(wcscmp(result, L"auto") == 0 && stores.legacyReads == 2 && stores.writes == 1);

    stores = (struct Stores){.own = TerrikonLanguageInvalid, .legacy = TerrikonLanguageValid};
    terrikon_choose_language(true, read_language, write_language, &stores, result);
    assert(wcscmp(result, L"auto") == 0 && stores.legacyReads == 0 && stores.writes == 0);
    assert(terrikon_valid_language(L"ru") && terrikon_valid_language(L"pt_BR"));
    assert(!terrikon_valid_language(L"automatic") && !terrikon_valid_language(L"ru=ru"));
}
