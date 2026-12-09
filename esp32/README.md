# Firmware ESP32

Firmware del horno para Arduino IDE. Cada sensor y actuador vive en su propio
módulo dentro de `src/`; el sketch principal solo coordina el estado del horno.

## Estructura

```
horno_secado/
├── horno_secado.ino          Estados, modos de secado y coordinación
├── config.h                  Pines, umbrales y tiempos
└── src/
    ├── SensorDHT22.h/.cpp      Temperatura y humedad (control y pantalla)
    ├── SensorDS18B20.h/.cpp    Seguridad térmica
    ├── SensorPresencia.h/.cpp  HC-SR04: objeto dentro / stand-by
    ├── SensorGas.h/.cpp        MQ-2: precalentamiento y umbral
    ├── Buzzer.h/.cpp           Patrones de alarma sin bloquear
    ├── Actuadores.h/.cpp       Ventilador y calefactor
    ├── Boton.h/.cpp            Pulsador: corto y largo, con antirrebote
    └── Pantalla.h/.cpp         LCD 20x4 I2C
```

Para ajustar el comportamiento en pruebas basta con editar `config.h`.

## Librerías

Instalar desde el Gestor de librerías del Arduino IDE:

- **DHT sensor library** (Adafruit) + **Adafruit Unified Sensor**
- **OneWire** (Paul Stoffregen)
- **DallasTemperature** (Miles Burton)
- **LiquidCrystal I2C** (Frank de Brabander)

Placa: **ESP32 Dev Module**. Abrir `horno_secado/horno_secado.ino`; el IDE
compila automáticamente los módulos de `src/`.

## Conexiones

| Componente        | Pin ESP32 | Notas                                        |
|-------------------|-----------|----------------------------------------------|
| DHT22 DATA        | GPIO 27   | Pull-up 10k si el módulo no la trae          |
| DS18B20 DATA      | GPIO 15   | Pull-up **4.7k** a 3.3 V, alimentar a 3.3 V  |
| MQ-2 A0           | GPIO 26   | **Divisor de voltaje** 5 V → 3.3 V           |
| HC-SR04 TRIG      | GPIO 14   |                                              |
| HC-SR04 ECHO      | GPIO 34   | **Divisor de voltaje** 5 V → 3.3 V           |
| LCD SDA           | GPIO 22   | Dirección I2C 0x27 (o 0x3F)                  |
| LCD SCL           | GPIO 23   |                                              |
| Buzzer            | GPIO 32   | Buzzer activo                                |
| Ventilador 12 V   | GPIO 25   | MOSFET de nivel lógico, diodo en paralelo    |
| Calefactor        | GPIO 33   | Módulo relé activo en LOW                    |
| Botón             | GPIO 13   | Pulsador a GND, usa la pull-up interna       |

> El GPIO 26 es ADC2 y deja de leer si se activa el WiFi del ESP32. La
> comunicación con la Raspberry Pi debe ser por Serial/USB, o mover el MQ-2 a
> un pin ADC1 (32–39).

Todos los módulos de 5 V y el ESP32 deben compartir GND, igual que la fuente
de 12 V del ventilador.

## Estados y reglas

La primera condición verdadera decide el estado:

| Prioridad | Estado            | Condición                          | Salidas                          | Buzzer               |
|-----------|-------------------|------------------------------------|----------------------------------|----------------------|
| 1         | ALERTA GAS        | MQ-2 > 1000 (tras 60 s)            | Sistema apagado                  | Continuo             |
| 2         | SOBRETEMPERATURA  | DS18B20 ≥ 70 °C                    | Sistema apagado                  | Intermitente rápido  |
| 3         | FALLA SEGURIDAD   | DS18B20 sin lecturas válidas       | Sistema apagado                  | Doble pitido         |
| 4         | FALLA GAS         | MQ-2 < 15 o pin flotante por 5 s   | Sistema apagado                  | Triple pitido        |
| 5         | FALLA DHT22       | DHT22 sin lecturas válidas         | Calefactor apagado               | Pitido cada 2 s      |
| 6         | FALLA HC-SR04     | HC-SR04 sin eco durante 3 s        | Calefactor apagado               | Pitido largo cada 3 s|
| 7         | STAND-BY          | HC-SR04 no detecta objeto (10 cm)  | Ventilador encendido             | —                    |
| 8         | SECADO COMPLETO   | Terminó el tiempo del modo         | Calefactor apagado               | 3 pitidos            |
| 9         | SECANDO           | Objeto dentro, ciclo en curso      | Control a 30 °C, ventilador ON   | 1 pitido al iniciar  |

- **Fallas de sensores:** el DHT22 y el DS18B20 fallan tras 5 lecturas
  inválidas seguidas; el MQ-2, si su lectura queda bajo `GAS_MIN_VALIDO` (15)
  durante 5 s. Un MQ-2 alimentado marca ~48 con aire limpio, así que una
  lectura cercana a 0 significa cable cortado o módulo sin alimentación. Si el
  cable se suelta justo en el GPIO 26, el pin queda al aire y lee ruido: en
  cada lectura el ESP32 carga el pin a 0 y a 3.3 V y compara (prueba de carga).
  Con el divisor conectado ambas lecturas coinciden; al aire la diferencia
  supera `GAS_DIF_FLOTANTE` y, tras 5 s, el estado pasa a `FALLA GAS`, incluso
  durante el precalentamiento. Las lecturas flotantes no disparan la alarma de
  gas. Conviene poner la resistencia de 20k a GND en la misma fila del GPIO 26.
  El
  HC-SR04 falla si no recibe eco durante 3 s: con la cámara cerrada siempre
  debería medir el objeto o la pared del fondo. Si la cámara vacía no devuelve
  eco, desactiva esta regla con `PRESENCIA_DETECTAR_FALLA` en `config.h`. En
  falla, la pantalla, el monitor serial y Flask muestran `---` en vez del
  último valor.
- **Rearme automático:** las emergencias se liberan solas cuando los valores
  vuelven a la normalidad (DS18B20 < 65 °C, gas < 900).
- **Pausa:** durante una falla o emergencia el tiempo de secado queda en pausa
  y continúa al volver a la normalidad.
- **Reinicio:** al retirar el objeto de la cámara el ciclo vuelve a cero.
- **Ventilador:** siempre encendido salvo en emergencias
  (`VENTILADOR_EN_EMERGENCIA` en `config.h`).
- **Calefactor:** control on/off a 30 °C con histéresis de 1 °C mediante un
  relé activo en LOW; el pin queda en HIGH desde el arranque para que el relé
  no se active mientras el ESP32 inicia. Con `CALEFACTOR_INSTALADO = false`
  en `config.h` queda siempre apagado.

## Botón

| Pulsación      | Acción                                                        |
|----------------|---------------------------------------------------------------|
| Corta          | Siguiente modo de secado: 5 → 15 → 30 → 45 → 60 → 5 min       |
| Corta (alarma) | Silencia el buzzer; no cambia el modo                         |
| Larga (2 s)    | Reinicia el ciclo de secado desde cero (con objeto dentro)    |

- Silenciar solo apaga el buzzer: las salidas siguen la regla de seguridad y la
  pantalla muestra `Alarma silenciada`. Si el estado cambia, vuelve a sonar.
- Cada acción se confirma con un pitido breve y se registra con `[BOTON]` en
  el monitor serial.
- Desde un tiempo personalizado, la pulsación corta pasa al siguiente modo fijo.
- Tiempos en `config.h`: `BOTON_ANTIRREBOTE_MS` y `BOTON_LARGO_MS`.

## Pantalla

```
T: 30.1C  H: 45.2%
Modo: 30 min
SECANDO 12:34
Vent:ON   Calef:OFF
```

## Monitor serial

115200 baudios, con salto de línea. Cada 2 s se imprime un reporte:

```
============ HORNO DE SECADO ============
[DHT22]   Temp: 30.1 C | Hum: 45.2 % | Objetivo: 30.0 C
[DS18B20] Temp: 30.6 C | Limite: 70.0 C | OK
[HC-SR04] Dist: 6.3 cm | Rango: 10 cm | Objeto dentro
[MQ-2]    ADC: 850 | Umbral: 1000 | OK
[SISTEMA] Estado: SECANDO | Modo: 30 min | Restante: 12:34
[SALIDAS] Ventilador: ON | Calefactor: OFF
```

Los cambios de estado se registran con `[EVENTO]`.

Después de cada reporte se envía una línea JSON para el servidor Flask de la
Raspberry Pi. Las líneas que no empiezan con `{` son solo para lectura humana:

```json
{"temp":30.1,"hum":45.2,"temp_ds":30.6,"dist":6.3,"objeto":true,"gas":850,
 "gas_calentando":false,"estado":"SECANDO","modo":30,"restante":754,
 "ventilador":true,"calefactor":false,"calefactor_instalado":true,"uptime":1234}
```

Los valores sin lectura llegan como `null`; `restante` vale `-1` cuando no hay
ciclo en curso.

Al encender y cada 30 s también se envían los límites de `config.h`. Flask los
usa directamente, así que los umbrales y modos se configuran solo en el ESP32:

```json
{"limites":{"modos":[5,15,30,45,60],"modo_min":1,"modo_max":180,
 "temp_objetivo":30.0,"ds18b20_emergencia":70.0,"gas_umbral":1000}}
```

| Comando        | Acción                               |
|----------------|--------------------------------------|
| `5`, `15`, `30`, `45`, `60` | Modos de secado (minutos)         |
| `1` a `180`    | Tiempo personalizado (minutos)       |
| `?`            | Muestra la ayuda                     |
