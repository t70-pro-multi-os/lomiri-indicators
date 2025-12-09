/*
 * Copyright (C) 2025 UBports Foundation.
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

#include <nmofono/wwan/sim.h>

#include <NemoModemmanagerInterface.h>

#include <QObject>

namespace nmofono
{
namespace wwan
{

class OfonoNemoSlotManager : public QObject
{
    Q_OBJECT
public:
    typedef std::shared_ptr<OfonoNemoSlotManager> Ptr;

    OfonoNemoSlotManager(const QDBusConnection& connection,
                         QObject *parent = nullptr);
    void setDataSim(const wwan::Sim::Ptr &dataSim);

private:
    void handleReadyChanged(bool ready);
    void handleDataSimImsiChanged(const QString &);
    void setDefaultDataSimIfAppropriate();

    OrgNemomobileOfonoModemManagerInterface m_dbusIntf;
    bool m_ready;
    wwan::Sim::Ptr m_dataSim;
};

}
}
