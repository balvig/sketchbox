// Getting the device onto Wi-Fi.
//
// The network's name and password are kept in the device's memory. If there
// are none, or the network cannot be joined within 30 s of switching on, the
// device opens its own open hotspot, named after the device, with a page for
// entering them (see portal.cpp); saving restarts the device. This is checked
// at start-up only, as on the Pi, so a router restart later does not bring
// the hotspot up; after that the hotspot opens only when asked for
// (openSetup). Recording carries on throughout.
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

// Network task, once: joins the stored network or opens the hotspot.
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

// The stored network's name, empty if none.
String storedName();

// Stores a network's name and password. The caller restarts the device.
void save(const String& name, const String& password);

// Main loop: opens the hotspot although a network is stored, for changing it
// while that network is out of reach. It takes the network task a few
// seconds (it looks for networks first); setupOpening() is true meanwhile.
// Nothing stored is lost.
void openSetup();
bool setupOpening();

// Main loop: closes the hotspot and goes back to trying the stored network.
// Does nothing if there is none.
void closeSetup();

// Main loop: answers the name lookups that make phones open the setup page.
void service();

}  // namespace net
