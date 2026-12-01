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

#include <QByteArray>
#include <QList>
#include <QString>

/**
 * What the network indicator reads from the tailscale CLI's JSON: the
 * fields of `tailscale status --json` and `tailscale debug prefs` that
 * lomiri-system-settings' Tailscale page reads too (its tailscaleparse.cpp,
 * cut down to the quick settings).
 */
namespace TailscaleParse
{

struct Node
{
    QString id;         // stable node ID, as prefs' ExitNodeID
    QString name;       // MagicDNS name's first label, or the host name
    QString dnsName;
    QString ipv4;
    QString ipv6;
    bool online = false;
    bool exitNode = false;        // the exit node in use
    bool exitNodeOption = false;  // offers to be one
    bool mullvad = false;         // a Mullvad exit node (one with a location)
    QString country;
    QString city;
};

struct Status
{
    bool valid = false;
    QString state;      // BackendState: NoState, NeedsLogin, NeedsMachineAuth, Stopped, Starting, Running
    QString version;    // "1.90.4"
    Node self;
    QList<Node> peers;  // in natural name order
};

struct Prefs
{
    bool valid = false;
    bool wantRunning = false;
    QString exitNodeId;
    QString exitNodeIp;
    QString autoExitNode;     // "auto:any" while Tailscale picks the exit node
    bool exitNodeAllowLanAccess = false;
    bool corpDns = false;     // use Tailscale DNS
    bool routeAll = false;    // use Tailscale subnets (accept routes)
};

bool operator==(const Node& a, const Node& b);

bool operator==(const Status& a, const Status& b);

bool operator==(const Prefs& a, const Prefs& b);

Status status(const QByteArray& json);

Prefs prefs(const QByteArray& json);

// Whether a "1.90.4" version is at least major.minor.
bool versionAtLeast(const QString& version, int major, int minor);

}
