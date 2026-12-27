// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// This workaround is for GCC's emulated TLS and its POSIX thread model.
// The other MinGW thread models and LLVM's runtime do not use this pair
// of winpthreads keys.
#if defined(__MINGW32__) && defined(__GNUC__) && !defined(__clang__)
# include <cstddef>
# if defined(__GLIBCXX__)
#  include <bits/gthr.h>
#  include <_mingw.h>
#  if defined(_GLIBCXX_GCC_GTHR_POSIX_H)

// winpthreads switched from ascending to descending key order in
// mingw-w64 13 (8e06daa36d). __WINPTHREADS_VERSION did not change.
// Use the mingw-w64 release of a matching headers/runtime toolchain.
// A custom or mixed toolchain can explicitly set this to 0 or 1 after
// checking the linked runtime's key order and that GCC uses emutls.
// GCC 16 and later may use native TLS, so do not guess for them.
#   ifndef TERRIKON_MINGW_TLS_KEY_ORDER_WORKAROUND
#    if defined(__MINGW64_VERSION_MAJOR) && __MINGW64_VERSION_MAJOR > 0 \
        && __MINGW64_VERSION_MAJOR < 13 && __GNUC__ < 16
#     define TERRIKON_MINGW_TLS_KEY_ORDER_WORKAROUND 1
#    else
#     define TERRIKON_MINGW_TLS_KEY_ORDER_WORKAROUND 0
#    endif
#   endif

#   if TERRIKON_MINGW_TLS_KEY_ORDER_WORKAROUND
#    include <cxxabi.h>

/* With the old ascending order, Qt's per-thread objects can otherwise be
 * destroyed after libgcc has released their emulated TLS storage.
 * Create the destructor key before the first thread_local allocation.
 * Do not do this on the newer descending-order runtime. */
__attribute__((constructor(101))) static void createThreadExitKey()
{
    static char unused;
    abi::__cxa_thread_atexit([](void *) {}, &unused, nullptr);
}
#   endif
#  endif
# endif
#endif
