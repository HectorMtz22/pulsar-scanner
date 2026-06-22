# Hardware — Pulsar Scanner

Guía de construcción del adaptador K-Line para conectar el ESP32 a la ECU de la
Bajaj Pulsar N160.

> ⚠ **Riesgo eléctrico.** Estás conectándote al bus de diagnóstico de la moto.
> Un error de cableado puede dañar la ECU. Trabaja con la moto apagada, verifica
> cada conexión con multímetro y comparte siempre la masa (GND). Bajo tu propio
> riesgo.

---

## 1. Por qué hace falta un transceiver

El K-Line es un bus **half-duplex de un solo cable que opera a 12 V**, mientras
que el ESP32 trabaja a 3.3 V. No se puede conectar directo: necesitas un
transceiver que traduzca niveles y maneje la naturaleza bidireccional del bus.
El recomendado es el **ST L9637(D)**, diseñado justo para ISO 9141 / K-Line.
Alternativas válidas: NXP MC33660, MC33199.

---

## 2. Pinout del L9637D (SO-8)

Tomado del datasheet oficial de ST (Doc ID 1765):

| Pin | Nombre | Función                                   |
|-----|--------|-------------------------------------------|
| 1   | RX     | Salida hacia el µC (lo que llega del K)   |
| 2   | LO     | Salida del comparador L (**sin usar**)    |
| 3   | VCC    | Alimentación lógica estabilizada (3–5 V)  |
| 4   | TX     | Entrada desde el µC (lo que va al K)      |
| 5   | GND    | Masa común                                |
| 6   | K      | E/S bidireccional hacia el K-Line de la moto |
| 7   | VS     | Alimentación de batería (12 V)            |
| 8   | LI     | Entrada del comparador L (**sin usar**)   |

La L-Line (pines 2 y 8) no se usa: las motos modernas diagnostican solo por
K-Line.

---

## 3. Conexiones

```
        ESP32 (WROOM-32)                 L9637D                 Moto
        ┌──────────────┐            ┌──────────────┐
        │   GPIO16 (RX2)│◄───────────┤1 RX          │
        │   GPIO17 (TX2)│───────────►│4 TX          │
        │          3V3  │───────────►│3 VCC         │
        │          GND  │───────────┤5 GND         ├──────────► GND moto
        │               │            │6 K           ├──────────► K-Line (conector diag.)
        │               │            │7 VS          ├──────────► +12 V (con switch)
        └──────────────┘            └──────────────┘
                                       │6 K  ──[ 510Ω ]── 7 VS │  (pull-up RKO)
                                       │6 K  ──[ 1nF ]── GND   │  (filtro EMI, opcional)
```

Detalles importantes:

- **Pull-up de 510 Ω entre K (pin 6) y VS (pin 7).** Es el `RKO` del datasheet;
  ST especifica que no debe superar 510 Ω. Imprescindible para que el bus
  marque bien el nivel alto en reposo.
- **VCC desde el 3V3 del ESP32.** El datasheet cubre VCC de 3 a 7 V; al
  alimentar con 3.3 V, la salida RX queda en niveles de 3.3 V, **seguros para el
  ESP32** sin necesidad de divisor. La entrada TX acepta 3.3 V de sobra
  (`VTXhigh` mínimo = 2.5 V).
- **Masa común obligatoria** entre ESP32, L9637D y chasis de la moto. Sin GND
  compartida no hay comunicación.
- **Condensador de ~1 nF en K a GND** (opcional): reduce EMI; el datasheet usa
  `CK ≈ 1.3 nF` en su circuito de aplicación.

---

## 4. Alimentación

En el banco basta el USB del ESP32. En la moto:

- Toma **+12 V después del switch de ignición** (no directo de batería, para que
  el scanner se apague con la moto) hacia un **convertidor buck 12 V → 5 V**
  (MP1584, LM2596 o similar) y de ahí al pin 5V/VIN del ESP32.
- El **VS del L9637D (pin 7) sí va a 12 V** directo de ese mismo ramal.
- Recomendado: **diodo 1N4007** en serie en VS (protección de inversión de
  polaridad) y un **fusible de 1 A** en la toma de 12 V.

---

## 5. Conector de diagnóstico de la Bajaj

Las Pulsar FI traen un **acople de diagnóstico sellado** (normalmente bajo el
asiento o tapa lateral, cerca de la ECU). Expone, como mínimo: **K-Line**,
**+12 V** y **GND**.

Cómo identificar los pines (con multímetro, switch en ON, motor apagado):

1. **GND**: continuidad con el chasis/negativo de batería (0 Ω).
2. **+12 V**: ~12.6 V respecto a GND con el switch en ON.
3. **K-Line**: reposa en **nivel alto (~12 V vía el pull-up de la ECU)** pero
   **sin** ser una fuente de poder — si le pones carga, no entrega corriente
   como el de +12 V. Es la línea por la que la herramienta oficial (Bajaj
   Mahindra Tool / DTSi) habla con la ECU.

> No te fíes solo de los colores. **Verifica contra el diagrama eléctrico del
> manual de servicio** antes de conectar VS/12 V, para no meter 12 V donde no va.

---

## 6. Lista de materiales (BOM)

| Cant. | Componente                                  | Notas                          |
|-------|---------------------------------------------|--------------------------------|
| 1     | ESP32 DevKit (WROOM-32)                      | cualquier variante con UART2   |
| 1     | L9637D (SO-8)                                | + breakout o PCB; o MC33199/MC33660 |
| 1     | Resistencia 510 Ω                            | pull-up K→VS                   |
| 1     | Condensador 1 nF                             | filtro K→GND (opcional)        |
| 1     | Buck 12 V→5 V (MP1584 / LM2596)              | solo para alimentar en la moto |
| 1     | Diodo 1N4007                                 | protección de polaridad en VS  |
| 1     | Fusible 1 A + portafusible                   | en la toma de 12 V             |
| 1     | Conector/pigtail para el acople de la moto   | según el coople de tu N160     |
| —     | Cable, perfboard/PCB, caja                   |                                |

---

## 7. Notas de robustez

- El firmware deja **UART0 libre** para depuración por USB y usa **UART2**
  (GPIO16/17) para el K-Line, así puedes ver los logs mientras pruebas.
- Si no logras enganchar con *fast init*, prueba *5 baudios* cambiando
  `InitMethod` en `src/PidCatalog.cpp` (campo `init` del perfil).
- Para banco sin moto, mira `tools/ecu_emulator.py`: emula la ECU por un
  USB-TTL a 3.3 V conectado directo a GPIO16/17 (sin el L9637D).
