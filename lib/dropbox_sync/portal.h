// The device's own web page, for putting it on Wi-Fi and linking it to
// Dropbox from a phone or computer. No password, like the Pi version's.
#pragma once

namespace portal {

// The page is served when it is needed: on the setup hotspot, and while the
// device is not linked to Dropbox. show(true) serves it at other times too,
// for changing the Wi-Fi network.
void show(bool on);
bool shown();

// Call from the main loop; serves the page while it is shown and the device
// has an address (on the network, or its own setup hotspot).
void handle();

// True once new Wi-Fi details have been saved: the main loop should finish
// what it is doing and restart the device.
bool restartWanted();

}  // namespace portal
