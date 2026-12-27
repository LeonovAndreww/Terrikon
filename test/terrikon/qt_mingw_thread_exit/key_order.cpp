// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone probe for the linked winpthreads runtime, not its headers.
#include <windows.h>
#include <pthread.h>

#include <atomic>
#include <cstdio>
#include <cstring>

namespace {

pthread_key_t keys[2];
int tokens[2] = {0, 1};
int order[2] = {-1, -1};
std::atomic<unsigned> calls{0};
HANDLE nativeThread = nullptr;

void record(void *value)
{
    const unsigned index = calls.fetch_add(1);
    if (index < 2)
        order[index] = *static_cast<int *>(value);
}

void *worker(void *)
{
    const HANDLE process = GetCurrentProcess();
    if (!DuplicateHandle(process, GetCurrentThread(), process, &nativeThread,
                         SYNCHRONIZE, FALSE, 0))
        return nullptr;
    if (pthread_setspecific(keys[0], &tokens[0]) ||
        pthread_setspecific(keys[1], &tokens[1]))
        return nullptr;
    return &tokens[0];
}

}

int main(int argc, char **argv)
{
    if (argc > 2 || (argc == 2 && std::strcmp(argv[1], "ascending") &&
                     std::strcmp(argv[1], "descending")))
    {
        std::fputs("usage: key_order [ascending|descending]\n", stderr);
        return 2;
    }
    if (pthread_key_create(&keys[0], record) ||
        pthread_key_create(&keys[1], record))
        return 2;

    pthread_t thread;
    void *result = nullptr;
    if (pthread_create(&thread, nullptr, worker, nullptr) ||
        pthread_join(thread, &result) || !nativeThread)
        return 2;
    const DWORD wait = WaitForSingleObject(nativeThread, INFINITE);
    CloseHandle(nativeThread);
    pthread_key_delete(keys[0]);
    pthread_key_delete(keys[1]);
    if (!result || wait != WAIT_OBJECT_0 || calls.load() != 2 ||
        order[0] < 0 || order[1] < 0 || order[0] == order[1])
        return 2;

    const char *direction = keys[order[0]] < keys[order[1]] ?
                            "ascending" : "descending";
    std::printf("winpthreads key destructor order: %s\n", direction);
    return argc == 2 && std::strcmp(argv[1], direction) ? 1 : 0;
}
