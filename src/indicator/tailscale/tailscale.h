/*
 * Copyright (C) 2026 lexia lim
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License version 3, as published
 * by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranties of
 * MERCHANTABILITY, SATISFACTORY QUALITY, or FITNESS FOR A PARTICULAR
 * PURPOSE.  See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#pragma once

#include <tailscale/tailscale-parse.h>
#include <lomiri/util/DefinesPtrs.h>

#include <QByteArray>
#include <QElapsedTimer>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>

/**
 * Tailscale for the network indicator's quick settings.
 *
 * It reads tailscaled's state from its local API, over the daemon's own
 * socket (the snap's or the package's): GET /localapi/v0/status and
 * /localapi/v0/prefs, which `tailscale status --json` and `tailscale debug
 * prefs` print, and it follows the IPN bus (/localapi/v0/watch-ipn-bus) to
 * read them again when the state, the prefs or the netmap change. Reading
 * spawns no process: the tailscale snap's CLI goes through snap-confine
 * each time it runs.
 *
 * Without the socket it falls back to the CLI, once a minute.
 *
 * Changes go through the tailscale CLI as lomiri-system-settings' Tailscale
 * page drives it (plugins/network-common/tailscale.cpp): the CLI runs as
 * the user, and a change tailscaled refuses because the user is not its
 * operator yet runs the same pkexec helper, tailscale-set-operator, then
 * once more.
 *
 * Refreshes are debounced, at most one is in flight, and they are spaced
 * out: idle, Tailscale costs no process at all with the socket and two a
 * minute without it.
 */
class Tailscale: public QObject
{
    Q_OBJECT

public:
    LOMIRI_DEFINES_PTRS(Tailscale);

    // The value of exit-node for "let Tailscale pick" (Tailscale 1.86 on).
    static const QString AUTO_EXIT_NODE;

    explicit Tailscale(QObject* parent = nullptr);

    ~Tailscale();

    // The CLI or the daemon's socket is there.
    bool installed() const;

    // tailscaled answered: state() is one of its backend states.
    bool reachable() const;

    QString state() const;

    // Connected, or on its way.
    bool running() const;

    // A change is under way.
    bool busy() const;

    const TailscaleParse::Status& status() const;

    const TailscaleParse::Prefs& prefs() const;

    // The exit nodes on offer, in name order.
    QList<TailscaleParse::Node> exitNodes() const;

    // The exit node in use: its ID, AUTO_EXIT_NODE while Tailscale picks,
    // or empty for none.
    QString exitNode() const;

    // The daemon can pick the exit node itself (exit-node=auto:any).
    bool canPickExitNode() const;

public Q_SLOTS:
    // Read the state again soon: debounced, spaced out, one at a time.
    void refresh();

    void setRunning(bool running);

    // `tailscale set --<flag>=<value>`, for the flags the menu has.
    void set(const QString& flag, const QString& value);

    // An exit node's ID, AUTO_EXIT_NODE, or empty for none.
    void setExitNode(const QString& id);

Q_SIGNALS:
    void changed();

    void busyChanged(bool busy);

    // A change failed; message is tailscale's last line.
    void failed(const QString& message);

protected:
    typedef std::function<void(int code, const QString& output)> Callback;

    typedef std::function<void(int status, const QByteArray& body)> HttpCallback;

    void findCli();

    void findSocket();

    // Milliseconds, divided by the tests' time scale.
    int ms(int milliseconds) const;

    void run(const QStringList& args, bool mutating, Callback callback, bool mayBecomeOperator = true);

    void finished(const QStringList& args, bool mutating, int code, const QString& output,
                  Callback callback, bool mayBecomeOperator);

    void becomeOperator(const QStringList& retry, Callback callback);

    void change(const QStringList& args);

    void addBusy(int delta);

    // Ask for a refresh; urgent ones (after a change) are not spaced out.
    void scheduleRefresh(bool urgent);

    void startRefresh();

    void refreshDone(const TailscaleParse::Status& status, const TailscaleParse::Prefs& prefs);

    void localGet(const QString& path, HttpCallback callback);

    void startWatching();

    void watchReadyRead();

    void watchStopped();

    void poll();

    QString m_cli;

    QString m_socketPath;

    int m_timeScale = 1;

    TailscaleParse::Status m_status;

    TailscaleParse::Prefs m_prefs;

    int m_busy = 0;

    // A refresh is in flight; another was asked for meanwhile.
    bool m_refreshing = false;
    bool m_refreshPending = false;
    bool m_refreshUrgent = false;

    // When the last refresh started, to space them out.
    QElapsedTimer m_lastRefresh;

    QTimer m_refreshTimer;

    // The IPN bus.
    QLocalSocket* m_watch = nullptr;
    QByteArray m_watchBuffer;
    bool m_watchHeaders = false;
    QElapsedTimer m_watchUp;
    int m_watchBackoff = 0;
    QTimer m_watchRetry;

    // Without the socket: the CLI, now and then.
    QTimer m_pollTimer;
};
