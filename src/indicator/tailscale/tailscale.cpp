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

#include <tailscale/tailscale.h>

#include <QDebug>
#include <QFileInfo>

#include <memory>

// The helper lomiri-system-settings installs for its Tailscale page; its
// polkit rule lets the device's administrators run it without a password.
#ifndef TAILSCALE_HELPER
#define TAILSCALE_HELPER "/usr/libexec/lomiri-system-settings/tailscale-set-operator"
#endif

namespace
{

// Set (to a path, or empty for "no Tailscale") by the tests.
const char* const CLI_ENV = "INDICATOR_NETWORK_TAILSCALE_CLI";

const int REFRESH_DELAY_MS = 300;
const int WATCH_RETRY_MIN_MS = 2000;
const int WATCH_RETRY_MAX_MS = 60000;

QString lastLine(const QString& output)
{
    const QStringList lines = output.trimmed().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    return lines.isEmpty() ? QString() : lines.last().trimmed();
}

}

const QString Tailscale::AUTO_EXIT_NODE = QStringLiteral("auto:any");

Tailscale::Tailscale(QObject* parent) :
        QObject(parent)
{
    m_refreshSoon.setSingleShot(true);
    m_refreshSoon.setInterval(REFRESH_DELAY_MS);
    connect(&m_refreshSoon, &QTimer::timeout, this, &Tailscale::refresh);

    m_watchRestart.setSingleShot(true);
    connect(&m_watchRestart, &QTimer::timeout, this, [this]() {
        if (m_cli.isEmpty())
        {
            findCli();
        }
        startWatching();
        refresh();
    });

    findCli();
    startWatching();
    refresh();
}

Tailscale::~Tailscale()
{
    if (m_watcher)
    {
        m_watcher->disconnect(this);
        m_watcher->kill();
        m_watcher->waitForFinished(1000);
    }
}

void Tailscale::findCli()
{
    if (qEnvironmentVariableIsSet(CLI_ENV))
    {
        m_cli = qEnvironmentVariable(CLI_ENV);
        return;
    }
    for (const char* path : {"/snap/bin/tailscale", "/usr/bin/tailscale", "/usr/sbin/tailscale"})
    {
        if (QFileInfo(QString::fromLatin1(path)).isExecutable())
        {
            m_cli = QString::fromLatin1(path);
            return;
        }
    }
}

bool Tailscale::installed() const
{
    return !m_cli.isEmpty();
}

bool Tailscale::reachable() const
{
    return installed() && m_status.valid && !m_status.state.isEmpty();
}

QString Tailscale::state() const
{
    return m_status.state;
}

bool Tailscale::running() const
{
    return reachable() && (m_status.state == QLatin1String("Running") || m_status.state == QLatin1String("Starting"));
}

bool Tailscale::busy() const
{
    return m_busy > 0;
}

const TailscaleParse::Status& Tailscale::status() const
{
    return m_status;
}

const TailscaleParse::Prefs& Tailscale::prefs() const
{
    return m_prefs;
}

QList<TailscaleParse::Node> Tailscale::exitNodes() const
{
    QList<TailscaleParse::Node> nodes;
    for (const auto& peer : m_status.peers)
    {
        if (peer.exitNodeOption)
        {
            nodes << peer;
        }
    }
    return nodes;
}

QString Tailscale::exitNode() const
{
    if (!m_prefs.autoExitNode.isEmpty())
    {
        return AUTO_EXIT_NODE;
    }
    if (!m_prefs.exitNodeId.isEmpty())
    {
        return m_prefs.exitNodeId;
    }
    for (const auto& peer : m_status.peers)
    {
        if (peer.exitNode || (!m_prefs.exitNodeIp.isEmpty() && peer.ipv4 == m_prefs.exitNodeIp))
        {
            return peer.id;
        }
    }
    return m_prefs.exitNodeIp;
}

bool Tailscale::canPickExitNode() const
{
    return TailscaleParse::versionAtLeast(m_status.version, 1, 86);
}

void Tailscale::addBusy(int delta)
{
    const bool before = busy();
    m_busy = qMax(0, m_busy + delta);
    if (before != busy())
    {
        Q_EMIT busyChanged(busy());
    }
}

void Tailscale::run(const QStringList& args, bool mutating, Callback callback, bool mayBecomeOperator)
{
    if (m_cli.isEmpty())
    {
        if (callback)
        {
            callback(-1, QString());
        }
        return;
    }
    if (mutating)
    {
        addBusy(1);
    }
    auto process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    auto output = std::make_shared<QString>();
    connect(process, &QProcess::readyRead, this, [process, output]() {
        *output += QString::fromUtf8(process->readAll());
    });
    connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, process, output, args, mutating, callback, mayBecomeOperator](int code, QProcess::ExitStatus status) {
        *output += QString::fromUtf8(process->readAll());
        process->deleteLater();
        finished(args, mutating, status == QProcess::NormalExit ? code : -1, *output, callback, mayBecomeOperator);
    });
    // A process that does not start never finishes.
    connect(process, &QProcess::errorOccurred, this,
            [this, process, args, mutating, callback](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
        {
            return;
        }
        process->deleteLater();
        finished(args, mutating, -1, QStringLiteral("could not run %1").arg(m_cli), callback, false);
    });
    process->start(m_cli, args);
}

void Tailscale::finished(const QStringList& args, bool mutating, int code, const QString& output,
                         Callback callback, bool mayBecomeOperator)
{
    if (code != 0 && mutating)
    {
        const QString lower = output.toLower();
        if (lower.contains(QLatin1String("access denied")) || lower.contains(QLatin1String("permission denied"))
            || lower.contains(QLatin1String("sudo tailscale")) || lower.contains(QLatin1String("--operator")))
        {
            if (mayBecomeOperator)
            {
                // Still busy: the retry takes over this run's count.
                becomeOperator(args, callback);
                return;
            }
        }
        // "tailscale up" keeps the settings the device has only when they
        // are all named again; tailscale prints the command that does.
        else if (args.value(0) == QLatin1String("up") && lower.contains(QLatin1String("non-default flags")))
        {
            for (const QString& line : output.split(QLatin1Char('\n')))
            {
                const QString command = line.trimmed();
                if (command.startsWith(QLatin1String("tailscale up ")))
                {
                    QStringList again = QProcess::splitCommand(command).mid(1);
                    for (const QString& a : args.mid(1))
                    {
                        if (!again.contains(a))
                        {
                            again << a;
                        }
                    }
                    if (!again.isEmpty() && again != args.mid(1))
                    {
                        addBusy(-1);
                        run(QStringList{QStringLiteral("up")} + again, true, callback, mayBecomeOperator);
                        return;
                    }
                }
            }
        }
    }
    if (mutating)
    {
        addBusy(-1);
    }
    if (callback)
    {
        callback(code, output);
    }
}

void Tailscale::becomeOperator(const QStringList& retry, Callback callback)
{
    auto process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, process, retry, callback](int code, QProcess::ExitStatus status) {
        const QString output = QString::fromUtf8(process->readAll());
        process->deleteLater();
        addBusy(-1);
        if (status == QProcess::NormalExit && code == 0)
        {
            run(retry, true, callback, false);
        }
        else if (callback)
        {
            callback(code ? code : -1, output);
        }
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, callback](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
        {
            return;
        }
        process->deleteLater();
        addBusy(-1);
        if (callback)
        {
            callback(-1, QStringLiteral("could not run pkexec"));
        }
    });
    process->start(QStringLiteral("pkexec"), {QStringLiteral(TAILSCALE_HELPER)});
}

void Tailscale::refresh()
{
    if (m_cli.isEmpty())
    {
        return;
    }
    if (m_refreshing > 0)
    {
        m_refreshAgain = true;
        return;
    }
    m_refreshing = 2;
    m_refreshAgain = false;

    auto status = std::make_shared<TailscaleParse::Status>();
    auto prefs = std::make_shared<TailscaleParse::Prefs>();
    auto done = [this, status, prefs]() {
        if (--m_refreshing > 0)
        {
            return;
        }
        // Without a daemon (or a JSON answer) there are no prefs either.
        if (!status->valid)
        {
            *prefs = TailscaleParse::Prefs();
        }
        if (!(*status == m_status) || !(*prefs == m_prefs))
        {
            m_status = *status;
            m_prefs = *prefs;
            Q_EMIT changed();
        }
        if (m_refreshAgain)
        {
            refresh();
        }
    };
    run({QStringLiteral("status"), QStringLiteral("--json")}, false, [status, done](int, const QString& output) {
        // tailscale prints the status of a stopped or logged out daemon too;
        // an error (no daemon) is not JSON.
        *status = TailscaleParse::status(output.toUtf8());
        done();
    });
    run({QStringLiteral("debug"), QStringLiteral("prefs")}, false, [prefs, done](int code, const QString& output) {
        if (code == 0)
        {
            *prefs = TailscaleParse::prefs(output.toUtf8());
        }
        done();
    });
}

void Tailscale::startWatching()
{
    if (m_watcher)
    {
        return;
    }
    if (m_cli.isEmpty())
    {
        // Installed later (the snap, say): look again now and then.
        m_watchRestart.start(WATCH_RETRY_MAX_MS);
        return;
    }

    m_watcher = new QProcess(this);
    m_watcher->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_watcher, &QProcess::readyRead, this, [this]() {
        m_watcher->readAll();
        m_watchBackoff = 0;
        // A burst of notifications (a new netmap and the prefs, say) makes
        // one refresh.
        m_refreshSoon.start();
    });
    auto stopped = [this]() {
        if (!m_watcher)
        {
            return;
        }
        m_watcher->deleteLater();
        m_watcher = nullptr;
        // tailscaled stopped or restarted, or never ran: watch again, less
        // often while it stays away.
        m_watchRestart.start(qMin(WATCH_RETRY_MAX_MS, WATCH_RETRY_MIN_MS << qMin(m_watchBackoff, 5)));
        m_watchBackoff++;
        refresh();
    };
    connect(m_watcher, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, stopped);
    connect(m_watcher, &QProcess::errorOccurred, this, [stopped](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
        {
            stopped();
        }
    });
    m_watcher->start(m_cli, {QStringLiteral("debug"), QStringLiteral("watch-ipn"), QStringLiteral("--netmap=false")});
}

void Tailscale::change(const QStringList& args)
{
    run(args, true, [this, args](int code, const QString& output) {
        if (code != 0)
        {
            const QString line = lastLine(output);
            Q_EMIT failed(line.isEmpty() ? QStringLiteral("tailscale %1 failed").arg(args.value(0)) : line);
        }
        refresh();
    });
}

void Tailscale::setRunning(bool running)
{
    change({running ? QStringLiteral("up") : QStringLiteral("down")});
}

void Tailscale::set(const QString& flag, const QString& value)
{
    static const QStringList allowed = {
        QStringLiteral("accept-dns"), QStringLiteral("accept-routes"),
        QStringLiteral("exit-node"), QStringLiteral("exit-node-allow-lan-access"),
    };
    if (!allowed.contains(flag))
    {
        return;
    }
    change({QStringLiteral("set"), QStringLiteral("--%1=%2").arg(flag, value)});
}

void Tailscale::setExitNode(const QString& id)
{
    QString value = id;
    if (!id.isEmpty() && id != AUTO_EXIT_NODE)
    {
        for (const auto& peer : m_status.peers)
        {
            if (peer.id == id)
            {
                value = !peer.ipv4.isEmpty() ? peer.ipv4 : !peer.dnsName.isEmpty() ? peer.dnsName : peer.ipv6;
                break;
            }
        }
    }
    set(QStringLiteral("exit-node"), value);
}
