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

#include <connectivityqt/connectivity.h>
#include <connectivityqt/modems-list-model.h>


#include <dbus-types.h>

#include <libqtdbustest/DBusTestRunner.h>
#include <libqtdbustest/QProcessDBusService.h>
#include <libqtdbusmock/DBusMock.h>

#include <lomiri/gmenuharness/MatchUtils.h>
#include <lomiri/gmenuharness/MenuMatcher.h>

#include <NetworkManager.h>
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <QLocalServer>
#include <QLocalSocket>
#include <QMap>
#include <QPointer>
#include <QSignalSpy>
#include <QTest>

#include "utils/signalspy-utils.h"

inline QString qVariantToString(const QVariant& variant) {
    QString output;
    QDebug dbg(&output);
    dbg << variant;
    return output;
}

inline void PrintTo(const QVariant& variant, std::ostream* os) {
    QString output;
    QDebug dbg(&output);
    dbg << variant;

    *os << "QVariant(" << output.toStdString() << ")";
}

inline void PrintTo(const QString& s, std::ostream* os) {
    *os << "\"" << s.toStdString() << "\"";
}

inline void PrintTo(const QStringList& list, std::ostream* os) {
    QString output;
    QDebug dbg(&output);
    dbg << list;

    *os << "QStringList(" << output.toStdString() << ")";
}

inline void PrintTo(const QList<QDBusObjectPath>& list, std::ostream* os) {
    QString output;
    for (const auto& path: list)
    {
        output.append("\"" + path.path() + "\",");
    }

    *os << "QList<QDBusObjectPath>(" << output.toStdString() << ")";
}

/**
 * A fake tailscaled local API on a Unix socket: GET /localapi/v0/status and
 * /localapi/v0/prefs answer with the given JSON, /localapi/v0/watch-ipn-bus
 * stays open for notify(); every request is counted by its path.
 */
class FakeTailscaled
{
public:
    explicit FakeTailscaled(const QString& path);

    ~FakeTailscaled();

    // A notification on every open IPN bus connection.
    void notify(const QByteArray& json);

    int requests(const QString& path) const;

    int watching() const;

    QString path;

    QByteArray status;

    QByteArray prefs;

    // The IPN bus closes as soon as it opens.
    bool closeWatch = false;

private:
    void serve(QLocalSocket* socket);

    QLocalServer m_server;

    QMap<QString, int> m_requests;

    QList<QPointer<QLocalSocket>> m_watchers;
};

class IndicatorNetworkTestBase: public testing::Test
{
public:
    enum class Secure
    {
        insecure,
        wpa,
        wpa_enterprise
    };

    enum class ApMode
    {
        infra,
        adhoc
    };

    enum class ConnectionStatus
    {
        connected,
        disconnected
    };

    enum class Toggle
    {
        enabled,
        disabled
    };

    enum class Chassis
    {
        desktop,
        laptop,
        server,
        tablet,
        handset,
        vm,
        container
    };

    IndicatorNetworkTestBase();

    ~IndicatorNetworkTestBase();

protected:
    void SetUp() override;
    void TearDown() override;

    virtual void registerDBusMocks() = 0;

    virtual void setupDBusMocks() = 0;

    void setDataUsageIndicationSetting(bool value);

    static lomiri::gmenuharness::MenuMatcher::Parameters phoneParameters();

    static lomiri::gmenuharness::MenuMatcher::Parameters phoneWifiSettingsParameters();

    static lomiri::gmenuharness::MenuMatcher::Parameters unlockSimParameters(std::string const& busName, int exportId);

    void startIndicator();

    void setChassis(Chassis chassis);

    QString createEthernetDevice(int state, const QString& id = "0");

    QString createEthernetConnection(const QString& name, const QString& device);

    QString createWiFiDevice(int state, const QString& id = "0");

    QString createOfonoModemDevice(const QString &ofonoPath, const QString& id);

    void setDeviceStatistics(const QString &device, quint64 tx, quint64 rx);
    quint32 getStatisticsRefreshRateMs(const QString &device);


    static QString randomMac();

    void enableWiFi();

    void disableWiFi();

    QString createAccessPoint(const QString& id, const QString& ssid, const QString& device, uchar strength = 100,
                              Secure secure = Secure::wpa, ApMode apMode = ApMode::infra, const QString& mac = randomMac());

    void removeAccessPoint(const QString& device, const QString& ap);

    QString createAccessPointConnection(const QString& id, const QString& ssid, const QString& device);

    void removeWifiConnection(const QString& device, const QString& connection);

    QString createActiveConnection(const QString& id, const QString& device, const QString& connection, const QString& specificObject = "/");

    void removeActiveConnection(const QString& device, const QString& active_connection);

    void setGlobalConnectedState(int state);

    void setNmProperty(const QString& path, const QString& iface, const QString& name, const QVariant& value);

    QString createModem(const QString& id);

    void setModemProperty(const QString& path, const QString& propertyName, const QVariant& value);

    void setSimManagerProperty(const QString& path, const QString& propertyName, const QVariant& value);

    void setConnectionManagerProperty(const QString& path, const QString& propertyName, const QVariant& value);

    QVariantMap getConnectionManagerProperties(const QString& path);

    void setNetworkRegistrationProperty(const QString& path, const QString& propertyName, const QVariant& value);

    enum DisplayPowerState {
        Off,
        On,
    };
    void setDisplayPowerState(DisplayPowerState value);

    OrgFreedesktopDBusMockInterface& notificationsMockInterface();

    OrgFreedesktopDBusMockInterface& modemMockInterface(const QString& path);

    OrgFreedesktopDBusMockInterface& networkManagerMockInterface();

    QString createVpnConnection(const QString& id,
                                const QString& serviceType = "org.freedesktop.NetworkManager.openvpn",
                                const QStringMap& =
                                {
                                    {"connection-type", "tls"},
                                    {"remote", "remote"},
                                    {"ca", "/path/to/ca.crt"},
                                    {"cert", "/path/to/cert.crt"},
                                    {"cert-pass-flags", "1"},
                                    {"key", "/path/to/key.key"}
                                },
                                const QStringMap& secrets = {});

    QString importVpnConnection();

    // A NetworkManager WireGuard profile (connection type "wireguard").
    QString createWireguardConnection(const QString& id);

    // A fake tailscale CLI in the temporary directory, for the indicator to
    // run (INDICATOR_NETWORK_TAILSCALE_CLI): it answers `status --json` and
    // `debug prefs` with the given JSON, quits `debug watch-ipn` at once,
    // and logs every command line to tailscaleLog(). Call before
    // startIndicator().
    void fakeTailscale(const QString& statusJson, const QString& prefsJson);

    // tailscaled's socket for the indicator (INDICATOR_NETWORK_TAILSCALE_SOCKET);
    // call before startIndicator().
    std::shared_ptr<FakeTailscaled> fakeTailscaled(const QString& statusJson, const QString& prefsJson);

    // Every interval of the indicator's Tailscale divided by this, so that a
    // minute passes in a fraction of one (INDICATOR_NETWORK_TAILSCALE_TIMESCALE).
    void setTailscaleTimeScale(int scale);

    // The tailscale CLI's command lines so far.
    int tailscaleCommandCount();

    // The indicator's match rules on the session and the system bus.
    int indicatorMatchRules();

    // Lomiri's lock screen up or not (com.lomiri.LomiriGreeter IsActive).
    void setGreeterActive(bool active);

    // Changes refused until the fake pkexec has run (tailscaled's operator).
    void fakeTailscaleOperator();

    QString pkexecLog();

    QString tailscaleLog();

    // Waits for a line in the fake CLI's log.
    bool waitForTailscaleCommand(const QString& line, int timeoutMs = 10000);

    // A fake wl-copy first in PATH, logging what it was given.
    void fakeWlCopy();

    QString wlCopyLog();

    void deleteSettings(const QString& path);

    connectivityqt::Connectivity::UPtr newConnectivity();

    QVariantList getMethodCall(const QSignalSpy& spy, const QString& method);

    static bool qDBusArgumentToMap(QVariant const& variant, QVariantMap& map);

    static QString firstModem();

    static lomiri::gmenuharness::MenuItemMatcher flightModeSwitch(bool toggled = false);
    static lomiri::gmenuharness::MenuItemMatcher mobileDataSwitch(bool toggled = false);

    static lomiri::gmenuharness::MenuItemMatcher accessPoint(const std::string& ssid, Secure secure,
                ApMode apMode, ConnectionStatus connectionStatus, uchar strength = 100);

    static lomiri::gmenuharness::MenuItemMatcher wifiEnableSwitch(bool toggled = true);

    static lomiri::gmenuharness::MenuItemMatcher wifiSettings();

    static lomiri::gmenuharness::MenuItemMatcher modemInfo(const std::string& simIdentifier,
                const std::string& label,
                const std::string& statusIcon,
                bool locked = false,
                const std::string& connectivityIcon = "");

    static lomiri::gmenuharness::MenuItemMatcher ethernetInfo(const std::string& label,
                                                             const std::string& status,
                                                             Toggle autoConnect = Toggle::enabled);

    static lomiri::gmenuharness::MenuItemMatcher radio(const std::string& label,
                                                      Toggle toggled);

    static lomiri::gmenuharness::MenuItemMatcher cellularSettings();

    static lomiri::gmenuharness::MenuItemMatcher ethernetSettings();

    static lomiri::gmenuharness::MenuItemMatcher vpnSettings();

    static lomiri::gmenuharness::MenuItemMatcher vpnHeader();

    static lomiri::gmenuharness::MenuItemMatcher sectionHeader(const std::string& label);

    static std::vector<std::string> getThemedIcon(const std::string& name);

    static lomiri::gmenuharness::MenuItemMatcher vpnConnection(const std::string& name, ConnectionStatus connected = ConnectionStatus::disconnected);

    static connectivityqt::Sim* getModemSim(const QAbstractItemModel& model, int idx)
    {
        auto sim = model.data(model.index(idx,0),
                              connectivityqt::ModemsListModel::RoleSim)
                .value<connectivityqt::Sim*>();
        EXPECT_TRUE(sim);
        return sim;
    }

    static std::unique_ptr<QSortFilterProxyModel> getSortedModems(connectivityqt::Connectivity& connectivity);

    QtDBusTest::DBusTestRunner dbusTestRunner;

    QtDBusMock::DBusMock dbusMock;

    QtDBusTest::DBusServicePtr indicator;

    QTemporaryDir temporaryDir;
};
