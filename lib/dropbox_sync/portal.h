// The device's own web page, for putting it on Wi-Fi and linking it to
// Dropbox from a phone or computer. No password, like the Pi version's.
#pragma once

namespace portal {

// Call from the main loop; starts the page once the device has an address
// (on the network, or its own setup hotspot) and serves it.
void handle();

// True once new Wi-Fi details have been saved: the main loop should finish
// what it is doing and restart the device.
bool restartWanted();

}  // namespace portal
