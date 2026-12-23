/*****************************************************************************
 * Copyright (C) 2024 VLC authors and VideoLAN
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

#include "dialogs/dialogs/dialogmodel.hpp"
#include "../../../../lib/libvlc_internal.h"

#include <QTest>
#include <QSignalSpy>
#include <QThreadPool>
#include <atomic>
#include <memory>

using namespace Qt::StringLiterals;

class TestVLCDialogModel : public QObject
{
    Q_OBJECT

    struct Result {
        std::atomic<bool> ready = false;
        int action = -1;
        vlc_dialog_id *id = nullptr;
        QString username;
        QString password;
        bool store = false;
    };

    libvlc_instance_t *m_libvlc = nullptr;
    vlc_object_t *m_object = nullptr;
    VLCDialogModel *m_model = nullptr;
    QThreadPool m_pool;

    QVariant field(const QString &key) const { return m_model->current().value(key); }
    QString token() const { return field(u"token"_s).toString(); }

    auto question(const QByteArray &title)
    {
        auto result = std::make_shared<Result>();
        m_pool.start([object = m_object, result, title] {
            result->action = vlc_dialog_wait_question(object, VLC_DIALOG_QUESTION_WARNING,
                "Cancel", "Yes", "No", title.constData(), "Question text");
            result->ready = true;
        });
        return result;
    }

    vlc_dialog_id *progress(const char *title)
    {
        return vlc_dialog_display_progress(m_object, false, 0.f, "Cancel", title, "Waiting");
    }

private slots:
    void initTestCase()
    {
        const char *args[] = {"--no-media-library", "--no-plugins-cache"};
        m_libvlc = libvlc_new(ARRAY_SIZE(args), args);
        QVERIFY(m_libvlc);
        m_object = VLC_OBJECT(m_libvlc->p_libvlc_int);
    }

    void cleanupTestCase()
    {
        if (m_libvlc)
            libvlc_release(m_libvlc);
    }

    void init()
    {
        m_model = VLCDialogModel::createInstance(m_object);
    }

    void cleanup()
    {
        VLCDialogModel::killInstance();
        QVERIFY(m_pool.waitForDone(2000));
    }

    void testProgressBeforeView()
    {
        auto result = std::make_shared<Result>();
        m_pool.start([object = m_object, result] {
            result->id = vlc_dialog_display_progress(object, false, 0.f, "Cancel", "Disk", "Waiting");
            result->ready = true;
        });

        // No QML provider is needed to receive or complete a request.
        QTRY_VERIFY(result->ready);
        QVERIFY(result->id);
        QTRY_COMPARE(field(u"title"_s).toString(), u"Disk"_s);
        m_model->dismiss(token());
        QVERIFY(vlc_dialog_is_cancelled(m_object, result->id));
        vlc_dialog_release(m_object, result->id);
        QVERIFY(token().isEmpty());
    }

    void testProgressQueue()
    {
        auto *disk = progress("Drive recovery");
        auto *cache = progress("Building cache");
        QVERIFY(disk && cache);
        QTRY_COMPARE(field(u"title"_s).toString(), u"Drive recovery"_s);
        const auto diskToken = token();
        QCOMPARE(vlc_dialog_update_progress_text(m_object, cache, 0.25f, "Scanning"), 0);
        QVERIFY(!vlc_dialog_is_cancelled(m_object, disk));
        m_model->dismiss(diskToken);
        QVERIFY(vlc_dialog_is_cancelled(m_object, disk));
        vlc_dialog_release(m_object, disk);
        QTRY_COMPARE(field(u"title"_s).toString(), u"Building cache"_s);
        QTRY_COMPARE(field(u"text"_s).toString(), u"Scanning"_s);
        QCOMPARE(field(u"position"_s).toFloat(), 0.25f);

        // The old button's token cannot dismiss the next request.
        m_model->dismiss(diskToken);
        QVERIFY(!vlc_dialog_is_cancelled(m_object, cache));
        const auto cacheToken = token();

        // The producer finishes while its progress dialog is still on screen.
        vlc_dialog_release(m_object, cache);
        m_model->dismiss(cacheToken);
        QCoreApplication::processEvents();
        QVERIFY(token().isEmpty());
    }

    void testQuestionPreemptsProgress()
    {
        auto *disk = progress("Drive recovery");
        QVERIFY(disk);
        QTRY_COMPARE(field(u"kind"_s).toInt(), int(VLCDialogModel::Progress));
        const auto progressToken = token();
        auto first = question("First question");
        QTRY_COMPARE(field(u"title"_s).toString(), u"First question"_s);
        const auto firstToken = token();
        auto second = question("Second question");
        QCOMPARE(field(u"text"_s).toString(), u"Question text"_s);
        QCOMPARE(field(u"action1"_s).toString(), u"Yes"_s);
        QCOMPARE(field(u"type"_s).toInt(), int(VLC_DIALOG_QUESTION_WARNING));
        m_model->replyQuestion(firstToken, 2);
        QTRY_VERIFY(first->ready);
        QCOMPARE(first->action, 2);
        QTRY_COMPARE(field(u"title"_s).toString(), u"Second question"_s);
        m_model->replyQuestion(firstToken, 2);
        m_model->replyQuestion(token(), 1);
        QTRY_VERIFY(second->ready);
        QCOMPARE(second->action, 1);
        QCOMPARE(token(), progressToken);
        QVERIFY(!vlc_dialog_is_cancelled(m_object, disk));
        vlc_dialog_release(m_object, disk);
        QTRY_VERIFY(token().isEmpty());
    }

    void testLogin()
    {
        auto result = std::make_shared<Result>();
        m_pool.start([object = m_object, result] {
            char *user = nullptr, *password = nullptr;
            result->action = vlc_dialog_wait_login(object, &user, &password, &result->store,
                                                   "Default User", "Login", "Please log in");
            result->username = QString::fromUtf8(user);
            result->password = QString::fromUtf8(password);
            free(user);
            free(password);
            result->ready = true;
        });
        QTRY_COMPARE(field(u"title"_s).toString(), u"Login"_s);
        QCOMPARE(field(u"kind"_s).toInt(), int(VLCDialogModel::Login));
        QCOMPARE(field(u"askStore"_s).toBool(), true);
        QCOMPARE(field(u"defaultUser"_s).toString(), u"Default User"_s);
        m_model->replyLogin(token(), u"test user"_s, u"test text"_s, false);
        QTRY_VERIFY(result->ready);
        QCOMPARE(result->action, 1);
        QCOMPARE(result->username, u"test user"_s);
        QCOMPARE(result->password, u"test text"_s);
        QVERIFY(!result->store);
    }

    void testCompleteBeforeUiDelivery()
    {
        auto *disk = progress("Short operation");
        QVERIFY(disk);
        vlc_dialog_release(m_object, disk);
        QSignalSpy shown(m_model, &VLCDialogModel::currentChanged);
        QCoreApplication::processEvents();
        QCOMPARE(shown.count(), 0);
        QVERIFY(token().isEmpty());
    }

    void testShutdown()
    {
        auto result = question("Closing question");
        QTRY_COMPARE(field(u"title"_s).toString(), u"Closing question"_s);
        auto *progressOnClose = progress("Closing progress");
        QVERIFY(progressOnClose);
        m_model->shutdown();
        m_model->shutdown();
        QTRY_VERIFY(result->ready);
        QCOMPARE(result->action, 0);
        QVERIFY(vlc_dialog_is_cancelled(m_object, progressOnClose));
        vlc_dialog_release(m_object, progressOnClose);
        QVERIFY(token().isEmpty());
    }

    void testSameThread()
    {
        const int reply = vlc_dialog_wait_question(m_object, VLC_DIALOG_QUESTION_WARNING,
                                                   "Cancel", "Yes", nullptr, "Title", "Message");
        QCOMPARE(reply, 0);
    }
};

QTEST_GUILESS_MAIN(TestVLCDialogModel)
#include "test_vlc_dialog_model.moc"
