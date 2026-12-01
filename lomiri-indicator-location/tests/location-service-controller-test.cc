/*
 * Copyright 2026 lexia lim
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 3.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "gtest-dbus-fixture.h"

#include <glib/gstdio.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "src/location-service-controller.h"

/***
****  The indicator keeps the GPS state in $XDG_CONFIG_HOME: a directory
****  of its own for these tests.
***/

namespace
{
std::string config_home;

std::string state_file()
{
    return config_home + "/lomiri-indicator-location/location.conf";
}

void remove_state_file()
{
    g_remove(state_file().c_str());
    g_rmdir((config_home + "/lomiri-indicator-location").c_str());
}

class ConfigHome : public ::testing::Environment
{
public:
    void SetUp() override
    {
        gchar* dir = g_dir_make_tmp("lomiri-indicator-location-test-XXXXXX", nullptr);
        ASSERT_NE(nullptr, dir);
        config_home = dir;
        g_free(dir);
        g_setenv("XDG_CONFIG_HOME", config_home.c_str(), TRUE);
    }

    void TearDown() override
    {
        remove_state_file();
        g_rmdir(config_home.c_str());
    }
};

auto* const config_home_environment = ::testing::AddGlobalTestEnvironment(new ConfigHome);
}  // namespace

/***
****  A lomiri-location-service stand-in: the properties the indicator reads
****  and sets, on a connection of its own, so that it can go away and come
****  back as the service does when it restarts.
***/

class FakeLocationService
{
public:
    bool online{true};
    bool gps{true};  // the service starts with GPS on, always
    bool network{true};
    std::vector<std::pair<std::string, bool>> sets;  // the Set calls

    explicit FakeLocationService(const char* address)
    {
        GError* error = nullptr;
        connection = g_dbus_connection_new_for_address_sync(
            address,
            GDBusConnectionFlags(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                 G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
            nullptr, nullptr, &error);
        g_assert_no_error(error);

        GDBusNodeInfo* node = g_dbus_node_info_new_for_xml(INTROSPECTION, &error);
        g_assert_no_error(error);
        static const GDBusInterfaceVTable vtable = {nullptr, get_property, set_property, {nullptr}};
        object_id = g_dbus_connection_register_object(connection, OBJECT_PATH, node->interfaces[0], &vtable, this,
                                                      nullptr, &error);
        g_assert_no_error(error);
        g_dbus_node_info_unref(node);

        GVariant* reply = g_dbus_connection_call_sync(
            connection, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
            g_variant_new("(su)", BUS_NAME, 0u), G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, -1, nullptr, &error);
        g_assert_no_error(error);
        guint32 result;
        g_variant_get(reply, "(u)", &result);
        g_variant_unref(reply);
        g_assert_cmpuint(result, ==, 1);  // DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER
    }

    ~FakeLocationService()
    {
        g_dbus_connection_unregister_object(connection, object_id);
        g_dbus_connection_close_sync(connection, nullptr, nullptr);
        g_object_unref(connection);
    }

    // a change made by the service itself (or another client)
    void change(const char* name, bool value)
    {
        store(name, value);
        emit_changed(name, g_variant_new_boolean(value));
    }

private:
    static constexpr const char* BUS_NAME{"com.lomiri.location.Service"};
    static constexpr const char* OBJECT_PATH{"/com/lomiri/location/Service"};
    static constexpr const char* INTROSPECTION{
        "<node>"
        "  <interface name='com.lomiri.location.Service'>"
        "    <property name='IsOnline' type='b' access='readwrite'/>"
        "    <property name='DoesSatelliteBasedPositioning' type='b' access='readwrite'/>"
        "    <property name='DoesReportCellAndWifiIds' type='b' access='readwrite'/>"
        "    <property name='State' type='s' access='read'/>"
        "  </interface>"
        "</node>"};

    GDBusConnection* connection{nullptr};
    guint object_id{0};

    void store(const char* name, bool value)
    {
        if (!g_strcmp0(name, "IsOnline"))
            online = value;
        else if (!g_strcmp0(name, "DoesSatelliteBasedPositioning"))
            gps = value;
        else if (!g_strcmp0(name, "DoesReportCellAndWifiIds"))
            network = value;
    }

    void emit_changed(const char* name, GVariant* value)
    {
        GVariantBuilder changed;
        g_variant_builder_init(&changed, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&changed, "{sv}", name, value);
        g_dbus_connection_emit_signal(connection, nullptr, OBJECT_PATH, "org.freedesktop.DBus.Properties",
                                      "PropertiesChanged",
                                      g_variant_new("(sa{sv}as)", BUS_NAME, &changed, nullptr), nullptr);
    }

    static GVariant* get_property(GDBusConnection*, const gchar*, const gchar*, const gchar*,
                                  const gchar* name, GError**, gpointer gself)
    {
        auto self = static_cast<FakeLocationService*>(gself);
        if (!g_strcmp0(name, "IsOnline"))
            return g_variant_new_boolean(self->online);
        if (!g_strcmp0(name, "DoesSatelliteBasedPositioning"))
            return g_variant_new_boolean(self->gps);
        if (!g_strcmp0(name, "DoesReportCellAndWifiIds"))
            return g_variant_new_boolean(self->network);
        return g_variant_new_string(self->online ? "enabled" : "disabled");
    }

    static gboolean set_property(GDBusConnection*, const gchar*, const gchar*, const gchar*,
                                 const gchar* name, GVariant* value, GError**, gpointer gself)
    {
        auto self = static_cast<FakeLocationService*>(gself);
        const bool b = g_variant_get_boolean(value);
        self->sets.emplace_back(name, b);
        // as the service does: PropertiesChanged only when it changes
        bool before;
        if (!g_strcmp0(name, "IsOnline"))
            before = self->online;
        else if (!g_strcmp0(name, "DoesSatelliteBasedPositioning"))
            before = self->gps;
        else
            before = self->network;
        if (before != b)
            self->change(name, b);
        return TRUE;
    }
};

/***
****
***/

class LocationServiceControllerTest : public GTestDBusFixture
{
    typedef GTestDBusFixture super;

protected:
    std::unique_ptr<FakeLocationService> service;
    std::unique_ptr<LocationServiceController> controller;

    void SetUp() override
    {
        super::SetUp();
        remove_state_file();
    }

    void TearDown() override
    {
        controller.reset();
        service.reset();
        wait_msec(100);
        super::TearDown();
    }

    void start_service()
    {
        service.reset(new FakeLocationService(g_test_dbus_get_bus_address(test_dbus)));
    }

    // the service going away and starting over, with GPS on again
    void restart_service()
    {
        service.reset();
        ASSERT_TRUE(wait_until([this] { return !controller->is_valid().get(); }));
        start_service();
    }

    bool wait_until(const std::function<bool()>& done)
    {
        for (int i = 0; i < 100 && !done(); ++i)
        {
            wait_msec(50);
        }
        return done();
    }

    // the controller has read everything from the service
    void wait_for_controller()
    {
        ASSERT_TRUE(wait_until(
            [this]
            {
                return controller->is_valid().get() && controller->gps_enabled().get() == service->gps &&
                       controller->network_location_enabled().get() == service->network &&
                       controller->location_service_enabled().get() == service->online;
            }));
    }

    bool gps_sets_to(bool value) const
    {
        for (const auto& set : service->sets)
        {
            if (set.first == "DoesSatelliteBasedPositioning" && set.second == value)
            {
                return true;
            }
        }
        return false;
    }

    // the saved GPS state: -1 for none
    int saved_gps()
    {
        int ret = -1;
        GKeyFile* key_file = g_key_file_new();
        if (g_key_file_load_from_file(key_file, state_file().c_str(), G_KEY_FILE_NONE, nullptr))
        {
            GError* error = nullptr;
            const bool value = g_key_file_get_boolean(key_file, "Location", "GPS", &error);
            if (error == nullptr)
            {
                ret = value ? 1 : 0;
            }
            g_clear_error(&error);
        }
        g_key_file_free(key_file);
        return ret;
    }
};

TEST_F(LocationServiceControllerTest, NetworkLocation)
{
    start_service();
    service->network = false;
    controller.reset(new LocationServiceController());
    wait_for_controller();
    EXPECT_FALSE(controller->network_location_enabled().get());

    // the service's changes are followed
    service->change("DoesReportCellAndWifiIds", true);
    EXPECT_TRUE(wait_until([this] { return controller->network_location_enabled().get(); }));

    // and the controller's go to the service
    controller->set_network_location_enabled(false);
    EXPECT_TRUE(wait_until([this] { return !service->network; }));
    EXPECT_TRUE(wait_until([this] { return !controller->network_location_enabled().get(); }));
    controller->set_network_location_enabled(true);
    EXPECT_TRUE(wait_until([this] { return service->network; }));
    EXPECT_TRUE(wait_until([this] { return controller->network_location_enabled().get(); }));
}

TEST_F(LocationServiceControllerTest, NothingChosenNothingSet)
{
    start_service();
    controller.reset(new LocationServiceController());
    wait_for_controller();
    wait_msec(200);

    // no GPS state saved: the service's is left alone, and not saved
    EXPECT_TRUE(service->sets.empty());
    EXPECT_EQ(-1, saved_gps());
}

TEST_F(LocationServiceControllerTest, GpsOffSurvivesRestart)
{
    start_service();
    controller.reset(new LocationServiceController());
    wait_for_controller();

    // "Battery saving": GPS off
    controller->set_gps_enabled(false);
    ASSERT_TRUE(wait_until([this] { return !controller->gps_enabled().get(); }));
    EXPECT_EQ(0, saved_gps());

    // the service starts over with GPS on; the indicator turns it off again
    restart_service();
    ASSERT_TRUE(service->gps);
    EXPECT_TRUE(wait_until([this] { return gps_sets_to(false); }));
    EXPECT_TRUE(wait_until([this] { return !service->gps && !controller->gps_enabled().get(); }));
    EXPECT_TRUE(controller->is_valid().get());
    EXPECT_EQ(0, saved_gps());

    // GPS back on: a restart then sets nothing
    controller->set_gps_enabled(true);
    ASSERT_TRUE(wait_until([this] { return controller->gps_enabled().get(); }));
    EXPECT_EQ(1, saved_gps());
    restart_service();
    wait_for_controller();
    wait_msec(200);
    EXPECT_TRUE(service->sets.empty());
    EXPECT_TRUE(service->gps);
}

TEST_F(LocationServiceControllerTest, GpsChangedElsewhereIsKept)
{
    start_service();
    controller.reset(new LocationServiceController());
    wait_for_controller();

    // GPS turned off by another client of the service
    service->change("DoesSatelliteBasedPositioning", false);
    ASSERT_TRUE(wait_until([this] { return !controller->gps_enabled().get(); }));
    EXPECT_EQ(0, saved_gps());

    restart_service();
    EXPECT_TRUE(wait_until([this] { return !service->gps && !controller->gps_enabled().get(); }));
}

TEST_F(LocationServiceControllerTest, IndicatorRestartKeepsGpsOff)
{
    start_service();
    controller.reset(new LocationServiceController());
    wait_for_controller();
    controller->set_gps_enabled(false);
    ASSERT_TRUE(wait_until([this] { return !service->gps; }));

    // the indicator (not the service) starting over: nothing to set
    controller.reset();
    service->sets.clear();
    controller.reset(new LocationServiceController());
    wait_for_controller();
    wait_msec(200);
    EXPECT_FALSE(controller->gps_enabled().get());
    EXPECT_TRUE(service->sets.empty());
}
