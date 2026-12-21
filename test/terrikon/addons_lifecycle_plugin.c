#include <vlc_common.h>
#include <vlc_addons.h>
#include <vlc_interrupt.h>
#include <vlc_plugin.h>
#include <vlc_threads.h>
#include <vlc_variables.h>

static int WaitForStop(vlc_object_t *object)
{
    vlc_sem_t wait;
    vlc_sem_init(&wait, 0);
    var_SetBool(vlc_object_instance(object), "fixture-addons-waiting", false);
    var_SetBool(vlc_object_instance(object), "fixture-addons-waiting", true);
    return vlc_sem_wait_i11e(&wait) == 0 ? VLC_SUCCESS : VLC_EGENERIC;
}

static int Find(addons_finder_t *finder)
{
    if (!strcmp(finder->psz_uri, "fixture:wait"))
        return WaitForStop(VLC_OBJECT(finder));

    addon_entry_t *entry = addon_entry_New();
    if (!entry)
        return VLC_ENOMEM;
    entry->uuid[0] = 17;
    entry->e_type = ADDON_EXTENSION;
    ARRAY_APPEND(finder->entries, entry);
    return VLC_SUCCESS;
}

static int OpenFinder(vlc_object_t *object)
{
    addons_finder_t *finder = (addons_finder_t *)object;
    if (!finder->psz_uri || strncmp(finder->psz_uri, "fixture:", 8))
        return VLC_EGENERIC;
    finder->pf_find = Find;
    return VLC_SUCCESS;
}

static int Install(addons_storage_t *storage, addon_entry_t *entry)
{
    (void)entry;
    return WaitForStop(VLC_OBJECT(storage));
}

static int Catalog(addons_storage_t *storage, addon_entry_t **entries, int count)
{
    (void)storage;
    (void)entries;
    (void)count;
    return VLC_SUCCESS;
}

static int OpenStorage(vlc_object_t *object)
{
    addons_storage_t *storage = (addons_storage_t *)object;
    storage->pf_install = Install;
    storage->pf_remove = Install;
    storage->pf_catalog = Catalog;
    return VLC_SUCCESS;
}

vlc_module_begin()
    set_description("Add-ons lifecycle test module")
    set_capability("addons finder", 100)
    set_callback(OpenFinder)
    add_submodule()
    set_capability("addons storage", 100)
    add_shortcut("addons.store.install")
    set_callback(OpenStorage)
vlc_module_end()
