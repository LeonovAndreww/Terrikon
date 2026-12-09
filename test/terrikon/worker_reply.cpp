#include "../../modules/gui/qt/terrikon/worker_reply.hpp"

#include <QCoreApplication>
#include <cassert>
#include <thread>

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    int result = 0;
    {
        QObject owner;
        auto inbox = (new terrikon::WorkerReply(&owner))->inbox();
        std::thread work([&] { inbox->post(42, [&](int value) { result = value; }); });
        work.join();
        QCoreApplication::processEvents();
        assert(result == 42);
    }
    std::shared_ptr<terrikon::WorkerReply::Inbox> abandoned;
    {
        QObject owner;
        abandoned = (new terrikon::WorkerReply(&owner))->inbox();
        abandoned->post(99, [&](int value) { result = value; });
    }
    std::thread late([&] { abandoned->post(100, [&](int value) { result = value; }); });
    late.join();
    QCoreApplication::processEvents();
    assert(result == 42);
}
