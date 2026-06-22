// =============================================================================
//  ScannerFSM.h  —  Máquina de estados del diagnóstico
// -----------------------------------------------------------------------------
//  FSM explícita que orquesta el enlace (arranque, sesión, keep-alive, lecturas,
//  borrado, barrido y manejo de fallos). Ver docs/STATE_MACHINE.md. Reconstruido
//  a partir del uso en ScannerFSM.cpp.
// =============================================================================
#pragma once
#include <Arduino.h>
#include <functional>
#include "config.h"
#include "KLineTransport.h"
#include "Kwp2000.h"
#include "PidCatalog.h"
#include "Telemetry.h"

// -----------------------------------------------------------------------------
//  Estados. El orden debe coincidir con STATE_NAMES[] en ScannerFSM.cpp
//  (se indexa con (uint8_t)state).
// -----------------------------------------------------------------------------
enum class ScannerState : uint8_t {
    BOOT = 0,
    IDLE,
    LINK_INIT,
    START_SESSION,
    READ_ECU_INFO,
    CONNECTED,
    LIVE,
    READ_DTC,
    CLEAR_DTC,
    RAW_SWEEP,
    ERROR,
    BUS_FAULT,
    DISCONNECTING
};

// -----------------------------------------------------------------------------
//  Eventos (los postea la capa web o el botón BOOT).
// -----------------------------------------------------------------------------
enum class Event : uint8_t {
    NONE = 0,
    CONNECT,
    DISCONNECT,
    ENTER_LIVE,
    PAUSE_LIVE,
    READ_DTC,
    CLEAR_DTC,
    START_SWEEP,
    RESET
};

// -----------------------------------------------------------------------------
//  Callbacks hacia la capa web.
// -----------------------------------------------------------------------------
using LogCallback   = std::function<void(const String&)>;
//  (lid, payload, len, ok): un renglón del barrido de IDs. payload=nullptr/len=0
//  cuando ok=false (ese Local Identifier no respondió).
using SweepCallback = std::function<void(uint8_t, const uint8_t*, size_t, bool)>;

class ScannerFSM {
public:
    // --- Ciclo de vida ---
    void begin();    // inicializa LED + KWP y entra en IDLE
    void tick();     // avanza la FSM; llamar continuamente desde loop()

    // --- Entrada de eventos ---
    void postEvent(Event e);

    // --- Estado / telemetría (para la capa web) ---
    const char*       stateName() const;
    ScannerState      state() const            { return _state; }
    uint8_t           retryCount() const        { return _initRetry; }
    Telemetry&        telemetry()              { return _t; }
    const Telemetry&  telemetry() const        { return _t; }
    const String&     errorText() const        { return _err; }

    // --- Callbacks ---
    void onLog(LogCallback cb)                 { _logCb = cb; }
    void onSweep(SweepCallback cb)             { _sweepCb = cb; }

    // Rango del barrido de Local Identifiers (por defecto 0x00..0x20).
    void setSweepRange(uint8_t start, uint8_t end) { _sweepLid = start; _sweepEnd = end; }

private:
    // --- Utilidades ---
    void  log(const String& m);
    void  transition(ScannerState s);
    Event takeEvent();
    void  updateLed();

    // --- Manejadores por estado ---
    void doLinkInit();
    void doStartSession();
    void doReadEcuInfo();
    bool keepAliveIfDue();
    void doConnectedIdle();
    void pollNextRecord();
    void doLivePoll();
    void parseDtcResponse(const KwpResponse& r);
    void doReadDtc();
    void doClearDtc();
    void doRawSweep();
    void doError();
    void doDisconnect();

    // --- Composición ---
    KLineTransport _kline;          // capa física (debe construirse antes que _kwp)
    Kwp2000        _kwp{_kline};     // cliente KWP2000 sobre la capa física
    Telemetry      _t;              // modelo de datos en vivo

    // --- Estado de la FSM ---
    ScannerState _state    = ScannerState::BOOT;
    ScannerState _returnTo = ScannerState::CONNECTED;  // a dónde volver tras DTC/sweep
    Event        _pending  = Event::NONE;

    // --- Temporizadores (millis) ---
    uint32_t _tEnter     = 0;       // entrada al estado actual (backoff)
    uint32_t _tKeepAlive = 0;       // último tráfico/keep-alive
    uint32_t _tPoll      = 0;       // último poll de datos en vivo

    // --- Contadores ---
    uint8_t _initRetry = 0;         // reintentos de arranque
    uint8_t _reqFails  = 0;         // fallos seguidos de request
    uint8_t _recIdx    = 0;         // índice round-robin de bloques

    // --- Barrido de IDs ---
    uint8_t _sweepLid = 0x00;       // Local Identifier actual
    uint8_t _sweepEnd = 0x20;       // último Local Identifier a barrer

    // --- Diagnóstico ---
    String _err;                    // último mensaje de error

    // --- Callbacks ---
    LogCallback   _logCb;
    SweepCallback _sweepCb;
};
