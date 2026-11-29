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

#include <tailscale/tailscale-parse.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

#include <algorithm>

namespace
{

QJsonObject object(const QByteArray& json, bool* valid)
{
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &error);
    *valid = error.error == QJsonParseError::NoError && doc.isObject();
    return doc.object();
}

QString withoutDot(QString name)
{
    while (name.endsWith(QLatin1Char('.')))
    {
        name.chop(1);
    }
    return name;
}

// Names in the order people expect: case-insensitive, numbers by value
// ("device2" before "device10"), as System Settings sorts them.
bool naturalLess(const QString& a, const QString& b)
{
    int i = 0, j = 0;
    while (i < a.size() && j < b.size())
    {
        if (a.at(i).isDigit() && b.at(j).isDigit())
        {
            int ie = i, je = j;
            while (ie < a.size() && a.at(ie).isDigit())
            {
                ie++;
            }
            while (je < b.size() && b.at(je).isDigit())
            {
                je++;
            }
            QString na = a.mid(i, ie - i), nb = b.mid(j, je - j);
            while (na.size() > 1 && na.startsWith(QLatin1Char('0')))
            {
                na.remove(0, 1);
            }
            while (nb.size() > 1 && nb.startsWith(QLatin1Char('0')))
            {
                nb.remove(0, 1);
            }
            if (na.size() != nb.size())
            {
                return na.size() < nb.size();
            }
            if (na != nb)
            {
                return na < nb;
            }
            i = ie;
            j = je;
            continue;
        }
        const int c = QString::compare(a.mid(i, 1), b.mid(j, 1), Qt::CaseInsensitive);
        if (c != 0)
        {
            return c < 0;
        }
        i++;
        j++;
    }
    return a.size() - i < b.size() - j;
}

TailscaleParse::Node node(const QJsonObject& p)
{
    TailscaleParse::Node n;
    n.id = p.value(QStringLiteral("ID")).toString();
    n.dnsName = withoutDot(p.value(QStringLiteral("DNSName")).toString());
    const QString hostName = p.value(QStringLiteral("HostName")).toString();
    n.name = n.dnsName.isEmpty() ? hostName : n.dnsName.section(QLatin1Char('.'), 0, 0);
    for (const QJsonValue& v : p.value(QStringLiteral("TailscaleIPs")).toArray())
    {
        const QString a = v.toString();
        if (a.contains(QLatin1Char(':')))
        {
            if (n.ipv6.isEmpty())
            {
                n.ipv6 = a;
            }
        }
        else if (n.ipv4.isEmpty())
        {
            n.ipv4 = a;
        }
    }
    n.online = p.value(QStringLiteral("Online")).toBool();
    n.exitNode = p.value(QStringLiteral("ExitNode")).toBool();
    n.exitNodeOption = p.value(QStringLiteral("ExitNodeOption")).toBool();
    const QJsonObject loc = p.value(QStringLiteral("Location")).toObject();
    n.country = loc.value(QStringLiteral("Country")).toString();
    n.city = loc.value(QStringLiteral("City")).toString();
    // Mullvad's exit nodes are the ones with a location, as in the apps.
    n.mullvad = !loc.isEmpty() && n.exitNodeOption;
    return n;
}

}

namespace TailscaleParse
{

bool operator==(const Node& a, const Node& b)
{
    return a.id == b.id && a.name == b.name && a.dnsName == b.dnsName && a.ipv4 == b.ipv4
            && a.ipv6 == b.ipv6 && a.online == b.online && a.exitNode == b.exitNode
            && a.exitNodeOption == b.exitNodeOption && a.mullvad == b.mullvad
            && a.country == b.country && a.city == b.city;
}

bool operator==(const Status& a, const Status& b)
{
    return a.valid == b.valid && a.state == b.state && a.version == b.version
            && a.self == b.self && a.peers == b.peers;
}

bool operator==(const Prefs& a, const Prefs& b)
{
    return a.valid == b.valid && a.wantRunning == b.wantRunning && a.exitNodeId == b.exitNodeId
            && a.exitNodeIp == b.exitNodeIp && a.autoExitNode == b.autoExitNode
            && a.exitNodeAllowLanAccess == b.exitNodeAllowLanAccess && a.corpDns == b.corpDns
            && a.routeAll == b.routeAll;
}

Status status(const QByteArray& json)
{
    Status s;
    const QJsonObject o = object(json, &s.valid);
    s.state = o.value(QStringLiteral("BackendState")).toString();
    s.version = o.value(QStringLiteral("Version")).toString().section(QLatin1Char('-'), 0, 0);
    const QJsonObject self = o.value(QStringLiteral("Self")).toObject();
    if (!self.isEmpty())
    {
        s.self = node(self);
    }
    const QJsonObject peers = o.value(QStringLiteral("Peer")).toObject();
    for (auto it = peers.constBegin(); it != peers.constEnd(); ++it)
    {
        s.peers << node(it.value().toObject());
    }
    std::stable_sort(s.peers.begin(), s.peers.end(), [](const Node& a, const Node& b) {
        return naturalLess(a.name, b.name);
    });
    return s;
}

Prefs prefs(const QByteArray& json)
{
    Prefs p;
    const QJsonObject o = object(json, &p.valid);
    p.wantRunning = o.value(QStringLiteral("WantRunning")).toBool();
    p.exitNodeId = o.value(QStringLiteral("ExitNodeID")).toString();
    p.exitNodeIp = o.value(QStringLiteral("ExitNodeIP")).toString();
    p.autoExitNode = o.value(QStringLiteral("AutoExitNode")).toString();
    p.exitNodeAllowLanAccess = o.value(QStringLiteral("ExitNodeAllowLANAccess")).toBool();
    p.corpDns = o.value(QStringLiteral("CorpDNS")).toBool();
    p.routeAll = o.value(QStringLiteral("RouteAll")).toBool();
    return p;
}

bool versionAtLeast(const QString& version, int major, int minor)
{
    const QStringList parts = version.split(QLatin1Char('.'));
    bool ok1 = false, ok2 = false;
    const int ma = parts.value(0).toInt(&ok1);
    const int mi = parts.value(1).toInt(&ok2);
    if (!ok1 || !ok2)
    {
        return false;
    }
    return ma > major || (ma == major && mi >= minor);
}

}
