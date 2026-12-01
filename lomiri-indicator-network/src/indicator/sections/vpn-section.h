/*
 * Copyright (C) 2015 Canonical Ltd.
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
 *
 * Author: Pete Woods <pete.woods@canonical.com>
 */

#pragma once

#include <menuitems/switch-item.h>
#include <menuitems/section.h>
#include <nmofono/vpn/vpn-manager.h>
#include <nmofono/vpn/wireguard-manager.h>
#include <notify-cpp/notification-manager.h>
#include <tailscale/tailscale.h>

#include <functional>

#include <lomiri/util/DefinesPtrs.h>

class VpnSection : public Section
{
    class Private;
    std::shared_ptr<Private> d;

public:
    LOMIRI_DEFINES_PTRS(VpnSection);

    /**
     * NetworkManager's VPN and WireGuard profiles with a switch each,
     * Tailscale's switch and quick settings (this device's address, its
     * subnets and DNS, the exit node), and the way to System Settings.
     */
    VpnSection(nmofono::vpn::VpnManager::SPtr vpnManager,
               nmofono::vpn::WireguardManager::SPtr wireguardManager,
               Tailscale::SPtr tailscale,
               notify::NotificationManager::SPtr notificationManager);
    virtual ~VpnSection() = default;

    virtual ActionGroup::Ptr actionGroup();
    virtual MenuModel::Ptr menuModel();

    // A VPN, WireGuard tunnel or Tailscale is connected.
    bool active() const;

    // Called with active() now and whenever it changes.
    void setActiveCallback(std::function<void(bool)> callback);
};
