//
// For more Support see: https://t.me/Deivid21Hub
//
// Copyright (C) 1996 - 2026 INACAP
// Copyright (C) 2017 - 2026 Deivid Ignacio Parra (Deivid21)
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//

/*
 * Horno de Secado Automatizado para Endoscopios - ESP32
 * Taller de Diseño de Proyectos Electrónicos - INACAP
 *
 * Programa principal: lee cada módulo, decide el estado del horno y
 * controla las salidas. Las lecturas y reglas de cada sensor viven en src/.
 *
 * Estados (de mayor a menor prioridad):
 *   ALERTA GAS        MQ-2 sobre el umbral           -> sistema apagado
 *   SOBRETEMPERATURA  DS18B20 sobre 70 °C            -> sistema apagado
 *   FALLA SEGURIDAD   DS18B20 sin lecturas           -> sistema apagado
 *   FALLA GAS         MQ-2 sin señal o pin flotante  -> sistema apagado
 *   FALLA DHT22       DHT22 sin lecturas             -> calefactor apagado
 *   FALLA HC-SR04     HC-SR04 sin eco                -> calefactor apagado, ciclo en pausa
 *   STAND-BY          HC-SR04 no detecta objeto      -> espera
 *   SECADO COMPLETO   terminó el tiempo del modo     -> espera retirar el objeto
 *   SECANDO           objeto dentro, ciclo en curso  -> control a 30 °C
 *
 * Las emergencias se rearman solas cuando los valores vuelven a lo normal.
 * Durante una emergencia o falla el tiempo de secado queda en pausa.
 *
 * Botón (GPIO 13):
 *   corto   siguiente modo de secado; si suena una alarma, la silencia
 *           (el sistema sigue protegido y vuelve a sonar si cambia el estado)
 *   largo   2 s: reinicia el ciclo de secado desde cero
 *
 * Comandos por monitor serial (115200 baudios, con salto de línea):
 *   5 | 15 | 30 | 45 | 60   modos de secado (minutos)
 *   1 a 180                  tiempo personalizado (minutos)
 *   ?                        muestra la ayuda
 */
#include "config.h"
#include "src/SensorDHT22.h"
#include "src/SensorDS18B20.h"
#include "src/SensorPresencia.h"
#include "src/SensorGas.h"
#include "src/Buzzer.h"
#include "src/Actuadores.h"
#include "src/Pantalla.h"
#include "src/Boton.h"

// ============================================================
// Módulos
// ============================================================
SensorDHT22     dht22(PIN_DHT22);
SensorDS18B20   ds18b20(PIN_DS18B20);
SensorPresencia presencia(PIN_TRIG, PIN_ECHO);
SensorGas       gas(PIN_MQ2);
Buzzer          buzzer(PIN_BUZZER);
Actuadores      actuadores(PIN_VENTILADOR, PIN_CALEFACTOR);
Pantalla        pantalla(LCD_DIRECCION);
Boton           boton(PIN_BOTON);

// ============================================================
// Estado del horno
// ============================================================
enum class Estado : uint8_t {
  STAND_BY,
  SECANDO,
  SECADO_COMPLETO,
  FALLA_DHT22,
  FALLA_HC_SR04,
  FALLA_SEGURIDAD,
  FALLA_GAS,
  SOBRETEMPERATURA,
  ALERTA_GAS
};

Estado        estado         = Estado::STAND_BY;
uint8_t       modoMinutos    = MODO_POR_DEFECTO;
unsigned long transcurridoMs = 0;  // tiempo de secado acumulado
unsigned long ultimoLoop     = 0;
unsigned long ultimaPantalla = 0;
unsigned long ultimoReporte  = 0;
unsigned long ultimosLimites = 0;
bool          alarmaSilenciada = false;  // con el botón; se anula al cambiar de estado

const char* nombreEstado(Estado e) {
  switch (e) {
    case Estado::STAND_BY:         return "STAND-BY";
    case Estado::SECANDO:          return "SECANDO";
    case Estado::SECADO_COMPLETO:  return "SECADO COMPLETO";
    case Estado::FALLA_DHT22:      return "FALLA DHT22";
    case Estado::FALLA_HC_SR04:    return "FALLA HC-SR04";
    case Estado::FALLA_SEGURIDAD:  return "FALLA SEGURIDAD";
    case Estado::FALLA_GAS:        return "FALLA GAS";
    case Estado::SOBRETEMPERATURA: return "SOBRETEMPERATURA";
    case Estado::ALERTA_GAS:       return "ALERTA GAS";
  }
  return "?";
}

bool esEmergencia(Estado e) {
  return e == Estado::ALERTA_GAS || e == Estado::SOBRETEMPERATURA ||
         e == Estado::FALLA_SEGURIDAD || e == Estado::FALLA_GAS;
}

// Estados con un patrón de buzzer que se repite
bool tieneAlarma(Estado e) {
  return esEmergencia(e) || e == Estado::FALLA_DHT22 || e == Estado::FALLA_HC_SR04;
}

unsigned long duracionCicloMs() {
  return (unsigned long)modoMinutos * 60000UL;
}

long restanteSeg() {
  if (transcurridoMs >= duracionCicloMs()) return 0;
  return (long)((duracionCicloMs() - transcurridoMs) / 1000);
}

// ============================================================
// Reglas: la primera condición verdadera decide el estado
// ============================================================
Estado evaluarEstado() {
  if (gas.enEmergencia())              return Estado::ALERTA_GAS;
  if (ds18b20.enEmergencia())          return Estado::SOBRETEMPERATURA;
  if (ds18b20.enFalla())               return Estado::FALLA_SEGURIDAD;
  if (gas.enFalla())                   return Estado::FALLA_GAS;
  if (dht22.enFalla())                 return Estado::FALLA_DHT22;
  if (presencia.enFalla())             return Estado::FALLA_HC_SR04;
  if (!presencia.hayObjeto())          return Estado::STAND_BY;
  if (transcurridoMs >= duracionCicloMs()) return Estado::SECADO_COMPLETO;
  return Estado::SECANDO;
}

void aplicarSalidas() {
  PatronBuzzer sonido = PatronBuzzer::SILENCIO;

  switch (estado) {
    case Estado::ALERTA_GAS:
      actuadores.calefactor(false);
      actuadores.ventilador(VENTILADOR_EN_EMERGENCIA);
      sonido = PatronBuzzer::CONTINUO;
      break;

    case Estado::SOBRETEMPERATURA:
      actuadores.calefactor(false);
      actuadores.ventilador(VENTILADOR_EN_EMERGENCIA);
      sonido = PatronBuzzer::RAPIDO;
      break;

    case Estado::FALLA_SEGURIDAD:
      actuadores.calefactor(false);
      actuadores.ventilador(VENTILADOR_EN_EMERGENCIA);
      sonido = PatronBuzzer::DOBLE;
      break;

    case Estado::FALLA_GAS:  // sin vigilancia de gas no es seguro operar
      actuadores.calefactor(false);
      actuadores.ventilador(VENTILADOR_EN_EMERGENCIA);
      sonido = PatronBuzzer::TRIPLE;
      break;

    case Estado::FALLA_DHT22:  // sin dato de control no se calienta
      actuadores.calefactor(false);
      actuadores.ventilador(true);
      sonido = PatronBuzzer::LENTO;
      break;

    case Estado::FALLA_HC_SR04:  // sin saber si hay objeto no se calienta
      actuadores.calefactor(false);
      actuadores.ventilador(true);
      sonido = PatronBuzzer::LARGO;
      break;

    case Estado::STAND_BY:
      actuadores.calefactor(false);
      actuadores.ventilador(true);
      sonido = PatronBuzzer::SILENCIO;
      break;

    case Estado::SECADO_COMPLETO:
      actuadores.calefactor(false);
      actuadores.ventilador(true);
      sonido = PatronBuzzer::TRES_PITIDOS;
      break;

    case Estado::SECANDO:
      actuadores.regularTemperatura(dht22.temperatura());
      actuadores.ventilador(true);
      sonido = PatronBuzzer::PITIDO_CORTO;
      break;
  }

  // Silenciar solo apaga el buzzer: las salidas siguen la regla de seguridad
  buzzer.patron(alarmaSilenciada ? PatronBuzzer::SILENCIO : sonido);
}

// ============================================================
// Tiempo de secado
// ============================================================
void actualizarTiempo(unsigned long delta) {
  if (presencia.enFalla()) {
    return;  // sensor sin eco: el ciclo queda en pausa, no se reinicia
  }
  if (!presencia.hayObjeto()) {
    transcurridoMs = 0;  // sin objeto, el próximo ciclo parte de cero
  } else if (estado == Estado::SECANDO) {
    transcurridoMs += delta;  // en fallas y emergencias queda en pausa
  }
}

// ============================================================
// Monitor serial
// ============================================================
// Acepta los modos fijos y cualquier tiempo personalizado dentro del rango
bool esModoValido(int minutos) {
  return minutos >= MODO_MIN_MINUTOS && minutos <= MODO_MAX_MINUTOS;
}

void mostrarAyuda() {
  Serial.println("Comandos:");
  Serial.print("  ");
  for (uint8_t i = 0; i < CANTIDAD_MODOS; i++) {
    Serial.printf(i == 0 ? "%u" : " | %u", MODOS_MINUTOS[i]);
  }
  Serial.println("  -> modos de secado (minutos)");
  Serial.printf("  %u a %u  -> tiempo personalizado (minutos)\n", MODO_MIN_MINUTOS, MODO_MAX_MINUTOS);
  Serial.println("  ?  -> esta ayuda");
}

void procesarComando(String cmd) {
  cmd.trim();
  if (cmd.length() == 0) return;

  if (cmd == "?") {
    mostrarAyuda();
    return;
  }

  int minutos = cmd.toInt();
  if (esModoValido(minutos)) {
    modoMinutos = minutos;
    Serial.printf("[COMANDO] Modo de secado: %u min\n", modoMinutos);
  } else {
    Serial.printf("[COMANDO] '%s' no reconocido. Escribe ? para ver la ayuda\n", cmd.c_str());
  }
}

void leerComandos() {
  static String buffer;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      procesarComando(buffer);
      buffer = "";
    } else if (buffer.length() < 16) {
      buffer += c;
    }
  }
}

// ============================================================
// Botón
// ============================================================
uint8_t siguienteModo(uint8_t actual) {
  for (uint8_t i = 0; i < CANTIDAD_MODOS; i++) {
    if (MODOS_MINUTOS[i] > actual) return MODOS_MINUTOS[i];
  }
  return MODOS_MINUTOS[0];  // después del último vuelve al primero
}

void atenderBoton(EventoBoton evento) {
  if (evento == EventoBoton::NINGUNO) return;

  if (evento == EventoBoton::CORTO) {
    if (tieneAlarma(estado)) {
      // Durante una alarma el botón solo la silencia; no cambia el modo
      if (!alarmaSilenciada) {
        alarmaSilenciada = true;
        Serial.printf("[BOTON]   Alarma silenciada (%s sigue activo)\n", nombreEstado(estado));
      }
    } else {
      modoMinutos = siguienteModo(modoMinutos);
      buzzer.confirmar(60);
      Serial.printf("[BOTON]   Modo de secado: %u min\n", modoMinutos);
    }
  } else {  // LARGO
    if (presencia.hayObjeto()) {
      transcurridoMs = 0;
      buzzer.confirmar(300);
      Serial.println("[BOTON]   Ciclo de secado reiniciado");
    } else {
      Serial.println("[BOTON]   Sin objeto en la cámara: no hay ciclo que reiniciar");
    }
  }
  ultimaPantalla = 0;  // refresca la pantalla en esta misma vuelta
}

void registrarCambio(Estado anterior, Estado nuevo) {
  Serial.printf("[EVENTO]  %s -> %s\n", nombreEstado(anterior), nombreEstado(nuevo));
  if (esEmergencia(nuevo))        Serial.println("[EVENTO]  Sistema apagado por seguridad");
  else if (esEmergencia(anterior)) Serial.println("[EVENTO]  Valores normales, sistema rearmado");
}

void reporteSerial() {
  Serial.println("============ HORNO DE SECADO ============");
  dht22.imprimir();
  ds18b20.imprimir();
  presencia.imprimir();
  gas.imprimir();

  Serial.printf("[SISTEMA] Estado: %s | Modo: %u min", nombreEstado(estado), modoMinutos);
  if (presencia.hayObjeto() && estado != Estado::SECADO_COMPLETO) {
    long r = restanteSeg();
    Serial.printf(" | Restante: %02ld:%02ld%s", r / 60, r % 60,
                  estado == Estado::SECANDO ? "" : " (en pausa)");
  }
  Serial.println();
  actuadores.imprimir();
}

// Formatea un float para JSON (NaN -> null)
void jsonFloat(char* buf, size_t len, float valor) {
  if (isnan(valor)) snprintf(buf, len, "null");
  else              snprintf(buf, len, "%.1f", valor);
}

// Una línea JSON por reporte: la lee el servidor Flask de la Raspberry Pi.
// Las líneas que no empiezan con '{' son para lectura humana y Flask las ignora.
void enviarJSON() {
  char temp[12], hum[12], tempDs[12], dist[12];
  jsonFloat(temp,   sizeof(temp),   dht22.temperatura());
  jsonFloat(hum,    sizeof(hum),    dht22.humedad());
  jsonFloat(tempDs, sizeof(tempDs), ds18b20.temperatura());
  jsonFloat(dist,   sizeof(dist),   presencia.distancia() < 0 ? NAN : presencia.distancia());
  char gasTxt[8];  // en falla se envía null para no registrar ruido
  if (gas.enFalla()) snprintf(gasTxt, sizeof(gasTxt), "null");
  else               snprintf(gasTxt, sizeof(gasTxt), "%d", gas.valor());

  long restante = (presencia.hayObjeto() && estado != Estado::SECADO_COMPLETO) ? restanteSeg() : -1;

  Serial.printf("{\"temp\":%s,\"hum\":%s,\"temp_ds\":%s,\"dist\":%s,\"objeto\":%s,"
                "\"gas\":%s,\"gas_calentando\":%s,\"estado\":\"%s\",\"modo\":%u,"
                "\"restante\":%ld,\"ventilador\":%s,\"calefactor\":%s,"
                "\"calefactor_instalado\":%s,\"uptime\":%lu}\n",
                temp, hum, tempDs, dist,
                presencia.hayObjeto() ? "true" : "false",
                gasTxt, gas.calentando() ? "true" : "false",
                nombreEstado(estado), modoMinutos, restante,
                actuadores.ventiladorEncendido() ? "true" : "false",
                actuadores.calefactorEncendido() ? "true" : "false",
                CALEFACTOR_INSTALADO ? "true" : "false",
                millis() / 1000);
}

// Límites de config.h para Flask: así el panel usa siempre los mismos valores que el ESP32
// y no hace falta repetirlos en la Raspberry Pi.
void enviarLimites() {
  Serial.print("{\"limites\":{\"modos\":[");
  for (uint8_t i = 0; i < CANTIDAD_MODOS; i++) {
    Serial.printf(i == 0 ? "%u" : ",%u", MODOS_MINUTOS[i]);
  }
  Serial.printf("],\"modo_min\":%u,\"modo_max\":%u,\"temp_objetivo\":%.1f,"
                "\"ds18b20_emergencia\":%.1f,\"gas_umbral\":%d}}\n",
                MODO_MIN_MINUTOS, MODO_MAX_MINUTOS, TEMP_OBJETIVO,
                DS18B20_TEMP_EMERGENCIA, GAS_UMBRAL);
}

void actualizarPantalla() {
  DatosPantalla d;
  d.temperatura = dht22.temperatura();
  d.humedad     = dht22.humedad();
  d.dhtConDatos = dht22.tieneDatos();
  d.modoMinutos = modoMinutos;
  d.estado      = nombreEstado(estado);
  d.restanteSeg = (estado == Estado::SECANDO) ? restanteSeg() : -1;
  d.ventilador  = actuadores.ventiladorEncendido();
  d.calefactor  = actuadores.calefactorEncendido();
  d.silenciado  = alarmaSilenciada;
  pantalla.mostrar(d);
}

// ============================================================
// Programa
// ============================================================
void setup() {
  Serial.begin(115200);

  actuadores.iniciar();
  buzzer.iniciar();
  dht22.iniciar();
  ds18b20.iniciar();
  presencia.iniciar();
  gas.iniciar();
  pantalla.iniciar(PIN_SDA, PIN_SCL);
  boton.iniciar();

  Serial.println();
  Serial.println("Horno de Secado para Endoscopios - ESP32");
  if (!ds18b20.encontrado())
    Serial.println("[AVISO]   DS18B20 no encontrado: revisa la conexión y la pull-up de 4.7k");
  mostrarAyuda();

  enviarLimites();
  buzzer.pitidoPrueba();
  pantalla.bienvenida(ds18b20.encontrado());

  ultimoLoop = millis();
}

void loop() {
  unsigned long ahora = millis();
  unsigned long delta = ahora - ultimoLoop;
  ultimoLoop = ahora;

  leerComandos();

  dht22.actualizar(ahora);
  ds18b20.actualizar(ahora);
  presencia.actualizar(ahora);
  gas.actualizar(ahora);

  actualizarTiempo(delta);

  Estado nuevo = evaluarEstado();
  if (nuevo != estado) {
    registrarCambio(estado, nuevo);
    estado = nuevo;
    alarmaSilenciada = false;  // un estado nuevo vuelve a sonar
  }

  atenderBoton(boton.actualizar(ahora));

  aplicarSalidas();
  buzzer.actualizar(ahora);

  if (ahora - ultimaPantalla >= INTERVALO_PANTALLA_MS) {
    ultimaPantalla = ahora;
    actualizarPantalla();
  }
  if (ahora - ultimosLimites >= INTERVALO_LIMITES_MS) {
    ultimosLimites = ahora;
    enviarLimites();
  }
  if (ahora - ultimoReporte >= INTERVALO_REPORTE_MS) {
    ultimoReporte = ahora;
    reporteSerial();
    enviarJSON();
  }
}
