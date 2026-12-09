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
 * Boton - Pulsador entre el GPIO y GND, con la pull-up interna
 *
 * Filtra el rebote y distingue dos pulsaciones sin bloquear el loop:
 *   CORTO  se suelta antes de BOTON_LARGO_MS (se informa al soltar)
 *   LARGO  se mantiene BOTON_LARGO_MS (se informa una vez, sin esperar a soltar)
 */
#pragma once

#include <Arduino.h>

enum class EventoBoton : uint8_t {
  NINGUNO,
  CORTO,
  LARGO
};

class Boton {
public:
  explicit Boton(uint8_t pin);

  void        iniciar();
  EventoBoton actualizar(unsigned long ahora);

private:
  uint8_t       _pin;
  bool          _lectura   = false;  // última lectura cruda (true = pulsado)
  bool          _pulsado   = false;  // estado ya filtrado
  bool          _largo     = false;  // la pulsación actual ya se informó como larga
  unsigned long _cambio    = 0;      // momento del último cambio crudo
  unsigned long _inicio    = 0;      // momento en que empezó la pulsación
};
