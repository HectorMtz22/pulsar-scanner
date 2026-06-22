// =============================================================================
//  config.h  —  Pines, timings y ajustes del Pulsar Scanner   ← AJUSTES
// -----------------------------------------------------------------------------
//  Todo lo dependiente del hardware/instalación vive aquí. El resto del firmware
//  es genérico de KWP2000. Reconstruido a partir de los símbolos que usan los
//  .cpp (no había copia original en el repositorio).
// =============================================================================
#pragma once
#include <Arduino.h>

// -----------------------------------------------------------------------------
//  UART del K-Line
// -----------------------------------------------------------------------------
//  El firmware deja UART0 libre para depuración por USB y usa UART2 (GPIO16/17)
//  para el K-Line. Ver docs/HARDWARE.md.
constexpr int           KLINE_UART_NUM = 2;        // UART2 del ESP32
constexpr unsigned long KLINE_BAUD     = 10400;    // ISO 14230: 10400 baud, 8N1

// -----------------------------------------------------------------------------
//  Logging
// -----------------------------------------------------------------------------
//  1 = volcar TX/RX en hex y trazas del enlace por Serial (115200). 0 = callado.
#define LOG_KLINE_HEX 1

// -----------------------------------------------------------------------------
//  Ritmo del polling de datos en vivo (ms entre bloques del round-robin)
// -----------------------------------------------------------------------------
//  Usado sin namespace por ScannerFSM (doLivePoll compara contra LIVE_POLL_PERIOD/2).
constexpr uint32_t LIVE_POLL_PERIOD = 100;

// -----------------------------------------------------------------------------
//  Asignación de pines (ESP32 WROOM-32)
// -----------------------------------------------------------------------------
namespace pins {
    constexpr int K_RX     = 16;   // GPIO16 (RX2) <- RX del L9637D
    constexpr int K_TX     = 17;   // GPIO17 (TX2) -> TX del L9637D
    constexpr int LED_STAT = 2;    // LED on-board: refleja el estado de la FSM
    constexpr int BOOT     = 0;    // botón BOOT: control físico (conectar/ver/desconectar)
}

// -----------------------------------------------------------------------------
//  Temporización KWP2000 / ISO 14230  (todo en milisegundos)
// -----------------------------------------------------------------------------
namespace timing {
    // --- Arranque (fast init) ---
    constexpr uint32_t T_IDLE_BEFORE = 300;   // Tidle: bus en alto antes del pulso
    constexpr uint32_t T_INIL        = 25;    // TiniL: 25 ms en bajo
    constexpr uint32_t T_INIH        = 25;    // TiniH: 25 ms en alto

    // --- Arranque (5 baudios) ---
    constexpr uint32_t T_5BAUD_BIT   = 200;   // 5 baud => 200 ms por bit
    constexpr uint32_t T_W1_MAX      = 300;   // W1: espera del patrón de sincronía/0x55
    constexpr uint32_t T_W4          = 50;    // W4: antes de devolver la inversión de KB2

    // --- Inter-byte / request-response ---
    constexpr uint32_t P1_INTERBYTE  = 20;    // P1: separación entre bytes de la ECU
    constexpr uint32_t P2_MIN        = 25;    // P2: mínimo antes de esperar respuesta
    constexpr uint32_t P2_MAX        = 100;   // P2max: tope de espera de la respuesta
    constexpr uint32_t P3_MIN        = 55;    // P3: separación entre intercambios
    constexpr uint32_t P4_INTERBYTE  = 2;     // P4: separación entre bytes que enviamos

    // --- Sesión / robustez ---
    constexpr uint32_t KEEP_ALIVE    = 2000;  // TesterPresent cada 2 s
    constexpr uint8_t  MAX_INIT_RETRY = 3;    // reintentos de arranque -> BUS_FAULT
    constexpr uint8_t  MAX_REQ_RETRY  = 2;    // reintentos por request (timeout/checksum)
    constexpr uint32_t RETRY_BACKOFF  = 600;  // espera entre reintentos de arranque
}

// -----------------------------------------------------------------------------
//  WiFi / dashboard  (lo consume la capa web — WebInterface)
// -----------------------------------------------------------------------------
//  true  = el ESP32 levanta su propio Access Point.
//  false = se conecta a tu red (rellena WIFI_STA_*).
//  Nota: NO usar el nombre WIFI_MODE_AP — choca con el enum wifi_mode_t del core
//  ESP32 (esp_wifi_types.h) y rompe la compilación al incluir <WiFi.h>.
#define WIFI_AP_MODE true

constexpr char WIFI_AP_SSID[] = "PulsarScanner";
constexpr char WIFI_AP_PASS[] = "pulsar160";      // cámbiala
constexpr char WIFI_STA_SSID[] = "";              // tu red (modo STA)
constexpr char WIFI_STA_PASS[] = "";
constexpr char MDNS_HOST[]     = "pulsar";        // http://pulsar.local
