/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/lyrics_query.hpp"

#include <QCoreApplication>
#include <QEventLoop>
#include <QHash>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <cassert>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTcpServer server;
    assert(server.listen(QHostAddress::LocalHost, 0));
    QNetworkAccessManager network;
    network.setProxy(QNetworkProxy::NoProxy);

    const terrikon::LyricsQuery fields{
        {QStringLiteral("artist_name"), QString::fromUtf8("А+Б & C")},
        {QStringLiteral("track_name"), QStringLiteral("C++ / 50% / %2B = ? #")},
        {QStringLiteral("q"), QStringLiteral("Plus + and space")},
    };
    for (const auto &path : {QStringLiteral("/get"), QStringLiteral("/search")})
    {
        QEventLoop loop;
        QByteArray received;
        const auto connection = QObject::connect(&server, &QTcpServer::newConnection, &loop, [&] {
            auto *socket = server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::readyRead, &loop, [&, socket] {
                received += socket->readAll();
                if (received.contains("\r\n\r\n"))
                {
                    socket->write("HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n");
                    socket->disconnectFromHost();
                }
            });
        });
        QUrl url;
        url.setScheme(QStringLiteral("http"));
        url.setHost(QStringLiteral("127.0.0.1"));
        url.setPort(server.serverPort());
        url.setPath(path);
        terrikon::setLyricsQuery(url, fields);
        auto *reply = network.get(QNetworkRequest(url));
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        QTimer::singleShot(2000, &loop, &QEventLoop::quit);
        loop.exec();
        QObject::disconnect(connection);
        assert(reply->isFinished() && reply->error() == QNetworkReply::NoError);
        reply->deleteLater();

        const QByteArray resource = received.split('\n').value(0).split(' ').value(1);
        assert(resource.startsWith(path.toUtf8() + '?'));
        QHash<QString, QString> decoded;
        for (const auto &field : resource.mid(resource.indexOf('?') + 1).split('&'))
        {
            const auto split = field.indexOf('=');
            assert(split > 0);
            auto formValue = field.mid(split + 1);
            // Match a form decoder: raw '+' works like a space, '%2B' does not.
            formValue.replace('+', ' ');
            decoded.insert(QUrl::fromPercentEncoding(field.left(split)), QUrl::fromPercentEncoding(formValue));
        }
        for (const auto &[key, value] : fields)
            assert(decoded.value(key) == value);
    }
    return 0;
}
