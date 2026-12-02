
// ============================================================
// E-IDS ESP32-C3 GATEWAY
// Board: WT32-ETH01-EVO
// MCU: ESP32-C3
// Ethernet: DM9051 SPI
//
// STM32 USART2 PA2 (TX) -> ESP32-C3 GPIO5 (RX)
// Ethernet -> DM9051 SPI
// Go backend -> HTTP POST
//
// ESP32 Arduino Core: 3.3.x
// ============================================================

#include <Arduino.h>
#include <SPI.h>
#include <ETH.h>
#include <WiFi.h>
#include <string.h>

#include "src/backend_client.h"
#include "src/hmac.h"
#include "src/uart_link.h"
#include "secrets.h"

// ============================================================
// ETHERNET CONFIGURATION - WT32-ETH01-EVO
// ============================================================

#define ETH_PHY_TYPE       ETH_PHY_DM9051
#define ETH_PHY_ADDR       1

#define ETH_CS_PIN         9
#define ETH_INT_PIN        8
#define ETH_RST_PIN        6

#define ETH_SCLK_PIN       7
#define ETH_MISO_PIN       3
#define ETH_MOSI_PIN       10

#define ETH_SPI_CLOCK      8

// ============================================================
// UART CONFIGURATION
// ============================================================

// STM32 PA2 TX -> ESP32-C3 GPIO5 RX
#define STM32_RX_PIN       5

// ============================================================
// E-IDS COUNTERS
// ============================================================

static UartLineBuffer lineBuf;

static uint32_t acceptedCount = 0;
static uint32_t rejectedCount = 0;
static uint32_t spoofedCount = 0;

static uint32_t lastHeartbeatMs = 0;

static bool ethernetInitialized = false;

// ============================================================
// ETHERNET EVENT HANDLER
// ============================================================

static void onNetworkEvent(
    WiFiEvent_t event,
    WiFiEventInfo_t info
) {
    switch (event) {

        case ARDUINO_EVENT_ETH_START:
            Serial.println("[ETH] Ethernet started");
            ETH.setHostname("eids-gateway");
            break;

        case ARDUINO_EVENT_ETH_CONNECTED:
            Serial.println("[ETH] Physical link connected");
            break;

        case ARDUINO_EVENT_ETH_GOT_IP:
            Serial.println();
            Serial.println("========== ETHERNET READY ==========");
            Serial.printf(
                "IP:      %s\n",
                ETH.localIP().toString().c_str()
            );
            Serial.printf(
                "Gateway: %s\n",
                ETH.gatewayIP().toString().c_str()
            );
            Serial.printf(
                "Subnet:  %s\n",
                ETH.subnetMask().toString().c_str()
            );
            Serial.printf(
                "MAC:     %s\n",
                ETH.macAddress().c_str()
            );
            Serial.println("====================================");
            break;

        case ARDUINO_EVENT_ETH_DISCONNECTED:
            Serial.println("[ETH] Ethernet link disconnected");
            break;

        case ARDUINO_EVENT_ETH_STOP:
            Serial.println("[ETH] Ethernet stopped");
            break;

        default:
            break;
    }
}

// ============================================================
// ETHERNET INITIALIZATION
// ============================================================

static void startEthernet() {

    Serial.println();
    Serial.println("================================");
    Serial.println(" E-IDS Ethernet initialization");
    Serial.println(" Board: WT32-ETH01-EVO");
    Serial.println(" Controller: DM9051");
    Serial.println("================================");

    WiFi.onEvent(onNetworkEvent);

    Serial.println("[ETH] Starting SPI Ethernet...");

    const bool ok = ETH.begin(
        ETH_PHY_TYPE,
        ETH_PHY_ADDR,
        ETH_CS_PIN,
        ETH_INT_PIN,
        ETH_RST_PIN,
        SPI2_HOST,
        ETH_SCLK_PIN,
        ETH_MISO_PIN,
        ETH_MOSI_PIN,
        ETH_SPI_CLOCK
    );

    if (!ok) {
        Serial.println("[ETH] ERROR: ETH.begin() failed!");
        ethernetInitialized = false;
        return;
    }

    ethernetInitialized = true;

    Serial.println("[ETH] ETH.begin() OK");
    Serial.println("[ETH] Waiting for physical link and DHCP...");

    const uint32_t startTime = millis();

    while (millis() - startTime < 20000) {

        if (ETH.linkUp() && ETH.localIP() != IPAddress(0, 0, 0, 0)) {
            Serial.println("[ETH] DHCP successful!");
            break;
        }

        delay(250);
    }

    if (!ETH.linkUp()) {
        Serial.println("[ETH] WARNING: Link DOWN");
    }

    if (ETH.localIP() == IPAddress(0, 0, 0, 0)) {
        Serial.println("[ETH] WARNING: No IP address received");
    }

    Serial.printf(
        "[ETH] Link: %s\n",
        ETH.linkUp() ? "UP" : "DOWN"
    );

    Serial.printf(
        "[ETH] IP: %s\n",
        ETH.localIP().toString().c_str()
    );

    Serial.printf(
        "[ETH] MAC: %s\n",
        ETH.macAddress().c_str()
    );

    // Korak 0 (dijagnostika): da li mreža 10.10.23.x uopšte ima DNS i izlaz
    // na internet — bez toga nijedan tunel ne može da radi.
    if (ETH.localIP() != IPAddress(0, 0, 0, 0)) {
        Serial.printf("[DNS] server: %s\n", ETH.dnsIP().toString().c_str());
        IPAddress resolved;
        const int ok = WiFi.hostByName("example.com", resolved);
        Serial.printf("[DNS] hostByName(example.com) -> %s\n",
                      ok ? resolved.toString().c_str()
                         : "FAIL (ne razrešava → tunel neće moći da radi)");
    }
}

// ============================================================
// NETWORK STATUS
// ============================================================

static bool networkReady() {

    if (!ethernetInitialized) {
        return false;
    }

    if (!ETH.linkUp()) {
        return false;
    }

    if (ETH.localIP() == IPAddress(0, 0, 0, 0)) {
        return false;
    }

    return true;
}

// ============================================================
// UART EVENT PROCESSING
// ============================================================

static void handleLine(const char *line) {

    const uint32_t now = millis();

    ParsedEvent ev;

    // --------------------------------------------------------
    // 0. PARSING
    // --------------------------------------------------------

    if (!uart_parse_event(line, ev)) {

        ParsedEvent empty;
        memset(&empty, 0, sizeof(empty));

        Serial.println("[UART] Malformed message");

        if (networkReady()) {
            backend_post_event(
                empty,
                line,
                EventStatus::Reject,
                "malformed",
                false,
                now
            );
        }

        return;
    }

    // --------------------------------------------------------
    // 1. HMAC AUTHENTICATION
    // --------------------------------------------------------

    char signedPart[UART_LINE_MAX + 1];
    char mac[9];

    const bool hasMac =
        uart_signed_part(
            line,
            signedPart,
            sizeof(signedPart),
            mac
        ) > 0;

    if (!hasMac || !eidsVerifyMac(HMAC_KEY, signedPart, mac)) {

        spoofedCount++;

        Serial.printf(
            "[SPOOFED #%lu] %s\n",
            (unsigned long)spoofedCount,
            line
        );

        if (networkReady()) {
            backend_post_event(
                ev,
                line,
                EventStatus::Reject,
                "auth",
                false,
                now
            );
        }

        return;
    }

    // --------------------------------------------------------
    // 2. SEQUENCE / REPLAY PROTECTION
    // --------------------------------------------------------

    if (!uart_seq_check_accept(ev)) {

        rejectedCount++;

        Serial.printf(
            "[REPLAY #%lu] %s\n",
            (unsigned long)rejectedCount,
            line
        );

        if (networkReady()) {
            backend_post_event(
                ev,
                line,
                EventStatus::Reject,
                "replay",
                true,
                now
            );
        }

        return;
    }

    // --------------------------------------------------------
    // 3. STM32 DECISION
    // --------------------------------------------------------

    if (strcmp(ev.evt, "ACCEPT") == 0) {

        acceptedCount++;

        Serial.printf(
            "[ACCEPT #%lu] %s\n",
            (unsigned long)acceptedCount,
            line
        );

        if (networkReady()) {
            backend_post_event(
                ev,
                line,
                EventStatus::Accept,
                nullptr,
                true,
                now
            );
        }

    } else {

        rejectedCount++;

        const char *reason =
            uart_reason_lower(
                ev.hasReason ? ev.reason : "MALFORMED"
            );

        if (reason == nullptr) {
            reason = "malformed";
        }

        Serial.printf(
            "[REJECT #%lu] reason=%s\n",
            (unsigned long)rejectedCount,
            reason
        );

        if (networkReady()) {
            backend_post_event(
                ev,
                line,
                EventStatus::Reject,
                reason,
                true,
                now
            );
        }
    }
}

// ============================================================
// SETUP
// ============================================================

void setup() {

    // Debug serial / FTDI
    Serial.begin(DEBUG_BAUD);

    delay(1000);

    Serial.println();
    Serial.println("================================");
    Serial.println("       E-IDS ESP32 GATEWAY");
    Serial.println("       WT32-ETH01-EVO");
    Serial.println("================================");

    Serial.printf(
        "Chip: %s\n",
        ESP.getChipModel()
    );

    Serial.printf(
        "Free heap: %lu\n",
        (unsigned long)ESP.getFreeHeap()
    );

    // STM32 UART
    Serial.println("[UART] Initializing Serial1...");

    Serial1.begin(
        LINK_BAUD,
        SERIAL_8N1,
        STM32_RX_PIN,
        -1
    );

    Serial.printf(
        "[UART] RX GPIO: %d\n",
        STM32_RX_PIN
    );

    Serial.printf(
        "[UART] Baud: %d\n",
        LINK_BAUD
    );

    // Ethernet
    startEthernet();

    Serial.println();
    Serial.println("[SYSTEM] E-IDS gateway ready");
    Serial.println("[SYSTEM] Waiting for STM32 messages...");
}

// ============================================================
// MAIN LOOP
// ============================================================

void loop() {

    // --------------------------------------------------------
    // UART RECEIVE
    // --------------------------------------------------------

    while (Serial1.available() > 0) {

        const char c = (char)Serial1.read();

        if (lineBuf.push(c)) {
            handleLine(lineBuf.line());
        }
    }

    // --------------------------------------------------------
    // HEARTBEAT
    // --------------------------------------------------------

    const uint32_t now = millis();

    if (now - lastHeartbeatMs >= HEARTBEAT_PERIOD_MS) {

        lastHeartbeatMs = now;

        if (networkReady()) {

            const String ip = ETH.localIP().toString();

            backend_post_heartbeat(
                now / 1000,
                ip.c_str(),
                ESP.getFreeHeap()
            );

            Serial.printf(
                "[HEARTBEAT] IP=%s heap=%lu\n",
                ip.c_str(),
                (unsigned long)ESP.getFreeHeap()
            );

        } else {

            Serial.println(
                "[HEARTBEAT] Ethernet unavailable - waiting for network"
            );
        }

        Serial.printf(
            "[STATS] accepted=%lu rejected=%lu spoofed=%lu heap=%lu\n",
            (unsigned long)acceptedCount,
            (unsigned long)rejectedCount,
            (unsigned long)spoofedCount,
            (unsigned long)ESP.getFreeHeap()
        );
    }
}
