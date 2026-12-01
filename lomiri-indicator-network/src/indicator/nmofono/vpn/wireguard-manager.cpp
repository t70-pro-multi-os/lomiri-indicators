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

#include <nmofono/vpn/wireguard-manager.h>

#include <NetworkManager.h>
#include <NetworkManagerSettingsInterface.h>
#include <NetworkManagerSettingsConnectionInterface.h>

#include <QDebug>
#include <QMap>

using namespace std;

namespace nmofono
{

using namespace connection;

namespace vpn
{

class WireguardConnection::Priv: public QObject
{
    Q_OBJECT

public:
    Priv(WireguardConnection& parent) :
        p(parent)
    {
    }

    void settingsUpdated()
    {
        auto reply = m_connection->GetSettings();
        reply.waitForFinished();
        if (reply.isError())
        {
            qWarning() << reply.error().message();
            return;
        }

        QVariantDictMap settings = reply;
        m_valid = settings.value("connection").value("type").toString() == "wireguard";

        QString id = settings.value("connection").value("id").toString();
        if (id != m_id)
        {
            m_id = id;
            Q_EMIT p.idChanged(m_id);
        }
    }

    void setActive(bool active)
    {
        if (m_active == active)
        {
            return;
        }
        m_active = active;
        Q_EMIT p.activeChanged(m_active);
    }

    void setBusy(bool busy)
    {
        if (m_busy == busy)
        {
            return;
        }
        m_busy = busy;
        Q_EMIT p.busyChanged(m_busy);
    }

    ActiveConnection::SPtr findActiveConnection() const
    {
        for (const auto& con : m_activeConnectionManager->connections())
        {
            if (con->connectionPath().path() == m_connection->path())
            {
                return con;
            }
        }
        return ActiveConnection::SPtr();
    }

public Q_SLOTS:
    void activeConnectionsUpdated()
    {
        for (const auto& con : m_activeConnectionManager->connections())
        {
            connect(con.get(), &ActiveConnection::connectionPathChanged, this, &Priv::activeConnectionsUpdated, Qt::UniqueConnection);
            connect(con.get(), &ActiveConnection::stateChanged, this, &Priv::activeConnectionsUpdated, Qt::UniqueConnection);
        }

        auto active = findActiveConnection();
        if (!active)
        {
            setActive(false);
            setBusy(false);
            return;
        }

        switch (active->state())
        {
            case ActiveConnection::State::activating:
                setActive(true);
                setBusy(true);
                break;
            case ActiveConnection::State::activated:
                setActive(true);
                setBusy(false);
                break;
            case ActiveConnection::State::deactivating:
                setActive(false);
                setBusy(true);
                break;
            default:
                setActive(false);
                setBusy(false);
                break;
        }
    }

public:
    WireguardConnection& p;

    ActiveConnectionManager::SPtr m_activeConnectionManager;

    shared_ptr<OrgFreedesktopNetworkManagerSettingsConnectionInterface> m_connection;

    QString m_id;

    bool m_valid = false;

    bool m_active = false;

    bool m_busy = false;
};

WireguardConnection::WireguardConnection(const QDBusObjectPath& path,
                                         ActiveConnectionManager::SPtr activeConnectionManager,
                                         const QDBusConnection& systemConnection) :
        d(new Priv(*this))
{
    d->m_activeConnectionManager = activeConnectionManager;
    d->m_connection = make_shared<OrgFreedesktopNetworkManagerSettingsConnectionInterface>(
                NM_DBUS_SERVICE, path.path(), systemConnection);

    d->settingsUpdated();
    connect(d->m_connection.get(), &OrgFreedesktopNetworkManagerSettingsConnectionInterface::Updated, d.get(), &Priv::settingsUpdated);

    if (!d->m_valid)
    {
        return;
    }

    d->activeConnectionsUpdated();
    connect(d->m_activeConnectionManager.get(), &ActiveConnectionManager::connectionsChanged, d.get(), &Priv::activeConnectionsUpdated);
}

WireguardConnection::~WireguardConnection()
{
}

QDBusObjectPath WireguardConnection::path() const
{
    return QDBusObjectPath(d->m_connection->path());
}

QString WireguardConnection::id() const
{
    return d->m_id;
}

bool WireguardConnection::isValid() const
{
    return d->m_valid;
}

bool WireguardConnection::isActive() const
{
    return d->m_active;
}

bool WireguardConnection::isBusy() const
{
    return d->m_busy;
}

void WireguardConnection::setActive(bool active)
{
    if (active == d->m_active)
    {
        return;
    }

    if (active)
    {
        // On straight away, as VpnConnection does: the switch would flick
        // back while NetworkManager's new active connection is on its way.
        d->setActive(true);
        if (!d->m_activeConnectionManager->activate(path()))
        {
            d->setActive(false);
            Q_EMIT activationFailed();
        }
    }
    else
    {
        auto activeConnection = d->findActiveConnection();
        if (activeConnection)
        {
            d->m_activeConnectionManager->deactivate(activeConnection);
        }
    }
}


class WireguardManager::Priv: public QObject
{
    Q_OBJECT

public:
    Priv(WireguardManager& parent) :
        p(parent)
    {
    }

    bool addConnection(const QDBusObjectPath& path)
    {
        if (m_connections.contains(path))
        {
            return false;
        }
        auto connection = make_shared<WireguardConnection>(path, m_activeConnectionManager, m_settingsInterface->connection());
        if (!connection->isValid())
        {
            return false;
        }
        m_connections[path] = connection;
        return true;
    }

public Q_SLOTS:
    void newConnection(const QDBusObjectPath& path)
    {
        if (addConnection(path))
        {
            Q_EMIT p.connectionsChanged();
        }
    }

    void connectionRemoved(const QDBusObjectPath& path)
    {
        if (m_connections.take(path))
        {
            Q_EMIT p.connectionsChanged();
        }
    }

public:
    WireguardManager& p;

    ActiveConnectionManager::SPtr m_activeConnectionManager;

    shared_ptr<OrgFreedesktopNetworkManagerSettingsInterface> m_settingsInterface;

    QMap<QDBusObjectPath, WireguardConnection::SPtr> m_connections;
};

WireguardManager::WireguardManager(ActiveConnectionManager::SPtr activeConnectionManager,
                                   const QDBusConnection& systemConnection) :
        d(new Priv(*this))
{
    d->m_activeConnectionManager = activeConnectionManager;
    d->m_settingsInterface = make_shared<OrgFreedesktopNetworkManagerSettingsInterface>(
                NM_DBUS_SERVICE, NM_DBUS_PATH_SETTINGS, systemConnection);

    for (const auto& path : d->m_settingsInterface->connections())
    {
        d->addConnection(path);
    }

    connect(d->m_settingsInterface.get(), &OrgFreedesktopNetworkManagerSettingsInterface::NewConnection, d.get(), &Priv::newConnection);
    connect(d->m_settingsInterface.get(), &OrgFreedesktopNetworkManagerSettingsInterface::ConnectionRemoved, d.get(), &Priv::connectionRemoved);
}

WireguardManager::~WireguardManager()
{
}

QList<WireguardConnection::SPtr> WireguardManager::connections() const
{
    return d->m_connections.values();
}

}
}

#include "wireguard-manager.moc"
