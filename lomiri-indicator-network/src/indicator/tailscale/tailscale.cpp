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
#include <QJsonDocument>
#include <QJsonObject>

#include <memory>

// The helper lomiri-system-settings installs for its Tailscale page; its
// polkit rule lets the device's administrators run it without a password.
#ifndef TAILSCALE_HELPER
#define TAILSCALE_HELPER "/usr/libexec/lomiri-system-settings/tailscale-set-operator"
#endif

namespace
{

// Set by the tests: the CLI, tailscaled's socket (a path, or empty for
// none) and a divisor for every interval below.
const char* const CLI_ENV = "INDICATOR_NETWORK_TAILSCALE_CLI";
const char* const SOCKET_ENV = "INDICATOR_NETWORK_TAILSCALE_SOCKET";
const char* const TIMESCALE_ENV = "INDICATOR_NETWORK_TAILSCALE_TIMESCALE";

// Where tailscaled listens: the snap (its --socket) and the package.
const char* const SOCKETS[] = {
    "/var/snap/tailscale/common/socket/tailscaled.sock",
    "/run/tailscale/tailscaled.sock",
    "/var/run/tailscale/tailscaled.sock",
};

// A burst of IPN bus notifications makes one refresh; after a change the
// state is read again straight away.
const int DEBOUNCE_MS = 500;
const int URGENT_DEBOUNCE_MS = 100;
// Refreshes the IPN bus asks for are at least this far apart.
const int SOCKET_MIN_INTERVAL_MS = 3000;
// Without the socket: the CLI once a minute (two processes, status and
// prefs), and never more often unless a change was made.
const int POLL_MS = 60000;
const int CLI_MIN_INTERVAL_MS = 30000;
// The IPN bus again after it closed: 5 s, then longer, up to a minute; a
// connection that stayed up this long starts the wait over.
const int WATCH_RETRY_MIN_MS = 5000;
const int WATCH_RETRY_MAX_MS = 60000;
const int WATCH_STABLE_MS = 30000;
const int HTTP_TIMEOUT_MS = 10000;

// The IPN bus notifications to follow: no private keys, and netmap updates
// rate-limited by tailscaled (ipn.NotifyNoPrivateKeys | NotifyRateLimit).
const char* const WATCH_PATH = "/localapi/v0/watch-ipn-bus?mask=272";

QByteArray request(const QString& path)
{
    // HTTP/1.0: the body ends where the connection does, never chunked.
    return "GET " + path.toUtf8() + " HTTP/1.0\r\nHost: local-tailscaled.sock\r\n\r\n";
}

// "HTTP/1.0 200 OK\r\n...\r\n\r\n<body>": the status, and the body.
int parseResponse(const QByteArray& response, QByteArray* body)
{
    const int end = response.indexOf("\r\n\r\n");
    if (end < 0)
    {
        return -1;
    }
    const QByteArray head = response.left(end);
    const QList<QByteArray> status = head.left(head.indexOf("\r\n")).split(' ');
    bool ok = false;
    const int code = status.value(1).toInt(&ok);
    if (!ok)
    {
        return -1;
    }
    *body = response.mid(end + 4);
    if (head.toLower().contains("transfer-encoding: chunked"))
    {
        QByteArray plain;
        int pos = 0;
        while (pos < body->size())
        {
            const int eol = body->indexOf("\r\n", pos);
            if (eol < 0)
            {
                break;
            }
            const int size = body->mid(pos, eol - pos).trimmed().toInt(&ok, 16);
            if (!ok || size == 0)
            {
                break;
            }
            plain += body->mid(eol + 2, size);
            pos = eol + 2 + size + 2;
        }
        *body = plain;
    }
    return code;
}

// An IPN bus notification worth reading the state again for: the backend
// state, the prefs or the netmap changed, or an error came.
bool relevant(const QByteArray& line)
{
    if (line.size() > 1024 * 1024)
    {
        // Only a netmap is this big.
        return true;
    }
    const QJsonObject n = QJsonDocument::fromJson(line).object();
    for (const char* key : {"State", "Prefs", "NetMap", "ErrMessage", "LoginFinished"})
    {
        if (n.contains(QLatin1String(key)))
        {
            return true;
        }
    }
    return false;
}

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
    bool ok = false;
    const int scale = qEnvironmentVariableIntValue(TIMESCALE_ENV, &ok);
    m_timeScale = ok && scale > 0 ? scale : 1;

    m_refreshTimer.setSingleShot(true);
    connect(&m_refreshTimer, &QTimer::timeout, this, &Tailscale::startRefresh);

    m_watchRetry.setSingleShot(true);
    connect(&m_watchRetry, &QTimer::timeout, this, &Tailscale::startWatching);

    m_pollTimer.setInterval(ms(POLL_MS));
    connect(&m_pollTimer, &QTimer::timeout, this, &Tailscale::poll);

    findCli();
    findSocket();
    if (!m_socketPath.isEmpty())
    {
        startWatching();
    }
    else
    {
        m_pollTimer.start();
    }
    scheduleRefresh(true);
}

Tailscale::~Tailscale()
{
    if (m_watch)
    {
        m_watch->disconnect(this);
        m_watch->abort();
    }
}

int Tailscale::ms(int milliseconds) const
{
    return qMax(1, milliseconds / m_timeScale);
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

void Tailscale::findSocket()
{
    if (qEnvironmentVariableIsSet(SOCKET_ENV))
    {
        const QString path = qEnvironmentVariable(SOCKET_ENV);
        m_socketPath = !path.isEmpty() && QFileInfo::exists(path) ? path : QString();
        return;
    }
    m_socketPath.clear();
    for (const char* path : SOCKETS)
    {
        if (QFileInfo::exists(QString::fromLatin1(path)))
        {
            m_socketPath = QString::fromLatin1(path);
            return;
        }
    }
}

bool Tailscale::installed() const
{
    return !m_cli.isEmpty() || !m_socketPath.isEmpty();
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
    scheduleRefresh(true);
}

void Tailscale::scheduleRefresh(bool urgent)
{
    if (urgent)
    {
        m_refreshUrgent = true;
    }
    if (m_refreshing)
    {
        // One at a time: again once this one is done.
        m_refreshPending = true;
        return;
    }
    int delay = ms(m_refreshUrgent ? URGENT_DEBOUNCE_MS : DEBOUNCE_MS);
    if (!m_refreshUrgent && m_lastRefresh.isValid())
    {
        const int minInterval = ms(m_socketPath.isEmpty() ? CLI_MIN_INTERVAL_MS : SOCKET_MIN_INTERVAL_MS);
        delay = qMax(delay, int(minInterval - m_lastRefresh.elapsed()));
    }
    // A later request never puts off one already due.
    if (!m_refreshTimer.isActive() || m_refreshTimer.remainingTime() > delay)
    {
        m_refreshTimer.start(delay);
    }
}

void Tailscale::startRefresh()
{
    if (m_refreshing)
    {
        m_refreshPending = true;
        return;
    }
    m_refreshing = true;
    m_refreshUrgent = false;
    m_lastRefresh.start();

    auto status = std::make_shared<TailscaleParse::Status>();
    auto prefs = std::make_shared<TailscaleParse::Prefs>();

    if (!m_socketPath.isEmpty())
    {
        localGet(QStringLiteral("/localapi/v0/status"), [this, status, prefs](int code, const QByteArray& body) {
            if (code != 200)
            {
                refreshDone(*status, *prefs);
                return;
            }
            *status = TailscaleParse::status(body);
            localGet(QStringLiteral("/localapi/v0/prefs"), [this, status, prefs](int code, const QByteArray& body) {
                if (code == 200)
                {
                    *prefs = TailscaleParse::prefs(body);
                }
                refreshDone(*status, *prefs);
            });
        });
        return;
    }

    if (m_cli.isEmpty())
    {
        refreshDone(*status, *prefs);
        return;
    }
    // tailscale prints the status of a stopped or logged out daemon too;
    // an error (no daemon) is not JSON.
    run({QStringLiteral("status"), QStringLiteral("--json")}, false, [this, status, prefs](int, const QString& output) {
        *status = TailscaleParse::status(output.toUtf8());
        if (!status->valid)
        {
            refreshDone(*status, *prefs);
            return;
        }
        run({QStringLiteral("debug"), QStringLiteral("prefs")}, false, [this, status, prefs](int code, const QString& output) {
            if (code == 0)
            {
                *prefs = TailscaleParse::prefs(output.toUtf8());
            }
            refreshDone(*status, *prefs);
        });
    });
}

void Tailscale::refreshDone(const TailscaleParse::Status& status, const TailscaleParse::Prefs& prefs)
{
    m_refreshing = false;
    // Without a daemon (or a JSON answer) there are no prefs either.
    const TailscaleParse::Prefs p = status.valid ? prefs : TailscaleParse::Prefs();
    if (!(status == m_status) || !(p == m_prefs))
    {
        m_status = status;
        m_prefs = p;
        Q_EMIT changed();
    }
    if (m_refreshPending)
    {
        m_refreshPending = false;
        scheduleRefresh(m_refreshUrgent);
    }
}

void Tailscale::localGet(const QString& path, HttpCallback callback)
{
    auto socket = new QLocalSocket(this);
    auto response = std::make_shared<QByteArray>();
    auto done = std::make_shared<bool>(false);
    auto finish = [socket, response, done, callback](bool complete) {
        if (*done)
        {
            return;
        }
        *done = true;
        socket->disconnect();
        socket->abort();
        socket->deleteLater();
        QByteArray body;
        const int code = complete ? parseResponse(*response, &body) : -1;
        callback(code, body);
    };
    connect(socket, &QLocalSocket::connected, socket, [socket, path]() {
        socket->write(request(path));
    });
    connect(socket, &QLocalSocket::readyRead, socket, [socket, response]() {
        *response += socket->readAll();
    });
    connect(socket, &QLocalSocket::disconnected, socket, [socket, response, finish]() {
        *response += socket->readAll();
        finish(true);
    });
    connect(socket, &QLocalSocket::errorOccurred, socket, [socket, response, finish](QLocalSocket::LocalSocketError error) {
        if (error == QLocalSocket::PeerClosedError)
        {
            *response += socket->readAll();
            finish(true);
        }
        else
        {
            finish(false);
        }
    });
    QTimer::singleShot(ms(HTTP_TIMEOUT_MS), socket, [finish]() {
        finish(false);
    });
    socket->connectToServer(m_socketPath);
}

void Tailscale::startWatching()
{
    if (m_watch || m_socketPath.isEmpty())
    {
        return;
    }
    m_watch = new QLocalSocket(this);
    m_watchBuffer.clear();
    m_watchHeaders = false;
    QLocalSocket* watch = m_watch;
    connect(watch, &QLocalSocket::connected, this, [this, watch]() {
        m_watchUp.start();
        watch->write(request(QString::fromLatin1(WATCH_PATH)));
    });
    connect(watch, &QLocalSocket::readyRead, this, &Tailscale::watchReadyRead);
    connect(watch, &QLocalSocket::disconnected, this, &Tailscale::watchStopped);
    connect(watch, &QLocalSocket::errorOccurred, this, [this, watch](QLocalSocket::LocalSocketError) {
        // A failed connect never emits disconnected.
        if (watch == m_watch && watch->state() == QLocalSocket::UnconnectedState)
        {
            watchStopped();
        }
    });
    watch->connectToServer(m_socketPath);
}

void Tailscale::watchReadyRead()
{
    if (!m_watch)
    {
        return;
    }
    m_watchBuffer += m_watch->readAll();
    bool refresh = false;
    if (!m_watchHeaders)
    {
        const int end = m_watchBuffer.indexOf("\r\n\r\n");
        if (end < 0)
        {
            if (m_watchBuffer.size() > 64 * 1024)
            {
                m_watch->abort();
                watchStopped();
            }
            return;
        }
        QByteArray body;
        if (parseResponse(m_watchBuffer, &body) != 200)
        {
            qWarning() << "Tailscale: tailscaled refused to watch its IPN bus:" << body.trimmed().left(200);
            m_watch->abort();
            watchStopped();
            return;
        }
        m_watchHeaders = true;
        m_watchBuffer.remove(0, end + 4);
        // Back on the bus: whatever changed meanwhile.
        refresh = true;
    }
    int eol;
    while ((eol = m_watchBuffer.indexOf('\n')) >= 0)
    {
        const QByteArray line = m_watchBuffer.left(eol).trimmed();
        m_watchBuffer.remove(0, eol + 1);
        if (!line.isEmpty() && relevant(line))
        {
            refresh = true;
        }
    }
    if (m_watchBuffer.size() > 16 * 1024 * 1024)
    {
        // A netmap too big to keep: it is a change all the same.
        m_watchBuffer.clear();
        refresh = true;
    }
    if (refresh)
    {
        scheduleRefresh(false);
    }
}

void Tailscale::watchStopped()
{
    if (!m_watch)
    {
        return;
    }
    QLocalSocket* watch = m_watch;
    m_watch = nullptr;
    const auto error = watch->error();
    const bool wasUp = m_watchHeaders && m_watchUp.isValid() && m_watchUp.elapsed() >= ms(WATCH_STABLE_MS);
    watch->disconnect(this);
    watch->abort();
    watch->deleteLater();

    if (error == QLocalSocket::SocketAccessError)
    {
        // Not ours to read: the CLI, once a minute.
        qWarning() << "Tailscale: cannot open" << m_socketPath << "- reading through the CLI";
        m_socketPath.clear();
        m_pollTimer.start();
        scheduleRefresh(false);
        return;
    }

    m_watchBackoff = wasUp ? 0 : qMin(m_watchBackoff + 1, 4);
    const int wait = qMin(ms(WATCH_RETRY_MAX_MS), ms(WATCH_RETRY_MIN_MS) << m_watchBackoff);
    m_watchRetry.start(wait);
    // tailscaled stopped or restarted: show it (spaced out, no process).
    scheduleRefresh(false);
}

void Tailscale::poll()
{
    // tailscaled started, or was installed, since: its socket after all.
    findSocket();
    if (!m_socketPath.isEmpty())
    {
        m_pollTimer.stop();
        startWatching();
        scheduleRefresh(true);
        return;
    }
    const bool before = installed();
    if (m_cli.isEmpty())
    {
        findCli();
    }
    if (installed() != before)
    {
        Q_EMIT changed();
    }
    scheduleRefresh(false);
}

void Tailscale::change(const QStringList& args)
{
    run(args, true, [this, args](int code, const QString& output) {
        if (code != 0)
        {
            const QString line = lastLine(output);
            Q_EMIT failed(line.isEmpty() ? QStringLiteral("tailscale %1 failed").arg(args.value(0)) : line);
        }
        scheduleRefresh(true);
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
