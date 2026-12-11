/* SPDX-License-Identifier: GPL-2.0-or-later. Initial native release is offline.
 * Single-player uses upstream's real loopback protocol; no fake LAN backend.
 */
#include "quakedef.h"
#include "net/sys.h"
#include "net/defs.h"
#include "net/loopback.h"
net_driver_t net_drivers[]={
 {"Loopback",false,Loop_Init,Loop_Listen,Loop_QueryAddresses,Loop_SearchForHosts,
  Loop_Connect,Loop_CheckNewConnections,Loop_GetAnyMessage,Loop_GetMessage,
  Loop_SendMessage,Loop_SendUnreliableMessage,Loop_CanSendMessage,
  Loop_CanSendUnreliableMessage,Loop_Close,Loop_Shutdown}
};
const int net_numdrivers=1;
net_landriver_t net_landrivers[1];
const int net_numlandrivers=0;
