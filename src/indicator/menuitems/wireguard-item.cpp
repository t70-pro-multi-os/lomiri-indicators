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

#include <menuitems/wireguard-item.h>
#include <menuitems/switch-item.h>

using namespace std;
using namespace nmofono::vpn;

class WireguardItem::Private
{
public:
    WireguardConnection::SPtr m_connection;
    SwitchItem::Ptr m_item;
};

WireguardItem::WireguardItem(WireguardConnection::SPtr connection)
    : d(new Private)
{
    d->m_connection = connection;

    static int id = 0;
    ++id;
    d->m_item = make_shared<SwitchItem>(d->m_connection->id(), "vpn", "wireguard" + QString::number(id));
    d->m_item->menuItem()->setIcon("network-vpn");
    d->m_item->setState(d->m_connection->isActive());
    d->m_item->setEnabled(!d->m_connection->isBusy());
    m_actionGroupMerger->add(d->m_item->actionGroup());

    auto item = d->m_item;
    connect(d->m_connection.get(), &WireguardConnection::idChanged, d->m_item->menuItem().get(), &MenuItem::setLabel);
    connect(d->m_connection.get(), &WireguardConnection::busyChanged, d->m_item.get(), [item](bool busy) {
        item->setEnabled(!busy);
    });
    connect(d->m_connection.get(), &WireguardConnection::activeChanged, d->m_item.get(), &SwitchItem::setState);
    connect(d->m_item.get(), &SwitchItem::stateUpdated, d->m_connection.get(), &WireguardConnection::setActive);
}

MenuItem::Ptr
WireguardItem::menuItem()
{
    return d->m_item->menuItem();
}
