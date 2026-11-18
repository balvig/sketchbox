#include "portal.h"

#include <WebServer.h>

#include "dropbox.h"
#include "network.h"

namespace portal {

namespace {

// Exists only while the page is served, so that it costs no memory otherwise.
WebServer* server = nullptr;
bool wanted = false;
bool restart = false;

const char kHead[] PROGMEM =
    "<!doctype html><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>Setup</title>"
    "<style>body{font:17px system-ui;max-width:32em;margin:2em auto;padding:0 1em}"
    "input,button{font:inherit;padding:.5em}input{width:100%;box-sizing:border-box;margin:.3em 0 1em}"
    "li{margin:1em 0}</style>";

// The top of every page, with the device's name as its heading.
String head() {
  return String(FPSTR(kHead)) + "<h1>" + net::name() + "</h1>";
}

String wifiForm() {
  String form = F("<h2>Wi-Fi</h2><form method=post action=/wifi>Network name"
                  "<input name=name list=seen autocapitalize=off autocorrect=off required value='");
  form += net::setupMode() ? String() : net::storedName();
  form += F("'><datalist id=seen>");
  form += net::seenNetworks();
  form += F("</datalist>Password<input name=password type=password>"
            "<button>Save and restart</button></form>"
            "<p>2.4 GHz networks only. If the device cannot join, it opens the ");
  form += net::name();
  form += F(" hotspot again.</p>");
  return form;
}

void showPage() {
  String page = head();
  if (net::setupMode()) {
    page += F("<p><b>Not on Wi-Fi yet.</b> Recording works meanwhile; uploading needs a network.</p>");
    page += wifiForm();
    server->send(200, "text/html", page);
    return;
  }
  page += F("<p><b>");
  page += dropbox::status();
  page += F("</b></p>");
  if (!dropbox::configured()) {
    page += F("<p>No Dropbox app key is built into this firmware.</p>");
  } else if (dropbox::linked()) {
    page += F("<p>Finished takes are sent to the app's Dropbox folder.</p>"
              "<form method=post action=/unlink><button>Unlink</button></form>");
  } else {
    page += F("<ol><li><a target=_blank href='");
    page += dropbox::authorizeUrl();
    page += F("'>Open Dropbox and allow access</a>. It shows you a code.</li>"
              "<li><form method=post action=/link>Paste the code here:"
              "<input name=code autocomplete=off required><button>Link</button></form></li></ol>");
  }
  page += F("<p><a href=/wifi>Change Wi-Fi network</a></p>");
  server->send(200, "text/html", page);
}

void backToPage() {
  server->sendHeader("Location", String("http://") + net::address() + "/");
  server->send(303);
}

void openPage() {
  server = new WebServer(80);
  server->on("/", HTTP_GET, showPage);
  server->on("/wifi", HTTP_GET, [] { server->send(200, "text/html", head() + wifiForm()); });
  server->on("/wifi", HTTP_POST, [] {
    net::save(server->arg("name"), server->arg("password"));
    server->send(200, "text/html",
                 head() + F("<p>Saved. The device is restarting and will join that "
                            "network.</p>"));
    restart = true;
  });
  server->on("/link", HTTP_POST, [] {
    dropbox::submitCode(server->arg("code"));
    // The exchange takes a few seconds in the network task: show progress.
    server->send(200, "text/html",
                 head() + F("<meta http-equiv=refresh content='8;url=/'>Linking, one moment..."));
  });
  server->on("/unlink", HTTP_POST, [] {
    dropbox::unlink();
    backToPage();
  });
  // In setup mode every address leads here, so that a phone joining the
  // hotspot opens the page by itself.
  server->onNotFound([] {
    if (net::setupMode()) {
      backToPage();
    } else {
      server->send(404, "text/plain", "Not found");
    }
  });
  server->begin();
  Serial.printf("portal: open at http://%s\n", net::address().c_str());
}

void closePage() {
  server->stop();
  delete server;
  server = nullptr;
  Serial.println("portal: closed");
}

}  // namespace

void show(bool on) { wanted = on; }

bool shown() {
  // Needed for linking; and for a minute after, so that the browser's "linked"
  // page still loads.
  static uint32_t neededAt = 0;
  static bool needed = false;
  if (dropbox::configured() && !dropbox::linked()) {
    needed = true;
    neededAt = millis();
  } else if (needed && millis() - neededAt > 60000) {
    needed = false;
  }
  return wanted || needed || net::setupMode();
}

void handle() {
  net::service();
  bool serve = shown() && !net::address().isEmpty();
  if (serve && !server) openPage();
  if (!serve && server) closePage();
  if (server) server->handleClient();
}

bool restartWanted() { return restart; }

}  // namespace portal
