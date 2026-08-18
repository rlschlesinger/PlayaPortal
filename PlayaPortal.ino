/*
 * PlayaPortal — an ESP32 captive-portal prank AP.
 *
 * Broadcasts an open WiFi network. Any client that joins gets every DNS
 * lookup answered with the ESP32's own IP, and every HTTP request either
 * redirected or answered with one page: a fake "enter your email to connect"
 * portal whose email field runs away from the cursor / finger. After a random
 * 5-15 dodges it drops the bit and tells them to put the phone down.
 *
 * The page lives in portal.html. It is served gzipped from portal_gz.h, which
 * build_portal.py generates — run that after every edit to portal.html:
 *
 *     python3 build_portal.py
 *
 * Board: any ESP32 (esp32dev / DevKitC / etc), Arduino core for ESP32 v2 or v3.
 * Libraries: all bundled with the core (WiFi, DNSServer, WebServer).
 */

#include <WiFi.h>
#include <DNSServer.h>
#include <WebServer.h>

#include "portal_gz.h"

// ---------------------------------------------------------------- config ---
static const char *AP_SSID = "Burning Man WiFi";
static const char *AP_PASS = nullptr;   // nullptr = open network
static const uint8_t AP_CHANNEL = 6;
static const uint8_t AP_MAX_CLIENTS = 8;

static const IPAddress AP_IP(192, 168, 4, 1);
static const IPAddress AP_GW(192, 168, 4, 1);
static const IPAddress AP_MASK(255, 255, 255, 0);

static const byte DNS_PORT = 53;

DNSServer dnsServer;
WebServer server(80);

static uint32_t reqCount = 0;

// --------------------------------------------------------------- handlers ---

static String portalUrl() {
  return String("http://") + AP_IP.toString() + "/";
}

static void noCache() {
  server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
  server.sendHeader("Pragma", "no-cache");
  server.sendHeader("Expires", "0");
}

// One line per request on the serial console — the only window we have into
// what a phone actually asks for once it has joined.
static void logReq(const char *outcome) {
  Serial.printf("[%lu] %s%s -> %s  (%u sta)\n",
                (unsigned long)++reqCount,
                server.hostHeader().c_str(),
                server.uri().c_str(),
                outcome,
                WiFi.softAPgetStationNum());
}

// Serve the page, gzipped. Uncompressed this is ~27KB, which is enough TCP
// segments out of a softAP that a captive-portal mini browser can bail out
// partway through — leaving a page that renders (the CSS is in <head>) but
// whose <script> never landed, so nothing responds to taps.
void handlePortal() {
  logReq("200 gzip");
  noCache();
  server.sendHeader("Content-Encoding", "gzip");
  server.sendHeader("Connection", "close");
  server.send_P(200, "text/html", (PGM_P)PORTAL_GZ, PORTAL_GZ_LEN);
}

// Is this request already addressed to us by IP?
static bool hostIsUs() {
  String h = server.hostHeader();
  String me = AP_IP.toString();
  return h == me || h.startsWith(me + ":");
}

// Anything else — a typed URL, a background request, a stray link. If it was
// aimed at some other host, bounce the browser to the portal so the address
// bar actually lands on it. Requests already aimed at us get the page.
void handleCatchAll() {
  if (!hostIsUs()) {
    logReq("302 -> portal");
    noCache();
    server.sendHeader("Location", portalUrl(), true);
    server.sendHeader("Connection", "close");
    server.send(302, "text/plain", "");
    return;
  }
  handlePortal();
}

void setup() {
  Serial.begin(115200);
  delay(200);

  WiFi.persistent(false);
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(AP_IP, AP_GW, AP_MASK);
  WiFi.softAP(AP_SSID, AP_PASS, AP_CHANNEL, /*hidden=*/0, AP_MAX_CLIENTS);
  delay(500);

  Serial.printf("\nAP  : %s\nIP  : %s\nPAGE: %u bytes gzipped\n",
                AP_SSID, WiFi.softAPIP().toString().c_str(),
                (unsigned)PORTAL_GZ_LEN);

  // Wildcard DNS: answer every lookup with our own address.
  dnsServer.setErrorReplyCode(DNSReplyCode::NoError);
  dnsServer.setTTL(0);
  dnsServer.start(DNS_PORT, "*", AP_IP);

  // OS captive-portal probes get the page directly with a 200 — serving real
  // content (not a redirect) is what most reliably pops iOS's Captive Network
  // Assistant and Android's "Sign in to network".
  server.on("/generate_204", handlePortal);            // Android
  server.on("/gen_204", handlePortal);                 // Android
  server.on("/hotspot-detect.html", handlePortal);     // iOS / macOS
  server.on("/library/test/success.html", handlePortal);
  server.on("/connecttest.txt", handlePortal);         // Windows
  server.on("/ncsi.txt", handlePortal);                // Windows
  server.on("/fwlink", handlePortal);                  // Windows
  server.on("/canonical.html", handlePortal);          // Firefox / Ubuntu
  server.on("/success.txt", handlePortal);             // Firefox
  server.on("/", handlePortal);

  // Everything else: redirect to the portal URL.
  server.onNotFound(handleCatchAll);

  server.begin();
  Serial.println("HTTP: portal on /, 302 redirect for everything else");
  Serial.println("---- request log ----");
}

void loop() {
  dnsServer.processNextRequest();
  server.handleClient();
  delay(1);
}
