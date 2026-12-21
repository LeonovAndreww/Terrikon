#include <assert.h>
#include <stdatomic.h>

#include <vlc_common.h>
#include <vlc/vlc.h>
#include <vlc_addons.h>
#include <vlc_variables.h>

#include "../../lib/libvlc_internal.h"

struct Observation
{
    atomic_uint found;
    vlc_sem_t finished;
    vlc_sem_t waiting;
};

static void Found(addons_manager_t *manager, addon_entry_t *entry)
{
    struct Observation *observation = manager->owner.sys;
    assert(entry->uuid[0] == 17);
    ++observation->found;
}

static void Finished(addons_manager_t *manager)
{
    struct Observation *observation = manager->owner.sys;
    vlc_sem_post(&observation->finished);
}

static void Changed(addons_manager_t *manager, addon_entry_t *entry)
{
    (void)manager;
    (void)entry;
}

static int Waiting(vlc_object_t *object, const char *name, vlc_value_t before,
                   vlc_value_t after, void *opaque)
{
    struct Observation *observation = opaque;
    (void)object;
    (void)name;
    (void)before;
    if (after.b_bool)
        vlc_sem_post(&observation->waiting);
    return VLC_SUCCESS;
}

int main(void)
{
    libvlc_instance_t *instance = libvlc_new(0, NULL);
    assert(instance);
    vlc_object_t *root = VLC_OBJECT(instance->p_libvlc_int);
    struct Observation observation;
    atomic_init(&observation.found, 0);
    vlc_sem_init(&observation.finished, 0);
    vlc_sem_init(&observation.waiting, 0);
    const struct addons_manager_owner owner = {&observation, Found, Finished, Changed};
    assert(var_Create(root, "fixture-addons-waiting", VLC_VAR_BOOL) == VLC_SUCCESS);
    var_AddCallback(root, "fixture-addons-waiting", Waiting, &observation);

    for (unsigned i = 0; i < 100; ++i)
    {
        addons_manager_t *manager = addons_manager_New(root, &owner);
        assert(manager);
        addons_manager_Gather(manager, "fixture:seed");
        addons_manager_Delete(manager);
    }

    addons_manager_t *manager = addons_manager_New(root, &owner);
    assert(manager);
    atomic_store(&observation.found, 0);
    // Completed callbacks from the immediate-close cases were synchronous
    // with their joins. Drain them before the next manager's assertions.
    while (!vlc_sem_timedwait(&observation.finished, vlc_tick_now()))
        ;

    addons_manager_Gather(manager, "fixture:seed");
    addons_manager_Gather(manager, "fixture:seed");
    vlc_sem_wait(&observation.finished);
    vlc_sem_wait(&observation.finished);
    assert(atomic_load(&observation.found) == 1);

    const addon_uuid_t uuid = { 17 };
    assert(addons_manager_Install(manager, uuid) == VLC_SUCCESS);
    vlc_sem_wait(&observation.waiting);
    assert(addons_manager_Remove(manager, uuid) == VLC_SUCCESS);
    addons_manager_Gather(manager, "fixture:wait");
    vlc_sem_wait(&observation.waiting);
    addons_manager_Gather(manager, "fixture:seed");
    addons_manager_Delete(manager); // Both workers interrupted, pending work dropped.
    assert(atomic_load(&observation.found) == 1);
    var_DelCallback(root, "fixture-addons-waiting", Waiting, &observation);
    libvlc_release(instance);
}
