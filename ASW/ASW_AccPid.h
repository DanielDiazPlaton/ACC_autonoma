#ifndef ASW_ACC_PID_H
#define ASW_ACC_PID_H

#include <stdint.h>
#include <stdbool.h>

/* Periodo de muestreo del lazo PID (OsTask_control = 50 ms) */
#define ASW_PID_DT_S                0.05f

/* Ganancias PID (amortiguamiento ~0.75 sobre la planta longitudinal) */
#define ASW_PID_KP                  3.20f
#define ASW_PID_KI                  0.65f
#define ASW_PID_KD                  0.25f

/* Distancias en cm adaptadas a banco de exposición (<= 1 metro) */
#define ASW_COLLISION_DIST_ON_CM    60U   /* < 60 cm: AEB / corte motor / alarma */
#define ASW_COLLISION_DIST_OFF_CM   70U   /* > 70 cm: libera histéresis de alarma */
#define ASW_GAP1_SAFE_DIST_CM       80U   /* Gap 1 (cercano): seguimiento 60..80 cm */
#define ASW_GAP2_SAFE_DIST_CM       90U   /* Gap 2 (medio):   seguimiento 60..90 cm */
#define ASW_GAP3_SAFE_DIST_CM       100U  /* Gap 3 (lejano):  seguimiento 60..100 cm */

/* Velocidad mínima en movimiento para disparar alarma al cruzar < 60 cm */
#define ASW_COLLISION_SPEED_ON_KMH  5U

/* Patrón intermitente de la bocina en ticks de 50 ms (2 ON / 2 OFF = 100 ms ON, 100 ms OFF) */
#define ASW_BEEP_ON_TICKS           2U
#define ASW_BEEP_PERIOD_TICKS       4U

/* Límites operativos y control ON/OFF del L298N (IN1) */
#define ASW_DEFAULT_SET_SPEED_KMH   60U
#define ASW_MIN_VALID_SET_SPEED_KMH 20U
#define ASW_MAX_VEHICLE_SPEED_KMH   140U
#define ASW_MANUAL_MOTOR_ON_KMH     5U
#define ASW_MANUAL_MOTOR_OFF_KMH    2U
#define ASW_ACC_MOTOR_ON_THR_PCT    12U
#define ASW_ACC_MOTOR_OFF_THR_PCT   5U

typedef struct {
    bool     ignition_on;
    bool     acc_active;
    uint8_t  manual_speed_kmh;
    uint8_t  set_speed_req_kmh;
    uint8_t  gap_level_req;
    bool     target_detected;
    uint16_t fused_dist_cm;
} Asw_AccInputs_t;

typedef struct {
    uint8_t vehicle_speed_kmh;
    uint8_t effective_target_kmh;
    uint8_t set_speed_active_kmh;
    uint8_t throttle_cmd_pct;
    uint8_t brake_cmd_pct;
    bool    motor_in1_cmd;
    bool    collision_alarm;  /* Estado lógico de alerta (para CAN / clúster) */
    bool    buzzer_cmd;       /* Pulso físico intermitente para PTB3 (ti-ti-ti) */
    bool    following_active;
} Asw_AccOutputs_t;

void ASW_AccPid_Init(void);
void ASW_AccPid_Step(const Asw_AccInputs_t *in, Asw_AccOutputs_t *out);

#endif /* ASW_ACC_PID_H */