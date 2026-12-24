/*****************************************************************************
 * media_trash.hpp: move only the confirmed media file to the system trash
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *****************************************************************************/

#ifndef TERRIKON_MEDIA_TRASH_HPP
#define TERRIKON_MEDIA_TRASH_HPP

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUrl>
#include <QOperatingSystemVersion>
#ifdef _WIN32
# include <windows.h>
# include <shlobj.h>
# include <shobjidl.h>
# include <shellapi.h>
# include <sherrors.h>
# include <atomic>
#endif

namespace terrikon {

enum class MediaTrashResult { Changed, Failed, Moved, GoneUnconfirmed, Cancelled, NotMoved };

inline QString trashableMediaPath(const QString &mrl)
{
    const QUrl url(mrl, QUrl::StrictMode);
    if (!url.isValid() || !url.isLocalFile() || url.hasQuery() || url.hasFragment())
        return {};
    const QString path = url.toLocalFile();
    return QDir::isAbsolutePath(path) ? path : QString{};
}

#ifdef _WIN32
namespace trash_detail {
class Apartment
{
public:
    const HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

template<typename T> struct ComPtr
{
    T *ptr = nullptr;
    ~ComPtr() { if (ptr) ptr->Release(); }
    T *operator->() const { return ptr; }
};

class RecycleSink final : public IFileOperationProgressSink
{
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override
    {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != IID_IFileOperationProgressSink)
            return E_NOINTERFACE;
        *out = static_cast<IFileOperationProgressSink *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_refs; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const auto remaining = --m_refs;
        if (!remaining)
            delete this;
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT result) override { finishResult = result; return S_OK; }
    // Only the single requested file should be operated on.
    HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem *, LPCWSTR) override { return reject(); }
    HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem *, LPCWSTR, HRESULT, IShellItem *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem *, IShellItem *, LPCWSTR) override { return reject(); }
    HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem *, IShellItem *, LPCWSTR, HRESULT, IShellItem *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem *, IShellItem *, LPCWSTR) override { return reject(); }
    HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem *, IShellItem *, LPCWSTR, HRESULT, IShellItem *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem *, LPCWSTR) override { return reject(); }
    HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem *, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem *) override { return S_OK; }

    HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD flags, IShellItem *item) override
    {
        SFGAOF attributes = 0;
        if (!(flags & TSF_DELETE_RECYCLE_IF_POSSIBLE) || !item
            || FAILED(item->GetAttributes(SFGAO_FILESYSTEM | SFGAO_FOLDER, &attributes))
            || !(attributes & SFGAO_FILESYSTEM) || (attributes & SFGAO_FOLDER))
            return reject();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem *, HRESULT result, IShellItem *recycled) override
    {
        // The documented new item is null for a permanent deletion.
        postResult = result;
        confirmed = SUCCEEDED(result) && recycled != nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE UpdateProgress(UINT, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }

    bool confirmed = false;
    bool blocked = false;
    HRESULT postResult = S_OK;
    HRESULT finishResult = S_OK;

private:
    HRESULT reject()
    {
        blocked = true;
        return E_ABORT;
    }
    std::atomic<ULONG> m_refs{1};
};
} // namespace trash_detail

inline MediaTrashResult moveToWindowsTrash(const QString &path, quintptr owner)
{
    using namespace trash_detail;
    Apartment apartment;
    if (FAILED(apartment.result))
        return MediaTrashResult::Failed;

    ComPtr<IShellItem> item;
    const QString native = QDir::toNativeSeparators(path);
    const auto filepath = reinterpret_cast<LPCWSTR>(native.utf16());
    if (FAILED(SHCreateItemFromParsingName(filepath, nullptr, IID_IShellItem,
                                           reinterpret_cast<void **>(&item.ptr))) || !item.ptr)
        return MediaTrashResult::Failed;

    ComPtr<RecycleSink> sink{new RecycleSink};
    ComPtr<IFileOperation> operation;
    if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IFileOperation, reinterpret_cast<void **>(&operation.ptr)))
        || !operation.ptr)
        return MediaTrashResult::Failed;

    // Suppress the extra ordinary recycle confirmation, not the shell's
    // warning if it cannot recycle the file. Win7 implements ALLOWUNDO;
    // the explicit RECYCLEONDELETE flag was introduced in Windows 8.
    DWORD flags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING
                | FOF_NO_CONNECTED_ELEMENTS;
    if (QOperatingSystemVersion::current() >= QOperatingSystemVersion::Windows8)
        flags |= FOFX_RECYCLEONDELETE;
    if (FAILED(operation->SetOperationFlags(flags)))
        return MediaTrashResult::Failed;

    const HWND window = reinterpret_cast<HWND>(owner);
    DWORD ownerProcess = 0;
    if (!window || !IsWindow(window) || !GetWindowThreadProcessId(window, &ownerProcess)
        || ownerProcess != GetCurrentProcessId()
        || FAILED(operation->SetOwnerWindow(window)))
        return MediaTrashResult::Failed;

    if (FAILED(operation->DeleteItem(item.ptr, sink.ptr)))
        return MediaTrashResult::Failed;

    const HRESULT result = operation->PerformOperations();
    BOOL aborted = TRUE;
    const HRESULT abortResult = operation->GetAnyOperationsAborted(&aborted);
    // Don't confuse an access failure with a missing source.
    const DWORD source = GetFileAttributesW(filepath);
    const DWORD error = source == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
    const bool gone = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    if (gone)
    {
        if (SUCCEEDED(result) && SUCCEEDED(abortResult) && !aborted && sink->confirmed && !sink->blocked)
            return MediaTrashResult::Moved;
        return MediaTrashResult::GoneUnconfirmed;
    }
    if (source == INVALID_FILE_ATTRIBUTES)
        return MediaTrashResult::Failed; // unknown, not proof of cancellation

    const auto userCancelled = [](HRESULT hr) {
        return hr == COPYENGINE_E_USER_CANCELLED || hr == COPYENGINE_S_USER_IGNORED
            || hr == HRESULT_FROM_WIN32(ERROR_CANCELLED);
    };
    const auto compatibleWithCancel = [userCancelled](HRESULT hr) {
        return SUCCEEDED(hr) || hr == E_ABORT || userCancelled(hr);
    };
    const bool explicitCancel = (userCancelled(result) || userCancelled(sink->postResult)
                              || userCancelled(sink->finishResult))
                             && compatibleWithCancel(result)
                             && compatibleWithCancel(sink->postResult)
                             && compatibleWithCancel(sink->finishResult);
    // Shell may return S_OK on a cancelled operation. An aborted operation
    // without an error can be stopped by the user or the system; it needs
    // no error dialog, but must not mask our own safety rejection.
    const bool cleanStop = SUCCEEDED(result) && SUCCEEDED(abortResult) && aborted
                         && SUCCEEDED(sink->postResult) && SUCCEEDED(sink->finishResult);
    if (!sink->blocked && !sink->confirmed && (explicitCancel || cleanStop))
        return MediaTrashResult::Cancelled;
    return MediaTrashResult::NotMoved;
}
#endif

inline MediaTrashResult moveConfirmedMediaToTrash(const QString &confirmedMrl,
                                                   const QString &currentMrl,
                                                   quintptr owner = 0)
{
    const QString path = trashableMediaPath(confirmedMrl);
    if (path.isEmpty() || currentMrl != confirmedMrl || !QFileInfo(path).isFile())
        return MediaTrashResult::Changed;

#ifdef _WIN32
    return moveToWindowsTrash(path, owner);
#else
    Q_UNUSED(owner);
    QFile file(path);
    // A trash service may be unavailable, e.g. on network drives. Never
    // fall back to QFile::remove() or any permanent deletion.
    return file.moveToTrash() ? MediaTrashResult::Moved : MediaTrashResult::Failed;
#endif
}

}

#endif
