// SPDX-License-Identifier: GPL-3.0-only
#include "seatpower.h"

#include <QCoreApplication>
#include <QDebug>
#include <QSocketNotifier>
#include <QThread>
#include <QTimer>
#include <seat-power.h>
#include <fcntl.h>
#include <unistd.h>
#include <vector>
#include <utility>

namespace ScreenLocker
{
SeatPower *SeatPower::self()
{
    Q_ASSERT(QThread::currentThread() == qApp->thread());
    static auto instance = new SeatPower(qApp);
    return instance;
}

SeatPower::SeatPower(QObject *parent)
    : QObject(parent)
{
    char *error = nullptr;
    if (seat_power_client_new(SEAT_POWER_NORMAL, nullptr, 3000, &m_client, &error) < 0) {
        qWarning() << "Native power access failed:" << error;
        seat_power_string_free(error);
        return;
    }
    // The SDK subscribes before reading the snapshot. Dispatch queued messages
    // after consumers have connected; never lose preparation already in progress.
    m_notifier = new QSocketNotifier(seat_power_poll_fd(m_client), QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &SeatPower::dispatch);
    seat_power_snapshot snapshot{};
    if (seat_power_snapshot_get(m_client, &snapshot) < 0) {
        qWarning() << seat_power_last_error(m_client);
        m_notifier->setEnabled(false);
        seat_power_client_free(m_client);
        m_client = nullptr;
        return;
    }
    m_preparing = snapshot.preparing_for_sleep;
    // Synchronous SDK calls may have buffered signals after consuming socket
    // readiness. Drive that queue too, not only the borrowed descriptor.
    auto pump = new QTimer(this);
    pump->setInterval(100);
    connect(pump, &QTimer::timeout, this, [this] {
        if (m_client && m_notifier->isEnabled()) dispatch();
    });
    pump->start();
}

SeatPower::~SeatPower()
{
    seat_power_client_free(m_client);
}

bool SeatPower::isValid() const
{
    return m_client;
}

bool SeatPower::preparingForSleep() const
{
    return m_preparing;
}

int SeatPower::delaySleep(const char *reason)
{
    Q_ASSERT(QThread::currentThread() == thread());
    int fd = -1;
    if (!m_client || seat_power_inhibit(m_client, "sleep", "KWin / Screen Locker", reason, "delay", &fd) < 0) {
        qWarning() << "Native sleep inhibition failed:" << (m_client ? seat_power_last_error(m_client) : "no access");
        return -1;
    }
    const int flags = fcntl(fd, F_GETFD);
    if (flags < 0 || fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

void SeatPower::dispatch()
{
    // SDK callbacks must not reenter it. Deliver Qt signals only after dispatch
    // returns: a consumer may acquire an inhibitor from its false callback.
    std::vector<std::pair<int, bool>> events;
    const int result = seat_power_dispatch(m_client, [](void *data, int event, int active) {
        static_cast<decltype(events) *>(data)->emplace_back(event, active != 0);
    }, &events);
    if (result < 0) {
        m_notifier->setEnabled(false);
        qWarning() << "Native power event connection failed:" << seat_power_last_error(m_client);
        Q_EMIT failed();
        return;
    }
    for (const auto &[event, active] : events) {
        if (event == SEAT_POWER_SLEEP && active != m_preparing) {
            m_preparing = active;
            Q_EMIT prepareForSleep(active);
        }
    }
}
}

#include "moc_seatpower.cpp"
