// =============================================================================
//  WebInterface.h  —  Servidor web + WebSocket del dashboard
// -----------------------------------------------------------------------------
//  Sirve el dashboard embebido (gzip) y expone un WebSocket en /ws que habla el
//  mismo protocolo JSON que data/index.html:
//
//    cliente → ESP32 (texto):  connect | live | pause | readdtc | cleardtc |
//                              sweep | disconnect | reset
//    ESP32 → cliente (JSON) :  {type:"telem"|"state"|"dtcs"|"log"|"sweep", ...}
//
//  Los comandos se traducen a eventos de la FSM; la telemetría/estado/DTCs se
//  empujan a los clientes desde loop().
// =============================================================================
#pragma once
#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include "config.h"
#include "ScannerFSM.h"

class WebInterface {
public:
    // Arranca el servidor + WebSocket y engancha los callbacks de la FSM.
    void begin(ScannerFSM& fsm);

    // Llamar desde loop(): limpieza de clientes + push periódico/por-cambio.
    void loop();

private:
    void onWsEvent(AsyncWebSocket* server, AsyncWebSocketClient* client,
                   AwsEventType type, void* arg, uint8_t* data, size_t len);
    void handleCommand(const String& cmd);

    void pushState();
    void pushTelem();
    void pushDtcs();
    void pushLog(const String& msg);
    void pushSweep(uint8_t lid, const uint8_t* data, size_t len, bool ok);

    ScannerFSM*    _fsm = nullptr;
    AsyncWebServer _server{80};
    AsyncWebSocket _ws{"/ws"};

    // Detección de cambios para no inundar el WebSocket.
    bool        _pushSnapshot = false;     // enviar snapshot completo a un cliente nuevo
    uint32_t    _tTelem       = 0;         // último push de telemetría
    const char* _lastState    = nullptr;   // último stateName() (puntero estable)
    uint8_t     _lastRetries  = 0;
    uint32_t    _lastDtcSig   = 0;         // firma de la lista de DTCs
};
