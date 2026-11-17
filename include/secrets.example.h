// Copy to secrets.h (which git ignores) and fill in. Only needed for the
// upload test; without it everything else still works.
#pragma once

#define WIFI_SSID "your network"
#define WIFI_PASSWORD "your password"
// An access token for a Dropbox app with files.content.write permission.
// The "Generate" button in the app console gives one that lasts four hours.
#define DROPBOX_TOKEN "sl...."
