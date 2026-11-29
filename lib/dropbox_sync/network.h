// Getting the device onto Wi-Fi.
//
// The network's name and password are kept in the device's memory, and that
// network is tried for as long as it is out of reach. For entering them the
// device opens its own open hotspot, named after the device, with a page (see
// portal.cpp); saving closes the hotspot and joins that network, without a
// restart. The hotspot only opens when asked for (openSetup), never by
// itself, and closes again with closeSetup.
// Recording carries on throughout.
//
// start() and keepUp() block and belong to the network task. The rest may be
// called from the main loop.
#pragma once
#include <Arduino.h>

namespace net {

// The device's name: the setup hotspot's name and the page's heading. Set
// before start().
void setName(const char* name);
const char* name();

// Network task, once: joins the stored network, if there is one.
void start();

// Network task, regularly: rejoins if the connection has dropped.
void keepUp();

// True when on the user's network.
bool online();

// True when the device is running its own hotspot for setup.
bool setupMode();

// Where the device's page is: its address on the network, or the hotspot's.
// Empty while neither is up.
String address();

// The networks seen just before the hotspot opened, as <option> tags.
const String& seenNetworks();

// The stored network's name, empty if none. Not escaped: see escaped().
String storedName();

// `text` made safe to put in a web page, in text or a quoted attribute.
String escaped(const String& text);

// Main loop: stores a network's name and password. The network task then
// leaves the hotspot, or the network it is on, and joins that one.
void save(const String& name, const String& password);

// Main loop: opens the hotspot although a network is stored, for changing it
// while that network is out of reach. It takes the network task a few
// seconds (it looks for networks first); setupOpening() is true meanwhile.
// Nothing stored is lost.
void openSetup();
bool setupOpening();

// Main loop: closes the hotspot and goes back to trying the stored network,
// if there is one.
void closeSetup();

// Main loop: answers the name lookups that make phones open the setup page.
void service();

}  // namespace net
