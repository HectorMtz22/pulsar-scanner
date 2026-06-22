// =============================================================================
//  KLineTransport.h  —  Capa física K-Line (half-duplex, arranques)
// -----------------------------------------------------------------------------
//  Maneja el UART del K-Line, los arranques (fast init y 5 baudios) y la E/S
//  cruda byte a byte con consumo del eco half-duplex. Reconstruido a partir del
//  uso en KLineTransport.cpp y Kwp2000.cpp.
// =============================================================================
#pragma once
#include <Arduino.h>
#include "config.h"

class KLineTransport {
public:
    // Crea el periférico UART y deja el bus en reposo.
    void begin();

    // --- Arranques del enlace ---
    void fastInitPulse();                                       // pulso 25/25 ms
    bool fiveBaudInit(uint8_t addr, uint8_t& kb1, uint8_t& kb2); // arranque a 5 baud

    // --- E/S cruda (con manejo de eco) ---
    void write(const uint8_t* buf, size_t len);  // envía y consume el eco de cada byte
    void writeByte(uint8_t b);                   // un byte + consume su eco
    int  readByte(uint32_t timeout_ms);          // lee un byte; -1 si timeout
    void flushInput();                           // descarta lo pendiente en RX

private:
    // Conmuta entre el periférico UART y el control manual del pin TX (para los
    // pulsos de arranque, que se hacen bit-banging).
    void attachUart();
    void detachUart();
    void driveTx(bool high);                     // nivel del pin TX (alto = idle)

    HardwareSerial* _serial = nullptr;
};
