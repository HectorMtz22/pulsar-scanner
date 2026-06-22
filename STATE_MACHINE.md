# Máquina de estados — Pulsar Scanner

El diagnóstico se maneja con una **FSM explícita** (`src/ScannerFSM.{h,cpp}`).
Cada estado es determinista, el estado actual se publica en vivo al dashboard y
todas las transiciones quedan registradas en el log del enlace.

---

## 1. Diagrama

```
   ┌──────┐  begin()
   │ BOOT │────────────► IDLE ◄──────────────────────────────────┐
   └──────┘               │ CONNECT                               │
                          ▼                                       │
                     LINK_INIT ───fail───► ERROR ──┐              │
                          │ ok                 │   │ backoff      │ DISCONNECT
                          ▼                     │   │ + retry      │ (StopComm)
                    START_SESSION               │   ▼              │
                          │ ok                  │ (reintenta       │
                          ▼                     │  LINK_INIT)      │
                    READ_ECU_INFO               │                  │
                          │ ok      exhausted   ▼                  │
                          ▼        ┌────► BUS_FAULT ◄──┐           │
      ┌───────────────► CONNECTED  │        │ RESET    │           │
      │                  │ │ │ │    │        ▼          │           │
      │  ENTER_LIVE      │ │ │ └────┘      IDLE         │           │
      │                  │ │ └─READ_DTC──► READ_DTC ────┤ return    │
      │                  │ │                            │           │
      │                  │ └───CLEAR_DTC─► CLEAR_DTC ───┤ return    │
      │                  │                              │           │
      │  START_SWEEP     ▼                              │           │
      └───────────────► LIVE ──PAUSE_LIVE───────────────┘           │
                          │  │                                      │
                          │  └────(READ_DTC / CLEAR_DTC / SWEEP)────┤ return
                          │                                         │
                          └─────────────────────────────────────────┘

   RAW_SWEEP: lanzable desde CONNECTED o LIVE; al terminar vuelve al origen.
   DISCONNECTING: corre StopCommunication y cae a IDLE.
```

---

## 2. Estados

| Estado          | Propósito                                                            |
|-----------------|----------------------------------------------------------------------|
| `BOOT`          | Arranque del firmware; pasa de inmediato a IDLE.                     |
| `IDLE`          | Sin sesión. WiFi/dashboard arriba, esperando orden de conectar.     |
| `LINK_INIT`     | Arranca el enlace K-Line (fast init o 5 baud) + StartCommunication.  |
| `START_SESSION` | Abre la sesión de diagnóstico (StartDiagnosticSession 0x10).         |
| `READ_ECU_INFO` | Lee la identificación de la ECU una vez (0x1A).                      |
| `CONNECTED`     | Sesión viva en reposo; solo mantiene keep-alive.                    |
| `LIVE`          | Polling round-robin de los bloques de datos en vivo.                |
| `READ_DTC`      | Lee y parsea los códigos de falla (0x18).                           |
| `CLEAR_DTC`     | Borra los códigos (0x14) y relee para confirmar.                    |
| `RAW_SWEEP`     | Barre Local Identifiers y entrega hex crudo (calibración).          |
| `ERROR`         | Fallo recuperable; espera backoff y reintenta el arranque.          |
| `BUS_FAULT`     | Fallo duro tras agotar reintentos; requiere RESET manual.           |
| `DISCONNECTING` | Cierra la sesión (StopCommunication) y vuelve a IDLE.               |

---

## 3. Eventos

| Evento        | Origen                          | Significado                         |
|---------------|---------------------------------|-------------------------------------|
| `CONNECT`     | botón "Conectar" / BOOT corto   | iniciar enlace                      |
| `DISCONNECT`  | botón "Desconectar" / BOOT largo| cerrar sesión                       |
| `ENTER_LIVE`  | botón "Datos en vivo"           | empezar polling                     |
| `PAUSE_LIVE`  | botón "Pausar vivo"             | detener polling, quedarse conectado |
| `READ_DTC`    | botón "Leer fallas"             | leer DTCs                           |
| `CLEAR_DTC`   | botón "Borrar fallas" (+ modal) | borrar DTCs                         |
| `START_SWEEP` | botón "Barrido de IDs"          | descubrir Local Identifiers         |
| `RESET`       | botón "Reiniciar bus" / BOOT    | salir de BUS_FAULT                  |

---

## 4. Tabla de transiciones

| Estado actual    | Evento / condición                | Estado siguiente |
|------------------|-----------------------------------|------------------|
| BOOT             | (automático)                      | IDLE             |
| IDLE             | CONNECT                           | LINK_INIT        |
| LINK_INIT        | arranque OK                       | START_SESSION    |
| LINK_INIT        | arranque falla                    | ERROR            |
| START_SESSION    | sesión OK                         | READ_ECU_INFO    |
| START_SESSION    | sesión rechazada                  | ERROR            |
| READ_ECU_INFO    | (siempre, lea o no la ID)         | CONNECTED        |
| CONNECTED        | ENTER_LIVE                        | LIVE             |
| CONNECTED        | READ_DTC                          | READ_DTC         |
| CONNECTED        | CLEAR_DTC                         | CLEAR_DTC        |
| CONNECTED        | START_SWEEP                       | RAW_SWEEP        |
| CONNECTED        | keep-alive perdido (×3)           | ERROR            |
| LIVE             | PAUSE_LIVE                        | CONNECTED        |
| LIVE             | READ_DTC / CLEAR_DTC / START_SWEEP| (resp.) + regreso a LIVE |
| LIVE             | fallos de lectura seguidos (×5)   | ERROR            |
| READ_DTC         | (terminado)                       | `_returnTo` (CONNECTED o LIVE) |
| CLEAR_DTC        | (terminado)                       | `_returnTo`      |
| RAW_SWEEP        | barrido completo                  | `_returnTo`      |
| ERROR            | quedan reintentos + backoff       | LINK_INIT        |
| ERROR            | reintentos agotados               | BUS_FAULT        |
| BUS_FAULT        | RESET                             | IDLE             |
| *cualquiera*     | DISCONNECT (salvo IDLE/BOOT)      | DISCONNECTING    |
| DISCONNECTING    | (StopCommunication enviado)       | IDLE             |

`_returnTo` recuerda desde dónde se entró a READ_DTC / CLEAR_DTC / RAW_SWEEP,
para regresar a CONNECTED o a LIVE según corresponda.

---

## 5. Temporización y robustez

- **Keep-alive**: en CONNECTED/LIVE se envía TesterPresent cada `KEEP_ALIVE`
  (2 s). Cualquier request exitoso reinicia el temporizador.
- **Reintentos de arranque**: hasta `MAX_INIT_RETRY` (3) con `RETRY_BACKOFF`
  (600 ms) entre intentos. Agotados → BUS_FAULT.
- **Reintentos por request**: cada intercambio reintenta hasta `MAX_REQ_RETRY`
  (2) ante timeout o checksum malo.
- **Detección de pérdida de enlace**: 3 keep-alive fallidos seguidos en
  CONNECTED, o 5 lecturas fallidas en LIVE, mandan a ERROR (que reintenta solo).

---

## 6. Patrón del LED de estado

El LED on-board (GPIO2) refleja el estado sin necesidad del teléfono:

| Estado                          | LED                       |
|---------------------------------|---------------------------|
| IDLE                            | parpadeo lento (1 s)      |
| LINK_INIT / START_SESSION / READ_ECU_INFO | parpadeo rápido (100 ms) |
| CONNECTED                       | fijo encendido            |
| LIVE                            | parpadeo medio (250 ms)   |
| ERROR                           | parpadeo nervioso (150 ms)|
| BUS_FAULT                       | destello muy lento (1.5 s)|
| DISCONNECTING / otros           | parpadeo (400 ms)         |
