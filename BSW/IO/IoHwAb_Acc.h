#ifndef IOHWAB_ACC_H
#define IOHWAB_ACC_H

#include <stdint.h>
#include <stdbool.h>

/* Calibración del potenciómetro (12 bits: 0..4095 -> 0..140 km/h) */
#define IOHWAB_ADC_MAX_RAW        4095U
#define IOHWAB_ADC_TOP_RAW        4020U  /* Garantiza llegar a 140 km/h en tope alto */
#define IOHWAB_ADC_DEADZONE_RAW   400U   /* Todo valor <= 400 clava en 0 km/h */
#define IOHWAB_ADC_HYST_RAW       25U    /* Banda anti-vibración en cuentas ADC */
#define IOHWAB_MANUAL_MAX_KMH     140U

int IoHwAb_Init(void);
uint8_t IoHwAb_ReadManualSpeedKmh(uint16_t *raw_adc_out);
void IoHwAb_SetAlarmBuzzer(bool enable);
void IoHwAb_SetCruiseMotorEnable(bool enable);
bool IoHwAb_GetAlarmBuzzerState(void);
bool IoHwAb_GetCruiseMotorState(void);

#endif /* IOHWAB_ACC_H */