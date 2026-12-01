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

#include <menuitems/item.h>
#include <nmofono/vpn/wireguard-manager.h>
#include <lomiri/util/DefinesPtrs.h>

// A WireGuard profile's switch, as VpnItem is a VPN profile's.
class WireguardItem : public Item
{
    class Private;
    std::shared_ptr<Private> d;

public:
    LOMIRI_DEFINES_PTRS(WireguardItem);

    WireguardItem(nmofono::vpn::WireguardConnection::SPtr connection);

    ~WireguardItem() = default;

    MenuItem::Ptr menuItem() override;
};
