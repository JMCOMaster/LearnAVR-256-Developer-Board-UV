extern "C" {
  #include "lcd.h"
}

#include <avr/io.h>
#include <util/delay.h>
#include <Arduino.h> // Necesario para millis() y random()


// ==============================================================================
// 1. ESTRUCTURAS DE HARDWARE Y CONSTANTES
// ==============================================================================

struct LedHardware {
  volatile uint8_t *port;
  uint8_t bit;
};

// Mapeo de los 12 LEDs (Omitiendo PC1 y PC3 ya que son el botón redundante)
const LedHardware leds[12] = {
  {&PORTD, PORTD1}, {&PORTD, PORTD2}, {&PORTD, PORTD3}, {&PORTD, PORTD4},
  {&PORTD, PORTD5}, {&PORTD, PORTD6}, {&PORTD, PORTD7}, {&PORTG, PORTG0},
  {&PORTG, PORTG1}, {&PORTC, PORTC0}, {&PORTC, PORTC2}, {&PORTC, PORTC4}
};

// Nombres de los modos para el LCD (Rellenados a 10 caracteres para sobreescribir limpio)
const char* nombresModo[8] = {
  "Cylon     ", "Expansion  ", "Marquesina", "Apilador  ", "Aleatorio ", "Modo 5    ", "Modo 6    ", "Modo 7    "
};

// Variables de Estado del Sistema
bool isPlaying = true;
uint8_t modoActual = 0;
uint8_t modoAnterior = 255;
bool estadoAnteriorPlay = false;

// Variables de Temporización y Animación
unsigned long ultimoUpdateLED = 0;
uint8_t frameAnimacion = 0;
int8_t direccionAnimacion = 1;

// Variables ADC
uint16_t pot1_val = 0;
uint16_t pot2_val = 0;
uint16_t last_pot1_val = 0;
uint16_t last_pot2_val = 0;

// Variables Debounce
unsigned long lastDebounceTime = 0;
bool lastButtonRead = false;
bool buttonState = false;

// ==============================================================================
// 2. FUNCIONES BASE (Hardware Abstraction)
// ==============================================================================

void ADC_init() {
  DIDR0 = 0x00;
  DIDR2 = 0x00;
  ADMUX = 0x40; // Referencia AVCC
  ADCSRA = 0x84; // Habilitar ADC, preescalador 16
  ADCSRB = 0x00;
}

unsigned int ADC_read(unsigned char adc_input) {
  ADMUX = (adc_input & 0x1F) | 0X40;
  if (adc_input & 0x20) ADCSRB |= (1 << MUX5);
  else ADCSRB &= ~(1 << MUX5);
  _delay_us(1);
  ADCSRA |= (1 << ADSC);
  while ((ADCSRA & (1 << ADIF)) == 0);
  ADCSRA |= (1 << ADIF);
  return ADCW;
}

// Filtro Pasa-Bajos: Promedia 4 muestras mediante Bitshift (>> 2)
uint16_t leer_ADC_filtrado(uint8_t canal) {
  uint32_t suma = 0;
  for (int i = 0; i < 4; i++) {
    suma += ADC_read(canal);
  }
  return (suma >> 2); 
}

// Linealización de potenciómetro logarítmico por aproximación cuadrática
uint16_t linealizar_log(uint16_t valor_adc) {
  uint32_t temp = (uint32_t)valor_adc * valor_adc;
  return (uint16_t)(temp / 1023);
}

void apagar_todos_leds() {
  for (int i = 0; i < 12; i++) {
    *(leds[i].port) &= ~(1 << leds[i].bit);
  }
}

void set_led(uint8_t indice, bool estado) {
  if (indice > 11) return;
  if (estado) *(leds[indice].port) |= (1 << leds[indice].bit);
  else        *(leds[indice].port) &= ~(1 << leds[indice].bit);
}

// ==============================================================================
// 3. SECUENCIADOR Y PATRONES
// ==============================================================================

void ejecutar_patron(uint8_t modo, uint16_t pot2_lineal) {
  apagar_todos_leds();
  
  switch (modo) {
    case 0: { // Cylon (Ping-Pong)
      // pot2 controla el ancho del rayo (1 a 4 LEDs)
      uint8_t ancho = 1 + (pot2_lineal / 256); 
      for (uint8_t i = 0; i < ancho; i++) {
        if (frameAnimacion - i >= 0) set_led(frameAnimacion - i, true);
      }
      frameAnimacion += direccionAnimacion;
      if (frameAnimacion == 11) direccionAnimacion = -1;
      else if (frameAnimacion == 0) direccionAnimacion = 1;
      break;
    }
    
    case 1: { // Expansión Central
      // pot2 controla la expansión máxima (1 a 6)
      uint8_t expansionMax = 1 + (pot2_lineal / 171);
      set_led(5 - frameAnimacion, true);
      set_led(6 + frameAnimacion, true);
      frameAnimacion++;
      if (frameAnimacion >= expansionMax) frameAnimacion = 0;
      break;
    }
    
    case 2: { // Marquesina (Chase)
      // pot2 controla el espacio (1 a 4)
      uint8_t espacio = 1 + (pot2_lineal / 256);
      for (uint8_t i = 0; i < 12; i++) {
        if ((i + frameAnimacion) % (espacio + 1) == 0) set_led(i, true);
      }
      frameAnimacion++;
      if (frameAnimacion > espacio) frameAnimacion = 0;
      break;
    }
    
    case 3: { // Apilador (Stacker)
      // pot2 controla límite máximo de LEDs apilados (1 a 12)
      static uint8_t limiteSuperior = 11;
      uint8_t maxStack = 1 + (pot2_lineal / 86); 
      
      // Encender los LEDs ya apilados
      for(uint8_t i = 11; i > limiteSuperior; i--) set_led(i, true);
      
      // Dibujar LED en movimiento
      set_led(frameAnimacion, true);
      frameAnimacion++;
      
      if (frameAnimacion > limiteSuperior) {
        limiteSuperior--;
        frameAnimacion = 0;
        if (limiteSuperior < (12 - maxStack)) limiteSuperior = 11; // Reset
      }
      break;
    }
    
    case 4: { // Impacto Estocástico
      // pot2 controla probabilidad/cantidad max encendida
      uint8_t umbral = pot2_lineal / 4; // 0-255
      for (uint8_t i = 0; i < 12; i++) {
        if (random(255) < umbral) set_led(i, true);
      }
      break;
    }
  }
}

// ==============================================================================
// 4. ACTUALIZACIÓN VISUAL (LCD)
// ==============================================================================

void actualizar_LCD(bool forzarUpdate) {
  // Linea 1: Nombre del Patrón y Estado
  if (modoActual != modoAnterior || isPlaying != estadoAnteriorPlay || forzarUpdate) {
    lcd_gotoxy(0, 0);
    lcd_puts(nombresModo[modoActual]);
    lcd_gotoxy(10, 0);
    lcd_puts(isPlaying ? "[PLAY]" : "[PAUS]");
    
    modoAnterior = modoActual;
    estadoAnteriorPlay = isPlaying;
  }

  // Linea 2: Barras de Progreso (P1[|||] P2[|||])
  // Evitamos actualizar si el valor del ADC no cambió significativamente (Histeresis de 10)
  if (abs((int)pot1_val - (int)last_pot1_val) > 10 || abs((int)pot2_val - (int)last_pot2_val) > 10 || forzarUpdate) {
    
    uint8_t barrasP1 = pot1_val / 341; // Mapea a 0-3 barras
    uint8_t barrasP2 = pot2_val / 341; // Mapea a 0-3 barras

    lcd_gotoxy(0, 1);
    lcd_puts("P1[");
    for(int i=0; i<3; i++) lcd_putc(i < barrasP1 ? '|' : ' ');
    lcd_puts("] P2[");
    for(int i=0; i<3; i++) lcd_putc(i < barrasP2 ? '|' : ' ');
    lcd_puts("]");

    last_pot1_val = pot1_val;
    last_pot2_val = pot2_val;
  }
}

// ==============================================================================
// 5. SETUP Y LOOP PRINCIPAL
// ==============================================================================

void setup() {
  // Configurar LEDs como salidas mediante DDRx
  DDRD |= (1 << DDD1) | (1 << DDD2) | (1 << DDD3) | (1 << DDD4) | (1 << DDD5) | (1 << DDD6) | (1 << DDD7);
  DDRG |= (1 << DDG0) | (1 << DDG1);
  DDRC |= (1 << DDC0) | (1 << DDC2) | (1 << DDC4);
  apagar_todos_leds();

  // Configurar Entradas (DIP Switch en PL1, PL2, PL3 y Botones PC1, PC3)
  DDRL &= ~((1 << DDL1) | (1 << DDL2) | (1 << DDL3));
  DDRC &= ~((1 << DDC1) | (1 << DDC3));
  
  // Desactivar Pull-ups internos ya que usas externos
  PORTL &= ~((1 << PORTL1) | (1 << PORTL2) | (1 << PORTL3));
  PORTC &= ~((1 << PORTC1) | (1 << PORTC3));

  // Inicializar periféricos
  ADC_init();
  // Inicialización del LCD
  lcd_init();
  //Encender el LCD
  lcd_on();
  //Limpiar memoria temporal del LCD
  lcd_clear();

  // Enciende el Backlight del LCD
  DDRK = DDRK | (1 << PK3);
  PORTK |= (1 << PK3);
  
  // Dibujar UI inicial
  actualizar_LCD(true);
}

void loop() {
  // 1. Lectura del Selector de Patrón (DIP Switch PL1 a PL3)
  // Desplazamos 1 bit a la derecha porque empezamos en el pin 1, no en el 0
  modoActual = (PINL & ((1 << PINL1) | (1 << PINL2) | (1 << PINL3))) >> 1;
  if (modoActual > 4) modoActual = 4; // Limitar a los 5 patrones creados

  // 2. Debounce y Lectura Redundante del Botón (PC1 OR PC3)
  bool currentButtonRead = ((PINC & (1 << PINC1)) != 0) || ((PINC & (1 << PINC3)) != 0);
  
  if (currentButtonRead != lastButtonRead) {
    lastDebounceTime = millis();
  }
  
  if ((millis() - lastDebounceTime) > 20) {
    if (currentButtonRead != buttonState) {
      buttonState = currentButtonRead;
      if (buttonState) {
        isPlaying = !isPlaying; // Toggle Play/Pause on Flanco de subida
      }
    }
  }
  lastButtonRead = currentButtonRead;

  // 3. Lectura de ADC Filtrada
  pot1_val = leer_ADC_filtrado(0); // PF0 (Velocidad)
  pot2_val = leer_ADC_filtrado(1); // PF1 (Atributo Visual)
  
  // 4. Actualización Visual del LCD (Diferencial)
  actualizar_LCD(false);

  // 5. Temporización No Bloqueante de LEDs
  if (isPlaying) {
    // Mapeo inverso para P1: Mayor lectura ADC = Menor delay (Más rápido)
    // Rango de velocidad: ~20ms a ~400ms
    unsigned long delayFrame = 400 - ((uint32_t)pot1_val * 380 / 1023); 
    
    if (millis() - ultimoUpdateLED >= delayFrame) {
      ultimoUpdateLED = millis();
      uint16_t pot2_linealizado = linealizar_log(pot2_val);
      ejecutar_patron(modoActual, pot2_linealizado);
    }
  }
}