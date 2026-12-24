// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <KScreenLocker/kscreenlocker_export.h>
#include <QObject>

struct seat_power_client;
class QSocketNotifier;

namespace ScreenLocker
{
// One process-owned client for the compositor and its embedded locker. All
// methods and notifications run on the application thread, never a hidden worker.
class KSCREENLOCKER_EXPORT SeatPower : public QObject
{
    Q_OBJECT
public:
    static SeatPower *self();
    ~SeatPower() override;
    bool isValid() const;
    bool preparingForSleep() const;
    // Caller owns the returned CLOEXEC fd; -1 is an error, never a fake grant.
    int delaySleep(const char *reason);
Q_SIGNALS:
    void prepareForSleep(bool active);
    void failed();
private:
    explicit SeatPower(QObject *parent);
    void dispatch();
    seat_power_client *m_client = nullptr;
    QSocketNotifier *m_notifier = nullptr;
    bool m_preparing = false;
};
}
