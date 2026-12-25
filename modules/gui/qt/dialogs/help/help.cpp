/*****************************************************************************
 * help.cpp : Help and About dialogs
 ****************************************************************************
 * Copyright (C) 2007 the VideoLAN team
 *
 * Authors: Jean-Baptiste Kempf <jb (at) videolan.org>
 *          Rémi Duraffort <ivoire (at) via.ecp.fr>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "qt.hpp"
#include "help.hpp"
#include "util/qt_dirs.hpp"
#include "maininterface/mainctx.hpp"

#include <vlc_about.h>
#include <vlc_intf_strings.h>

#ifdef UPDATE_CHECK
# include <vlc_interrupt.h>
# include <vlc_stream.h>
# include "dialogs/dialogs_provider.hpp"
# include <QCoreApplication>
# include <QCryptographicHash>
# include <QDateTime>
# include <QDesktopServices>
# include <QDir>
# include <QFile>
# include <QJsonArray>
# include <QJsonDocument>
# include <QJsonObject>
# include <QOperatingSystemVersion>
# include <QPointer>
# include <QRegularExpression>
# include <QUuid>
# include "terrikon/update_assets.hpp"
# include "terrikon/update_installer_guard.hpp"
# include <QUrl>
# include <algorithm>
# include <atomic>
# include <memory>
# include <thread>
# include <vector>
# ifdef _WIN32
#  include <windows.h>
#  include <shellapi.h>
#  include <aclapi.h>
# endif
#endif

/* Release builds write terrikon/release.h (TERRIKON_RELEASE, the N of
 * 4.0.0-terrikon.N) before they are built; other builds are number 0 */
#if __has_include("terrikon/release.h")
# include "terrikon/release.h"
#endif
#ifndef TERRIKON_RELEASE
# define TERRIKON_RELEASE 0
#endif

#include <QTextBrowser>
#include <QString>
#include <QDialogButtonBox>
#include <QEvent>
#include <QDate>
#include <QSettings>
#include <QPushButton>

#include <cassert>


HelpDialog::HelpDialog( qt_intf_t *_p_intf ) : QVLCFrame( _p_intf )

{
    setWindowTitle( qtr( "Help" ) );
    setWindowRole( "vlc-help" );
    setMinimumSize( 350, 300 );

    QVBoxLayout *layout = new QVBoxLayout( this );

    QTextBrowser *helpBrowser = new QTextBrowser( this );
    helpBrowser->setOpenExternalLinks( true );
    helpBrowser->setHtml( qfut(I_LONGHELP) );

    QDialogButtonBox *closeButtonBox = new QDialogButtonBox( this );
    closeButtonBox->addButton(
        new QPushButton( qtr("&Close") ), QDialogButtonBox::RejectRole );
    closeButtonBox->setFocus();

    layout->addWidget( helpBrowser );
    layout->addWidget( closeButtonBox );

    connect( closeButtonBox, &QDialogButtonBox::rejected, this, &HelpDialog::close );
    restoreWidgetPosition( "Help", QSize( 500, 450 ) );
}

HelpDialog::~HelpDialog()
{
    saveWidgetPosition( "Help" );
}

/* "Version 4.0.0-terrikon.N, based on VLC 4.0.0-dev ..." for a release */
static QString versionText()
{
    const QString vlc = qtr( "Based on VLC %1" ).arg( qfu( VERSION_MESSAGE ) );
    if ( TERRIKON_RELEASE <= 0 )
        return vlc;
    return qtr( "Version %1" ).arg( QStringLiteral( "4.0.0-terrikon." ) + QString::number( TERRIKON_RELEASE ) )
        + QStringLiteral( "\n" ) + vlc;
}

AboutDialog::AboutDialog( qt_intf_t *_p_intf)
            : QVLCDialog( nullptr, _p_intf ), b_advanced( false )
{
    /* Build UI */
    ui.setupUi( this );
    setWindowTitle( qtr( "About" ) );
    setWindowRole( "vlc-about" );
    setWindowModality( Qt::WindowModal );

    /* The .ui file paints parts of it light: follow the palette instead,
     * which is dark with a dark player */
    setStyleSheet( QString() );
    ui.horizontalFrame->setStyleSheet( QString() );
    /* The footer stays a shade apart, in the palette's own shade */
    ui.footer->setStyleSheet( QString() );
    ui.footer->setAutoFillBackground( true );
    ui.footer->setBackgroundRole( QPalette::AlternateBase );

    ui.version->setText( versionText() );
    ui.title->setText("<html><head/><body><p><span style=\" font-size:26pt;\"> Terrikon </span></p></body></html>");

    /* Links in a colour that reads on a light and a dark window alike */
    const QString link = QStringLiteral("<a href=\"%1\"><span style=\" text-decoration: underline; color:#5b9bd5;\">%2</span></a>");
    ui.MainBlabla->setText("<html><head/><body><p>"
        + qtr( "Terrikon is a free player for game recordings and series. "
               "It keeps every audio track of a recording at hand, makes clips "
               "and plays in a small window over other apps." )
        + "</p><p>"
        + qtr( "It is built on VLC media player, made by the volunteers of the %1 community, "
               "and plays everything VLC plays." )
              .arg( link.arg( QStringLiteral("https://www.videolan.org/"), QStringLiteral("VideoLAN") ) )
        + "</p><p>"
        + link.arg( QStringLiteral("https://github.com/LeonovAndreww/Terrikon"), qtr( "Source code" ) )
        + "</p></body></html>");

    const QDate today = QDate::currentDate();
    if( today.month() == 4 && today.day() == 1
            && var_InheritBool( p_intf, "qt-icon-change" ) )
        ui.VLCcone->setPixmap( QPixmap( ":/logo/vlc128-aprilfools.png" ) );

    ui.update->hide();

    /* GPL License */
    ui.licensePage->setText( qfu( psz_license ) );

    /* People who helped */
    ui.creditPage->setText( qfu( psz_thanks ) );

    /* People who wrote the software */
    ui.authorsPage->setText( qfu( psz_authors ) );

    ui.licenseButton->setText( "<html><head/><body><p><span style=\" text-decoration: underline; color:#5b9bd5;\">"+qtr( "License" )+"</span></p></body></html>");
    ui.licenseButton->installEventFilter( this );

    ui.authorsButton->setText( "<html><head/><body><p><span style=\" text-decoration: underline; color:#5b9bd5;\">"+qtr( "Authors" )+"</span></p></body></html>");
    ui.authorsButton->installEventFilter( this );

    ui.creditsButton->setText( "<html><head/><body><p><span style=\" text-decoration: underline; color:#5b9bd5;\">"+qtr( "Credits" )+"</span></p></body></html>");
    ui.creditsButton->installEventFilter( this );

    ui.version->installEventFilter( this );
}

void AboutDialog::showLicense()
{
    ui.stackedWidget->setCurrentWidget( ui.licensePage );
}

void AboutDialog::showAuthors()
{
    ui.stackedWidget->setCurrentWidget( ui.authorsPage );
}

void AboutDialog::showCredit()
{
    ui.stackedWidget->setCurrentWidget( ui.creditPage );
}

bool AboutDialog::eventFilter(QObject *obj, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonPress )
    {
        if( obj == ui.version )
        {
            if( !b_advanced )
            {
                ui.version->setText(qfu( VLC_CompileBy() )+ "@" + qfu( VLC_CompileHost() )
                    + " " + __DATE__ + " " + __TIME__);
                b_advanced = true;
            }
            else
            {
                ui.version->setText( versionText() );
                b_advanced = false;
            }
            return true;
        }
        else if( obj == ui.licenseButton )
            showLicense();
        else if( obj == ui.authorsButton )
            showAuthors();
        else if( obj == ui.creditsButton )
            showCredit();

        return false;
    }

    return QVLCDialog::eventFilter( obj, event);
}

void AboutDialog::showEvent( QShowEvent *event )
{
    ui.stackedWidget->setCurrentWidget( ui.blablaPage );
    QVLCDialog::showEvent( event );
}

#ifdef UPDATE_CHECK

namespace {

const char latestRelease[] = "https://api.github.com/repos/LeonovAndreww/Terrikon/releases/latest";
#ifdef _WIN32
// A staging directory is created with its final ACL, never hardened after
// creation. Alternate elevated administrators must still be able to read
// the verified installer and the current user must be able to clean it up.
class UpdateDirectorySecurity
{
public:
    UpdateDirectorySecurity()
    {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
            return;
        DWORD size = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        m_user.resize(size);
        const BOOL read = size && GetTokenInformation(token, TokenUser, m_user.data(), size, &size);
        CloseHandle(token);
        if (!read)
            return;

        PSID user = reinterpret_cast<TOKEN_USER *>(m_user.data())->User.Sid;
        DWORD systemSize = sizeof(m_system), adminSize = sizeof(m_admin);
        if (!IsValidSid(user)
            || !CreateWellKnownSid(WinLocalSystemSid, nullptr, m_system, &systemSize)
            || !CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, m_admin, &adminSize))
            return;
        for (PSID sid : {user, static_cast<PSID>(m_system), static_cast<PSID>(m_admin)})
            if (std::none_of(m_sids.cbegin(), m_sids.cend(),
                             [sid](PSID existing) { return EqualSid(existing, sid); }))
                m_sids.push_back(sid);

        DWORD aclSize = sizeof(ACL);
        for (PSID sid : m_sids)
            aclSize += sizeof(ACCESS_ALLOWED_ACE) - sizeof(DWORD) + GetLengthSid(sid);
        m_acl.resize(aclSize);
        auto *acl = reinterpret_cast<PACL>(m_acl.data());
        if (!InitializeAcl(acl, aclSize, ACL_REVISION))
            return;
        for (PSID sid : m_sids)
            if (!AddAccessAllowedAceEx(acl, ACL_REVISION, inheritFlags, FILE_ALL_ACCESS, sid))
                return;

        if (!InitializeSecurityDescriptor(&m_descriptor, SECURITY_DESCRIPTOR_REVISION)
            || !SetSecurityDescriptorOwner(&m_descriptor, user, FALSE)
            || !SetSecurityDescriptorDacl(&m_descriptor, TRUE, acl, FALSE)
            || !SetSecurityDescriptorControl(&m_descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED))
            return;
        m_ready = true;
    }

    Q_DISABLE_COPY_MOVE(UpdateDirectorySecurity)

    bool isValid() const { return m_ready; }
    SECURITY_ATTRIBUTES attributes()
    {
        return {sizeof(SECURITY_ATTRIBUTES), &m_descriptor, FALSE};
    }

    bool matches(HANDLE directory) const
    {
        PSID owner = nullptr;
        PACL acl = nullptr;
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        const DWORD result = GetSecurityInfo(directory, SE_FILE_OBJECT,
                            OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                            &owner, nullptr, &acl, nullptr, &descriptor);
        bool valid = result == ERROR_SUCCESS && descriptor && owner && acl
                  && EqualSid(owner, m_sids.front()) && acl->AceCount == m_sids.size();
        SECURITY_DESCRIPTOR_CONTROL control = 0;
        DWORD revision = 0;
        valid = valid && GetSecurityDescriptorControl(descriptor, &control, &revision)
                      && (control & SE_DACL_PROTECTED);
        std::vector<bool> found(m_sids.size());
        for (DWORD i = 0; valid && i < acl->AceCount; ++i)
        {
            void *raw = nullptr;
            valid = GetAce(acl, i, &raw) && raw;
            if (!valid)
                break;
            const auto *header = static_cast<const ACE_HEADER *>(raw);
            valid = header->AceType == ACCESS_ALLOWED_ACE_TYPE && header->AceFlags == inheritFlags;
            if (!valid)
                break;
            auto *ace = static_cast<ACCESS_ALLOWED_ACE *>(raw);
            PSID sid = &ace->SidStart;
            valid = ace->Mask == FILE_ALL_ACCESS && IsValidSid(sid);
            if (!valid)
                break;
            const auto it = std::find_if(m_sids.cbegin(), m_sids.cend(),
                                         [sid](PSID allowed) { return EqualSid(allowed, sid); });
            valid = it != m_sids.cend() && !found[it - m_sids.cbegin()];
            if (valid)
                found[it - m_sids.cbegin()] = true;
        }
        if (descriptor)
            LocalFree(descriptor);
        return valid;
    }

private:
    static constexpr DWORD inheritFlags = OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE;
    bool m_ready = false;
    std::vector<BYTE> m_user, m_acl;
    alignas(DWORD) BYTE m_system[SECURITY_MAX_SID_SIZE], m_admin[SECURITY_MAX_SID_SIZE];
    std::vector<PSID> m_sids;
    SECURITY_DESCRIPTOR m_descriptor{};
};
#endif

// mkdir must actually create a new directory, never reuse an existing one.
class UpdateStaging
{
public:
    UpdateStaging(const QDir &temp, const QString &setupName) : m_name(setupName)
    {
        if (setupName.isEmpty() || QFileInfo(setupName).fileName() != setupName)
            return;
#ifdef _WIN32
        UpdateDirectorySecurity security;
        if (!security.isValid())
            return;
        auto attributes = security.attributes();
#endif
        for (int attempt = 0; attempt < 8; ++attempt)
        {
            const QString name = QStringLiteral("Terrikon-update-")
                               + QUuid::createUuid().toString(QUuid::Id128);
#ifdef _WIN32
            const QString path = temp.absoluteFilePath(name);
            const auto native = QDir::toNativeSeparators(path).toStdWString();
            if (!CreateDirectoryW(native.c_str(), &attributes))
            {
                if (GetLastError() == ERROR_ALREADY_EXISTS)
                    continue;
                return;
            }
            // Pin the directory itself: the parent can have delete-child
            // permission. Never follow a substituted reparse point.
            const HANDLE handle = CreateFileW(native.c_str(),
                         READ_CONTROL | FILE_READ_ATTRIBUTES | DELETE,
                         FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (handle == INVALID_HANDLE_VALUE)
                return;
            BY_HANDLE_FILE_INFORMATION info{};
            if (!GetFileInformationByHandle(handle, &info)
                || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                || !security.matches(handle))
            {
                // Neither use nor remove a directory we cannot verify.
                CloseHandle(handle);
                return;
            }
            m_directory = handle;
            m_path = path;
            return;
#else
            if (temp.mkdir(name))
            {
                m_path = temp.absoluteFilePath(name);
                return;
            }
#endif
        }
    }

    ~UpdateStaging()
    {
#ifdef _WIN32
        if (m_directory == INVALID_HANDLE_VALUE)
            return;
        if (m_remove)
        {
            // Handoff destroys its installer file handle first. Keep the
            // directory pinned during cleanup and delete the original empty
            // directory by handle, rather than by name after closing it.
            QFile::remove(filePath(m_name));
            QFile::remove(filePath(QStringLiteral(".installer-handoff")));
            FILE_DISPOSITION_INFO remove{TRUE};
            SetFileInformationByHandle(m_directory, FileDispositionInfo, &remove, sizeof(remove));
        }
        CloseHandle(m_directory);
#else
        if (!m_remove || m_path.isEmpty())
            return;
        const QFileInfo info(m_path);
        if (!info.isDir() || info.isSymLink() || info.isJunction())
            return;
        QFile::remove(filePath(m_name));
        QFile::remove(filePath(QStringLiteral(".installer-handoff")));
        QDir().rmdir(m_path);
#endif
    }

    Q_DISABLE_COPY_MOVE(UpdateStaging)
    bool isValid() const { return !m_path.isEmpty(); }
    QString filePath(const QString &name) const { return QDir(m_path).filePath(name); }
    void setAutoRemove(bool remove) { m_remove = remove; }

private:
    QString m_name;
    QString m_path;
    bool m_remove = true;
#ifdef _WIN32
    HANDLE m_directory = INVALID_HANDLE_VALUE;
#endif
};

/* Only collect previously handed-off installers, not an active job or
 * the contents of a shared download directory. Windows won't remove an
 * executable still in use; it can be retried on the next update check. */
void collectOldInstallers()
{
    const auto temp = QDir::temp();
    static const QRegularExpression directory(QStringLiteral("^Terrikon-update-(?:[A-Za-z0-9]{6}|[a-f0-9]{32})$"));
    static const QRegularExpression installer(QStringLiteral("^Terrikon-4\\.0\\.0-terrikon\\.[0-9]+-win(?:arm)?64(?:-normal|-legacy)?-setup\\.exe$"));
    const auto now = QDateTime::currentDateTimeUtc();
    for (const auto &candidate : temp.entryInfoList({QStringLiteral("Terrikon-update-*")},
                                                    QDir::Dirs | QDir::NoSymLinks | QDir::NoDotAndDotDot))
    {
        if (candidate.isJunction() || !directory.match(candidate.fileName()).hasMatch())
            continue;
        const QDir staging(candidate.absoluteFilePath());
        const QString marker = staging.filePath(QStringLiteral(".installer-handoff"));
        const QFileInfo receipt(marker);
        if (receipt.isSymLink() || !receipt.isFile() || receipt.lastModified().secsTo(now) < 7 * 86400)
            continue;
        const auto files = staging.entryInfoList({QStringLiteral("Terrikon-*-win*64*-setup.exe")},
                                                 QDir::Files | QDir::NoSymLinks);
        if (files.size() == 1 && installer.match(files.front().fileName()).hasMatch()
                && QFile::remove(files.front().absoluteFilePath()))
        {
            QFile::remove(marker);
            QDir().rmdir(staging.absolutePath());
        }
    }
}

using terrikon::WindowsPackageVariant;

struct WindowsUpdateTarget
{
    WindowsPackageVariant variant = WindowsPackageVariant::Unknown;
    bool portable = false;
};

WindowsUpdateTarget windowsUpdateTarget()
{
#if defined(_WIN64) && (defined(Q_PROCESSOR_X86_64) || defined(Q_PROCESSOR_ARM_64))
    const QSettings registry(QStringLiteral("HKEY_LOCAL_MACHINE\\Software\\Terrikon"),
                             QSettings::Registry64Format);
    const QString install = registry.value(QStringLiteral("InstallDir")).toString();
    const QString registered = install.isEmpty() ? QString() : QDir(install).canonicalPath();
    const QString running = QDir(QCoreApplication::applicationDirPath()).canonicalPath();
    if (running.isEmpty())
        return {};
    const bool hasUninstaller = QFile::exists(QDir(running).filePath(QStringLiteral("uninstall.exe")));
    if (registered.isEmpty() || registered.compare(running, Qt::CaseInsensitive) != 0)
        return { WindowsPackageVariant::Unknown, !hasUninstaller };
    if (!hasUninstaller)
        return {};

    // A previous installation without an explicit stamp cannot be inferred
    // from the OS: a legacy package can also be installed on newer Windows.
    const auto installed = terrikon::windowsPackageVariant(
        registry.value(QStringLiteral("PackageVariant")).toString());
# ifdef TERRIKON_PACKAGE_VARIANT
    const auto build = terrikon::windowsPackageVariant(QLatin1String(TERRIKON_PACKAGE_VARIANT));
# else
    const auto build = WindowsPackageVariant::Unknown;
# endif
    const auto os = QOperatingSystemVersion::current();
    return { terrikon::windowsUpdateVariant(build, installed, os.majorVersion(), os.minorVersion()), false };
#else
    const bool hasUninstaller = QFile::exists(QDir(QCoreApplication::applicationDirPath())
                                             .filePath(QStringLiteral("uninstall.exe")));
    return { WindowsPackageVariant::Unknown, !hasUninstaller };
#endif
}

/* What an address answers, up to limit bytes; empty if it does not */
QByteArray fetchSmall(vlc_object_t *obj, const QString &url, qint64 limit)
{
    QByteArray body;
    stream_t *s = vlc_stream_NewURL(obj, qtu(url));
    if (!s)
        return body;
    char buf[16384];
    for (;;)
    {
        const ssize_t n = vlc_stream_Read(s, buf, sizeof(buf));
        if (n < 0)
        {
            body.clear();
            break;
        }
        if (n == 0)
            break;
        body.append(buf, n);
        if (body.size() > limit)
        {
            body.clear();
            break;
        }
    }
    vlc_stream_Delete(s);
    return body;
}

}

class UpdateModelPrivate
{
public:
    Q_DECLARE_PUBLIC(UpdateModel)
    UpdateModelPrivate(UpdateModel * pub)
        : q_ptr(pub)
    {
    }

    /* One check or download on a thread of its own. A cancelled job is not
     * waited for: it may sit in a name lookup or a read for a while, and the
     * interface must not hang on it (it did, for a whole download, when
     * "Update" was pressed right after "Cancel"). */
    struct Job
    {
        std::thread thread;
        vlc_interrupt_t *interrupt = nullptr;
        std::shared_ptr<std::atomic<bool>> cancel = std::make_shared<std::atomic<bool>>(false);
        std::shared_ptr<std::atomic<bool>> done = std::make_shared<std::atomic<bool>>(false);

        void stop()
        {
            *cancel = true;
            /* the network calls of the job give up when interrupted */
            if (interrupt)
                vlc_interrupt_kill(interrupt);
        }
        void join()
        {
            if (thread.joinable())
                thread.join();
            if (interrupt)
                vlc_interrupt_destroy(interrupt);
            interrupt = nullptr;
        }
    };

    void interruptJobs()
    {
        m_job.stop();
        for (Job &job : m_retired)
            job.stop();
    }

    ~UpdateModelPrivate()
    {
        interruptJobs();
        m_job.join();
        for (Job &job : m_retired)
            job.join();
    }

    /* Stops the current job without waiting for it */
    void retire()
    {
        if (!m_job.thread.joinable())
            return;
        m_job.stop();
        m_retired.push_back(std::move(m_job));
        m_job = Job();
    }

    /* Runs work(cancel) on a new job thread, with its own interrupt context.
     * Whatever a job reports back must check that m_generation is still the
     * one it was started with (++m_generation before run()): a newer job
     * has replaced it otherwise. */
    template<class Work>
    void run(Work work)
    {
        retire();
        /* the retired jobs that have ended can be joined without waiting */
        for (auto it = m_retired.begin(); it != m_retired.end(); )
        {
            if (*it->done)
            {
                it->join();
                it = m_retired.erase(it);
            }
            else
                ++it;
        }
        m_job.interrupt = vlc_interrupt_create();
        vlc_interrupt_t *interrupt = m_job.interrupt;
        std::shared_ptr<std::atomic<bool>> cancel = m_job.cancel;
        std::shared_ptr<std::atomic<bool>> done = m_job.done;
        m_job.thread = std::thread([work, interrupt, cancel, done] {
            vlc_interrupt_set(interrupt);
            work(cancel);
            vlc_interrupt_set(nullptr);
            *done = true;
        });
    }

    qt_intf_t *m_intf = nullptr;
    Job m_job;
    std::vector<Job> m_retired;
    unsigned m_generation = 0;
    bool m_stopping = false;

    UpdateModel::Status m_status = UpdateModel::Unchecked;
    UpdateModel::Status m_updateStatusOnAcknowledgment = UpdateModel::Unchecked;
    bool m_explicitCheck = false;

    QString m_version;
    QString m_description;
    QString m_pageUrl;
    QString m_setupUrl;
    QString m_setupName;
    QByteArray m_setupSum;
    qint64 m_setupSize = 0;
    WindowsPackageVariant m_setupVariant = WindowsPackageVariant::Unknown;
    QString m_error;
    double m_progress = 0.;

    UpdateModel* q_ptr = nullptr;
};

UpdateModel::UpdateModel(qt_intf_t * p_intf)
    : d_ptr(new UpdateModelPrivate(this))
{
    Q_D(UpdateModel);
    d->m_intf = p_intf;
}

UpdateModel::~UpdateModel()
{
}

int UpdateModel::currentRelease()
{
    return TERRIKON_RELEASE;
}

int UpdateModel::releaseOfTag(const QString &tag)
{
    static const QRegularExpression re(QStringLiteral("^v?4\\.0\\.0-terrikon\\.(\\d+)$"));
    const QRegularExpressionMatch m = re.match(tag.trimmed());
    return m.hasMatch() ? m.captured(1).toInt() : 0;
}

QByteArray UpdateModel::sumOf(const QByteArray &sums, const QString &name)
{
    /* sha256sum lines: "<64 hex digits>  <name>", a '*' before the name in
     * binary mode */
    for (QByteArray line : sums.split('\n'))
    {
        line = line.trimmed();
        const qsizetype space = line.indexOf(' ');
        if (space != 64)
            continue;
        QByteArray file = line.mid(space).trimmed();
        if (file.startsWith('*'))
            file.remove(0, 1);
        if (QString::fromUtf8(file) != name)
            continue;
        const QByteArray hash = line.left(64).toLower();
        static const QRegularExpression hex(QStringLiteral("^[0-9a-f]{64}$"));
        return hex.match(QString::fromLatin1(hash)).hasMatch() ? hash : QByteArray();
    }
    return {};
}

void UpdateModel::setStatus(Status status, const QString &error)
{
    Q_D(UpdateModel);
    d->m_status = status;
    d->m_error = error;
    emit updateStatusChanged();
}

UpdateModel* UpdateModel::create(QQmlEngine*, QJSEngine*)
{
    MainCtx* ctx = MainCtx::getInstance();
    assert(ctx);
    UpdateModel* model = ctx->getUpdateModel();
    assert(model);
    QJSEngine::setObjectOwnership(model, QJSEngine::CppOwnership);
    return model;
}

void UpdateModel::beginShutdown()
{
    Q_D(UpdateModel);
    if (d->m_stopping)
        return;
    d->m_stopping = true;
    ++d->m_generation;
    d->interruptJobs(); // Join only in the destructor; other work can stop now.
}

void UpdateModel::checkUpdate(bool explicitCheck)
{
    Q_D(UpdateModel);
    if (d->m_stopping || d->m_status == Downloading || d->m_status == Installing)
        return;

    if (d->m_status == Checking)
    {
        // The user can ask for the result of the request already in
        // progress, without cancelling it or starting a second fetch.
        if (explicitCheck && !d->m_explicitCheck)
        {
            d->m_explicitCheck = true;
            emit explicitCheckChanged();
        }
        return;
    }

    if (d->m_explicitCheck != explicitCheck)
    {
        d->m_explicitCheck = explicitCheck;
        emit explicitCheckChanged();
    }

    d->m_version.clear();
    d->m_description.clear();
    d->m_pageUrl.clear();
    d->m_setupUrl.clear();
    d->m_setupName.clear();
    d->m_setupSum.clear();
    d->m_setupSize = 0;
    d->m_setupVariant = WindowsPackageVariant::Unknown;
    setStatus(Checking);

    const QString url = QString::fromLatin1(latestRelease);
    vlc_object_t *obj = VLC_OBJECT(d->m_intf);
    QPointer<UpdateModel> self(this);
    const unsigned generation = ++d->m_generation;
    const auto target = windowsUpdateTarget();
    d->run([self, obj, url, generation, target](const std::shared_ptr<std::atomic<bool>> &) {
        collectOldInstallers();
        // An update lookup must not prompt for a proxy login or allow an
        // exception to certificate verification. The manual check reports
        // its own error after the request returns.
        const auto deleteObject = [](vlc_object_t *object) { vlc_object_delete(object); };
        std::unique_ptr<vlc_object_t, decltype(deleteObject)>
            request(vlc_object_create<vlc_object_t>(obj), deleteObject);
        if (request)
            request->no_interact = true;
        struct Found {
            bool ok = false;
            QString version, description, page, setupUrl, setupName;
            QByteArray sum;
            qint64 size = 0;
            int release = 0;
        } found;

        const QByteArray json = request ? fetchSmall(request.get(), url, 4 * 1024 * 1024)
                                        : QByteArray();
        const QJsonObject release = QJsonDocument::fromJson(json).object();
        const QString tag = release.value(QStringLiteral("tag_name")).toString();
        found.release = releaseOfTag(tag);
        if (found.release > 0)
        {
            found.ok = true;
            const QString canonicalTag = QStringLiteral("v4.0.0-terrikon.%1").arg(found.release);
            if (tag != canonicalTag)
                found.ok = false;
            found.version = canonicalTag.mid(1);
            found.description = release.value(QStringLiteral("body")).toString();
            found.page = QString::fromLatin1(terrikon::releaseRoot) + QStringLiteral("/tag/") + canonicalTag;
            if (found.ok && found.release > currentRelease())
            {
                const auto assets = terrikon::windowsUpdateAssets(release, canonicalTag, target.variant);
                if (assets.size > 0)
                {
                    found.setupName = assets.setupName;
                    found.setupUrl = assets.setupUrl;
                    found.size = assets.size;
                    found.sum = sumOf(fetchSmall(request.get(), assets.checksumUrl, 64 * 1024), assets.setupName);
                }
            }
        }

        QMetaObject::invokeMethod(qApp, [self, found, generation, target] {
            if (!self)
                return;
            UpdateModelPrivate *d = self->d_func();
            if (d->m_generation != generation || d->m_status != Checking)
                return;
            if (!found.ok)
            {
                msg_Warn(d->m_intf, "Terrikon update check did not return usable release data");
                if (d->m_explicitCheck)
                    self->setStatus(CheckFailed, qtr("Could not reach GitHub."));
                else
                    self->setStatus(Unchecked);
                return;
            }
            d->m_version = found.version;
            d->m_description = found.description;
            d->m_pageUrl = found.page;
            if (found.release <= currentRelease())
            {
                self->setStatus(UpToDate);
                return;
            }
            if (!found.sum.isEmpty())
            {
                d->m_setupUrl = found.setupUrl;
                d->m_setupName = found.setupName;
                d->m_setupSum = found.sum;
                d->m_setupSize = found.size;
                d->m_setupVariant = target.variant;
                self->setStatus(NeedUpdate);
                return;
            }
#ifdef _WIN32
            if (target.portable)
                self->setStatus(NeedUpdate, qtr("Download the matching portable ZIP from the release page."));
            else if (target.variant == WindowsPackageVariant::Unknown)
                self->setStatus(NeedUpdate, qtr("This Terrikon installation cannot update in place. Choose a matching installer on the release page."));
            else
                self->setStatus(NeedUpdate, qtr("No verified update is available for your Windows package."));
#else
            self->setStatus(NeedUpdate);
#endif
        }, Qt::QueuedConnection);
    });
}

bool UpdateModel::canInstall() const
{
    Q_D(const UpdateModel);
    return !d->m_setupSum.isEmpty()
        && d->m_setupVariant != WindowsPackageVariant::Unknown
        && windowsUpdateTarget().variant == d->m_setupVariant;
}

bool UpdateModel::canDownload() const
{
    Q_D(const UpdateModel);
    return !d->m_pageUrl.isEmpty();
}

bool UpdateModel::download()
{
    Q_D(UpdateModel);
    if (d->m_stopping || d->m_status != NeedUpdate)
        return false;

    if (!canInstall())
        return canDownload() && QDesktopServices::openUrl(QUrl(d->m_pageUrl));

    const unsigned generation = ++d->m_generation;
    d->m_progress = 0.;
    emit progressChanged();
    setStatus(Downloading);

    vlc_object_t *obj = VLC_OBJECT(d->m_intf);
    QPointer<UpdateModel> self(this);
    const QString url = d->m_setupUrl;
    const QByteArray sum = d->m_setupSum;
    const qint64 expected = d->m_setupSize;
    const QString setupName = d->m_setupName;
    d->run([self, obj, url, setupName, sum, expected, generation](const std::shared_ptr<std::atomic<bool>> &cancel) {
        enum { Ok, NoNetwork, NoDisk, Damaged, Cancelled, CannotOpen } result = Ok;
        // Destruct the installer handle before the staging directory, also
        // when the queued completion is discarded or installation is refused.
        struct Handoff {
            UpdateStaging staging;
            std::unique_ptr<terrikon::UpdateInstallerGuard> installer;
            explicit Handoff(const QString &name) : staging(QDir::temp(), name) {}
        };
        auto handoff = std::make_shared<Handoff>(setupName);
        const QString path = handoff->staging.isValid() ? handoff->staging.filePath(setupName) : QString();
        QFile out(path);
        stream_t *s = nullptr;
        if (path.isEmpty() || !out.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            result = NoDisk;
        else if (!(s = vlc_stream_NewURL(obj, qtu(url))))
            result = NoNetwork;
        else
        {
            QCryptographicHash hash(QCryptographicHash::Sha256);
            std::vector<char> buf(256 * 1024);
            qint64 got = 0;
            int shown = -1;
            for (;;)
            {
                if (*cancel)
                {
                    result = Cancelled;
                    break;
                }
                const ssize_t n = vlc_stream_Read(s, buf.data(), buf.size());
                if (n < 0)
                {
                    result = NoNetwork;
                    break;
                }
                if (n == 0)
                    break;
                if (n > expected - got)
                {
                    result = Damaged;
                    break;
                }
                if (out.write(buf.data(), n) != n)
                {
                    result = NoDisk;
                    break;
                }
                hash.addData(QByteArrayView(buf.data(), n));
                got += n;
                const int percent = int(got * 100 / expected);
                if (percent != shown)
                {
                    shown = percent;
                    QMetaObject::invokeMethod(qApp, [self, percent, generation] {
                        if (!self || self->d_func()->m_generation != generation
                                || self->d_func()->m_status != Downloading)
                            return;
                        self->d_func()->m_progress = std::min(percent, 100) / 100.;
                        emit self->progressChanged();
                    }, Qt::QueuedConnection);
                }
            }
            if (result == Ok && !out.flush())
                result = NoDisk;
            /* A short body cannot be a verified installer. */
            if (result == Ok && got != expected)
                result = NoNetwork;
            if (result == Ok && hash.result().toHex() != sum)
                result = Damaged;
        }
        out.close();
        if (s)
            vlc_stream_Delete(s);
        if (*cancel)
            result = Cancelled;
        if (result == Ok)
        {
            using Result = terrikon::UpdateInstallerGuard::Result;
            handoff->installer = std::make_unique<terrikon::UpdateInstallerGuard>(path);
            switch (handoff->installer->verify(expected, sum, *cancel))
            {
                case Result::Verified: break;
                case Result::Unavailable: result = CannotOpen; break;
                case Result::Damaged: result = Damaged; break;
                case Result::Cancelled: result = Cancelled; break;
            }
        }

        QMetaObject::invokeMethod(qApp, [self, result, handoff, generation] {
            if (!self || self->d_func()->m_generation != generation
                    || self->d_func()->m_status != Downloading)
                return;
            switch (result)
            {
            case Ok:
            {
                QFile receipt(handoff->staging.filePath(QStringLiteral(".installer-handoff")));
                if (!receipt.open(QIODevice::WriteOnly | QIODevice::NewOnly))
                {
                    self->setStatus(NeedUpdate, qtr("Could not save the update."));
                    break;
                }
                receipt.close();
                self->install(*handoff->installer);
                if (self->d_func()->m_status == Installing)
                    handoff->staging.setAutoRemove(false);
                break;
            }
            case NoNetwork:
                self->setStatus(NeedUpdate, qtr("The download stopped. Check the connection and try again."));
                break;
            case NoDisk:
                self->setStatus(NeedUpdate, qtr("Could not save the update."));
                break;
            case Damaged:
                self->setStatus(NeedUpdate, qtr("The downloaded file is damaged (checksum mismatch)."));
                break;
            case CannotOpen:
                self->setStatus(NeedUpdate, qtr("Could not start the installer."));
                break;
            case Cancelled:
                self->setStatus(NeedUpdate);
                break;
            }
        }, Qt::QueuedConnection);
    });
    return true;
}

void UpdateModel::cancelDownload()
{
    Q_D(UpdateModel);
    if (d->m_status != Downloading)
        return;
    /* the job removes its partial file when it notices; nothing it reports
     * matters any more */
    d->retire();
    ++d->m_generation;
    setStatus(NeedUpdate);
}

void UpdateModel::install(const terrikon::UpdateInstallerGuard &installer)
{
#ifdef _WIN32
    Q_D(UpdateModel);
    if (!canInstall() || !installer.verified())
    {
        setStatus(NeedUpdate, qtr("No verified update is available for your Windows package."));
        return;
    }
    /* Pass only the fixed update switch directly to Windows. The installer
     * resolves its destination from its own registry entry and reopens the
     * updated player through Explorer only after success. */
    const std::wstring file = QDir::toNativeSeparators(installer.path()).toStdWString();
    SHELLEXECUTEINFOW request = {};
    request.cbSize = sizeof(request);
    request.fMask = SEE_MASK_NOASYNC;
    request.lpVerb = L"runas";
    request.lpFile = file.c_str();
    request.lpParameters = L"/update";
    request.nShow = SW_HIDE;
    if (!ShellExecuteExW(&request))
    {
        msg_Err(d->m_intf, "could not start the update: %lu", GetLastError());
        setStatus(NeedUpdate, qtr("Could not start the installer."));
        return;
    }
    setStatus(Installing);
    THEDP->quit();
#else
    Q_UNUSED(installer);
    setStatus(NeedUpdate);
#endif
}

void UpdateModel::resetStatus()
{
    Q_D(UpdateModel);
    if (d->m_status == Unchecked || d->m_status == Downloading || d->m_status == Installing)
        return;
    setStatus(Unchecked);
}

UpdateModel::Status UpdateModel::updateStatus() const
{
    Q_D(const UpdateModel);
    return d->m_status;
}

QString UpdateModel::getVersion() const
{
    Q_D(const UpdateModel);
    return d->m_version;
}

QString UpdateModel::currentVersion() const
{
    return currentRelease() > 0
        ? QStringLiteral("4.0.0-terrikon.%1").arg(currentRelease()) : QString();
}

QString UpdateModel::getDescription() const
{
    Q_D(const UpdateModel);
    return d->m_description;
}

QString UpdateModel::getUrl() const
{
    Q_D(const UpdateModel);
    return d->m_pageUrl;
}

QString UpdateModel::getError() const
{
    Q_D(const UpdateModel);
    return d->m_error;
}

double UpdateModel::getProgress() const
{
    Q_D(const UpdateModel);
    return d->m_progress;
}

bool UpdateModel::explicitCheck() const
{
    Q_D(const UpdateModel);
    return d->m_explicitCheck;
}

void UpdateModel::resetExplicitCheck()
{
    Q_D(UpdateModel);
    if (!d->m_explicitCheck)
        return;
    d->m_explicitCheck = false;
    emit explicitCheckChanged();
}

UpdateModel::Status UpdateModel::updateStatusOnAcknowledgment() const
{
    Q_D(const UpdateModel);
    return d->m_updateStatusOnAcknowledgment;
}

void UpdateModel::setUpdateStatusOnAcknowledgment(UpdateModel::Status status)
{
    Q_D(UpdateModel);

    if (d->m_updateStatusOnAcknowledgment == status)
        return;

    d->m_updateStatusOnAcknowledgment = status;
    emit updateStatusOnAcknowledgmentChanged(status);
}

/*****************************************************************************
 * UpdateDialog
 *****************************************************************************/

UpdateDialog::UpdateDialog( qt_intf_t *_p_intf ) : QVLCFrame( _p_intf )
{
    /* build Ui */
    ui.setupUi( this );
    ui.updateDialogButtonBox->addButton( new QPushButton( qtr("&Close"), this ),
                                         QDialogButtonBox::RejectRole );
    QPushButton *recheckButton = new QPushButton( qtr("&Recheck version"), this );
    ui.updateDialogButtonBox->addButton( recheckButton, QDialogButtonBox::ActionRole );

    ui.updateNotifyButtonBox->addButton( new QPushButton( qtr("&Yes"), this ),
                                         QDialogButtonBox::AcceptRole );
    ui.updateNotifyButtonBox->addButton( new QPushButton( qtr("&No"), this ),
                                         QDialogButtonBox::RejectRole );

    setWindowTitle( qtr( "Terrikon updates" ) );
    setWindowRole( "vlc-update" );

    BUTTONACT( recheckButton, &UpdateDialog::checkOrDownload );
    connect( ui.updateDialogButtonBox, &QDialogButtonBox::rejected, this, &UpdateDialog::close );

    connect( ui.updateNotifyButtonBox, &QDialogButtonBox::accepted, this, &UpdateDialog::checkOrDownload );
    connect( ui.updateNotifyButtonBox, &QDialogButtonBox::rejected, this, &UpdateDialog::close );

    setMinimumSize( 300, 300 );
    setMaximumSize( 500, 300 );

    restoreWidgetPosition( "Update", maximumSize() );

    m_model = p_intf->p_mi->getUpdateModel();
    connect(m_model, &UpdateModel::updateStatusChanged, this, &UpdateDialog::updateUI);
    /* update status*/
    updateUI();
}

UpdateDialog::~UpdateDialog()
{
    saveWidgetPosition( "Update" );
}

bool UpdateDialog::event(QEvent* event)
{
    assert(event);

    if (Q_LIKELY(m_model))
    {
        switch(event->type())
        {
        case QEvent::Hide:
        case QEvent::Close:
        case QEvent::Destroy:
            m_model->resetExplicitCheck();
            m_model->setUpdateStatusOnAcknowledgment(m_model->updateStatus());
            break;
        default:
            break;
        }
    }

    return QVLCFrame::event(event);
}

/* Check for updates */
void UpdateDialog::checkOrDownload()
{
    switch (m_model->updateStatus()) {
    case UpdateModel::Unchecked:
    case UpdateModel::UpToDate:
    case UpdateModel::CheckFailed:
    case UpdateModel::Checking:
    {
        if (m_model->updateStatus() != UpdateModel::Checking)
            ui.stackedWidget->setCurrentWidget( ui.updateRequestPage );
        m_model->checkUpdate(true);
        break;
    }
    case UpdateModel::NeedUpdate:
    {
        m_model->download();
        break;
    }
    default:
        break;
    }
}

/* Notify the end of the update_Check */
void UpdateDialog::updateUI( )
{
    switch (m_model->updateStatus()) {
    case UpdateModel::NeedUpdate:
    {
        ui.stackedWidget->setCurrentWidget( ui.updateNotifyPage );
        QString message = qtr( "Terrikon %1 is available." ).arg( m_model->getVersion() );
        if ( !m_model->getError().isEmpty() )
            message += QStringLiteral(" ") + m_model->getError();
        ui.updateNotifyLabel->setText( message );
        ui.updateNotifyTextEdit->setMarkdown( m_model->getDescription() );
        break;
    }
    case UpdateModel::UpToDate:
    {
        ui.stackedWidget->setCurrentWidget( ui.updateDialogPage );
        ui.updateDialogLabel->setText(
            qtr( "You have the latest version of Terrikon." ) );
        break;
    }
    case UpdateModel::CheckFailed:
    {
        ui.stackedWidget->setCurrentWidget( ui.updateDialogPage );
        ui.updateDialogLabel->setText(
            qtr( "Could not check for updates." ) + QStringLiteral(" ") + m_model->getError() );
        break;
    }
    case UpdateModel::Checking:
    {
        ui.stackedWidget->setCurrentWidget( ui.updateDialogPage );
        ui.updateDialogLabel->setText(
            qtr( "Checking for updates..." ) );
        break;
    }
    case UpdateModel::Unchecked:
        ui.stackedWidget->setCurrentWidget( ui.updateRequestPage );
        break;
    case UpdateModel::Downloading:
        ui.stackedWidget->setCurrentWidget( ui.updateDialogPage );
        ui.updateDialogLabel->setText( qtr( "Downloading the update..." ) );
        break;
    case UpdateModel::Installing:
        ui.stackedWidget->setCurrentWidget( ui.updateDialogPage );
        ui.updateDialogLabel->setText( qtr( "Installing the update..." ) );
        break;
    }

    if (isVisible())
    {
        m_model->setUpdateStatusOnAcknowledgment(m_model->updateStatus());

        if (const auto w = windowHandle())
        {
            w->alert(0);
        }
    }
}

#endif
