#include "portal.h"

#include <WebServer.h>

#include "dropbox.h"
#include "network.h"

namespace portal {

namespace {

// Exists only while the page is served, so that it costs no memory otherwise.
WebServer* server = nullptr;
bool wanted = false;
bool saved = false;  // new Wi-Fi details, a moment ago
uint32_t savedAt = 0;

// Plain on purpose: the system's own font and its light or dark colours.
// Nothing is fetched from elsewhere: on the hotspot there is no internet.
const char kHead[] PROGMEM =
    "<!doctype html><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>Setup</title>"
    "<style>"
    ":root{color-scheme:light dark}"
    "body{margin:0;font:17px/1.5 system-ui,-apple-system,'Segoe UI',Roboto,sans-serif}"
    "main{max-width:24em;margin:0 auto;padding:2em 1.2em}"
    ".tag{display:block;font-size:.85em;opacity:.6}"
    "h1{font-size:1.6em;line-height:1.2;margin:.1em 0 1em}"
    "label{display:block;font-size:.9em;font-weight:600;margin-top:1.2em}"
    "input{width:100%;box-sizing:border-box;font:inherit;border:1px solid #8886;border-radius:8px;"
    "padding:.6em .7em;margin-top:.3em}"
    "button,.btn{display:block;width:100%;box-sizing:border-box;font:inherit;font-weight:600;"
    "text-align:center;text-decoration:none;color:#fff;background:#2563eb;border:0;border-radius:8px;"
    "padding:.7em;margin-top:1.2em;cursor:pointer}"
    ".step{border-top:1px solid #8884;padding:1.2em 0 1.6em}.n{font-weight:700;margin-right:.3em}"
    ".note{font-size:.85em;opacity:.7;margin-top:2em}p{margin:.6em 0}"
    "</style><main>";

// The top of every page: the device's name, small, over what the page is for.
String head(const char* title) {
  return String(FPSTR(kHead)) + "<span class=tag>" + net::name() + "</span><h1>" + title + "</h1>";
}

String wifiForm() {
  String form = F("<form method=post action=/wifi><label for=n>Network name</label>"
                  "<input id=n name=name list=seen autocapitalize=off autocorrect=off required value='");
  form += net::setupMode() ? String() : net::escaped(net::storedName());
  form += F("'><datalist id=seen>");
  form += net::seenNetworks();
  form += F("</datalist><label for=p>Password</label><input id=p name=password type=password>"
            "<button>Save</button></form>"
            "<p class=note>2.4 GHz networks only. If the device cannot join, it opens its own hotspot, ");
  form += net::name();
  form += F(", again.</p>");
  return form;
}

// The front page is about Dropbox (on the setup hotspot, about Wi-Fi, which
// comes first); the network otherwise has a page of its own, /wifi.
void showPage() {
  String page;
  if (net::setupMode()) {
    page = head("Connect to Wi-Fi");
    page += F("<p>Recording works without a network. Sending audio to Dropbox requires one.</p>");
    page += wifiForm();
  } else if (!dropbox::configured()) {
    page = head("Dropbox");
    page += F("<p>No Dropbox app key is built into this firmware.</p>");
  } else if (!dropbox::linked()) {
    page = head("Link Dropbox");
    page += F("<p>");
    page += dropbox::status();
    page += F("</p><div class=step><span class=n>1</span> Allow access. Dropbox then shows you a code."
              "<a class=btn target=_blank href='");
    page += dropbox::authorizeUrl();
    page += F("'>Open Dropbox</a></div>"
              "<div class=step><span class=n>2</span> Paste the code here."
              "<form method=post action=/link><input name=code aria-label=Code autocomplete=off required>"
              "<button>Link</button></form></div>");
  } else {
    page = head("Linked to Dropbox");
    page += F("<p>Finished takes are sent to the app's Dropbox folder.</p>"
              "<form method=post action=/unlink><button>Unlink</button></form>"
              "<p class=note>Unlinking stops the sending. Takes stay on the card until the device is "
              "linked again.</p>");
  }
  server->send(200, "text/html", page);
}

void backToPage() {
  server->sendHeader("Location", String("http://") + net::address() + "/");
  server->send(303);
}

void openPage() {
  server = new WebServer(80);
  server->on("/", HTTP_GET, showPage);
  server->on("/wifi", HTTP_GET, [] { server->send(200, "text/html", head("Change Wi-Fi") + wifiForm()); });
  server->on("/wifi", HTTP_POST, [] {
    server->send(200, "text/html",
                 head("Saved") + F("<p>The device is joining that network now. "
                                   "You can close this page.</p>"));
    net::save(server->arg("name"), server->arg("password"));
    savedAt = millis();
    saved = true;
  });
  server->on("/link", HTTP_POST, [] {
    dropbox::submitCode(server->arg("code"));
    // The exchange takes a few seconds in the network task: show progress.
    server->send(200, "text/html",
                 head("Linking") + F("<meta http-equiv=refresh content='8;url=/'><p>One moment...</p>"));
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
  // New Wi-Fi details were saved: the page has done its job. (A moment
  // later, so that its reply goes out first.)
  if (saved && millis() - savedAt > 400) {
    saved = false;
    wanted = false;
  }
  bool serve = shown() && !net::address().isEmpty();
  if (serve && !server) openPage();
  if (!serve && server) closePage();
  if (server) server->handleClient();
}

}  // namespace portal
