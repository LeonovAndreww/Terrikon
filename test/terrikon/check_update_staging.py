#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the production updater's isolated temporary staging on local Qt."""
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

qt = Path(__file__).resolve().parents[2] / "modules/gui/qt"
source = (qt / "dialogs/help/help.cpp").read_text()
start = source.index("class UpdateStaging")
implementation = source[start:source.index("\n};", start) + 3]
if "class UpdateDirectorySecurity" in source:
    security = source.index("class UpdateDirectorySecurity")
    implementation = "#ifdef _WIN32\n" + source[security:source.index("\n};", security) + 3] + "\n#endif\n" + implementation
code = r'''
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>
#include <QRegularExpression>
#include <cassert>
#include <algorithm>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <aclapi.h>
#else
#include <sys/stat.h>
#endif
'''
code += implementation + r'''
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir root;
    assert(root.isValid());
    const QDir parent(root.path());
    const QString name = QStringLiteral("Terrikon-4.0.0-terrikon.8-win64-normal-setup.exe");
    const QString legacyFile = parent.filePath(QStringLiteral("ordinary-file"));
    QFile unrelated(legacyFile);
    assert(unrelated.open(QIODevice::WriteOnly | QIODevice::NewOnly));
    assert(unrelated.write("keep") == 4);
    unrelated.close();
    const QString otherRoot = parent.filePath(QStringLiteral("second"));
    assert(parent.mkdir("second"));
    QString first, second, alive;
    {
#ifndef _WIN32
        const mode_t mask = umask(0022);
#endif
        UpdateStaging a(parent, name);
        UpdateStaging b(parent, name);
#ifndef _WIN32
        umask(mask);
#endif
        assert(a.isValid() && b.isValid());
        first = a.filePath(name);
        second = b.filePath(name);
        assert(first != second);
        assert(QFileInfo(first).absolutePath() != QFileInfo(second).absolutePath());
        assert(QRegularExpression("Terrikon-update-[a-f0-9]{32}").match(
            QFileInfo(QFileInfo(first).absolutePath()).fileName()).hasMatch());
#ifdef _WIN32
        // Inspect only the fixture's newly created directory and its ACL.
        // Share-delete on our read handle is needed because the staging
        // object itself owns DELETE access for safe cleanup.
        const auto native = QDir::toNativeSeparators(QFileInfo(first).absolutePath()).toStdWString();
        const HANDLE directory = CreateFileW(native.c_str(), READ_CONTROL | FILE_READ_ATTRIBUTES,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
                        nullptr);
        assert(directory != INVALID_HANDLE_VALUE);
        PACL acl = nullptr;
        PSID owner = nullptr;
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        assert(GetSecurityInfo(directory, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                               &owner, nullptr, &acl, nullptr, &descriptor) == ERROR_SUCCESS);
        SECURITY_DESCRIPTOR_CONTROL control = 0;
        DWORD revision = 0;
        assert(GetSecurityDescriptorControl(descriptor, &control, &revision) && (control & SE_DACL_PROTECTED));
        alignas(DWORD) BYTE system[SECURITY_MAX_SID_SIZE], admins[SECURITY_MAX_SID_SIZE];
        DWORD systemSize=sizeof(system), adminSize=sizeof(admins);
        assert(CreateWellKnownSid(WinLocalSystemSid, nullptr, system, &systemSize));
        assert(CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, admins, &adminSize));
        HANDLE token=nullptr;
        assert(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token));
        DWORD bytes=0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &bytes);
        std::vector<BYTE> user(bytes);
        assert(GetTokenInformation(token, TokenUser, user.data(), bytes, &bytes));
        CloseHandle(token);
        PSID userSid=reinterpret_cast<TOKEN_USER *>(user.data())->User.Sid;
        assert(EqualSid(owner,userSid));
        assert(acl && acl->AceCount == (EqualSid(userSid,system) || EqualSid(userSid,admins) ? 2 : 3));
        bool userFound=false, systemFound=false, adminFound=false;
        for (DWORD i=0; i<acl->AceCount; ++i) {
            void *raw=nullptr;
            assert(GetAce(acl,i,&raw));
            auto *ace=static_cast<ACCESS_ALLOWED_ACE *>(raw);
            assert(ace->Header.AceType==ACCESS_ALLOWED_ACE_TYPE);
            assert(ace->Header.AceFlags==(OBJECT_INHERIT_ACE|CONTAINER_INHERIT_ACE));
            assert(ace->Mask==FILE_ALL_ACCESS);
            PSID sid=&ace->SidStart;
            userFound |= EqualSid(sid,userSid);
            systemFound |= EqualSid(sid,system);
            adminFound |= EqualSid(sid,admins);
            assert(EqualSid(sid,userSid)||EqualSid(sid,system)||EqualSid(sid,admins));
        }
        assert(userFound&&systemFound&&adminFound);
        LocalFree(descriptor);
        CloseHandle(directory);
#else
        const auto permissions = QFileInfo(QFileInfo(first).absolutePath()).permissions();
        assert(permissions.testFlag(QFileDevice::ReadGroup) && permissions.testFlag(QFileDevice::ExeGroup));
#endif
        for (const auto &path : {first,second,a.filePath(".installer-handoff")})
        {
            QFile file(path);
            assert(file.open(QIODevice::WriteOnly | QIODevice::NewOnly));
            assert(file.write("fixture") == 7);
        }
        b.setAutoRemove(false);
        alive = QFileInfo(second).absolutePath();
        UpdateStaging invalid(parent, "../ordinary-file");
        assert(!invalid.isValid());
    }
    assert(!QFileInfo::exists(QFileInfo(first).absolutePath()));
    assert(QFileInfo::exists(second) && QFileInfo::exists(alive));
    assert(QFileInfo::exists(otherRoot) && QFileInfo::exists(legacyFile));
    assert(unrelated.open(QIODevice::ReadOnly) && unrelated.readAll() == "keep");
}
'''
def flags(env, option):
    return shlex.split(os.environ.get(env) or subprocess.check_output(
        ["pkg-config", option, "Qt6Core"], text=True))
with TemporaryDirectory() as tmp:
    d = Path(tmp)
    (d / "stage.cpp").write_text(code)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
                    *flags("QT_CFLAGS", "--cflags"), str(d / "stage.cpp"),
                    *flags("QT_LIBS", "--libs"), *(["-ladvapi32"] if os.name == "nt" else []),
                    "-o", str(d / ("check.exe" if os.name == "nt" else "check"))], check=True)
    subprocess.run([str(d / ("check.exe" if os.name == "nt" else "check"))], check=True)
