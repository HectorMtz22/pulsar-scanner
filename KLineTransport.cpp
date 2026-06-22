// =============================================================================
//  KLineTransport.cpp
// =============================================================================
#include "KLineTransport.h"

#if LOG_KLINE_HEX
  #define KLOG(...)  Serial.printf(__VA_ARGS__)
#else
  #define KLOG(...)
#endif

void KLineTransport::begin() {
    _serial = new HardwareSerial(KLINE_UART_NUM);
    attachUart();
    flushInput();
    KLOG("[KLINE] UART%d listo @ %lu baud (TX=%d RX=%d)\n",
         KLINE_UART_NUM, (unsigned long)KLINE_BAUD, pins::K_TX, pins::K_RX);
}

// -----------------------------------------------------------------------------
//  Gestión del periférico UART vs control manual del pin TX
// -----------------------------------------------------------------------------
void KLineTransport::attachUart() {
    _serial->begin(KLINE_BAUD, SERIAL_8N1, pins::K_RX, pins::K_TX);
    _serial->setTimeout(timing::P2_MAX);
}

void KLineTransport::detachUart() {
    _serial->end();
    pinMode(pins::K_TX, OUTPUT);
}

void KLineTransport::driveTx(bool high) {
    // Idle/recessive del K-Line = ALTO. Con el L9637D, TXD alto => K-Line alto.
    digitalWrite(pins::K_TX, high ? HIGH : LOW);
}

// -----------------------------------------------------------------------------
//  Fast init: bus alto (Tidle) -> 25 ms bajo -> 25 ms alto -> UART listo
// -----------------------------------------------------------------------------
void KLineTransport::fastInitPulse() {
    detachUart();
    driveTx(true);                       // asegurar idle alto
    delay(timing::T_IDLE_BEFORE);
    driveTx(false);                      // TiniL
    delay(timing::T_INIL);
    driveTx(true);                       // TiniH
    delay(timing::T_INIH);
    attachUart();                        // re-toma UART, la siguiente trama va inmediata
    flushInput();
    KLOG("[KLINE] fast init: pulso 25/25 ms emitido\n");
}

// -----------------------------------------------------------------------------
//  5-baud init: dirección a 5 baud, luego 0x55 + KB1 + KB2 a 10400, responder ~KB2
// -----------------------------------------------------------------------------
bool KLineTransport::fiveBaudInit(uint8_t addr, uint8_t& kb1, uint8_t& kb2) {
    detachUart();
    driveTx(true);
    delay(timing::T_IDLE_BEFORE);

    // --- Bit-bang del byte de dirección a 5 baudios (200 ms por bit) ---
    // Start bit (bajo) + 8 bits de datos LSB primero + stop bit (alto).
    driveTx(false);                      // start
    delay(timing::T_5BAUD_BIT);
    for (uint8_t i = 0; i < 8; i++) {
        driveTx((addr >> i) & 0x01);     // LSB primero
        delay(timing::T_5BAUD_BIT);
    }
    driveTx(true);                       // stop
    delay(timing::T_5BAUD_BIT);

    // --- Volver a UART para leer la respuesta de sincronía ---
    attachUart();
    flushInput();

    int sync = readByte(timing::T_W1_MAX);
    if (sync != 0x55) {
        KLOG("[KLINE] 5baud: sync inesperado (0x%02X)\n", sync);
        return false;
    }
    int k1 = readByte(timing::P2_MAX);
    int k2 = readByte(timing::P2_MAX);
    if (k1 < 0 || k2 < 0) {
        KLOG("[KLINE] 5baud: key bytes ausentes\n");
        return false;
    }
    kb1 = (uint8_t)k1;
    kb2 = (uint8_t)k2;

    // Responder con la inversión de KB2 tras W4.
    delay(timing::T_W4);
    writeByte((uint8_t)(~kb2));
    // La ECU a su vez devuelve la inversión de nuestra dirección; la leemos y
    // descartamos para dejar el bus limpio.
    readByte(timing::T_W1_MAX);

    KLOG("[KLINE] 5baud OK: KB1=0x%02X KB2=0x%02X\n", kb1, kb2);
    return true;
}

// -----------------------------------------------------------------------------
//  E/S cruda con manejo de eco
// -----------------------------------------------------------------------------
void KLineTransport::writeByte(uint8_t b) {
    _serial->write(b);
    _serial->flush();                    // espera a que salga físicamente
    // Consumir el eco de este byte (half-duplex): debe llegar igual.
    int echo = readByte(timing::P2_MIN + 20);
    (void)echo;                          // si difiere, la capa superior lo notará por checksum
}

void KLineTransport::write(const uint8_t* buf, size_t len) {
#if LOG_KLINE_HEX
    KLOG("[KLINE] TX:");
    for (size_t i = 0; i < len; i++) KLOG(" %02X", buf[i]);
    KLOG("\n");
#endif
    for (size_t i = 0; i < len; i++) {
        writeByte(buf[i]);
        if (i + 1 < len) delay(timing::P4_INTERBYTE);
    }
}

int KLineTransport::readByte(uint32_t timeout_ms) {
    uint32_t start = millis();
    while (millis() - start < timeout_ms) {
        if (_serial->available()) {
            return _serial->read();
        }
        // ceder un poco de CPU sin bloquear el watchdog
        delayMicroseconds(50);
    }
    return -1;
}

void KLineTransport::flushInput() {
    while (_serial->available()) _serial->read();
}
