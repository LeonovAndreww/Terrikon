/*****************************************************************************
 * lyrics_finder.cpp: Terrikon, lyrics for songs without them
 *****************************************************************************
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * ( at your option ) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "lyrics_finder.hpp"
#include "media_tools.hpp"
#include "player/player_controller.hpp"

#include <QCryptographicHash>
#include <QCursor>
#include <QFileDialog>
#include <QMenu>
#include <QSet>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>

#include <vlc_common.h>
#include <vlc_configuration.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace terrikon {

namespace {

QString cacheFolder()
{
    char *dir = config_GetUserDir(VLC_CACHE_DIR);
    const QString path = dir ? QString::fromUtf8(dir) + QStringLiteral("/lyrics") : QString();
    free(dir);
    return path;
}

QString cacheFile(const QString &key)
{
    const QString folder = cacheFolder();
    if (folder.isEmpty() || key.isEmpty())
        return {};
    const QByteArray hash = QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex();
    return folder + QLatin1Char('/') + QString::fromLatin1(hash) + QStringLiteral(".lrc");
}

/* LRC with its times multiplied by factor (a version played faster) */
QString scaleLrc(const QString &lrc, double factor)
{
    static const QRegularExpression stamp(QStringLiteral("\\[(\\d+):(\\d+(?:[.:]\\d+)?)\\]"));
    QString out;
    qsizetype from = 0;
    for (auto it = stamp.globalMatch(lrc); it.hasNext();)
    {
        const auto m = it.next();
        out += lrc.mid(from, m.capturedStart() - from);
        QString sec = m.captured(2);
        sec.replace(QLatin1Char(':'), QLatin1Char('.'));
        const double t = (m.captured(1).toLongLong() * 60 + sec.toDouble()) * factor;
        const long long cs = std::llround(t * 100);
        out += QString::asprintf("[%02lld:%02lld.%02lld]", cs / 6000, (cs / 100) % 60, cs % 100);
        from = m.capturedEnd();
    }
    return out + lrc.mid(from);
}

QString lyricsOf(const QJsonObject &o)
{
    const QString synced = o.value(QStringLiteral("syncedLyrics")).toString();
    return synced.isEmpty() ? o.value(QStringLiteral("plainLyrics")).toString() : synced;
}

}

struct LyricsFinder::Search
{
    struct Tally
    {
        QSet<qint64> seen;
        QList<Candidate> found;
    };

    Song song;
    QList<QUrl> requests;
    Tally tally;
    qsizetype next = 0;
    bool all = false;
    bool otherSpeed = false;
    bool reached = false;
    bool exactFirst = false;

    static Tally parse(const QByteArray &body, bool exact, const Song &song,
                       bool otherSpeed, Tally tally)
    {
        /* each answer kept as a choice: the nearest by length first, with
         * times before without; one of another length only for a version
         * sped up or slowed down, its times stretched to the file's */
        const auto consider = [&](const QJsonObject &o) {
            const qint64 id = o.value(QStringLiteral("id")).toInteger();
            const QString text = lyricsOf(o);
            if (text.isEmpty() || tally.seen.contains(id))
                return;
            tally.seen.insert(id);
            const double length = o.value(QStringLiteral("duration")).toDouble();
            const bool synced = !o.value(QStringLiteral("syncedLyrics")).toString().isEmpty();
            double score = song.seconds > 0 ? std::abs(length - song.seconds) : 0;
            double scale = 1;
            if (score > 15)
            {
                const double ratio = length > 0 ? song.seconds / length : 0;
                if (!otherSpeed || ratio < 0.5 || ratio > 2)
                    return;
                scale = ratio;
                score += 100;
            }
            if (!synced)
                score += 1000;
            Candidate c;
            const int secs = int(std::lround(length));
            c.label = QStringLiteral("%1 — %2  (%3:%4%5)")
                .arg(o.value(QStringLiteral("artistName")).toString(),
                     o.value(QStringLiteral("trackName")).toString())
                .arg(secs / 60).arg(secs % 60, 2, 10, QLatin1Char('0'))
                .arg(synced ? QStringLiteral(", ") + qtr("in time with the song")
                            : QStringLiteral(", ") + qtr("text only"));
            c.lrc = scale != 1 ? scaleLrc(text, scale) : text;
            c.score = score;
            tally.found << c;
        };

        const auto doc = QJsonDocument::fromJson(body);
        if (exact)
        {
            if (doc.isObject())
                consider(doc.object());
        }
        else
        {
            for (const QJsonValue &v : doc.array())
                consider(v.toObject());
        }
        return tally;
    }
};

LyricsFinder::LyricsFinder(qt_intf_t *intf, QObject *parent)
    : QObject(parent), m_intf(intf)
{
    PlayerController *player = intf->p_mainPlayerController;
    auto *later = new QTimer(this);
    later->setSingleShot(true);
    later->setInterval(300);
    connect(later, &QTimer::timeout, this, &LyricsFinder::lookLocally);
    connect(player, &PlayerController::inputChanged, this, [this, later] {
        ++m_playing;
        cancelSearch();
        setState(Idle);
        m_lookedAt.clear(); // played again: looked at again
        m_candidates.clear();
        later->start();
    });
    connect(player, &PlayerController::currentMetaChanged, later, qOverload<>(&QTimer::start));
}

void LyricsFinder::setState(State state)
{
    if (state == m_state)
        return;
    m_state = state;
    emit stateChanged();
}

LyricsFinder::Song LyricsFinder::current() const
{
    PlayerController *player = m_intf->p_mainPlayerController;
    Song song;
    song.url = player->getUrl().toString(QUrl::FullyEncoded);
    song.artist = player->getArtist().trimmed();
    song.title = player->getTitle().trimmed();
    song.album = player->getAlbum().trimmed();
    const double length = player->getLength().toSecf();
    song.seconds = length > 0 ? int(std::lround(length)) : 0;
    /* the song, wherever its file is; else the file */
    song.key = song.title.isEmpty() ? song.url
             : song.artist.toLower() + QLatin1Char('\n') + song.title.toLower();
    return song;
}

void LyricsFinder::apply(const QString &url, const QByteArray &raw)
{
    PlayerController *player = m_intf->p_mainPlayerController;
    if (raw.isEmpty() || player->getUrl().toString(QUrl::FullyEncoded) != url)
        return;
    if (!player->hasLyrics())
        player->setExternalLyrics(raw);
}

void LyricsFinder::lookLocally()
{
    PlayerController *player = m_intf->p_mainPlayerController;
    const Song song = current();
    if (song.url.isEmpty() || player->hasLyrics())
        return;
    const QString looked = song.url + QLatin1Char('\n') + song.key;
    if (looked == m_lookedAt)
        return;
    m_lookedAt = looked;

    const QUrl url(song.url);
    const QString sidecar = url.isLocalFile()
        ? QFileInfo(url.toLocalFile()).path() + QLatin1Char('/')
          + QFileInfo(url.toLocalFile()).completeBaseName() + QStringLiteral(".lrc")
        : QString();
    const QString kept = cacheFile(song.key);
    /* next to the file: maybe on a drive slow to answer */
    offThread(this, [sidecar, kept] {
        for (const QString &path : { sidecar, kept })
        {
            if (path.isEmpty())
                continue;
            QFile file(path);
            if (file.size() > 0 && file.size() < 2 * 1024 * 1024 && file.open(QIODevice::ReadOnly))
                return fromLrc(QString::fromUtf8(file.readAll()));
        }
        return QByteArray();
    }, [this, song, playing = m_playing](const QByteArray &raw) {
        if (playing == m_playing)
            apply(song.url, raw);
    });
}

LyricsFinder::~LyricsFinder()
{
    cancelSearch();
}

void LyricsFinder::cancelSearch()
{
    // Invalidate parsing results before abort() can emit finished().
    m_search.reset();
    auto *reply = std::exchange(m_pendingReply, nullptr);
    auto *deadline = std::exchange(m_requestDeadline, nullptr);
    if (!reply)
        return;
    if (deadline)
        deadline->stop();
    disconnect(reply, nullptr, this, nullptr);
    reply->abort();
    reply->deleteLater();
}

void LyricsFinder::find(bool all)
{
    if (m_state == Searching)
        return;
    const Song song = current();
    if (song.url.isEmpty())
        return;
    if (song.title.isEmpty() && QFileInfo(QUrl(song.url).path()).completeBaseName().isEmpty())
    {
        setState(NotFound);
        return;
    }

    auto search = std::make_shared<Search>();
    search->song = song;
    search->all = all;
    const QString base = QStringLiteral("https://lrclib.net/api/");

    /* What to ask for: the tags as they are, then the title cleaned of
     * what is in brackets ("(speed up)", "[Official Video]") and split
     * when it holds the artist too ("Artist - Title", as files from the
     * web often are) */
    static const QRegularExpression brackets(QStringLiteral("\\s*[\\(\\[][^\\)\\]]*[\\)\\]]"));
    static const QRegularExpression speedMark(
        QStringLiteral("speed|sped|nightcore|slowed|ускор|замедл"),
        QRegularExpression::CaseInsensitiveOption);
    const QString title = song.title.isEmpty()
        ? QFileInfo(QUrl(song.url).path()).completeBaseName() : song.title;
    /* a version played faster or slower: the same words, other times */
    search->otherSpeed = speedMark.match(title).hasMatch();
    struct Ask { QString artist, title; };
    QList<Ask> asks;
    if (!song.title.isEmpty())
        asks << Ask{ song.artist, song.title };
    QString clean = title;
    clean.remove(brackets);
    clean = clean.trimmed();
    if (const qsizetype dash = clean.indexOf(QStringLiteral(" - ")); dash > 0)
        asks << Ask{ clean.left(dash).trimmed(), clean.mid(dash + 3).trimmed() };
    else if (clean != song.title || song.title.isEmpty())
        asks << Ask{ song.artist, clean };


    /* Try the exact tuple first, then the normal and loose search queries. */
    if (!song.artist.isEmpty() && !song.title.isEmpty() && song.seconds > 0)
    {
        QUrl url(base + QStringLiteral("get"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("artist_name"), song.artist);
        q.addQueryItem(QStringLiteral("track_name"), song.title);
        if (!song.album.isEmpty())
            q.addQueryItem(QStringLiteral("album_name"), song.album);
        q.addQueryItem(QStringLiteral("duration"), QString::number(song.seconds));
        url.setQuery(q);
        search->requests << url;
        search->exactFirst = true;
    }

    for (const Ask &ask : asks)
    {
        QUrl url(base + QStringLiteral("search"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("track_name"), ask.title);
        if (!ask.artist.isEmpty())
            q.addQueryItem(QStringLiteral("artist_name"), ask.artist);
        url.setQuery(q);
        search->requests << url;
        if (!ask.artist.isEmpty())
        {
            QUrlQuery loose;
            loose.addQueryItem(QStringLiteral("q"), ask.artist + QLatin1Char(' ') + ask.title);
            url.setQuery(loose);
            search->requests << url;
        }
    }

    m_search = search;
    setState(Searching);
    fetchNext(search);
}

void LyricsFinder::fetchNext(const std::shared_ptr<Search> &search)
{
    if (search != m_search)
        return;
    if (search->next == search->requests.size() ||
        (!search->all && !search->tally.found.isEmpty()))
    {
        finishSearch(search);
        return;
    }

    // The interface owns all network handles. Parsing alone goes to a worker.
    // In particular shutdown aborts the reply before the Qt loop goes away.
    if (!m_network)
        m_network = std::make_unique<QNetworkAccessManager>();
    Q_ASSERT(!m_pendingReply);
    const bool exact = search->exactFirst && search->next == 0;
    QNetworkRequest request(search->requests.at(search->next++));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::SameOriginRedirectPolicy);
    auto *reply = m_pendingReply = m_network->get(request);
    reply->setReadBufferSize(16384);

    constexpr qsizetype maximum = 2 * 1024 * 1024;
    constexpr int limitMs = 5000;
    struct Response
    {
        QByteArray data;
        QElapsedTimer age;
        bool rejected = false;
    };
    auto bytes = std::make_shared<Response>();
    bytes->age.start();
    auto *deadline = m_requestDeadline = new QTimer(reply);
    deadline->setSingleShot(true);
    deadline->setTimerType(Qt::PreciseTimer);
    const auto acceptBytes = [reply, bytes] {
        if (bytes->rejected || bytes->age.hasExpired(limitMs))
            return false;
        const auto chunk = reply->readAll();
        if (chunk.size() > maximum - bytes->data.size())
            return false;
        bytes->data.append(chunk);
        return true;
    };
    const auto reject = [reply, bytes] {
        bytes->rejected = true;
        reply->abort();
    };
    connect(reply, &QNetworkReply::readyRead, this, [acceptBytes, reject] {
        if (!acceptBytes())
            reject();
    });
    connect(deadline, &QTimer::timeout, this, reject);

    const auto complete = [this, search, exact, reply, deadline, bytes, acceptBytes] {
        if (search != m_search || reply != m_pendingReply)
            return;
        m_pendingReply = nullptr;
        m_requestDeadline = nullptr;
        deadline->stop();
        const bool accepted = acceptBytes();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool ok = accepted && status == 200 && reply->error() == QNetworkReply::NoError;
        reply->deleteLater();
        search->reached |= ok || (accepted && status == 404);
        if (!ok)
        {
            fetchNext(search);
            return;
        }
        offThread(this, [data = std::move(bytes->data), exact, song = search->song,
                        faster = search->otherSpeed, tally = search->tally] {
            return Search::parse(data, exact, song, faster, tally);
        }, [this, search](const Search::Tally &parsed) {
            if (search != m_search)
                return;
            search->tally = parsed;
            fetchNext(search);
        });
    };
    connect(reply, &QNetworkReply::finished, this, complete);
    deadline->start(limitMs);
    if (reply->isFinished())
        complete();
}

void LyricsFinder::finishSearch(const std::shared_ptr<Search> &search)
{
    const auto publish = [this, search](const QList<Candidate> &found) {
        if (search != m_search || current().url != search->song.url)
            return;
        m_search.reset();
        m_candidates = found;
        emit candidatesChanged();
        if (found.isEmpty())
        {
            setState(search->reached ? NotFound : Failed);
            return;
        }
        if (search->all)
        {
            setState(Found);
            emit choicesReady();
        }
        else
            choose(0);
    };
    if (search->tally.found.size() < 2)
    {
        publish(search->tally.found);
        return;
    }
    offThread(this, [found = std::move(search->tally.found)] {
        auto sorted = found;
        std::stable_sort(sorted.begin(), sorted.end(),
                         [](const Candidate &a, const Candidate &b) { return a.score < b.score; });
        return sorted;
    }, publish);
}

void LyricsFinder::choose(int index)
{
    if (index < 0 || index >= m_candidates.size())
        return;
    use(m_candidates[index].lrc);
}

void LyricsFinder::use(const QString &lrc)
{
    const Song song = current();
    const QByteArray raw = fromLrc(lrc);
    if (song.url.isEmpty() || raw.isEmpty())
        return;
    m_intf->p_mainPlayerController->setExternalLyrics(raw);
    /* kept: the next time the song plays, these */
    const QString kept = cacheFile(song.key);
    if (!kept.isEmpty() && QDir().mkpath(QFileInfo(kept).path()))
    {
        /* all or nothing: a torn file would later be read as a cut-off text */
        QSaveFile file(kept);
        if (file.open(QIODevice::WriteOnly))
        {
            file.write(lrc.toUtf8());
            file.commit();
        }
    }
    setState(Found);
}

void LyricsFinder::loadFile()
{
    /* the song the dialog was opened for: another one may start meanwhile */
    const unsigned playing = m_playing;
    const QString path = QFileDialog::getOpenFileName(nullptr, qtr("Lyrics for this song"), QString(),
                                                      qtr("Lyrics (*.lrc *.txt)"));
    if (path.isEmpty() || playing != m_playing)
        return;
    /* read away from the window: the file may be on a slow drive */
    offThread(this, [path] {
        QFile f(path);
        if (f.size() < 2 * 1024 * 1024 && f.open(QIODevice::ReadOnly))
            return QString::fromUtf8(f.readAll());
        return QString();
    }, [this, playing](const QString &lrc) {
        if (playing == m_playing && !lrc.isEmpty())
            use(lrc);
    });
}

void LyricsFinder::showMenu()
{
    QMenu menu;
    QList<QAction *> picks;
    for (const Candidate &c : m_candidates)
        picks << menu.addAction(c.label);
    if (!picks.isEmpty())
        menu.addSeparator();
    QAction *search = menu.addAction(qtr("Look for other versions on LRCLIB"));
    QAction *file = menu.addAction(qtr("Load lyrics from a file…"));
    QAction *picked = menu.exec(QCursor::pos());
    if (!picked)
        return;
    if (picked == search)
        find(true);
    else if (picked == file)
        loadFile();
    else
        choose(picks.indexOf(picked));
}

QByteArray LyricsFinder::fromLrc(const QString &lrc)
{
    static const QRegularExpression stamp(QStringLiteral("^\\[(\\d+):(\\d+(?:[.:]\\d+)?)\\]"));
    static const QRegularExpression offsetTag(QStringLiteral("^\\[offset:\\s*([+-]?\\d+)\\]"),
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression tag(QStringLiteral("^\\[[a-zA-Z#]+:.*\\]$"));

    std::multimap<qint64, QString> timed;
    QStringList plain;
    qint64 offset = 0;
    const QStringList lines = lrc.split(QRegularExpression(QStringLiteral("\\r?\\n")));
    for (QString line : lines)
    {
        line = line.trimmed();
        if (const auto m = offsetTag.match(line); m.hasMatch())
        {
            offset = m.captured(1).toLongLong();
            continue;
        }
        QList<qint64> times;
        for (auto m = stamp.match(line); m.hasMatch(); m = stamp.match(line))
        {
            const double seconds = m.captured(2).replace(QLatin1Char(':'), QLatin1Char('.')).toDouble();
            times << m.captured(1).toLongLong() * 60000 + qint64(std::lround(seconds * 1000));
            line = line.mid(m.capturedLength());
        }
        if (!times.isEmpty())
        {
            for (qint64 t : times)
                timed.emplace(t, line.trimmed());
        }
        else if (!tag.match(line).hasMatch())
            plain << line;
    }

    QByteArray raw;
    const auto add = [&raw](qint64 ms, const QString &text) {
        raw += QByteArray::number(ms) + '\x1F' + text.toUtf8() + '\x1E';
    };
    if (!timed.empty())
    {
        for (const auto &[ms, text] : timed)
            add(std::max<qint64>(0, ms - offset), text);
    }
    else
    {
        while (!plain.isEmpty() && plain.last().isEmpty())
            plain.removeLast();
        while (!plain.isEmpty() && plain.first().isEmpty())
            plain.removeFirst();
        /* no times: far after any song's end, none ever current */
        qint64 ms = qint64(1) << 40;
        for (const QString &text : plain)
            add(ms++, text);
    }
    return raw;
}

}
