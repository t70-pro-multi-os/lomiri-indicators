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

#include <indicator-network-test-base-phone.h>

#include <QDebug>
#include <QTestEventLoop>
#include <QSignalSpy>
#include <QElapsedTimer>
#include <QTest>

using namespace std;
using namespace testing;
namespace mh = lomiri::gmenuharness;

namespace
{

class TestIndicatorVpn: public IndicatorNetworkTestBasePhone
{
protected:
    // What the menu around the VPN section looks like on the phone profile,
    // which Lomiri uses on phones and tablets.
    static mh::MenuItemMatcher phoneMenu(const mh::MenuItemMatcher& vpnSection)
    {
        return mh::MenuItemMatcher()
            .mode(mh::MenuItemMatcher::Mode::all)
            .submenu()
            .item(flightModeSwitch())
            .item(mh::MenuItemMatcher())
            .item(wifiEnableSwitch())
            .item(mh::MenuItemMatcher())
            .item(wifiSettings())
            .item(vpnSection);
    }
};

TEST_F(TestIndicatorVpn, ReadStateAtStartup)
{
    // Add VPN configurations
    auto appleConnection = createVpnConnection("apple");
    auto bananaConnection = createVpnConnection("banana");
    auto coconutConnection = createVpnConnection("coconut");

    // Add a physical device to use for the connection
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);

    // Activate the banana connection
    auto activeConnection = createActiveConnection("0", device, bananaConnection, "/");

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(mh::MenuItemMatcher()
            .mode(mh::MenuItemMatcher::Mode::all)
            .submenu()
            .item(flightModeSwitch())
            .item(mh::MenuItemMatcher())
            .item(wifiEnableSwitch())
            .item(mh::MenuItemMatcher())
            .item(wifiSettings())
            .item(mh::MenuItemMatcher()
                .section()
                .item(vpnHeader())
                .item(vpnConnection("apple"))
                .item(vpnConnection("banana", ConnectionStatus::connected))
                .item(vpnConnection("coconut"))
                .item(vpnSettings())
            )
        ).match());
}

TEST_F(TestIndicatorVpn, FollowStateChanges)
{
    // Add VPN configurations
    auto appleConnection = createVpnConnection("apple");
    auto bananaConnection = createVpnConnection("banana");

    // Add a physical device to use for the connection
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(mh::MenuItemMatcher()
            .mode(mh::MenuItemMatcher::Mode::all)
            .submenu()
            .item(flightModeSwitch())
            .item(mh::MenuItemMatcher())
            .item(wifiEnableSwitch())
            .item(mh::MenuItemMatcher())
            .item(wifiSettings())
            .item(mh::MenuItemMatcher()
                .section()
                .item(vpnHeader())
                .item(vpnConnection("apple"))
                .item(vpnConnection("banana"))
                .item(vpnSettings())
            )
        ).match());

    // Activate the apple connection
    auto activeConnection = createActiveConnection("0", device, appleConnection, "/");

    // Create another inactive connection
    auto coconutConnection = createVpnConnection("coconut");

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(mh::MenuItemMatcher()
            .mode(mh::MenuItemMatcher::Mode::all)
            .submenu()
            .item(flightModeSwitch())
            .item(mh::MenuItemMatcher())
            .item(wifiEnableSwitch())
            .item(mh::MenuItemMatcher())
            .item(wifiSettings())
            .item(mh::MenuItemMatcher()
                .section()
                .item(vpnHeader())
                .item(vpnConnection("apple", ConnectionStatus::connected))
                .item(vpnConnection("banana"))
                .item(vpnConnection("coconut"))
                .item(vpnSettings())
            )
        ).match());
}

TEST_F(TestIndicatorVpn, ActivatesConnection)
{
    // Add VPN configurations
    auto appleConnection = createVpnConnection("apple");

    // Add a physical device to use for the connection
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);

    ASSERT_NO_THROW(startIndicator());

    QSignalSpy networkManagerMockInterfaceSpy(&networkManagerMockInterface(),
                                   SIGNAL(MethodCalled(const QString &, const QVariantList &)));

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(mh::MenuItemMatcher()
            .mode(mh::MenuItemMatcher::Mode::all)
            .submenu()
            .item(flightModeSwitch())
            .item(mh::MenuItemMatcher())
            .item(wifiEnableSwitch())
            .item(mh::MenuItemMatcher())
            .item(wifiSettings())
            .item(mh::MenuItemMatcher()
                .section()
                .item(vpnHeader())
                .item(vpnConnection("apple")
                    .activate()
                )
                .item(vpnSettings())
            )
        ).match());

    // The call by its name: the mock also sees the indicator's own calls
    // (GetDevices), before or after it, and the NM mock calling its own
    // methods to make the state consistent.
    QElapsedTimer timer;
    timer.start();
    QVariantList call;
    while (call.isEmpty() && timer.elapsed() < 10000)
    {
        try
        {
            call = getMethodCall(networkManagerMockInterfaceSpy, "ActivateConnection");
        }
        catch (const domain_error&)
        {
            networkManagerMockInterfaceSpy.wait(500);
        }
    }
    EXPECT_EQ(qVariantToString(QVariant(QVariantList()
            << QVariant::fromValue(QDBusObjectPath(appleConnection))
            << QVariant::fromValue(QDBusObjectPath("/"))
            << QVariant::fromValue(QDBusObjectPath("/")))),
              qVariantToString(QVariant(call)));
}

TEST_F(TestIndicatorVpn, DeactivatesConnection)
{
    // Add VPN configurations
    auto appleConnection = createVpnConnection("apple");

    // Add a physical device to use for the connection
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);

    // Activate the apple connection
    auto activeConnection = createActiveConnection("0", device, appleConnection, "/");

    ASSERT_NO_THROW(startIndicator());

    QSignalSpy networkManagerMockInterfaceSpy(&networkManagerMockInterface(),
                                   SIGNAL(MethodCalled(const QString &, const QVariantList &)));

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(mh::MenuItemMatcher()
            .mode(mh::MenuItemMatcher::Mode::all)
            .submenu()
            .item(flightModeSwitch())
            .item(mh::MenuItemMatcher())
            .item(wifiEnableSwitch())
            .item(mh::MenuItemMatcher())
            .item(wifiSettings())
            .item(mh::MenuItemMatcher()
                .section()
                .item(vpnHeader())
                .item(vpnConnection("apple", ConnectionStatus::connected)
                    .activate()
                )
                .item(vpnSettings())
            )
        ).match());

    // The call by its name: the mock also sees the indicator's own calls
    // (GetDevices), before or after it, and the NM mock calling its own
    // methods to make the state consistent.
    QElapsedTimer timer;
    timer.start();
    QVariantList call;
    while (call.isEmpty() && timer.elapsed() < 10000)
    {
        try
        {
            call = getMethodCall(networkManagerMockInterfaceSpy, "DeactivateConnection");
        }
        catch (const domain_error&)
        {
            networkManagerMockInterfaceSpy.wait(500);
        }
    }
    EXPECT_EQ(qVariantToString(QVariant(QVariantList()
            << QVariant::fromValue(QDBusObjectPath(activeConnection)))),
              qVariantToString(QVariant(call)));
}

TEST_F(TestIndicatorVpn, importConnection)
{
    // Add VPN configurations
    auto sampleConnection = importVpnConnection();

    // Add a physical device to use for the connection
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(mh::MenuItemMatcher()
            .mode(mh::MenuItemMatcher::Mode::all)
            .submenu()
            .item(flightModeSwitch())
            .item(mh::MenuItemMatcher())
            .item(wifiEnableSwitch())
            .item(mh::MenuItemMatcher())
            .item(wifiSettings())
            .item(mh::MenuItemMatcher()
                .section()
                .item(vpnHeader())
                .item(vpnConnection("sample.ovpn"))
                .item(vpnSettings())
            )
        ).match());
}

static mh::MenuItemMatcher switchItem(const string& label, bool toggled)
{
    return mh::MenuItemMatcher::checkbox()
        .label(label)
        .string_attribute("x-ayatana-type", "org.ayatana.indicator.switch")
        .toggled(toggled);
}

static mh::MenuItemMatcher radioItem(const string& label, bool toggled)
{
    return mh::MenuItemMatcher::radio()
        .label(label)
        .action("indicator.vpn.tailscale-exit-node")
        .toggled(toggled);
}

static shared_ptr<GVariant> stringParameter(const string& value)
{
    return shared_ptr<GVariant>(g_variant_ref_sink(g_variant_new_string(value.c_str())), &mh::gvariant_deleter);
}

// A tailnet: this device, an exit node of the user's, one offline, a
// Mullvad exit node and a device that is not one.
static QString tailnetStatus(const QString& state = "Running", const QString& exitNode = "")
{
    return QString(R"({
  "Version": "1.90.4-t1234abcd",
  "BackendState": "%1",
  "Self": {"ID": "nSELF", "HostName": "t70", "DNSName": "t70.tail1234.ts.net.",
           "TailscaleIPs": ["100.64.0.1", "fd7a:115c:a1e0::1"], "Online": true},
  "Peer": {
    "nodekey:1": {"ID": "nNAS", "HostName": "nas", "DNSName": "nas.tail1234.ts.net.",
                  "TailscaleIPs": ["100.64.0.2"], "Online": true, "ExitNodeOption": true,
                  "ExitNode": %2},
    "nodekey:2": {"ID": "nOLD", "HostName": "old-pc", "DNSName": "old-pc.tail1234.ts.net.",
                  "TailscaleIPs": ["100.64.0.3"], "Online": false, "ExitNodeOption": true},
    "nodekey:3": {"ID": "nMUL", "HostName": "jp-tyo-wg-001.mullvad.ts.net",
                  "DNSName": "jp-tyo-wg-001.mullvad.ts.net.", "TailscaleIPs": ["100.64.0.4"],
                  "Online": true, "ExitNodeOption": true, "ExitNode": %3,
                  "Location": {"Country": "Japan", "CountryCode": "JP", "City": "Tokyo", "CityCode": "TYO"}},
    "nodekey:4": {"ID": "nPHONE", "HostName": "phone", "DNSName": "phone.tail1234.ts.net.",
                  "TailscaleIPs": ["100.64.0.5"], "Online": true}
  }
})").arg(state, exitNode == "nNAS" ? "true" : "false", exitNode == "nMUL" ? "true" : "false");
}

static QString tailnetPrefs(const QString& exitNode = "", bool routeAll = true)
{
    return QString(R"({"WantRunning": true, "RouteAll": %1, "CorpDNS": false,
                       "ExitNodeID": "%2", "ExitNodeAllowLANAccess": false})")
        .arg(routeAll ? "true" : "false", exitNode);
}

TEST_F(TestIndicatorVpn, NoVpnStillOffersSettings)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::all)
            .item(vpnSettings())
        )).match());
}

TEST_F(TestIndicatorVpn, WireguardReadStateAtStartup)
{
    auto appleConnection = createVpnConnection("apple");
    auto wgConnection = createWireguardConnection("wg-home");
    auto officeConnection = createWireguardConnection("office");

    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    auto activeConnection = createActiveConnection("0", device, wgConnection, "/");

    ASSERT_NO_THROW(startIndicator());

    // NetworkManager's VPN and WireGuard profiles together, by name.
    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::all)
            .item(vpnHeader())
            .item(vpnConnection("apple"))
            .item(vpnConnection("office"))
            .item(vpnConnection("wg-home", ConnectionStatus::connected))
            .item(vpnSettings())
        )).match());

    // Gone from NetworkManager, gone from the menu.
    deleteSettings(officeConnection);
    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::all)
            .item(vpnHeader())
            .item(vpnConnection("apple"))
            .item(vpnConnection("wg-home", ConnectionStatus::connected))
            .item(vpnSettings())
        )).match());
}

TEST_F(TestIndicatorVpn, WireguardActivatesConnection)
{
    auto wgConnection = createWireguardConnection("wg-home");

    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);

    ASSERT_NO_THROW(startIndicator());

    QSignalSpy networkManagerMockInterfaceSpy(&networkManagerMockInterface(),
                                   SIGNAL(MethodCalled(const QString &, const QVariantList &)));

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .item(vpnHeader())
            .item(vpnConnection("wg-home").activate())
            .item(vpnSettings())
        )).match());

    QElapsedTimer timer;
    timer.start();
    QVariantList call;
    while (call.isEmpty() && timer.elapsed() < 10000)
    {
        try
        {
            call = getMethodCall(networkManagerMockInterfaceSpy, "ActivateConnection");
        }
        catch (const domain_error&)
        {
            networkManagerMockInterfaceSpy.wait(500);
        }
    }
    EXPECT_EQ(qVariantToString(QVariant(QVariantList()
            << QVariant::fromValue(QDBusObjectPath(wgConnection))
            << QVariant::fromValue(QDBusObjectPath("/"))
            << QVariant::fromValue(QDBusObjectPath("/")))),
              qVariantToString(QVariant(call)));
}

TEST_F(TestIndicatorVpn, WireguardDeactivatesConnection)
{
    auto wgConnection = createWireguardConnection("wg-home");

    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    auto activeConnection = createActiveConnection("0", device, wgConnection, "/");

    ASSERT_NO_THROW(startIndicator());

    QSignalSpy networkManagerMockInterfaceSpy(&networkManagerMockInterface(),
                                   SIGNAL(MethodCalled(const QString &, const QVariantList &)));

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .item(vpnHeader())
            .item(vpnConnection("wg-home", ConnectionStatus::connected).activate())
            .item(vpnSettings())
        )).match());

    QElapsedTimer timer;
    timer.start();
    QVariantList call;
    while (call.isEmpty() && timer.elapsed() < 10000)
    {
        try
        {
            call = getMethodCall(networkManagerMockInterfaceSpy, "DeactivateConnection");
        }
        catch (const domain_error&)
        {
            networkManagerMockInterfaceSpy.wait(500);
        }
    }
    EXPECT_EQ(qVariantToString(QVariant(QVariantList()
            << QVariant::fromValue(QDBusObjectPath(activeConnection)))),
              qVariantToString(QVariant(call)));
}

TEST_F(TestIndicatorVpn, VpnActiveShowsLockInPanel)
{
    auto wgConnection = createWireguardConnection("wg-home");

    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(mh::MenuItemMatcher()
            .state_icons({"gsm-3g-full"})
        ).match());

    // A lock beside the network icons while a tunnel is up.
    auto activeConnection = createActiveConnection("0", device, wgConnection, "/");
    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(mh::MenuItemMatcher()
            .state_icons({"gsm-3g-full", "lock"})
        ).match());

    removeActiveConnection(device, activeConnection);
    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(mh::MenuItemMatcher()
            .state_icons({"gsm-3g-full"})
        ).match());
}

TEST_F(TestIndicatorVpn, TailscaleQuickSettings)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    fakeTailscale(tailnetStatus(), tailnetPrefs());
    fakeWlCopy();

    ASSERT_NO_THROW(startIndicator());

    // Tailscale on, this device's address, subnets and DNS, and the exit
    // nodes: none in use, automatic, the tailnet's own (Mullvad's are in
    // System Settings).
    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::all)
            .item(vpnHeader())
            .item(switchItem("Tailscale", true).action("indicator.vpn.tailscale"))
            .item(mh::MenuItemMatcher()
                .label("Copy this device's address (100.64.0.1)")
                .action("indicator.vpn.tailscale-copy-address"))
            .item(switchItem("Use Tailscale subnets", true))
            .item(switchItem("Use Tailscale DNS", false))
            .item(sectionHeader("Exit node"))
            .item(radioItem("No exit node", true))
            .item(radioItem("Automatic (recommended)", false))
            .item(radioItem("nas", false))
            .item(radioItem("old-pc (offline)", false))
            .item(mh::MenuItemMatcher()
                .label("More exit nodes…")
                .action("indicator.vpn.tailscale-exit-node-settings"))
            .item(vpnSettings())
        )).match());
}

TEST_F(TestIndicatorVpn, TailscaleCopiesAddress)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    fakeTailscale(tailnetStatus(), tailnetPrefs());
    fakeWlCopy();

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::starts_with)
            .item(vpnHeader())
            .item(switchItem("Tailscale", true))
            .item(mh::MenuItemMatcher()
                .action("indicator.vpn.tailscale-copy-address")
                .activate())
        )).match());

    QElapsedTimer timer;
    timer.start();
    while (wlCopyLog().isEmpty() && timer.elapsed() < 10000)
    {
        QTest::qWait(100);
    }
    EXPECT_EQ("100.64.0.1\n", wlCopyLog().toStdString());
}

TEST_F(TestIndicatorVpn, TailscaleChoosesExitNode)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    fakeTailscale(tailnetStatus(), tailnetPrefs());

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::starts_with)
            .item(vpnHeader())
            .item(switchItem("Tailscale", true))
            .item(mh::MenuItemMatcher()
                .label("This device's address: 100.64.0.1"))
            .item(switchItem("Use Tailscale subnets", true))
            .item(switchItem("Use Tailscale DNS", false))
            .item(sectionHeader("Exit node"))
            .item(radioItem("No exit node", true))
            .item(radioItem("Automatic (recommended)", false))
            .item(radioItem("nas", false).activate(stringParameter("nNAS")))
        )).match());

    // By its Tailscale address, as `tailscale set --exit-node` takes it.
    EXPECT_TRUE(waitForTailscaleCommand("set --exit-node=100.64.0.2")) << tailscaleLog().toStdString();
}

TEST_F(TestIndicatorVpn, TailscaleExitNodeInUse)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    fakeTailscale(tailnetStatus("Running", "nMUL"), tailnetPrefs("nMUL"));

    ASSERT_NO_THROW(startIndicator());

    // A Mullvad exit node in use is listed, with local network access.
    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::all)
            .item(vpnHeader())
            .item(switchItem("Tailscale", true))
            .item(mh::MenuItemMatcher()
                .label("This device's address: 100.64.0.1"))
            .item(switchItem("Use Tailscale subnets", true))
            .item(switchItem("Use Tailscale DNS", false))
            .item(sectionHeader("Exit node"))
            .item(radioItem("No exit node", false))
            .item(radioItem("Automatic (recommended)", false))
            .item(radioItem("Mullvad: Tokyo, Japan", true))
            .item(radioItem("nas", false))
            .item(radioItem("old-pc (offline)", false))
            .item(switchItem("Allow local network access", false).activate())
            .item(mh::MenuItemMatcher()
                .label("More exit nodes…"))
            .item(vpnSettings())
        )).match());

    EXPECT_TRUE(waitForTailscaleCommand("set --exit-node-allow-lan-access=true")) << tailscaleLog().toStdString();
}

TEST_F(TestIndicatorVpn, TailscaleSubnetsOff)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    fakeTailscale(tailnetStatus(), tailnetPrefs());

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::starts_with)
            .item(vpnHeader())
            .item(switchItem("Tailscale", true))
            .item(mh::MenuItemMatcher())
            .item(switchItem("Use Tailscale subnets", true).activate())
        )).match());

    EXPECT_TRUE(waitForTailscaleCommand("set --accept-routes=false")) << tailscaleLog().toStdString();
}

TEST_F(TestIndicatorVpn, TailscaleBecomesOperator)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    fakeTailscale(tailnetStatus(), tailnetPrefs());
    fakeTailscaleOperator();

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::starts_with)
            .item(vpnHeader())
            .item(switchItem("Tailscale", true))
            .item(mh::MenuItemMatcher())
            .item(switchItem("Use Tailscale subnets", true))
            .item(switchItem("Use Tailscale DNS", false).activate())
        )).match());

    // Refused, then System Settings' helper through pkexec, then again.
    EXPECT_TRUE(waitForTailscaleCommand("set --accept-dns=true")) << tailscaleLog().toStdString();
    QElapsedTimer timer;
    timer.start();
    while (tailscaleLog().count("set --accept-dns=true") < 2 && timer.elapsed() < 10000)
    {
        QTest::qWait(100);
    }
    EXPECT_EQ(2, tailscaleLog().count("set --accept-dns=true")) << tailscaleLog().toStdString();
    EXPECT_EQ("/usr/libexec/lomiri-system-settings/tailscale-set-operator\n", pkexecLog().toStdString());
}

TEST_F(TestIndicatorVpn, TailscaleLockScreenHidesDetails)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    fakeTailscale(tailnetStatus(), tailnetPrefs());
    setGreeterActive(true);

    ASSERT_NO_THROW(startIndicator());

    // Locked: the switch, as the VPN switches, but not this device's
    // address or the tailnet's device names.
    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::all)
            .item(vpnHeader())
            .item(switchItem("Tailscale", true))
            .item(vpnSettings())
        )).match());

    setGreeterActive(false);
    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::starts_with)
            .item(vpnHeader())
            .item(switchItem("Tailscale", true))
            .item(mh::MenuItemMatcher()
                .label("This device's address: 100.64.0.1"))
        )).match());
}

TEST_F(TestIndicatorVpn, TailscaleTurnsOff)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    fakeTailscale(tailnetStatus(), tailnetPrefs());

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::starts_with)
            .item(vpnHeader())
            .item(switchItem("Tailscale", true).activate())
        )).match());

    EXPECT_TRUE(waitForTailscaleCommand("down")) << tailscaleLog().toStdString();
}

TEST_F(TestIndicatorVpn, TailscaleStoppedTurnsOn)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    fakeTailscale(tailnetStatus("Stopped"), tailnetPrefs());

    ASSERT_NO_THROW(startIndicator());

    // Stopped: the switch alone.
    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::all)
            .item(vpnHeader())
            .item(switchItem("Tailscale", false).activate())
            .item(vpnSettings())
        )).match());

    EXPECT_TRUE(waitForTailscaleCommand("up")) << tailscaleLog().toStdString();
}

TEST_F(TestIndicatorVpn, TailscaleLoggedOut)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    fakeTailscale(tailnetStatus("NeedsLogin"), tailnetPrefs());

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::all)
            .item(vpnHeader())
            .item(switchItem("Tailscale (needs login)", false).enabled(true))
            .item(vpnSettings())
        )).match());
}

TEST_F(TestIndicatorVpn, TailscaleDaemonNotRunning)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    // What the CLI prints without tailscaled is not JSON.
    fakeTailscale("failed to connect to local tailscaled; it doesn't appear to be running", "");

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::all)
            .item(vpnHeader())
            .item(switchItem("Tailscale (not running)", false).enabled(false))
            .item(vpnSettings())
        )).match());
}

TEST_F(TestIndicatorVpn, TailscaleCliFallbackSpawnsFewProcesses)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    // No socket, and a CLI whose `debug watch-ipn` quits at once, as the
    // snap's did on the tablet (150 status and prefs runs a minute).
    fakeTailscale(tailnetStatus(), tailnetPrefs());
    setTailscaleTimeScale(10);

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::starts_with)
            .item(vpnHeader())
            .item(switchItem("Tailscale", true))
        )).match());

    // A simulated minute, idle: one poll, status and prefs.
    QTest::qWait(500);
    const int before = tailscaleCommandCount();
    QTest::qWait(6000);
    const int spawned = tailscaleCommandCount() - before;
    EXPECT_GE(spawned, 2) << tailscaleLog().toStdString();
    EXPECT_LE(spawned, 4) << tailscaleLog().toStdString();
    EXPECT_FALSE(tailscaleLog().contains("watch-ipn")) << tailscaleLog().toStdString();
}

TEST_F(TestIndicatorVpn, TailscaleLocalApiSpawnsNoProcess)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    fakeTailscale(tailnetStatus(), tailnetPrefs());
    auto daemon = fakeTailscaled(tailnetStatus(), tailnetPrefs());
    setTailscaleTimeScale(10);

    ASSERT_NO_THROW(startIndicator());

    // Read from tailscaled's socket, not the CLI.
    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::starts_with)
            .item(vpnHeader())
            .item(switchItem("Tailscale", true))
            .item(mh::MenuItemMatcher()
                .label("This device's address: 100.64.0.1"))
            .item(switchItem("Use Tailscale subnets", true))
        )).match());

    QElapsedTimer timer;
    timer.start();
    while (daemon->watching() < 1 && timer.elapsed() < 5000)
    {
        QTest::qWait(50);
    }
    EXPECT_EQ(1, daemon->watching());

    // A simulated minute, idle: no process, no request.
    const int statusBefore = daemon->requests("/localapi/v0/status");
    QTest::qWait(6000);
    EXPECT_EQ(0, tailscaleCommandCount()) << tailscaleLog().toStdString();
    EXPECT_EQ(statusBefore, daemon->requests("/localapi/v0/status"));

    // A burst of netmap updates makes one refresh.
    const int burstBefore = daemon->requests("/localapi/v0/status");
    for (int i = 0; i < 20; i++)
    {
        daemon->notify(R"({"NetMap":{"Domain":"tail1234.ts.net"}})");
    }
    QTest::qWait(1500);
    const int burst = daemon->requests("/localapi/v0/status") - burstBefore;
    EXPECT_GE(burst, 1);
    EXPECT_LE(burst, 2);

    // Health news is no reason to read the state again.
    const int healthBefore = daemon->requests("/localapi/v0/status");
    for (int i = 0; i < 5; i++)
    {
        daemon->notify(R"({"Health":{"Warnings":{}}})");
    }
    QTest::qWait(1500);
    EXPECT_EQ(healthBefore, daemon->requests("/localapi/v0/status"));

    // A change of prefs shows.
    daemon->prefs = tailnetPrefs("", false).toUtf8();
    daemon->notify(R"({"Prefs":{"RouteAll":false}})");
    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::starts_with)
            .item(vpnHeader())
            .item(switchItem("Tailscale", true))
            .item(mh::MenuItemMatcher())
            .item(switchItem("Use Tailscale subnets", false))
        )).match());
    EXPECT_EQ(0, tailscaleCommandCount()) << tailscaleLog().toStdString();
}

TEST_F(TestIndicatorVpn, TailscaleIpnBusClosingBacksOff)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    fakeTailscale(tailnetStatus(), tailnetPrefs());
    auto daemon = fakeTailscaled(tailnetStatus(), tailnetPrefs());
    daemon->closeWatch = true;
    setTailscaleTimeScale(10);

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::starts_with)
            .item(vpnHeader())
            .item(switchItem("Tailscale", true))
        )).match());

    // A simulated minute of an IPN bus that closes straight away: 5, 10,
    // 20, 40 s apart, then a minute; no process.
    const int watchBefore = daemon->requests("/localapi/v0/watch-ipn-bus");
    const int statusBefore = daemon->requests("/localapi/v0/status");
    QTest::qWait(6000);
    const int watches = daemon->requests("/localapi/v0/watch-ipn-bus") - watchBefore;
    const int reads = daemon->requests("/localapi/v0/status") - statusBefore;
    EXPECT_LE(watches, 5);
    EXPECT_LE(reads, watches + 1);
    EXPECT_EQ(0, tailscaleCommandCount()) << tailscaleLog().toStdString();
}

TEST_F(TestIndicatorVpn, MatchRulesStayConstant)
{
    setGlobalConnectedState(NM_STATE_CONNECTED_GLOBAL);
    auto device = createWiFiDevice(NM_DEVICE_STATE_ACTIVATED);
    auto appleConnection = createVpnConnection("apple");
    auto wgConnection = createWireguardConnection("wg-home");
    fakeTailscale(tailnetStatus(), tailnetPrefs());
    auto daemon = fakeTailscaled(tailnetStatus(), tailnetPrefs());
    setTailscaleTimeScale(10);

    ASSERT_NO_THROW(startIndicator());

    EXPECT_MATCHRESULT(mh::MenuMatcher(phoneParameters())
        .item(phoneMenu(mh::MenuItemMatcher()
            .section()
            .mode(mh::MenuItemMatcher::Mode::starts_with)
            .item(vpnHeader())
            .item(vpnConnection("apple"))
            .item(vpnConnection("wg-home"))
            .item(switchItem("Tailscale", true))
        )).match());
    QTest::qWait(1000);

    const int before = indicatorMatchRules();
    EXPECT_GT(before, 0);

    // Tailscale refreshes, profiles coming and going, a tunnel up and
    // down, the lock screen.
    for (int i = 0; i < 10; i++)
    {
        daemon->notify(R"({"NetMap":{"Domain":"tail1234.ts.net"}})");
        QTest::qWait(400);
    }
    for (int i = 0; i < 5; i++)
    {
        auto wg = createWireguardConnection(QString("wg-%1").arg(i));
        auto vpn = createVpnConnection(QString("vpn-%1").arg(i));
        QTest::qWait(200);
        deleteSettings(wg);
        deleteSettings(vpn);
        QTest::qWait(200);
    }
    auto active = createActiveConnection("0", device, wgConnection, "/");
    QTest::qWait(300);
    removeActiveConnection(device, active);
    setGreeterActive(true);
    QTest::qWait(300);
    setGreeterActive(false);
    QTest::qWait(1000);

    EXPECT_EQ(before, indicatorMatchRules());
}

} // namespace
