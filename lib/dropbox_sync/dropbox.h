// The device's authorisation with Dropbox.
//
// Linking is Dropbox's code flow for apps that cannot keep a secret (PKCE):
// the user opens authorizeUrl() in a browser, approves, and is shown a code;
// that code is exchanged for a refresh token, which is kept in the device's
// memory for good. Access tokens last four hours and are fetched with it as
// needed. Only the app key is built in; there is no app secret on the device.
//
// begin(), linked(), authorizeUrl(), submitCode(), unlink() and status() may
// be called from the main loop. work(), accessToken() and rejected() talk to
// Dropbox and belong to the network task.
#pragma once
#include <Arduino.h>

namespace dropbox {

// Call once from setup(), with the Dropbox app's key (not its secret).
void begin(const char* appKey);

// False when the app key is empty.
bool configured();

// True once a refresh token is stored.
bool linked();

// The page where the user approves the app and gets a code.
String authorizeUrl();

// Hands over the code the user was shown; work() exchanges it.
void submitCode(const String& code);

// Forgets the authorisation.
void unlink();

// A short line on how linking stands, for the web page.
const char* status();

// Network task: exchanges a submitted code, if there is one.
void work();

// Network task: gives a valid access token, fetching a new one if needed.
bool accessToken(String& token);

// Network task: Dropbox refused the access token; get a new one next time.
void rejected();

}  // namespace dropbox
