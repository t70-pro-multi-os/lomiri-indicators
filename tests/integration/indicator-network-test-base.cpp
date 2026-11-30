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

#include <memory>

#include <indicator-network-test-base.h>
#include <dbus-types.h>
#include <vpn-manager.h>

#include <HostnameInterface.h>
#include <NetworkManager.h>
#include <NetworkManagerSettingsConnectionInterface.h>
#include <NetworkManagerSettingsInterface.h>

#include <QDBusArgument>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTest>

#include <gio-helpers/util.h>

#define G_SETTINGS_ENABLE_BACKEND
#include <gio/gsettingsbackend.h>

using namespace QtDBusTest;
using namespace QtDBusMock;
using namespace std;
using namespace testing;
using namespace connectivityqt;
namespace mh = lomiri::gmenuharness;

IndicatorNetworkTestBase::IndicatorNetworkTestBase() :
    dbusMock(dbusTestRunner)
{
    DBusTypes::registerMetaTypes();
}

IndicatorNetworkTestBase::~IndicatorNetworkTestBase()
{
}

void IndicatorNetworkTestBase::SetUp()
{
    qputenv("INDICATOR_NETWORK_SETTINGS_PATH", temporaryDir.path().toUtf8().constData());
    qputenv("INDICATOR_NETWORK_UNDER_TESTING", "1");
    // No Tailscale unless a test fakes one: not the build machine's.
    qputenv("INDICATOR_NETWORK_TAILSCALE_CLI", "");
    qputenv("INDICATOR_NETWORK_TAILSCALE_SOCKET", "");
    qunsetenv("INDICATOR_NETWORK_TAILSCALE_TIMESCALE");
    qputenv("GSETTINGS_SCHEMA_DIR", INDICATOR_NETWORK_TESTING_GSETTINGS_SCHEMA_DIR);
    qputenv("INDICATOR_NETWORK_TESTING_GSETTINGS_INI", INDICATOR_NETWORK_TESTING_GSETTINGS_INI);

    if (QFile::exists(INDICATOR_NETWORK_TESTING_GSETTINGS_INI))
    {
        QFile::remove(INDICATOR_NETWORK_TESTING_GSETTINGS_INI);
    }
    QFile inifile(INDICATOR_NETWORK_TESTING_GSETTINGS_INI);
    inifile.open(QIODevice::WriteOnly | QIODevice::Text);
    QTextStream out(&inifile);
    out << "[root]\ndata-usage-indication=false\n";
    inifile.close();

    if (qEnvironmentVariableIsSet("TEST_WITH_BUSTLE"))
    {
        QDir::temp().mkpath("indicator-network-tests");
        QDir testDir(QDir::temp().filePath("indicator-network-tests"));

        const TestInfo* const test_info =
                UnitTest::GetInstance()->current_test_info();

        dbusTestRunner.registerService(
                DBusServicePtr(
                        new QProcessDBusService(
                                "", QDBusConnection::SessionBus,
                                "/usr/bin/bustle-pcap",
                                QStringList{"-e", testDir.filePath(QString("%1-%2").arg(test_info->name(), "session.log"))})));
        dbusTestRunner.registerService(
                DBusServicePtr(
                        new QProcessDBusService(
                                "", QDBusConnection::SystemBus,
                                "/usr/bin/bustle-pcap",
                                QStringList{"-y", testDir.filePath(QString("%1-%2").arg(test_info->name(), "system.log"))})));
    }

    registerDBusMocks();
    dbusMock.registerTemplate(DBusTypes::HOSTNAME_BUS_NAME, DBUSMOCK_TEMPLATE_DIR "hostname1.py", {}, QDBusConnection::SystemBus);
    dbusMock.registerTemplate(NM_DBUS_SERVICE, DBUSMOCK_TEMPLATE_DIR "networkmanager.py", {}, QDBusConnection::SystemBus);
    dbusMock.registerNotificationDaemon();
    // By default the ofono mock starts with one modem
    dbusMock.registerOfono({{"no_modem", true}});


    dbusMock.registerCustomMock(
                        DBusTypes::POWERD_DBUS_NAME,
                        DBusTypes::POWERD_DBUS_PATH,
                        DBusTypes::POWERD_DBUS_INTERFACE,
                        QDBusConnection::SystemBus);
    dbusMock.registerCustomMock(
                "com.canonical.Unity.Screen",
                "/com/canonical/Unity/Screen",
                "com.canonical.Unity.Screen",
                QDBusConnection::SystemBus);

#ifdef ENABLE_MECHANICD
    dbusMock.registerCustomMock(
                        DBusTypes::MECHANICD_DBUS_NAME,
                        DBusTypes::MECHANICD_DBUS_WIFI_PATH,
                        DBusTypes::MECHANICD_DBUS_WIFI_INTERFACE,
                        QDBusConnection::SystemBus);
#endif

    dbusMock.registerCustomMock(
                        "com.lomiri.URLDispatcher",
                        "/com/lomiri/URLDispatcher",
                        "com.lomiri.URLDispatcher",
                        QDBusConnection::SessionBus);
    // Lomiri's lock screen state, for the indicators.
    dbusMock.registerCustomMock(
                        "com.lomiri.LomiriGreeter",
                        "/com/lomiri/LomiriGreeter",
                        "com.lomiri.LomiriGreeter",
                        QDBusConnection::SessionBus);

    dbusTestRunner.startServices();

    setupDBusMocks();

    dbusMock.mockInterface(
                        "com.lomiri.LomiriGreeter",
                        "/com/lomiri/LomiriGreeter",
                        "com.lomiri.LomiriGreeter",
                        QDBusConnection::SessionBus).AddProperty(
                        "com.lomiri.LomiriGreeter", "IsActive", QDBusVariant(false)).waitForFinished();

    // Set up a basic URL dispatcher mock
    auto& urlDispatcher = dbusMock.mockInterface(
                        "com.lomiri.URLDispatcher",
                        "/com/lomiri/URLDispatcher",
                        "com.lomiri.URLDispatcher",
                        QDBusConnection::SessionBus);
    urlDispatcher.AddMethod(
                        "com.lomiri.URLDispatcher",
                        "DispatchURL", "ss", "",
                        ""
                     ).waitForFinished();
    urlDispatcher.AddMethod(
                        "com.lomiri.URLDispatcher",
                        "TestURL", "as", "as",
                        "ret = args[0]"
                     ).waitForFinished();

#ifdef ENABLE_MECHANICD
    // Set up a basic WPA supplicant mock
    auto& mechanicd_wifi = dbusMock.mockInterface(
                        DBusTypes::MECHANICD_DBUS_NAME,
                        DBusTypes::MECHANICD_DBUS_WIFI_PATH,
                        DBusTypes::MECHANICD_DBUS_WIFI_INTERFACE,
                        QDBusConnection::SystemBus);
    mechanicd_wifi.AddMethod(
                        DBusTypes::MECHANICD_DBUS_WIFI_INTERFACE,
                        "requestWifiModeSwitch",
                        "i",
                        "i",
                        "ret = 0"
                     ).waitForFinished();
#endif

    // Set up a basic Repowerd mock - only supports power states
    auto& powerd = dbusMock.mockInterface(
                        DBusTypes::POWERD_DBUS_NAME,
                        DBusTypes::POWERD_DBUS_PATH,
                        DBusTypes::POWERD_DBUS_INTERFACE,
                        QDBusConnection::SystemBus);
    powerd.AddMethod(
                        DBusTypes::POWERD_DBUS_INTERFACE,
                        "requestSysState",
                        "si",
                        "s",
                        "ret = 'dummy_cookie'"
                     ).waitForFinished();
    powerd.AddMethod(
                        DBusTypes::POWERD_DBUS_INTERFACE,
                        "clearSysState",
                        "s",
                        "",
                        ""
                     ).waitForFinished();


    // Identify the test when looking at Bustle logs
    QDBusConnection systemConnection = dbusTestRunner.systemConnection();
    systemConnection.registerService("org.TestIndicatorNetworkService");
    QDBusConnection sessionConnection = dbusTestRunner.sessionConnection();
    sessionConnection.registerService("org.TestIndicatorNetworkService");
}

void IndicatorNetworkTestBase::TearDown()
{
    if (QFile::exists(INDICATOR_NETWORK_TESTING_GSETTINGS_INI))
    {
        QFile::remove(INDICATOR_NETWORK_TESTING_GSETTINGS_INI);
    }
}

void IndicatorNetworkTestBase::setDataUsageIndicationSetting(bool value)
{
    GSettingsBackend *backend = g_keyfile_settings_backend_new(INDICATOR_NETWORK_TESTING_GSETTINGS_INI,
                                                               "/com/lomiri/indicator/network/",
                                                               "root");
    GSettings *settings = g_settings_new_with_backend("com.lomiri.indicator.network",
                                                      backend);
    g_settings_set_value (settings,
                          "data-usage-indication",
                          g_variant_new_boolean(value));
    g_settings_sync();
    g_object_unref(settings);
    g_object_unref(backend);
}


mh::MenuMatcher::Parameters IndicatorNetworkTestBase::phoneParameters()
{
    return mh::MenuMatcher::Parameters(
            "com.lomiri.indicator.network",
            { { "indicator", "/com/lomiri/indicator/network" } },
            "/com/lomiri/indicator/network/phone");
}

mh::MenuMatcher::Parameters IndicatorNetworkTestBase::phoneWifiSettingsParameters()
{
    return mh::MenuMatcher::Parameters(
            "com.lomiri.indicator.network",
            { { "indicator", "/com/lomiri/indicator/network" } },
            "/com/lomiri/indicator/network/phone_wifi_settings");
}

mh::MenuMatcher::Parameters IndicatorNetworkTestBase::unlockSimParameters(std::string const& busName, int exportId)
{
    return mh::MenuMatcher::Parameters(
            busName,
            { { "notifications", "/com/lomiri/indicator/network/unlocksim" + to_string(exportId) } },
            "/com/lomiri/indicator/network/unlocksim" + to_string(exportId));
}

void
IndicatorNetworkTestBase::startIndicator()
{
    try
    {
        if (qEnvironmentVariableIsSet("TEST_WITH_GDB"))
        {
            indicator.reset(new QProcessDBusService(DBusTypes::DBUS_NAME, QDBusConnection::SessionBus, "/usr/bin/gdb", QStringList
                { "-batch", "-ex", "run", "-ex", "bt", NETWORK_SERVICE_BIN }));
        }
        else
        {
            indicator.reset(new QProcessDBusService(DBusTypes::DBUS_NAME, QDBusConnection::SessionBus,
                NETWORK_SERVICE_BIN, QStringList()));
        }
        indicator->start(dbusTestRunner.sessionConnection());
    }
    catch (exception const& e)
    {
        cout << "startIndicator(): " << e.what() << endl;
        throw;
    }
}

void IndicatorNetworkTestBase::setChassis(Chassis chassis)
{
    static const QMap<Chassis, QString> CHASSIS_MAP{
        {Chassis::desktop, "desktop"},
        {Chassis::laptop, "laptop"},
        {Chassis::server, "server"},
        {Chassis::tablet, "tablet"},
        {Chassis::handset, "handset"},
        {Chassis::vm, "vm"},
        {Chassis::container, "container"}
    };

    OrgFreedesktopHostname1Interface hostnameInterface(DBusTypes::HOSTNAME_BUS_NAME, DBusTypes::HOSTNAME_OBJ_PATH, dbusTestRunner.systemConnection());
    auto reply = hostnameInterface.SetChassis(CHASSIS_MAP[chassis], true);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
}

QString IndicatorNetworkTestBase::createEthernetDevice(int state, const QString& id)
{
    auto& networkManager(dbusMock.networkManagerInterface());
    auto reply = networkManager.AddEthernetDevice(id, "eth" + id, state);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
    QString path = reply;

    if (state == NM_DEVICE_STATE_ACTIVATED)
    {
        setNmProperty(path, NM_DBUS_INTERFACE_DEVICE, "Autoconnect", true);
    }

    return reply;
}

QString IndicatorNetworkTestBase::createEthernetConnection(const QString& name, const QString& device)
{
    auto& networkManager(dbusMock.networkManagerInterface());

    VariantDictMap settings{
        {"802-3-ethernet", QVariantMap{
            {"duplex", "full"},
            {"mac-address", randomMac().toUtf8()},
            {"mac-address-blacklist", QStringList()}
        }},
        {"connection", QVariantMap{
            {"id", name},
            {"interface-name", "ens33"},
            {"type", "802-3-ethernet"},
            {"permissions", QStringList()},
            {"secondaries", QStringList()}
        }}
    };
    auto reply = networkManager.AddDeviceConnection(device, settings);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
    return reply;
}

QString IndicatorNetworkTestBase::createWiFiDevice(int state, const QString& id)
{
    auto& networkManager(dbusMock.networkManagerInterface());
    auto reply = networkManager.AddWiFiDevice(id, "wlan" + id, state);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
    return reply;
}

QString IndicatorNetworkTestBase::createOfonoModemDevice(const QString &ofonoPath, const QString& id)
{
    auto& networkManager(dbusMock.networkManagerInterface());
    QList<QVariant> argumentList;
    argumentList << QVariant(QString("modem") + id) << QVariant(ofonoPath);
    QDBusPendingReply<QString> reply = networkManager.asyncCallWithArgumentList(QStringLiteral("AddOfonoModemDevice"), argumentList);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
    return reply;
}

void IndicatorNetworkTestBase::setDeviceStatistics(const QString &device, quint64 tx, quint64 rx)
{
    auto& networkManager(dbusMock.networkManagerInterface());
    QList<QVariant> argumentList;
    argumentList << QVariant(device) << QVariant(tx) << QVariant(rx);
    networkManager.asyncCallWithArgumentList(QStringLiteral("SetDeviceStatistics"), argumentList).waitForFinished();
}

quint32 IndicatorNetworkTestBase::getStatisticsRefreshRateMs(const QString &device)
{
    QDBusInterface iface(NM_DBUS_SERVICE,
                         device,
                         "org.freedesktop.DBus.Properties",
                          QDBusConnection::systemBus());

    QDBusPendingReply<QVariant> reply = iface.asyncCall("Get", "org.freedesktop.NetworkManager.Device.Statistics", "RefreshRateMs");
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
    QVariant tmp = reply;
    return tmp.toInt();
}

QString IndicatorNetworkTestBase::randomMac()
{
    int high = 254;
    int low = 1;
    QString hardwareAddress;
    bool first = true;

    for (unsigned int i = 0; i < 6; ++i)
    {
        if (!first)
        {
            hardwareAddress.append(":");
        }
        int r = QRandomGenerator::global()->generate() % ((high + 1) - low) + low;
        hardwareAddress.append(QString("%1").arg(r, 2, 16, QChar('0')));
        first = false;
    }

    return hardwareAddress;
}

void IndicatorNetworkTestBase::enableWiFi()
{
    auto& urfkillInterface = dbusMock.urfkillInterface();
    auto reply = urfkillInterface.Block(1, false);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
}

void IndicatorNetworkTestBase::disableWiFi()
{
    auto& urfkillInterface = dbusMock.urfkillInterface();
    auto reply = urfkillInterface.Block(1, true);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
}

QString IndicatorNetworkTestBase::createAccessPoint(const QString& id, const QString& ssid, const QString& device, uchar strength,
                          Secure secure, ApMode apMode, const QString& mac)
{
    int secflags(NM_802_11_AP_SEC_NONE);
    if (secure == Secure::insecure)
    {
        secflags = NM_802_11_AP_SEC_NONE;
    }
    else if (secure == Secure::wpa)
    {
        secflags = NM_802_11_AP_SEC_KEY_MGMT_PSK;
    }
    else if (secure == Secure::wpa_enterprise)
    {
        secflags = NM_802_11_AP_SEC_KEY_MGMT_802_1X;
    }

    auto& networkManager(dbusMock.networkManagerInterface());
    auto reply = networkManager.AddAccessPoint(
                        device, id, ssid,
                        mac,
                        apMode == ApMode::adhoc ? NM_802_11_MODE_ADHOC : NM_802_11_MODE_INFRA,
                        0, 0, strength,
                        secflags);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
    return reply;
}

void IndicatorNetworkTestBase::removeAccessPoint(const QString& device, const QString& ap)
{
    auto& nm = dbusMock.networkManagerInterface();
    auto reply = nm.RemoveAccessPoint(device, ap);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
}

QString IndicatorNetworkTestBase::createAccessPointConnection(const QString& id, const QString& ssid, const QString& device)
{
    auto& networkManager(dbusMock.networkManagerInterface());
    auto reply = networkManager.AddWiFiConnection(device, id, ssid,
                                                  "");
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
    return reply;
}

void IndicatorNetworkTestBase::removeWifiConnection(const QString& device, const QString& connection)
{
    auto& nm = dbusMock.networkManagerInterface();
    auto reply = nm.RemoveWifiConnection(device, connection);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
}

QString IndicatorNetworkTestBase::createActiveConnection(const QString& id, const QString& device, const QString& connection, const QString& specificObject)
{
    auto& nm = dbusMock.networkManagerInterface();
    auto reply = nm.AddActiveConnection(QStringList() << device,
                           connection,
                           specificObject,
                           id,
                           NM_ACTIVE_CONNECTION_STATE_ACTIVATED);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
    return reply;
}

void IndicatorNetworkTestBase::removeActiveConnection(const QString& device, const QString& active_connection)
{
    auto& nm = dbusMock.networkManagerInterface();
    auto reply = nm.RemoveActiveConnection(device, active_connection);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
}

void IndicatorNetworkTestBase::setGlobalConnectedState(int state)
{
    auto& nm = dbusMock.networkManagerInterface();
    auto reply = nm.SetGlobalConnectionState(state);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
}

void IndicatorNetworkTestBase::setNmProperty(const QString& path, const QString& iface, const QString& name, const QVariant& value)
{
    auto& nm = dbusMock.networkManagerInterface();
    auto reply = nm.SetProperty(path, iface, name, QDBusVariant(value));
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
}

QString IndicatorNetworkTestBase::createModem(const QString& id)
{
    auto& ofono(dbusMock.ofonoInterface());
    QVariantMap modemProperties {{ "Powered", false } };
    auto reply = ofono.AddModem(id, modemProperties);
    reply.waitForFinished();
    if (reply.isError()) {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
        return "";
    }
    QString path = reply.value();

    // Initial ConnectionManager properties are insane, fix them here
    setConnectionManagerProperty(path, "Bearer", "none");
    setConnectionManagerProperty(path, "Powered", false);
    setConnectionManagerProperty(path, "Attached", false);

    return path;
}

void IndicatorNetworkTestBase::setModemProperty(const QString& path, const QString& propertyName, const QVariant& value)
{
    auto& ofono(dbusMock.ofonoModemInterface(path));
    auto reply = ofono.SetProperty(propertyName, QDBusVariant(value));
    reply.waitForFinished();
    if (reply.isError()) {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
}

void IndicatorNetworkTestBase::setSimManagerProperty(const QString& path, const QString& propertyName, const QVariant& value)
{
    auto& ofono(dbusMock.ofonoSimManagerInterface(path));
    auto reply = ofono.SetProperty(propertyName, QDBusVariant(value));
    reply.waitForFinished();
    if (reply.isError()) {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
}

void IndicatorNetworkTestBase::setConnectionManagerProperty(const QString& path, const QString& propertyName, const QVariant& value)
{
    auto& ofono(dbusMock.ofonoConnectionManagerInterface(path));
    auto reply = ofono.SetProperty(propertyName, QDBusVariant(value));
    reply.waitForFinished();
    if (reply.isError()) {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
}

QVariantMap IndicatorNetworkTestBase::getConnectionManagerProperties(const QString& path)
{
    auto& ofono(dbusMock.ofonoConnectionManagerInterface(path));
    auto reply = ofono.GetProperties();
    reply.waitForFinished();
    if (reply.isError()) {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
    return reply;
}

void IndicatorNetworkTestBase::setNetworkRegistrationProperty(const QString& path, const QString& propertyName, const QVariant& value)
{
    auto& ofono(dbusMock.ofonoNetworkRegistrationInterface(path));
    auto reply = ofono.SetProperty(propertyName, QDBusVariant(value));
    reply.waitForFinished();
    if (reply.isError()) {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
}

void IndicatorNetworkTestBase::setDisplayPowerState(DisplayPowerState value)
{
    // com.canonical.Unity.Screen interface only supports DisplayPowerStateChange signal
    // Interface does not implement proper properties - https://bugs.launchpad.net/ubuntu/+source/repowerd/+bug/1637722
    auto& unityscreen = dbusMock.mockInterface(
                            "com.canonical.Unity.Screen",
                            "/com/canonical/Unity/Screen",
                            "com.canonical.Unity.Screen",
                            QDBusConnection::SystemBus);

    QVariantList args;
    args << QVariant((qint32)(value)) << QVariant(qint32(0));
    unityscreen.EmitSignal("com.canonical.Unity.Screen", "DisplayPowerStateChange", "ii", args).waitForFinished();
}

OrgFreedesktopDBusMockInterface& IndicatorNetworkTestBase::notificationsMockInterface()
{
    return dbusMock.mockInterface("org.freedesktop.Notifications",
                                   "/org/freedesktop/Notifications",
                                   "org.freedesktop.Notifications",
                                   QDBusConnection::SessionBus);
}

OrgFreedesktopDBusMockInterface& IndicatorNetworkTestBase::modemMockInterface(const QString& path)
{
    return dbusMock.mockInterface("org.ofono",
                                   path,
                                   "",
                                   QDBusConnection::SystemBus);
}

OrgFreedesktopDBusMockInterface& IndicatorNetworkTestBase::networkManagerMockInterface()
{
    return dbusMock.mockInterface(NM_DBUS_SERVICE,
                                  NM_DBUS_PATH,
                                  NM_DBUS_INTERFACE,
                                  QDBusConnection::SystemBus);
}

bool IndicatorNetworkTestBase::qDBusArgumentToMap(QVariant const& variant, QVariantMap& map)
{
    if (variant.canConvert<QDBusArgument>())
    {
        QDBusArgument value(variant.value<QDBusArgument>());
        if (value.currentType() == QDBusArgument::MapType)
        {
            value >> map;
            return true;
        }
    }
    return false;
}

QString IndicatorNetworkTestBase::firstModem()
{
    return "/ril_0";
}

mh::MenuItemMatcher IndicatorNetworkTestBase::flightModeSwitch(bool toggled)
{
    return mh::MenuItemMatcher::checkbox()
        .label("Flight Mode")
        .action("indicator.airplane.enabled")
        .toggled(toggled);
}

mh::MenuItemMatcher IndicatorNetworkTestBase::mobileDataSwitch(bool toggled)
{
    return mh::MenuItemMatcher::checkbox()
        .label("Cellular data")
        .action("indicator.mobiledata.enabled")
        .toggled(toggled);
}

mh::MenuItemMatcher IndicatorNetworkTestBase::accessPoint(const string& ssid, Secure secure,
            ApMode apMode, ConnectionStatus connectionStatus, uchar strength)
{
    return mh::MenuItemMatcher::checkbox()
        .label(ssid)
        .widget("lomiri.widgets.systemsettings.tablet.accesspoint")
        .toggled(connectionStatus == ConnectionStatus::connected)
        .pass_through_attribute(
            "x-ayatana-wifi-ap-strength-action",
            shared_ptr<GVariant>(g_variant_new_byte(strength), &mh::gvariant_deleter))
        .boolean_attribute("x-ayatana-wifi-ap-is-secure", secure != Secure::insecure)
        .boolean_attribute("x-ayatana-wifi-ap-is-enterprise", secure == Secure::wpa_enterprise)
        .boolean_attribute("x-ayatana-wifi-ap-is-adhoc", apMode == ApMode::adhoc);
}

mh::MenuItemMatcher IndicatorNetworkTestBase::wifiEnableSwitch(bool toggled)
{
    return mh::MenuItemMatcher::checkbox()
        .label("Wi-Fi")
        .action("indicator.wifi.enable") // This action is accessed by system-settings-ui, do not change it
        .toggled(toggled);
}

mh::MenuItemMatcher IndicatorNetworkTestBase::wifiSettings()
{
    return mh::MenuItemMatcher()
        .label("Wi-Fi settings…")
        .action("indicator.wifi.settings");
}

mh::MenuItemMatcher IndicatorNetworkTestBase::modemInfo(const string& simIdentifier,
          const string& label,
          const string& statusIcon,
          bool locked,
          const string& connectivityIcon)
{
    return mh::MenuItemMatcher()
        .widget("com.lomiri.indicator.network.modeminfoitem")
        .pass_through_string_attribute("x-lomiri-modem-sim-identifier-label-action", simIdentifier)
        .pass_through_string_attribute("x-lomiri-modem-connectivity-icon-action", connectivityIcon)
        .pass_through_string_attribute("x-lomiri-modem-status-label-action", label)
        .pass_through_string_attribute("x-lomiri-modem-status-icon-action", statusIcon)
        .pass_through_boolean_attribute("x-lomiri-modem-roaming-action", false)
        .pass_through_boolean_attribute("x-lomiri-modem-locked-action", locked);
}

mh::MenuItemMatcher IndicatorNetworkTestBase::cellularSettings()
{
    return mh::MenuItemMatcher()
        .label("Cellular settings…")
        .action("indicator.cellular.settings");
}

mh::MenuItemMatcher IndicatorNetworkTestBase::ethernetInfo(const string& label,
                                                           const string& status,
                                                           Toggle autoConnect)
{
    return mh::MenuItemMatcher()
        .checkbox()
        .widget("org.ayatana.indicator.switch")
        .toggled(autoConnect == Toggle::enabled)
        .label(label)
        .pass_through_string_attribute("x-ayatana-subtitle-action", status);
}

mh::MenuItemMatcher IndicatorNetworkTestBase::radio(const string& label,
                                                    Toggle toggled)
{
    return mh::MenuItemMatcher()
        .radio()
        .label(label)
        .toggled(toggled == Toggle::enabled);
}

mh::MenuItemMatcher IndicatorNetworkTestBase::ethernetSettings()
{
    return mh::MenuItemMatcher()
        .label("Ethernet settings…")
        .action("indicator.ethernet.settings");
}

QString IndicatorNetworkTestBase::createVpnConnection(const QString& id,
                                                      const QString& serviceType,
                                                      const QStringMap& data,
                                                      const QStringMap& secrets)
{
    OrgFreedesktopNetworkManagerSettingsInterface settingsInterface(
            NM_DBUS_SERVICE, NM_DBUS_PATH_SETTINGS,
            dbusTestRunner.systemConnection());

    QVariantDictMap connection;
    connection["connection"] = QVariantMap {
        {"timestamp", 1441979296},
        {"type", "vpn"},
        {"id", id},
        {"uuid", QUuid::createUuid().toString().mid(1,36)}
    };
    connection["vpn"] = QVariantMap {
        {"service-type", serviceType},
        {"data", QVariant::fromValue(data)}
    };
    if (!secrets.isEmpty())
    {
        connection["vpn"]["secrets"] = QVariant::fromValue(secrets);
    }
    connection["ipv4"] = QVariantMap {
        {"routes", QStringList()},
        {"never-default", true},
        {"addresses", QStringList()},
        {"dns", QStringList()},
        {"method", "auto"}
    };
    connection["ipv6"] = QVariantMap {
        {"addresses", QStringList()},
        {"ip6-privacy", 0},
        {"dns", QStringList()},
        {"never-default", true},
        {"routes", QStringList()},
        {"method", "auto"}
    };
    auto reply = settingsInterface.AddConnection(connection);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
    QDBusObjectPath path(reply);
    return path.path();
}

QString IndicatorNetworkTestBase::createWireguardConnection(const QString& id)
{
    OrgFreedesktopNetworkManagerSettingsInterface settingsInterface(
            NM_DBUS_SERVICE, NM_DBUS_PATH_SETTINGS,
            dbusTestRunner.systemConnection());

    QVariantDictMap connection;
    connection["connection"] = QVariantMap {
        {"timestamp", 1441979296},
        {"type", "wireguard"},
        {"id", id},
        {"interface-name", id},
        {"uuid", QUuid::createUuid().toString().mid(1,36)}
    };
    connection["wireguard"] = QVariantMap {
        {"listen-port", 51820}
    };
    connection["ipv4"] = QVariantMap {
        {"addresses", QStringList()},
        {"method", "manual"}
    };
    auto reply = settingsInterface.AddConnection(connection);
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
    QDBusObjectPath path(reply);
    return path.path();
}

void IndicatorNetworkTestBase::fakeTailscale(const QString& statusJson, const QString& prefsJson)
{
    QDir dir(temporaryDir.path());
    auto write = [&dir](const QString& name, const QString& text) {
        QFile file(dir.filePath(name));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(text.toUtf8());
    };
    write("status.json", statusJson);
    write("prefs.json", prefsJson);
    write("tailscale.log", "");
    write("tailscale",
          "#!/bin/sh\n"
          "dir=$(dirname \"$0\")\n"
          "echo \"$*\" >> \"$dir/tailscale.log\"\n"
          "case \"$1 $2\" in\n"
          "  \"status --json\") cat \"$dir/status.json\" ;;\n"
          "  \"debug prefs\") cat \"$dir/prefs.json\" ;;\n"
          // As the snap's CLI did on the tablet: out at once. The indicator
          // must not lean on it.
          "  \"debug watch-ipn\") echo 'watch-ipn: not available' >&2; exit 1 ;;\n"
          // As tailscaled refuses a user who is not its operator.
          "  \"set \"*|\"up \"*|\"down \"*)\n"
          "    if [ -e \"$dir/operator-required\" ] && [ ! -e \"$dir/operator\" ]; then\n"
          "      echo 'Access denied: prefs write access denied' >&2\n"
          "      echo \"Use 'sudo tailscale $1' or 'tailscale up --operator=$USER' to not require root.\" >&2\n"
          "      exit 1\n"
          "    fi ;;\n"
          "esac\n"
          "exit 0\n");
    QFile::setPermissions(dir.filePath("tailscale"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    qputenv("INDICATOR_NETWORK_TAILSCALE_CLI", dir.filePath("tailscale").toUtf8());
}

FakeTailscaled::FakeTailscaled(const QString& path_) :
    path(path_)
{
    QLocalServer::removeServer(path);
    m_server.setSocketOptions(QLocalServer::WorldAccessOption);
    EXPECT_TRUE(m_server.listen(path)) << m_server.errorString().toStdString();
    QObject::connect(&m_server, &QLocalServer::newConnection, [this]() {
        while (auto socket = m_server.nextPendingConnection())
        {
            auto request = std::make_shared<QByteArray>();
            QObject::connect(socket, &QLocalSocket::readyRead, socket, [this, socket, request]() {
                if (request->contains("\r\n\r\n"))
                {
                    socket->readAll();
                    return;
                }
                *request += socket->readAll();
                if (!request->contains("\r\n\r\n"))
                {
                    return;
                }
                const QList<QByteArray> line = request->left(request->indexOf("\r\n")).split(' ');
                const QString target = QString::fromUtf8(line.value(1));
                const QString route = target.section('?', 0, 0);
                m_requests[route]++;
                if (route == "/localapi/v0/watch-ipn-bus")
                {
                    socket->write("HTTP/1.0 200 OK\r\nContent-Type: application/json\r\n\r\n");
                    socket->flush();
                    if (closeWatch)
                    {
                        socket->disconnectFromServer();
                        return;
                    }
                    m_watchers << socket;
                    return;
                }
                QByteArray body = route == "/localapi/v0/status" ? status
                                : route == "/localapi/v0/prefs" ? prefs : QByteArray("not found\n");
                const QByteArray code = (route == "/localapi/v0/status" || route == "/localapi/v0/prefs") ? "200 OK" : "404 Not Found";
                socket->write("HTTP/1.0 " + code + "\r\nContent-Type: application/json\r\n\r\n" + body);
                socket->flush();
                socket->disconnectFromServer();
            });
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        }
    });
}

FakeTailscaled::~FakeTailscaled()
{
    m_server.close();
    QLocalServer::removeServer(path);
}

void FakeTailscaled::notify(const QByteArray& json)
{
    for (const auto& watcher : m_watchers)
    {
        if (watcher && watcher->state() == QLocalSocket::ConnectedState)
        {
            watcher->write(json + "\n");
            watcher->flush();
        }
    }
}

int FakeTailscaled::requests(const QString& route) const
{
    return m_requests.value(route);
}

int FakeTailscaled::watching() const
{
    int n = 0;
    for (const auto& watcher : m_watchers)
    {
        n += watcher && watcher->state() == QLocalSocket::ConnectedState;
    }
    return n;
}

std::shared_ptr<FakeTailscaled> IndicatorNetworkTestBase::fakeTailscaled(const QString& statusJson, const QString& prefsJson)
{
    auto daemon = std::make_shared<FakeTailscaled>(QDir(temporaryDir.path()).filePath("tailscaled.sock"));
    daemon->status = statusJson.toUtf8();
    daemon->prefs = prefsJson.toUtf8();
    qputenv("INDICATOR_NETWORK_TAILSCALE_SOCKET", daemon->path.toUtf8());
    return daemon;
}

void IndicatorNetworkTestBase::setTailscaleTimeScale(int scale)
{
    qputenv("INDICATOR_NETWORK_TAILSCALE_TIMESCALE", QByteArray::number(scale));
}

int IndicatorNetworkTestBase::tailscaleCommandCount()
{
    return tailscaleLog().split('\n', Qt::SkipEmptyParts).size();
}

int IndicatorNetworkTestBase::indicatorMatchRules()
{
    auto process = indicator.dynamicCast<QtDBusTest::QProcessDBusService>();
    EXPECT_FALSE(process.isNull());
    if (process.isNull())
    {
        return -1;
    }
    const uint pid = uint(process->pid());
    int rules = 0;
    for (auto bus : {dbusTestRunner.sessionConnection(), dbusTestRunner.systemConnection()})
    {
        QDBusInterface stats("org.freedesktop.DBus", "/org/freedesktop/DBus",
                             "org.freedesktop.DBus.Debug.Stats", bus);
        QDBusInterface dbus("org.freedesktop.DBus", "/org/freedesktop/DBus",
                            "org.freedesktop.DBus", bus);
        QDBusMessage reply = stats.call("GetAllMatchRules");
        EXPECT_EQ(QDBusMessage::ReplyMessage, reply.type()) << reply.errorMessage().toStdString();
        if (reply.type() != QDBusMessage::ReplyMessage)
        {
            return -1;
        }
        // a{sas}
        const QDBusArgument arg = reply.arguments().value(0).value<QDBusArgument>();
        QMap<QString, QStringList> all;
        arg >> all;
        for (auto it = all.constBegin(); it != all.constEnd(); ++it)
        {
            QDBusReply<uint> owner = dbus.call("GetConnectionUnixProcessID", it.key());
            if (owner.isValid() && owner.value() == pid)
            {
                rules += it.value().size();
            }
        }
    }
    return rules;
}

void IndicatorNetworkTestBase::setGreeterActive(bool active)
{
    QDBusInterface properties("com.lomiri.LomiriGreeter", "/com/lomiri/LomiriGreeter",
                              "org.freedesktop.DBus.Properties", dbusTestRunner.sessionConnection());
    QDBusReply<void> reply = properties.call("Set", "com.lomiri.LomiriGreeter", "IsActive",
                                             QVariant::fromValue(QDBusVariant(active)));
    EXPECT_TRUE(reply.isValid()) << reply.error().message().toStdString();
}

void IndicatorNetworkTestBase::fakeTailscaleOperator()
{
    QDir dir(temporaryDir.path());
    {
        QFile required(dir.filePath("operator-required"));
        ASSERT_TRUE(required.open(QIODevice::WriteOnly));
    }
    dir.mkpath("bin");
    QFile file(dir.filePath("bin/pkexec"));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(QString("#!/bin/sh\necho \"$*\" >> \"%1\"\ntouch \"%2\"\n")
               .arg(dir.filePath("pkexec.log"), dir.filePath("operator")).toUtf8());
    file.close();
    QFile::setPermissions(file.fileName(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    qputenv("PATH", (dir.filePath("bin") + ":" + qgetenv("PATH")).toUtf8());
}

QString IndicatorNetworkTestBase::pkexecLog()
{
    QFile file(QDir(temporaryDir.path()).filePath("pkexec.log"));
    file.open(QIODevice::ReadOnly);
    return QString::fromUtf8(file.readAll());
}

QString IndicatorNetworkTestBase::tailscaleLog()
{
    QFile file(QDir(temporaryDir.path()).filePath("tailscale.log"));
    file.open(QIODevice::ReadOnly);
    return QString::fromUtf8(file.readAll());
}

bool IndicatorNetworkTestBase::waitForTailscaleCommand(const QString& line, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs)
    {
        if (tailscaleLog().split('\n').contains(line))
        {
            return true;
        }
        QTest::qWait(100);
    }
    return false;
}

void IndicatorNetworkTestBase::fakeWlCopy()
{
    QDir dir(temporaryDir.path());
    dir.mkpath("bin");
    QFile file(dir.filePath("bin/wl-copy"));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(QString("#!/bin/sh\necho \"$*\" >> \"%1\"\n").arg(dir.filePath("wl-copy.log")).toUtf8());
    file.close();
    QFile::setPermissions(file.fileName(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    qputenv("PATH", (dir.filePath("bin") + ":" + qgetenv("PATH")).toUtf8());
}

QString IndicatorNetworkTestBase::wlCopyLog()
{
    QFile file(QDir(temporaryDir.path()).filePath("wl-copy.log"));
    file.open(QIODevice::ReadOnly);
    return QString::fromUtf8(file.readAll());
}

QString IndicatorNetworkTestBase::importVpnConnection()
{
    nmofono::connection::ActiveConnectionManager::SPtr actConnManager =
        make_shared<nmofono::connection::ActiveConnectionManager>(
            QDBusConnection::systemBus()
        );
    nmofono::vpn::VpnManager::SPtr vpnManager = make_shared<nmofono::vpn::VpnManager>(
        actConnManager,
        QDBusConnection::systemBus()
    );
    const QString& ovpn_sample("sample.ovpn");

    auto reply = vpnManager->importConnection(
        nmofono::vpn::VpnConnection::Type::openvpn,
        ovpn_sample
    );
    if (reply.isNull())
    {
        EXPECT_FALSE(reply.isNull()) << std::string("Connection import failed");
    }
    return reply;
}

void IndicatorNetworkTestBase::deleteSettings(const QString& path)
{
    OrgFreedesktopNetworkManagerSettingsConnectionInterface iface(NM_DBUS_SERVICE, path,
                                                                  dbusTestRunner.systemConnection());
    auto reply = iface.Delete();
    reply.waitForFinished();
    if (reply.isError())
    {
        EXPECT_FALSE(reply.isError()) << reply.error().message().toStdString();
    }
}

Connectivity::UPtr IndicatorNetworkTestBase::newConnectivity()
{
    Connectivity::registerMetaTypes();
    auto connectivity = make_unique<Connectivity>(dbusTestRunner.sessionConnection());

    if (!connectivity->isInitialized())
    {
        QSignalSpy initSpy(connectivity.get(), SIGNAL(initialized()));
        initSpy.wait();
    }

    return connectivity;
}

QVariantList IndicatorNetworkTestBase::getMethodCall(const QSignalSpy& spy, const QString& method)
{
    for(const auto& call: spy)
    {
        if (call.first().toString() == method)
        {
            return call.at(1).toList();
        }
    }
    throw domain_error(qPrintable("No method call [" + method + "] could be found"));
}

mh::MenuItemMatcher IndicatorNetworkTestBase::vpnSettings()
{
    return mh::MenuItemMatcher()
        .label("VPN settings…")
        .action("indicator.vpn.settings");
}

mh::MenuItemMatcher IndicatorNetworkTestBase::sectionHeader(const string& label)
{
    return mh::MenuItemMatcher()
        .label(label)
        .string_attribute("x-ayatana-type", "org.ayatana.indicator.section");
}

mh::MenuItemMatcher IndicatorNetworkTestBase::vpnHeader()
{
    return sectionHeader("VPN");
}

// This function exists because GLib might do it's own mangling of icon list
// behind our back. For example, recently GLib starts adding fallback of
// "non-preferred style", which makes the list differs between different
// GLib versions [1].
//
// [1] https://gitlab.gnome.org/GNOME/glib/-/commit/e0f2671a4adca4b09bd84de186955d13a090ff49

vector<string> IndicatorNetworkTestBase::getThemedIcon(const string& name)
{
    GError *error = nullptr;
    auto gicon = unique_ptr<GIcon, GObjectDeleter>(g_icon_new_for_string(name.c_str(), &error));
    if (error)
    {
        qWarning() << error->message;
        g_error_free(error);
        return std::vector<std::string>{};
    }

    auto iconNames = g_themed_icon_get_names(G_THEMED_ICON(gicon.get()));
    vector<std::string> icons;
    for (auto i = 0; iconNames[i] != NULL; i++) {
        icons.emplace_back(iconNames[i]);
    }

    return icons;
}

mh::MenuItemMatcher IndicatorNetworkTestBase::vpnConnection(const string& name, ConnectionStatus connected)
{
    return mh::MenuItemMatcher::checkbox()
        .label(name)
        .themed_icon("icon", getThemedIcon("network-vpn"))
        .toggled(connected == ConnectionStatus::connected);
}

unique_ptr<QSortFilterProxyModel> IndicatorNetworkTestBase::getSortedModems(Connectivity& connectivity)
{
    auto modems = connectivity.modems();

    auto sortedModems = make_unique<QSortFilterProxyModel>();
    sortedModems->setSortRole(ModemsListModel::RoleIndex);
    sortedModems->sort(0);

    sortedModems->setSourceModel(modems);

    return sortedModems;
}
