// SPDX-License-Identifier: GPL-3.0-or-later
#include "Platform.h"

#ifdef _WIN32
#include <windows.h>
#include <string>
#if defined(__MINGW32__)
#include <pthread.h>
#endif
#else
#include <pthread.h>
#endif

namespace cam {

void setThreadName(std::thread &thread, const char *name)
{
#ifdef _WIN32
    // SetThreadDescription exists from Windows 10 1607; look it up so older
    // systems still start.
    using Fn = HRESULT(WINAPI *)(HANDLE, PCWSTR);
    static Fn fn = reinterpret_cast<Fn>(
        reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription")));
    if (!fn)
        return;
    std::wstring wide(name, name + std::char_traits<char>::length(name));
#if defined(__MINGW32__)
    // MinGW's std::thread runs on winpthreads; get the Win32 handle from it.
    HANDLE handle = static_cast<HANDLE>(pthread_gethandle(thread.native_handle()));
#else
    HANDLE handle = static_cast<HANDLE>(thread.native_handle());
#endif
    if (handle)
        fn(handle, wide.c_str());
#else
    pthread_setname_np(thread.native_handle(), name);
#endif
}

} // namespace cam
