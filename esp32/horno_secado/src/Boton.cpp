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
#include "Boton.h"
#include "../config.h"

Boton::Boton(uint8_t pin) : _pin(pin) {}

void Boton::iniciar() {
  pinMode(_pin, INPUT_PULLUP);  // suelto = HIGH, pulsado = LOW
}

EventoBoton Boton::actualizar(unsigned long ahora) {
  bool lectura = digitalRead(_pin) == LOW;
  if (lectura != _lectura) {
    _lectura = lectura;
    _cambio  = ahora;
  }

  // Antirrebote: el cambio cuenta solo si se mantiene estable
  if (_lectura != _pulsado && ahora - _cambio >= BOTON_ANTIRREBOTE_MS) {
    _pulsado = _lectura;
    if (_pulsado) {
      _inicio = ahora;
      _largo  = false;
    } else if (!_largo) {
      return EventoBoton::CORTO;
    }
  }

  if (_pulsado && !_largo && ahora - _inicio >= BOTON_LARGO_MS) {
    _largo = true;
    return EventoBoton::LARGO;
  }
  return EventoBoton::NINGUNO;
}
