/* This file is part of the KDE Project
   Copyright (c) 2018 Oleg Solovyov <mcpain@altlinux.org>

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 2 of the License, or
   (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "defaults.h"
#include "freememorynotifier.h"
#include <sys/sysinfo.h>

/* for getuid() */
#include <unistd.h>

#include <QDir>
#include <QMenu>
#include <QDebug>

#include <QtDBus>

#include <KLocalizedString>
#include <KConfigDialog>
#include <KNotification>
#include <KProcess>
#include <KUser>
#include <KMessageBox>

#include "settings.h"

#include <processcore/processes.h>
#include <processcore/process.h>
#include <signal.h>

FreeMemoryNotifier::FreeMemoryNotifier(QObject *parent)
    : QObject(parent)
    , m_notification(nullptr)
    , m_timer(new QTimer(this))
    , m_lastAvail(-1)
    , m_processes(new KSysGuard::Processes())
    , m_oomdNotification(nullptr)
{
    connect(m_timer, &QTimer::timeout, this, &FreeMemoryNotifier::checkFreeMemory);
    m_iface = new OrgFreedesktopOom1ManagerInterface(QStringLiteral("org.freedesktop.oom1"),
                                                     QStringLiteral("/org/freedesktop/oom1"),
                                                     QDBusConnection::systemBus(),
                                                     this);
    connect(m_iface, &OrgFreedesktopOom1ManagerInterface::Killed, this, &FreeMemoryNotifier::Killed);
    reload();
}

FreeMemoryNotifier::~FreeMemoryNotifier()
{
    // The notification is automatically destroyed when it goes away, so we only need to do this if
    // it is still being shown
    closeNotification();
}

void FreeMemoryNotifier::Killed(QString cgroup, QString reason)
{
    m_oomdNotification = new KNotification(QStringLiteral("oomdmemorynotifier"));
    m_oomdNotification->setComponentName(QStringLiteral("freememorynotifier"));
    m_oomdNotification->setText(i18nc("Killed for memory used",
                                      "<b>%1</b> was killed. Reason: <b>%2</b>", cgroup, reason));
    m_oomdNotification->sendEvent();
}

void FreeMemoryNotifier::closeNotification()
{
    if (m_notification) {
        m_notification->close();
    }
}

void FreeMemoryNotifier::createNotification()
{
    if (!m_notification) {
        m_notification = new KNotification(QStringLiteral("freememorynotif"));
        connect(m_notification, &KNotification::closed, this,
            [this]() {
                m_notification = nullptr;

                /* Notification was closed
                 * Do not create it if free RAM is ok */
                if (m_lastAvail != -1)
                    createNotification();
            });
        m_notification->setComponentName(QStringLiteral("freememorynotifier"));
        m_notification->setFlags(KNotification::NotificationFlag::Persistent);

        auto killAction = m_notification->addAction(i18n("Kill"));
        connect(killAction, &KNotificationAction::activated, this, &FreeMemoryNotifier::killProcess);

        auto taskmgrAction = m_notification->addAction(i18n("Open task manager"));
        connect(taskmgrAction, &KNotificationAction::activated, this, &FreeMemoryNotifier::showTaskManager);
    }
}

void FreeMemoryNotifier::reload()
{
    KSharedConfig::Ptr cfg = KSharedConfig::openConfig(QStringLiteral("memorynotifierrc"));
    KConfigGroup grp = cfg->group(QStringLiteral("General"));

    // If we are running, notifications are enabled
    m_enableNotification = grp.readEntry(CONFIG_ENABLE_NOTIFICATION, DEFAULT_ENABLE_NOTIFICATION);

    m_swapIncluded = grp.readEntry(CONFIG_INCLUDESWAP, DEFAULT_INCLUDESWAP);
    m_threshold = grp.readEntry<int>(CONFIG_THRESHOLD, DEFAULT_THRESHOLD);
    if (m_enableNotification)
        m_timer->start(1000 * 5 /* 5 seconds */);

    qDebug() << "UPDATING SETTINGS:";
    qDebug() << "Notifications are enabled:" << m_enableNotification;
    qDebug() << "Swap is included:" << m_swapIncluded;
    qDebug() << "Memorythreshold:" << m_threshold << "percent";
}

void FreeMemoryNotifier::updateMenu()
{
    m_processes->updateAllProcesses();
    const QList<KSysGuard::Process *> processlist = m_processes->getAllProcesses();

    qlonglong max_usage = 0;
    for (const KSysGuard::Process *process: processlist) {
        if (process->uid() != getuid())
            continue;
        qlonglong size = process->vmRSS();
        if (size > max_usage) {
            max_usage = size;
            m_process = process;
        }
    }
}

void FreeMemoryNotifier::checkFreeMemory()
{
    if (!m_enableNotification) {
        // do nothing if notifying is disabled;
        // also stop the timer that probably got us here in the first place
        m_timer->stop();

        return;
    }

    const KSysGuard::Process *processOld = m_process;

    updateMenu();

    quint64 freeram, buffers, totalram, cached = 0;
    quint64 freeswap = 0, totalswap = 0;
    quint64 total, free;

    struct sysinfo info;

    sysinfo(&info);       /* Get Information from system... */

    /*
     * The sysinfo.mem_unit member variable is not available in older 2.4 kernels.
     * If you have troubles compiling this code, set mem_unit to "1".
     */

    const int mem_unit = info.mem_unit;

    totalram = (quint64)(info.totalram)  * mem_unit; // total physical memory (without swaps)
    freeram  = (quint64)(info.freeram)   * mem_unit; // total free physical memory (without swaps)
    buffers  = (quint64)(info.bufferram) * mem_unit; // total disk buffer memory (without swaps)

    QFile file(QStringLiteral("/proc/meminfo"));
    if (file.open(QIODevice::ReadOnly)) {
        char buf[512];
        while (file.readLine(buf, sizeof(buf) - 1) > 0) {
            if (strncmp(buf,"Cached:",7)==0) {
                unsigned long v;
                v = strtoul(&buf[7],NULL,10);
                cached = (quint64)(v) * 1024; // Cached memory in RAM
                break;
            }
        }

        file.close();
    }

    // convert everything to MiB
    cached /= 1024 * 1024;
    buffers /= 1024 * 1024;

    if (m_swapIncluded) {
        totalswap = (quint64)(info.totalswap) * mem_unit; // total physical memory (swap only)
        freeswap  = (quint64)(info.freeswap)  * mem_unit; // total free physical memory (swap only)

        total = (totalram + totalswap) / (1024 * 1024); // to MiB
        free = (freeram + freeswap) / (1024 * 1024); // to MiB
    } else {
        total = totalram / (1024 * 1024); // to MiB
        free = freeram / (1024 * 1024); // to MiB
    }

    qint64 limit = (total * m_threshold) / 100;
    qint64 avail = free + cached + buffers;
    bool warn = false;

    if (avail < limit) {
        createNotification();
        int availpct = int(100 * avail / total);
        qDebug() << QStringLiteral("Free Memory Notifier: available: %1 MiB (%2 %)").arg(avail).arg(availpct);
        // avail memory dropped under a limit
        if (m_lastAvail < 0 || avail < m_lastAvail / 2) { // always warn the first time or when available dropped to a half of previous one, warn again
            m_lastAvail = avail;
            warn = true;
        } else if (avail > m_lastAvail) {     // the user freed some space
            m_lastAvail = avail;              // so warn if it goes low again
        }
        // do not change lastAvail otherwise, to handle free memory slowly going down

        // most-greedy process is changed, warn
        if (processOld != m_process) {
            warn = true;
        }

        m_notification->setText(i18nc("Warns the user that the system memory is running low, indicating the percentage",
                                      "<b>%1</b> is consuming too much memory, you have %2% remaining", m_process->name(), availpct));

        if (warn) {
            m_notification->sendEvent();
        }
    } else {                // the user freed some memory below warn limit
        m_lastAvail = -1;   // warn again if it goes under limit again
        closeNotification();
    }
}

void FreeMemoryNotifier::killProcess()
{
    QString msg;
    QString title;
    QString dontAskAgainKey;
    QString closeButton;
    msg = i18n("Are you sure you want to end this process?  Any unsaved work may be lost.");
    title =  i18nc("Dialog title", "End Process");
    dontAskAgainKey = QStringLiteral("endconfirmation");
    closeButton = i18n("End");

    int res = KMessageBox::warningContinueCancelList(new QWidget(), msg, QStringList(m_process->name()),
            title,
            KGuiItem(closeButton, QStringLiteral("process-stop")),
            KStandardGuiItem::cancel(),
            dontAskAgainKey);
    if (res != KMessageBox::Continue)
        return;

    m_processes->sendSignal(m_process->pid(), SIGTERM);
}

void FreeMemoryNotifier::showTaskManager()
{
    QDBusConnection con = QDBusConnection::sessionBus();
    QDBusConnectionInterface* interface = con.interface();
    if (interface->isServiceRegistered(QStringLiteral("org.kde.plasma-systemmonitor"))) {
        QDBusMessage msg = QDBusMessage::createMethodCall(QStringLiteral("org.kde.plasma-systemmonitor"),
                                                          QStringLiteral("/"),
                                                          QStringLiteral("org.qtproject.Qt.QWidget"),
                                                          QStringLiteral("showMaximized"));

        con.asyncCall(msg);
    }
    else {
        QString exe = QStandardPaths::findExecutable(QStringLiteral("plasma-systemmonitor"));
        QProcess::startDetached(exe, QStringList());
    }
}
