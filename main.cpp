// =============================================================================
//  main.cpp  —  Punto de entrada: conecta las capas
// -----------------------------------------------------------------------------
//  - Levanta WiFi (AP o STA según config.h) + mDNS.
//  - Arranca la máquina de estados del scanner (ScannerFSM), que ya posee la
//    capa física (KLineTransport), el cliente KWP2000 y la telemetría.
//  - Maneja el botón BOOT para control físico sin teléfono (ver README §Control
//    físico y docs/STATE_MACHINE.md).
//
//  PENDIENTE (capa web): cuando exista WebInterface, instánciala aquí, engancha
//  scanner.onLog()/onSweep() para empujar al dashboard por WebSocket y llama a
//  su loop() dentro de loop(). Los puntos de enganche están marcados con TODO.
// =============================================================================
#include <Arduino.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include "config.h"
#include "ScannerFSM.h"
#include "WebInterface.h"

static ScannerFSM   scanner;
static WebInterface web;

// -----------------------------------------------------------------------------
//  WiFi
// -----------------------------------------------------------------------------
static void setupWifi() {
    if (WIFI_AP_MODE) {
        WiFi.mode(WIFI_AP);
        WiFi.softAP(WIFI_AP_SSID, WIFI_AP_PASS);
        Serial.printf("[WIFI] AP \"%s\"  ->  http://%s\n",
                      WIFI_AP_SSID, WiFi.softAPIP().toString().c_str());
    } else {
        WiFi.mode(WIFI_STA);
        WiFi.begin(WIFI_STA_SSID, WIFI_STA_PASS);
        Serial.printf("[WIFI] conectando a \"%s\"", WIFI_STA_SSID);
        uint32_t t0 = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
            delay(250);
            Serial.print('.');
        }
        Serial.println();
        if (WiFi.status() == WL_CONNECTED)
            Serial.printf("[WIFI] STA ok  ->  http://%s\n", WiFi.localIP().toString().c_str());
        else
            Serial.println("[WIFI] STA sin conexión (el scanner sigue igual)");
    }

    if (MDNS.begin(MDNS_HOST))
        Serial.printf("[WIFI] mDNS: http://%s.local\n", MDNS_HOST);
}

// -----------------------------------------------------------------------------
//  Botón BOOT — control físico
// -----------------------------------------------------------------------------
//  Pulsación corta: depende del estado (conectar → ver datos → pausar).
//  Pulsación larga (≥ BOOT_LONG_MS): desconectar; en BUS_FAULT, reiniciar el bus.
// -----------------------------------------------------------------------------
static constexpr uint32_t BOOT_LONG_MS = 800;

static void handleButton() {
    static bool     prevPressed = false;
    static uint32_t downAt      = 0;
    static bool     longFired   = false;

    bool     pressed = (digitalRead(pins::BOOT) == LOW);   // activo en bajo
    uint32_t now     = millis();

    if (pressed && !prevPressed) {                         // flanco de bajada
        downAt    = now;
        longFired = false;
    }

    if (pressed && !longFired && (now - downAt) >= BOOT_LONG_MS) {
        longFired = true;                                  // pulsación larga
        if (scanner.state() == ScannerState::BUS_FAULT) scanner.postEvent(Event::RESET);
        else                                             scanner.postEvent(Event::DISCONNECT);
    }

    if (!pressed && prevPressed && !longFired) {           // flanco de subida = corta
        switch (scanner.state()) {
            case ScannerState::IDLE:      scanner.postEvent(Event::CONNECT);    break;
            case ScannerState::CONNECTED: scanner.postEvent(Event::ENTER_LIVE); break;
            case ScannerState::LIVE:      scanner.postEvent(Event::PAUSE_LIVE); break;
            case ScannerState::BUS_FAULT: scanner.postEvent(Event::RESET);      break;
            default: break;                                // en transición: ignorar
        }
    }

    prevPressed = pressed;
}

// -----------------------------------------------------------------------------
//  setup / loop
// -----------------------------------------------------------------------------
void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("\n[BOOT] Pulsar Scanner");
    Serial.printf("[BOOT] perfil: %s\n", catalog::bike().name);

    pinMode(pins::BOOT, INPUT_PULLUP);

    setupWifi();

    // Arranca el servidor + WebSocket y engancha los callbacks de log/barrido de
    // la FSM (WebInterface los empuja al dashboard).
    web.begin(scanner);

    scanner.begin();
}

void loop() {
    scanner.tick();      // avanza la máquina de estados (no bloqueante entre ticks)
    handleButton();
    web.loop();          // limpieza de clientes + push de telemetría/estado/DTCs
    delay(1);            // cede CPU al watchdog / stack WiFi
}
