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

#include <nmofono/connection/active-connection-manager.h>
#include <lomiri/util/DefinesPtrs.h>

#include <QDBusConnection>
#include <QDBusObjectPath>
#include <QList>
#include <QObject>
#include <QString>

namespace nmofono
{
namespace vpn
{

/**
 * A WireGuard profile of NetworkManager. NetworkManager keeps these apart
 * from its VPN plugins' profiles: their connection.type is "wireguard", not
 * "vpn", so VpnManager (and the connectivity service built on it, which
 * edits OpenVPN and PPTP settings) never sees them.
 */
class WireguardConnection: public QObject
{
    Q_OBJECT

public:
    LOMIRI_DEFINES_PTRS(WireguardConnection);

    WireguardConnection(const QDBusObjectPath& path,
                        connection::ActiveConnectionManager::SPtr activeConnectionManager,
                        const QDBusConnection& systemConnection);

    ~WireguardConnection();

    QDBusObjectPath path() const;

    QString id() const;

    bool isValid() const;

    bool isActive() const;

    bool isBusy() const;

public Q_SLOTS:
    void setActive(bool active);

Q_SIGNALS:
    void idChanged(const QString& id);

    void activeChanged(bool active);

    void busyChanged(bool busy);

    // NetworkManager refused to turn it on.
    void activationFailed();

protected:
    class Priv;
    std::shared_ptr<Priv> d;
};

/**
 * NetworkManager's WireGuard profiles, kept up to date from its
 * NewConnection and ConnectionRemoved signals.
 */
class WireguardManager: public QObject
{
    Q_OBJECT

public:
    LOMIRI_DEFINES_PTRS(WireguardManager);

    WireguardManager(connection::ActiveConnectionManager::SPtr activeConnectionManager,
                     const QDBusConnection& systemConnection);

    ~WireguardManager();

    QList<WireguardConnection::SPtr> connections() const;

Q_SIGNALS:
    void connectionsChanged();

protected:
    class Priv;
    std::shared_ptr<Priv> d;
};

}
}
