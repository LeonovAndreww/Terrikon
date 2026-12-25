/*****************************************************************************
 * link_resolver.cpp: web pages to playable streams, through yt-dlp
 *****************************************************************************
 * Copyright (C) 2026 Terrikon contributors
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

#include "link_resolver.hpp"
#include "gui_media_process.hpp"
#include "media_tools.hpp"
#include "qt.hpp"

#include <vlc_common.h>
#include <vlc_interface.h> /* EXTENSIONS_MEDIA */

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTimer>
#include <QCoreApplication>
#include <QPointer>
#include <QQueue>
#include <QDeadlineTimer>
#include <QRegularExpression>
#include <optional>

namespace terrikon {

bool isWebPage(const QUrl &url)
{
    const QString scheme = url.scheme().toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
        return false;
    const QString suffix = QFileInfo(url.path()).suffix().toLower();
    if (suffix.isEmpty())
        return true;
    /* a stream or a playlist VLC opens itself */
    static const QStringList direct = [] {
        QStringList list;
        for (const QString &pattern : QString::fromLatin1(EXTENSIONS_MEDIA ";" EXTENSIONS_PLAYLIST)
                                          .split(QLatin1Char(';'), Qt::SkipEmptyParts))
            list << pattern.mid(2).toLower(); /* "*.mkv" */
        list << QStringLiteral("m3u8") << QStringLiteral("mpd");
        return list;
    }();
    return !direct.contains(suffix);
}

static QStringList headerOptions(const QJsonObject &headers)
{
    QStringList options;
    const QString agent = headers.value(QStringLiteral("User-Agent")).toString();
    const QString referer = headers.value(QStringLiteral("Referer")).toString();
    if (!agent.isEmpty())
        options << QStringLiteral(":http-user-agent=") + agent;
    if (!referer.isEmpty())
        options << QStringLiteral(":http-referrer=") + referer;
    return options;
}

static bool sameSource(const QUrl &original, const QString &candidate)
{
    const QUrl resolved(candidate, QUrl::StrictMode);
    // Compare the fully encoded request, without dropping query, fragment
    // or normalizing path segments. Invalid URLs never count as equal.
    return original.isValid() && !original.isEmpty() && resolved.isValid()
        && !resolved.isEmpty() && original.toEncoded() == resolved.toEncoded();
}

static bool directGeneric(const QJsonObject &info, const QUrl &original,
                          const QString &stream, bool separateAudio)
{
    if (original.isEmpty() || separateAudio)
        return false;
    const QString suffix = QFileInfo(original.path()).suffix().toLower();
    const QString protocol = info.value(QStringLiteral("protocol")).toString();
    const QString manifest = info.value(QStringLiteral("manifest_url")).toString();
    const QUrl finalPage(info.value(QStringLiteral("webpage_url")).toString(), QUrl::StrictMode);
    // Generic reports the original requested address separately from
    // the final webpage after an HTTP redirect. An embedded manifest
    // has a different containing page. Keep the original URL so VLC
    // can expand IPTV lists instead of playing just the selected item.
    const bool redirectedManifest =
        sameSource(original, info.value(QStringLiteral("original_url")).toString())
        && (finalPage.scheme() == QLatin1String("http") || finalPage.scheme() == QLatin1String("https"))
        && sameSource(finalPage, manifest);
    const bool directManifest = (protocol == QLatin1String("m3u8") ||
                                 protocol == QLatin1String("m3u8_native")) &&
        (sameSource(original, manifest) || redirectedManifest);
    return sameSource(original, stream) || suffix == QLatin1String("m3u") ||
        suffix == QLatin1String("m3u8") || directManifest;
}

static ResolvedLink parseItem(const QJsonObject &info, const QUrl &original)
{
    ResolvedLink link;
    if (info.isEmpty())
    {
        link.error = qtr("yt-dlp gave nothing to play.");
        return link;
    }
    const bool generic = info.value(QStringLiteral("extractor")).toString().compare(QLatin1String("generic"), Qt::CaseInsensitive) == 0
        || info.value(QStringLiteral("extractor_key")).toString().compare(QLatin1String("Generic"), Qt::CaseInsensitive) == 0;
    link.title = info.value(QStringLiteral("title")).toString();

    /* A video and an audio stream to put together, or one with both */
    const QJsonArray formats = info.value(QStringLiteral("requested_formats")).toArray();
    if (formats.size() >= 2)
    {
        QJsonObject video, audio;
        for (const QJsonValue &value : formats)
        {
            const QJsonObject f = value.toObject();
            if (f.value(QStringLiteral("vcodec")).toString() != QLatin1String("none") && video.isEmpty())
                video = f;
            else if (audio.isEmpty())
                audio = f;
        }
        if (video.isEmpty())
            video = formats.at(0).toObject();
        link.mrl = video.value(QStringLiteral("url")).toString();
        link.options = headerOptions(video.value(QStringLiteral("http_headers")).toObject());
        // ':input-slave=' separates several slaves with '#', so a literal one must be escaped
        QString audioUrl = audio.value(QStringLiteral("url")).toString();
        audioUrl.replace(QLatin1Char('#'), QStringLiteral("%23"));
        if (!audioUrl.isEmpty())
            link.options << QStringLiteral(":input-slave=") + audioUrl;
    }
    else
    {
        link.mrl = info.value(QStringLiteral("url")).toString();
        link.options = headerOptions(info.value(QStringLiteral("http_headers")).toObject());
    }
    // Generic is also an embedded-media extractor. Only direct input
    // or a playlist at the original source should be kept unchanged.
    if (generic && directGeneric(info, original, link.mrl, formats.size() >= 2))
    {
        link = {};
        link.passthrough = true;
        return link;
    }
    if (link.mrl.isEmpty())
        link.error = qtr("yt-dlp found no stream.");
    return link;
}

static ResolvedLink parse(const QByteArray &json, const QUrl &original)
{
    const auto info = QJsonDocument::fromJson(json).object();
    if (info.value(QStringLiteral("_type")).toString() != QLatin1String("playlist"))
        return parseItem(info, original);
    ResolvedLink result;
    const auto entries = info.value(QStringLiteral("entries")).toArray();
    const int expected = info.value(QStringLiteral("playlist_count")).toInt();
    // Preserve the valid entries from a complete playlist response,
    // but never silently accept an over-limit or entirely unavailable list.
    if (entries.isEmpty() || entries.size() > 100 || expected > 100)
    {
        result.error = qtr("The complete playlist could not be resolved.");
        return result;
    }
    if (expected > entries.size())
        result.skippedPlaylistEntries = expected - int(entries.size());
    for (const auto &entry : entries)
    {
        const auto item = parseItem(entry.toObject(), QUrl());
        if (!item.error.isEmpty() || item.passthrough || item.mrl.isEmpty())
        {
            ++result.skippedPlaylistEntries;
            continue;
        }
        result.playlist.push_back({item.mrl, item.title, item.options});
    }
    if (result.playlist.isEmpty())
        result.error = qtr("The complete playlist could not be resolved.");
    return result;
}

// Flat playlist entries refer to pages, not expiring selected streams.
// Preserve an exact canonical web address in a URI whose inner scheme
// survives QUrl, queue persistence and normal copying.
static QUrl canonicalEntry(const QJsonObject &entry, const QUrl &playlist)
{
    const auto webUrl = [](const QString &value) {
        const QUrl url(value, QUrl::StrictMode);
        if (url.isValid() && !url.host().isEmpty()
                && (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https")))
            return url;
        return QUrl();
    };
    const QUrl page = webUrl(entry.value(QStringLiteral("webpage_url")).toString());
    if (!page.isEmpty() && page.toEncoded() != playlist.toEncoded())
        return page;
    const QString value = entry.value(QStringLiteral("url")).toString();
    const QString kind = entry.value(QStringLiteral("_type")).toString();
    const QUrl target = webUrl(value);
    if (!target.isEmpty() && target.toEncoded() != playlist.toEncoded()
            && (kind == QLatin1String("url") || kind == QLatin1String("url_transparent")
                || !isWebPage(target)))
        return target;
    // Flat YouTube entries sometimes carry only the video identifier.
    const QString extractor = entry.value(QStringLiteral("ie_key")).toString();
    const QRegularExpression id(QStringLiteral("^[A-Za-z0-9_-]{11}$"));
    if (extractor.compare(QLatin1String("Youtube"), Qt::CaseInsensitive) == 0
            && id.match(value).hasMatch())
        return QUrl(QStringLiteral("https://www.youtube.com/watch?v=") + value);
    return {};
}

static QString lazyPageMrl(const QUrl &page)
{
    return QStringLiteral("ytdl://page/")
        + QString::fromLatin1(QUrl::toPercentEncoding(QString::fromLatin1(page.toEncoded())));
}

// nullopt means the extractor returned a kind we cannot defer; use its
// ordinary full extraction rather than dropping a potentially valid item.
static std::optional<ResolvedLink> parseFlatPlaylist(const QJsonObject &info, const QUrl &original)
{
    if (info.value(QStringLiteral("_type")).toString() != QLatin1String("playlist"))
        return std::nullopt;
    const QJsonArray entries = info.value(QStringLiteral("entries")).toArray();
    const int expected = info.value(QStringLiteral("playlist_count")).toInt();
    ResolvedLink result;
    if (entries.isEmpty() || entries.size() > 100 || expected > 100)
    {
        result.error = qtr("The complete playlist could not be resolved.");
        return result;
    }
    if (expected > entries.size())
        result.skippedPlaylistEntries = expected - int(entries.size());
    for (const auto &value : entries)
    {
        if (value.isNull() || value.toObject().isEmpty())
        {
            ++result.skippedPlaylistEntries;
            continue;
        }
        const auto entry = value.toObject();
        const auto page = canonicalEntry(entry, original);
        if (page.isEmpty())
            return std::nullopt;
        result.playlist.push_back({lazyPageMrl(page),
            entry.value(QStringLiteral("title")).toString(), {}});
    }
    if (result.playlist.isEmpty())
        result.error = qtr("The complete playlist could not be resolved.");
    return result;
}

namespace {
struct Request
{
    QPointer<QObject> context;
    QUrl url;
    std::function<void(const ResolvedLink &)> done;
    std::function<bool()> current;
    bool lazyPlaylists = false;
    QDeadlineTimer deadline;
    bool valid() const { return context && (!current || current()); }
};

class ResolverQueue : public QObject
{
public:
    using QObject::QObject;

    void enqueue(Request request)
    {
        m_pending.enqueue(std::move(request));
        pump();
    }

private:
    void pump()
    {
        while (m_active < 2 && !m_pending.isEmpty())
        {
            Request request = m_pending.dequeue();
            if (!request.valid())
                continue;
            ++m_active;
            request.deadline = QDeadlineTimer(30000);
            const bool flat = request.lazyPlaylists;
            start(std::move(request), flat);
        }
    }

    void finished(const Request &request, const ResolvedLink &link)
    {
        --m_active;
        if (request.valid())
            request.done(link);
        QTimer::singleShot(0, this, [this] { pump(); });
    }

    void start(Request request, bool flat)
    {
        if (request.deadline.hasExpired())
        {
            ResolvedLink link;
            link.error = qtr("yt-dlp took too long.");
            finished(request, link);
            return;
        }
        const QString ytdlp = findTool(QStringLiteral("yt-dlp"));
        if (ytdlp.isEmpty())
        {
            QTimer::singleShot(0, this, [this, request] {
                ResolvedLink link;
                link.error = qtr("yt-dlp was not found.");
                link.toolMissing = true;
                finished(request, link);
            });
            return;
        }

        auto *process = new GuiMediaProcess(this);
        auto completed = std::make_shared<bool>(false);
        auto timedOut = std::make_shared<bool>(false);
        const auto finish = [this, process, request, completed](const ResolvedLink &link) {
            if (*completed)
                return;
            *completed = true;
            process->deleteLater();
            // Release the slot only after the child has exited (or failed
            // to start), not just after sending kill().
            finished(request, link);
        };
        connect(process, &QProcess::finished, this,
                [this, process, finish, completed, timedOut, request, flat](int code, QProcess::ExitStatus status) {
            if (*completed)
                return;
            ResolvedLink link;
            if (!request.valid())
            {
                finish(link);
                return;
            }
            if (*timedOut)
                link.error = qtr("yt-dlp took too long.");
            else if (status == QProcess::NormalExit)
            {
                // An extractor may report failure for one inaccessible
                // entry but emit a valid final playlist JSON document.
                // Accept that partial playlist only when omissions are
                // known. A single failed link or broken JSON still falls
                // back to the original input.
                const auto bytes = process->readAllStandardOutput();
                const auto info = QJsonDocument::fromJson(bytes).object();
                auto deferred = flat ? parseFlatPlaylist(info, request.url) : std::nullopt;
                const QString kind = info.value(QStringLiteral("_type")).toString();
                if (flat && !deferred && (kind == QLatin1String("playlist")
                        || kind == QLatin1String("url") || kind == QLatin1String("url_transparent")))
                {
                    // A delegated single or unrecognized playlist must still
                    // follow the normal full-format resolution path. Keep
                    // one queue slot and the original total deadline.
                    *completed = true;
                    process->deleteLater();
                    start(request, false);
                    return;
                }
                const auto parsed = deferred ? *deferred : parse(bytes, request.url);
                if (code == 0 || (parsed.error.isEmpty() && !parsed.playlist.isEmpty()
                                  && parsed.skippedPlaylistEntries > 0))
                    link = parsed;
                else
                    link.error = qtr("yt-dlp could not resolve the link.");
            }
            else
                link.error = qtr("yt-dlp could not resolve the link.");
            finish(link);
        });
        connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart)
                return;
            ResolvedLink link;
            link.error = qtr("yt-dlp could not be started.");
            finish(link);
        }, Qt::QueuedConnection);
        QTimer::singleShot(int(request.deadline.remainingTime()), process, [process, timedOut] {
            *timedOut = true;
            killMediaHelper(process);
        });
        auto *check = new QTimer(process);
        connect(check, &QTimer::timeout, process, [process, request] {
            if (!request.valid())
                killMediaHelper(process);
        });
        check->start(250);
        connect(request.context.data(), &QObject::destroyed, process, [process] { killMediaHelper(process); });
        // The batch reader accepts one encoded URL from stdin. In
        // particular, authentication and signed query parameters must not
        // be visible in the child process command line.
        connect(process, &QProcess::started, process, [process, request] {
            if (!request.valid())
            {
                killMediaHelper(process);
                return;
            }
            const QByteArray address = request.url.toEncoded() + '\n';
            if (process->write(address) != address.size())
                killMediaHelper(process);
            process->closeWriteChannel();
        });
        process->setStandardErrorFile(QProcess::nullDevice());
        QStringList arguments{ QStringLiteral("--no-playlist"), QStringLiteral("--ignore-errors"), QStringLiteral("--no-warnings"),
                                QStringLiteral("--format-sort-force"), QStringLiteral("-S"), QStringLiteral("res:1080,ie_pref"),
                                QStringLiteral("-f"), QStringLiteral("bv*+ba/b"),
                                // --no-playlist keeps watch links with a collection parameter
                                // as a single video. Bare playlist URLs still emit an entries object.
                                QStringLiteral("--playlist-end"), QStringLiteral("101"),
                                QStringLiteral("-J"), QStringLiteral("--batch-file"), QStringLiteral("-") };
        if (flat)
            arguments.prepend(QStringLiteral("--flat-playlist"));
        startMediaHelper(*process, ytdlp, arguments);
    }

    QQueue<Request> m_pending;
    int m_active = 0;
};

QPointer<ResolverQueue> &resolverQueue()
{
    static QPointer<ResolverQueue> queue;
    return queue;
}
} // namespace

void resolveLink(QObject *context, const QUrl &url,
                 const std::function<void(const ResolvedLink &)> &done,
                 std::function<bool()> current, bool lazyPlaylists)
{
    // All current callers submit from the UI thread. Sharing a queue across
    // controller instances keeps the number of children bounded globally.
    auto &queue = resolverQueue();
    if (!queue)
        queue = new ResolverQueue(QCoreApplication::instance());
    queue->enqueue({context, url, done, std::move(current), lazyPlaylists, {}});
}

void shutdownLinkResolver()
{
    // ThreadCleanup has already reaped all managed processes using the
    // common deadline and blocked their completion callbacks. The resolver
    // lives under QApp, which can survive interface-only unload. Discard
    // pending requests and the old active count before an interface reopens.
    auto &queue = resolverQueue();
    if (queue)
    {
        const auto children = queue->findChildren<QProcess *>(QString(), Qt::FindDirectChildrenOnly);
        // Already stopped by the common drain. If called outside that
        // contract, still never destroy a running QProcess; grant no
        // second normal budget.
        GuiMediaProcess::stop(children, 0);
        delete queue.data();
    }
}

}
