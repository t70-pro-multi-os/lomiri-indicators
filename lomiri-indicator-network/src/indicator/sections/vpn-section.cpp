/*
 * Copyright (C) 2015 Canonical Ltd.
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
 *
 * Author: Pete Woods <pete.woods@canonical.com>
 */

#include <sections/vpn-section.h>
#include <menuitems/vpn-item.h>
#include <menuitems/wireguard-item.h>
#include <menuitems/switch-item.h>
#include <menuitems/text-item.h>

#include "menumodel-cpp/action-group-merger.h"
#include "menumodel-cpp/menu-merger.h"

#include "url-dispatcher-cpp/url-dispatcher.h"

#include <util/qhash-sharedptr.h>
#include <util/localisation.h>

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDebug>
#include <QProcess>
#include <QStandardPaths>

#include <iostream>

using namespace std;
using namespace nmofono::vpn;

namespace
{

// The exit nodes of the user's own tailnet the menu lists before it points
// to System Settings for the rest; Mullvad's (hundreds, by country) are
// always there.
const int MAX_EXIT_NODES = 8;

const QString SECTION_TYPE = "org.ayatana.indicator.section";

// Lomiri's lock screen, as it tells the indicators (and the keyboard).
const QString GREETER_SERVICE = "com.lomiri.LomiriGreeter";
const QString GREETER_PATH = "/com/lomiri/LomiriGreeter";
const QString GREETER_INTERFACE = "com.lomiri.LomiriGreeter";

MenuItem::Ptr header(const QString& label)
{
    auto item = make_shared<MenuItem>(label);
    item->setAttribute("x-ayatana-type", TypedVariant<string>(SECTION_TYPE.toStdString()));
    return item;
}

}

class VpnSection::Private: public QObject
{
    Q_OBJECT

public:
    VpnManager::SPtr m_manager;

    WireguardManager::SPtr m_wireguardManager;

    Tailscale::SPtr m_tailscale;

    notify::NotificationManager::SPtr m_notificationManager;

    ActionGroupMerger::Ptr m_actionGroupMerger;

    Menu::Ptr m_topMenu;
    MenuItem::Ptr m_topItem;

    Menu::Ptr m_headerMenu;
    MenuItem::Ptr m_header;

    Menu::Ptr m_vpnSettingsMenu;
    TextItem::Ptr m_openVpnSettings;

    Menu::Ptr m_connectionsMenu;

    Menu::Ptr m_tailscaleMenu;

    MenuMerger::Ptr m_menuMerger;

    QMap<VpnConnection::SPtr, VpnItem::SPtr> m_items;

    QMap<WireguardConnection::SPtr, WireguardItem::SPtr> m_wireguardItems;

    // Tailscale's rows; the exit node radio items share m_tsExitNode.
    SwitchItem::Ptr m_tsSwitch;
    TextItem::Ptr m_tsCopy;
    SwitchItem::Ptr m_tsRoutes;
    SwitchItem::Ptr m_tsDns;
    MenuItem::Ptr m_tsExitHeader;
    ActionGroup::Ptr m_tsActions;
    Action::Ptr m_tsExitNode;
    SwitchItem::Ptr m_tsLan;
    TextItem::Ptr m_tsMoreExitNodes;
    QString m_tsLayout;
    QString m_tsAddress;

    bool m_active = false;
    function<void(bool)> m_activeCallback;

    // Locked, the menu keeps Tailscale's switch, as it keeps the VPN
    // switches, but not this device's address, the tailnet's device names
    // (the exit nodes) and settings.
    bool m_locked = false;

public Q_SLOTS:
    void greeterPropertiesChanged(const QString& interface, const QVariantMap& changed, const QStringList&)
    {
        if (interface == GREETER_INTERFACE && changed.contains("IsActive"))
        {
            m_locked = changed.value("IsActive").toBool();
            updateTailscale();
        }
    }

    void vpnConnectionsChanged()
    {
        auto connectionsList = m_manager->connections();
#if QT_VERSION < QT_VERSION_CHECK(5, 15, 0)
        auto connections = connectionsList.toSet();
        auto current(m_items.keys().toSet());
#else
        auto connections = QSet<std::shared_ptr<nmofono::vpn::VpnConnection>>(connectionsList.begin(), connectionsList.end());

        auto currentList = m_items.keys();
        auto current(QSet<std::shared_ptr<nmofono::vpn::VpnConnection>>(currentList.begin(), currentList.end()));
#endif

        auto removed(current);
        removed.subtract(connections);

        auto added(connections);
        added.subtract(current);

        for (auto connection : removed)
        {
            m_actionGroupMerger->remove(m_items[connection]->actionGroup());
            m_items.remove(connection);
        }

        for (auto connection : added)
        {
            auto item = make_shared<VpnItem>(connection);
            m_items[connection] = item;
            m_actionGroupMerger->add(item->actionGroup());
            connect(connection.get(), &VpnConnection::activeChanged, this, &Private::updateActive);
        }

        rebuildConnections();
    }

    void wireguardConnectionsChanged()
    {
        QSet<WireguardConnection::SPtr> connections;
        for (const auto& connection : m_wireguardManager->connections())
        {
            connections << connection;
        }

        for (auto connection : m_wireguardItems.keys())
        {
            if (!connections.contains(connection))
            {
                m_actionGroupMerger->remove(m_wireguardItems[connection]->actionGroup());
                m_wireguardItems.remove(connection);
            }
        }

        for (auto connection : connections)
        {
            if (m_wireguardItems.contains(connection))
            {
                continue;
            }
            auto item = make_shared<WireguardItem>(connection);
            m_wireguardItems[connection] = item;
            m_actionGroupMerger->add(item->actionGroup());
            connect(connection.get(), &WireguardConnection::activeChanged, this, &Private::updateActive);
            weak_ptr<WireguardConnection> weak(connection);
            connect(connection.get(), &WireguardConnection::activationFailed, this, [this, weak]() {
                if (auto c = weak.lock())
                {
                    notify(_("VPN Connection Failed"),
                           QString::fromUtf8(_("The WireGuard connection '%1' could not be turned on.")).arg(c->id()));
                }
            });
        }

        rebuildConnections();
    }

    void rebuildConnections()
    {
        // for now just throw everything away and rebuild
        /// @todo add MenuMerger::insert() and ::find()
        m_connectionsMenu->clear();

        multimap<QString, MenuItem::Ptr> sorted;
        QMapIterator<VpnConnection::SPtr, VpnItem::SPtr> it(m_items);
        while (it.hasNext())
        {
            it.next();
            sorted.insert(make_pair(it.key()->id(), it.value()->menuItem()));
        }
        QMapIterator<WireguardConnection::SPtr, WireguardItem::SPtr> wit(m_wireguardItems);
        while (wit.hasNext())
        {
            wit.next();
            sorted.insert(make_pair(wit.key()->id(), wit.value()->menuItem()));
        }
        for (auto pair : sorted)
        {
            m_connectionsMenu->append(pair.second);
        }

        updateHeader();
        updateActive();
    }

    void updateHeader()
    {
        bool any = !m_items.isEmpty() || !m_wireguardItems.isEmpty() || m_tailscale->installed();
        auto it = m_headerMenu->find(m_header);
        if (any && it == m_headerMenu->end())
        {
            m_headerMenu->append(m_header);
        }
        else if (!any && it != m_headerMenu->end())
        {
            m_headerMenu->remove(it);
        }
    }

    void updateActive()
    {
        bool active = m_tailscale->state() == QLatin1String("Running");
        for (const auto& connection : m_items.keys())
        {
            active |= connection->isActive();
        }
        for (const auto& connection : m_wireguardItems.keys())
        {
            active |= connection->isActive();
        }
        if (active != m_active)
        {
            m_active = active;
            if (m_activeCallback)
            {
                m_activeCallback(m_active);
            }
        }
    }

    void notify(const QString& summary, const QString& body)
    {
        if (m_notificationManager)
        {
            m_notificationManager->notify(summary, body, "network-vpn", {}, {}, 5)->show();
        }
    }

    void openSettings(const string& url)
    {
        UrlDispatcher::send(url, [](string url, bool success)
        {
            if (!success)
            {
                cerr << "URL Dispatcher failed on " << url << endl;
            }
        });
    }

    void openVpnSettings()
    {
        openSettings("settings:///system/vpn");
    }

    // Tailscale's menu rows and their states, from what tailscaled said last.
    void updateTailscale()
    {
        const auto& ts = *m_tailscale;
        const QString state = ts.state();

        QString label = QStringLiteral("Tailscale");
        if (!ts.reachable())
        {
            label = _("Tailscale (not running)");
        }
        else if (state == QLatin1String("NeedsLogin") || state == QLatin1String("NoState"))
        {
            label = _("Tailscale (needs login)");
        }
        else if (state == QLatin1String("NeedsMachineAuth"))
        {
            label = _("Tailscale (waiting for approval)");
        }
        else if (state == QLatin1String("Starting"))
        {
            label = _("Tailscale (connecting…)");
        }
        m_tsSwitch->menuItem()->setLabel(label);
        // While a change is under way the rows keep what was tapped.
        if (!ts.busy())
        {
            m_tsSwitch->setState(ts.running());
        }
        // Logged out, the switch opens System Settings, where the login is.
        m_tsSwitch->setEnabled(ts.reachable() && !ts.busy());

        const bool running = ts.reachable() && state == QLatin1String("Running") && !m_locked;
        const auto& self = ts.status().self;
        m_tsAddress = !self.ipv4.isEmpty() ? self.ipv4 : self.ipv6;
        const bool canCopy = !QStandardPaths::findExecutable(QStringLiteral("wl-copy")).isEmpty();
        m_tsCopy->setLabel(canCopy ? QString::fromUtf8(_("Copy this device's address (%1)")).arg(m_tsAddress)
                                   : QString::fromUtf8(_("This device's address: %1")).arg(m_tsAddress));

        const QString exitNode = ts.exitNode();
        if (!ts.busy())
        {
            m_tsRoutes->setState(ts.prefs().routeAll);
            m_tsDns->setState(ts.prefs().corpDns);
            m_tsLan->setState(ts.prefs().exitNodeAllowLanAccess);
            m_tsExitNode->setState(TypedVariant<string>(exitNode.toStdString()));
        }
        for (const auto& item : {m_tsRoutes, m_tsDns, m_tsLan})
        {
            item->setEnabled(!ts.busy());
        }
        m_tsExitNode->setEnabled(!ts.busy());

        // The exit nodes the menu offers: the tailnet's own, the one in use
        // whatever it is, and "let Tailscale pick" where the daemon can.
        QList<QPair<QString, QString>> choices;  // id, label
        bool more = false;
        if (running)
        {
            const auto nodes = ts.exitNodes();
            int own = 0;
            for (const auto& node : nodes)
            {
                const bool current = node.id == exitNode;
                if (node.mullvad)
                {
                    more = true;
                    if (!current)
                    {
                        continue;
                    }
                }
                else
                {
                    if (own >= MAX_EXIT_NODES && !current)
                    {
                        more = true;
                        continue;
                    }
                    own++;
                }
                QString name = node.name;
                if (node.mullvad)
                {
                    QStringList where;
                    for (const QString& w : {node.city, node.country})
                    {
                        if (!w.isEmpty())
                        {
                            where << w;
                        }
                    }
                    name = QString::fromUtf8(_("Mullvad: %1")).arg(where.isEmpty() ? node.name : where.join(QStringLiteral(", ")));
                }
                if (!node.online)
                {
                    name = QString::fromUtf8(_("%1 (offline)")).arg(name);
                }
                choices << qMakePair(node.id, name);
            }
            if (exitNode == Tailscale::AUTO_EXIT_NODE || (ts.canPickExitNode() && !nodes.isEmpty()))
            {
                QString autoLabel = _("Automatic (recommended)");
                if (exitNode == Tailscale::AUTO_EXIT_NODE)
                {
                    for (const auto& node : nodes)
                    {
                        if (node.exitNode)
                        {
                            autoLabel = QString::fromUtf8(_("Automatic: %1")).arg(node.name);
                        }
                    }
                }
                choices.prepend(qMakePair(Tailscale::AUTO_EXIT_NODE, autoLabel));
            }
            if (!exitNode.isEmpty() && exitNode != Tailscale::AUTO_EXIT_NODE)
            {
                bool listed = false;
                for (const auto& c : choices)
                {
                    listed |= c.first == exitNode;
                }
                if (!listed)
                {
                    // In use but not in the netmap (just removed, say).
                    choices << qMakePair(exitNode, exitNode);
                }
            }
        }
        const bool showExitNodes = running && (!choices.isEmpty() || more);

        // Rebuild the rows only when what they are changes; states and labels
        // above update in place.
        QStringList layout;
        layout << (ts.installed() ? "tailscale" : "") << (m_locked ? "locked" : "");
        if (running)
        {
            layout << (m_tsAddress.isEmpty() ? "" : "copy") << "routes" << "dns";
        }
        if (showExitNodes)
        {
            layout << "exit";
            for (const auto& c : choices)
            {
                layout << c.first + "=" + c.second;
            }
            layout << (exitNode.isEmpty() ? "" : "lan") << (more ? "more" : "");
        }
        const QString joined = layout.join(QLatin1Char('\n'));
        if (joined != m_tsLayout)
        {
            m_tsLayout = joined;
            m_tailscaleMenu->clear();
            if (ts.installed())
            {
                m_tailscaleMenu->append(m_tsSwitch->menuItem());
            }
            if (running)
            {
                if (!m_tsAddress.isEmpty())
                {
                    m_tailscaleMenu->append(m_tsCopy->menuItem());
                }
                m_tailscaleMenu->append(m_tsRoutes->menuItem());
                m_tailscaleMenu->append(m_tsDns->menuItem());
            }
            if (showExitNodes)
            {
                m_tailscaleMenu->append(m_tsExitHeader);
                auto none = make_shared<MenuItem>(_("No exit node"));
                none->setActionAndTargetValue("indicator." + m_tsExitNode->name(), TypedVariant<string>(""));
                m_tailscaleMenu->append(none);
                for (const auto& c : choices)
                {
                    auto item = make_shared<MenuItem>(c.second);
                    item->setActionAndTargetValue("indicator." + m_tsExitNode->name(),
                                                  TypedVariant<string>(c.first.toStdString()));
                    m_tailscaleMenu->append(item);
                }
                if (!exitNode.isEmpty())
                {
                    m_tailscaleMenu->append(m_tsLan->menuItem());
                }
                if (more)
                {
                    m_tailscaleMenu->append(m_tsMoreExitNodes->menuItem());
                }
            }
        }

        updateHeader();
        updateActive();
    }

    void tailscaleSwitched(bool on)
    {
        if (on == m_tailscale->running())
        {
            return;
        }
        const QString state = m_tailscale->state();
        if (on && state != QLatin1String("Stopped"))
        {
            // Logged out, or waiting for an administrator: the login and its
            // page are System Settings' job.
            m_tsSwitch->setState(false);
            openVpnSettings();
            return;
        }
        m_tailscale->setRunning(on);
    }

    void tailscaleExitNodeChosen(const Variant& parameter)
    {
        const QString id = QString::fromStdString(parameter.as<string>());
        if (id == m_tailscale->exitNode())
        {
            return;
        }
        m_tsExitNode->setState(TypedVariant<string>(id.toStdString()));
        m_tailscale->setExitNode(id);
    }

    void copyTailscaleAddress()
    {
        if (m_tsAddress.isEmpty())
        {
            return;
        }
        // wl-copy keeps offering the address in the background, through
        // Mir's data control extension, until something else is copied.
        if (!QProcess::startDetached(QStringLiteral("wl-copy"), {m_tsAddress}))
        {
            qWarning() << "Could not run wl-copy";
        }
    }

    void tailscaleFailed(const QString& message)
    {
        notify(QStringLiteral("Tailscale"), QString::fromUtf8(_("Tailscale could not make the change: %1")).arg(message));
        updateTailscale();
    }
};

VpnSection::VpnSection(nmofono::vpn::VpnManager::SPtr vpnManager,
                       nmofono::vpn::WireguardManager::SPtr wireguardManager,
                       Tailscale::SPtr tailscale,
                       notify::NotificationManager::SPtr notificationManager)
    : d(new Private)
{
    d->m_manager = vpnManager;
    d->m_wireguardManager = wireguardManager;
    d->m_tailscale = tailscale;
    d->m_notificationManager = notificationManager;

    d->m_actionGroupMerger = make_shared<ActionGroupMerger>();
    d->m_menuMerger = make_shared<MenuMerger>();

    d->m_headerMenu = make_shared<Menu>();
    d->m_header = header(_("VPN"));

    d->m_vpnSettingsMenu = make_shared<Menu>();
    d->m_openVpnSettings = make_shared<TextItem>(_("VPN settings…"), "vpn", "settings");
    // Always there, to set the first VPN up too.
    d->m_vpnSettingsMenu->append(d->m_openVpnSettings->menuItem());

    d->m_connectionsMenu = make_shared<Menu>();
    d->m_tailscaleMenu = make_shared<Menu>();

    d->m_menuMerger->append(d->m_headerMenu);
    d->m_menuMerger->append(d->m_connectionsMenu);
    d->m_menuMerger->append(d->m_tailscaleMenu);
    d->m_menuMerger->append(d->m_vpnSettingsMenu);

    // have the VPN list in their own section.
    d->m_topItem = MenuItem::newSection(d->m_menuMerger);
    d->m_topMenu = make_shared<Menu>();
    d->m_topMenu->append(d->m_topItem);

    QObject::connect(d->m_openVpnSettings.get(), &TextItem::activated, d.get(), &Private::openVpnSettings);
    d->m_actionGroupMerger->add(d->m_openVpnSettings->actionGroup());

    // Tailscale
    d->m_tsSwitch = make_shared<SwitchItem>(QStringLiteral("Tailscale"), "vpn", "tailscale");
    d->m_tsSwitch->menuItem()->setIcon("network-vpn");
    d->m_tsCopy = make_shared<TextItem>(QString(), "vpn", "tailscale-copy-address");
    d->m_tsRoutes = make_shared<SwitchItem>(_("Use Tailscale subnets"), "vpn", "tailscale-subnets");
    d->m_tsDns = make_shared<SwitchItem>(_("Use Tailscale DNS"), "vpn", "tailscale-dns");
    d->m_tsExitHeader = header(_("Exit node"));
    d->m_tsActions = make_shared<ActionGroup>();
    d->m_tsExitNode = make_shared<Action>("vpn.tailscale-exit-node", G_VARIANT_TYPE_STRING, TypedVariant<string>(""));
    d->m_tsActions->add(d->m_tsExitNode);
    d->m_tsLan = make_shared<SwitchItem>(_("Allow local network access"), "vpn", "tailscale-lan");
    // "settings" in the action name makes Lomiri draw it as a link.
    d->m_tsMoreExitNodes = make_shared<TextItem>(_("More exit nodes…"), "vpn", "tailscale-exit-node-settings");
    for (const auto& item : {d->m_tsSwitch, d->m_tsRoutes, d->m_tsDns, d->m_tsLan})
    {
        d->m_actionGroupMerger->add(item->actionGroup());
    }
    d->m_actionGroupMerger->add(d->m_tsCopy->actionGroup());
    d->m_actionGroupMerger->add(d->m_tsMoreExitNodes->actionGroup());
    d->m_actionGroupMerger->add(d->m_tsActions);

    auto ts = d->m_tailscale;
    QObject::connect(d->m_tsSwitch.get(), &SwitchItem::stateUpdated, d.get(), &Private::tailscaleSwitched);
    QObject::connect(d->m_tsRoutes.get(), &SwitchItem::stateUpdated, d.get(), [ts](bool on) {
        if (on != ts->prefs().routeAll)
        {
            ts->set(QStringLiteral("accept-routes"), on ? QStringLiteral("true") : QStringLiteral("false"));
        }
    });
    QObject::connect(d->m_tsDns.get(), &SwitchItem::stateUpdated, d.get(), [ts](bool on) {
        if (on != ts->prefs().corpDns)
        {
            ts->set(QStringLiteral("accept-dns"), on ? QStringLiteral("true") : QStringLiteral("false"));
        }
    });
    QObject::connect(d->m_tsLan.get(), &SwitchItem::stateUpdated, d.get(), [ts](bool on) {
        if (on != ts->prefs().exitNodeAllowLanAccess)
        {
            ts->set(QStringLiteral("exit-node-allow-lan-access"), on ? QStringLiteral("true") : QStringLiteral("false"));
        }
    });
    QObject::connect(d->m_tsExitNode.get(), &Action::activated, d.get(), &Private::tailscaleExitNodeChosen);
    QObject::connect(d->m_tsCopy.get(), &TextItem::activated, d.get(), &Private::copyTailscaleAddress);
    QObject::connect(d->m_tsMoreExitNodes.get(), &TextItem::activated, d.get(), &Private::openVpnSettings);
    QObject::connect(ts.get(), &Tailscale::changed, d.get(), &Private::updateTailscale);
    // Busy greys the rows out; done, they show what tailscaled has (a
    // refused change puts the switch back).
    QObject::connect(ts.get(), &Tailscale::busyChanged, d.get(), &Private::updateTailscale);
    QObject::connect(ts.get(), &Tailscale::failed, d.get(), &Private::tailscaleFailed);

    auto session = QDBusConnection::sessionBus();
    QDBusInterface greeter(GREETER_SERVICE, GREETER_PATH, "org.freedesktop.DBus.Properties", session);
    QDBusReply<QVariant> locked = greeter.call("Get", GREETER_INTERFACE, "IsActive");
    d->m_locked = locked.isValid() && locked.value().toBool();
    session.connect(GREETER_SERVICE, GREETER_PATH, "org.freedesktop.DBus.Properties", "PropertiesChanged",
                    d.get(), SLOT(greeterPropertiesChanged(QString, QVariantMap, QStringList)));

    QObject::connect(d->m_manager.get(), &VpnManager::connectionsChanged, d.get(), &Private::vpnConnectionsChanged);
    QObject::connect(d->m_wireguardManager.get(), &WireguardManager::connectionsChanged, d.get(), &Private::wireguardConnectionsChanged);
    d->vpnConnectionsChanged();
    d->wireguardConnectionsChanged();
    d->updateTailscale();
}

ActionGroup::Ptr
VpnSection::actionGroup()
{
    return d->m_actionGroupMerger->actionGroup();
}

MenuModel::Ptr
VpnSection::menuModel()
{
    return d->m_topMenu;
}

bool
VpnSection::active() const
{
    return d->m_active;
}

void
VpnSection::setActiveCallback(std::function<void(bool)> callback)
{
    d->m_activeCallback = callback;
    if (callback)
    {
        callback(d->m_active);
    }
}

#include "vpn-section.moc"
