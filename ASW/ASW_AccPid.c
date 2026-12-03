#include "ASW_AccPid.h"
#include <stddef.h>

/* Parámetros de la planta longitudinal virtual (acoplada al motor físico IN1) */
#define PLANT_MAX_ACCEL_KMH_S   12.0f  /* 100 % acelerador -> +12 km/h/s */
#define PLANT_MAX_BRAKE_KMH_S   35.0f  /* 100 % freno      -> -35 km/h/s */
#define PLANT_DRAG_COEFF        0.04f  /* Resistencia proporcional a velocidad */
#define PLANT_ROLL_LOSS_KMH_S   0.35f  /* Pérdida por rodamiento */
#define PID_INTEGRAL_LIMIT      60.0f

static bool    g_was_acc_active  = false;
static bool    g_collision_alarm = false;
static bool    g_motor_in1_on    = false;
static uint8_t g_beep_tick       = 0U;
static float   g_plant_speed_kmh = 0.0f;
static float   g_prev_speed_kmh  = 0.0f;
static float   g_pid_integral    = 0.0f;

static float clampf(float val, float min_v, float max_v)
{
    if (val < min_v) {
        return min_v;
    }
    if (val > max_v) {
        return max_v;
    }
    return val;
}

static uint16_t get_safe_dist_cm(uint8_t gap_level)
{
    switch (gap_level) {
    case 1U:
        return ASW_GAP1_SAFE_DIST_CM;
    case 3U:
        return ASW_GAP3_SAFE_DIST_CM;
    case 2U:
    default:
        return ASW_GAP2_SAFE_DIST_CM;
    }
}

void ASW_AccPid_Init(void)
{
    g_was_acc_active  = false;
    g_collision_alarm = false;
    g_motor_in1_on    = false;
    g_beep_tick       = 0U;
    g_plant_speed_kmh = 0.0f;
    g_prev_speed_kmh  = 0.0f;
    g_pid_integral    = 0.0f;
}

void ASW_AccPid_Step(const Asw_AccInputs_t *in, Asw_AccOutputs_t *out)
{
    if ((in == NULL) || (out == NULL)) {
        return;
    }

    uint8_t set_speed = (in->set_speed_req_kmh >= ASW_MIN_VALID_SET_SPEED_KMH)
                            ? in->set_speed_req_kmh
                            : ASW_DEFAULT_SET_SPEED_KMH;
    if (set_speed > ASW_MAX_VEHICLE_SPEED_KMH) {
        set_speed = ASW_MAX_VEHICLE_SPEED_KMH;
    }

    /* ==================== IGNICIÓN APAGADA (BLOQUEO TOTAL) ==================== */
    if (!in->ignition_on) {
        g_was_acc_active  = false;
        g_collision_alarm = false;
        g_motor_in1_on    = false;
        g_beep_tick       = 0U;
        g_pid_integral    = 0.0f;
        g_plant_speed_kmh = 0.0f;
        g_prev_speed_kmh  = 0.0f;

        out->vehicle_speed_kmh    = 0U;
        out->effective_target_kmh = 0U;
        out->set_speed_active_kmh = set_speed;
        out->throttle_cmd_pct     = 0U;
        out->brake_cmd_pct        = 0U;
        out->motor_in1_cmd        = false;
        out->collision_alarm      = false;
        out->buzzer_cmd           = false;
        out->following_active     = false;
        return;
    }

    /* ==================== MODO MANUAL (IGNICIÓN ON, ACC OFF) ==================== */
    if (!in->acc_active) {
        g_was_acc_active  = false;
        g_collision_alarm = false;
        g_beep_tick       = 0U;
        g_pid_integral    = 0.0f;
        g_plant_speed_kmh = (float)in->manual_speed_kmh;
        g_prev_speed_kmh  = g_plant_speed_kmh;

        /* Control físico del motor IN1 con el potenciómetro (con histéresis) */
        if (!g_motor_in1_on && (in->manual_speed_kmh >= ASW_MANUAL_MOTOR_ON_KMH)) {
            g_motor_in1_on = true;
        } else if (g_motor_in1_on && (in->manual_speed_kmh <= ASW_MANUAL_MOTOR_OFF_KMH)) {
            g_motor_in1_on = false;
        }

        out->vehicle_speed_kmh    = in->manual_speed_kmh;
        out->effective_target_kmh = in->manual_speed_kmh;
        out->set_speed_active_kmh = set_speed;
        out->throttle_cmd_pct     = (uint8_t)(((uint16_t)in->manual_speed_kmh * 100U) /
                                              ASW_MAX_VEHICLE_SPEED_KMH);
        out->brake_cmd_pct        = 0U;
        out->motor_in1_cmd        = g_motor_in1_on;
        out->collision_alarm      = false;
        out->buzzer_cmd           = false;
        out->following_active     = false;
        return;
    }

    /* ==================== TRANSICIÓN SUAVE A ACC ACTIVO ==================== */
    if (!g_was_acc_active) {
        g_was_acc_active  = true;
        g_plant_speed_kmh = (float)in->manual_speed_kmh;
        g_prev_speed_kmh  = g_plant_speed_kmh;
        g_pid_integral    = 0.0f;
    }

    /* ==================== CÁLCULO DE REFERENCIA Y ZONA AEB ==================== */
    uint16_t safe_dist_cm = get_safe_dist_cm(in->gap_level_req);
    float target_speed_kmh = (float)set_speed;
    bool following = false;
    bool hard_stop_zone = false;

    if (in->target_detected) {
        if (in->fused_dist_cm < ASW_COLLISION_DIST_ON_CM) {
            /* Obstáculo dentro de 60 cm: referencia a 0 km/h para detenerse */
            target_speed_kmh = 0.0f;
            following        = true;
            hard_stop_zone   = true;
        } else if (in->fused_dist_cm < safe_dist_cm) {
            /* Zona de seguimiento proporcional entre 60 cm y safe_dist_cm */
            float span  = (float)(safe_dist_cm - ASW_COLLISION_DIST_ON_CM);
            float ratio = (float)(in->fused_dist_cm - ASW_COLLISION_DIST_ON_CM) / span;
            target_speed_kmh = (float)set_speed * clampf(ratio, 0.0f, 1.0f);
            following = true;
        }
    }

    /* Evaluación de alarma (< 60 cm en movimiento >= 5 km/h) */
    uint8_t cur_speed_u8 = (uint8_t)(g_plant_speed_kmh + 0.5f);
    if (!g_collision_alarm) {
        if (in->target_detected &&
            (in->fused_dist_cm < ASW_COLLISION_DIST_ON_CM) &&
            (cur_speed_u8 >= ASW_COLLISION_SPEED_ON_KMH)) {
            g_collision_alarm = true;
            g_beep_tick       = 0U; /* Inicia siempre con pulso ON inmediato */
        }
    } else {
        if (!in->target_detected ||
            (in->fused_dist_cm > ASW_COLLISION_DIST_OFF_CM) ||
            (cur_speed_u8 == 0U)) {
            g_collision_alarm = false;
        }
    }

    /* ==================== CONTROLADOR PID LONGITUDINAL ==================== */
    float throttle_pct = 0.0f;
    float brake_pct    = 0.0f;

    if (hard_stop_zone || g_collision_alarm) {
        /* Frenado de emergencia AEB */
        g_pid_integral = 0.0f;
        throttle_pct   = 0.0f;
        brake_pct      = 100.0f;
    } else {
        float error = target_speed_kmh - g_plant_speed_kmh;
        float deriv = (g_plant_speed_kmh - g_prev_speed_kmh) / ASW_PID_DT_S;

        float p_term = ASW_PID_KP * error;
        float d_term = -ASW_PID_KD * deriv;
        float u_pre  = p_term + g_pid_integral + d_term;

        /* Anti-windup: solo integra si no está saturado en la dirección del error */
        bool sat_high = (u_pre >= 100.0f) && (error > 0.0f);
        bool sat_low  = (u_pre <= -100.0f) && (error < 0.0f);
        if (!sat_high && !sat_low) {
            g_pid_integral += ASW_PID_KI * error * ASW_PID_DT_S;
            g_pid_integral = clampf(g_pid_integral, -PID_INTEGRAL_LIMIT, PID_INTEGRAL_LIMIT);
        }

        float u_cmd = clampf(p_term + g_pid_integral + d_term, -100.0f, 100.0f);
        if (u_cmd >= 0.0f) {
            throttle_pct = u_cmd;
            brake_pct    = 0.0f;
        } else {
            throttle_pct = 0.0f;
            brake_pct    = -u_cmd;
        }
    }

    /* ==================== ACTUALIZACIÓN DE PLANTA (50 ms) ==================== */
    float accel_kmh_s = (throttle_pct / 100.0f) * PLANT_MAX_ACCEL_KMH_S
                      - (brake_pct / 100.0f) * PLANT_MAX_BRAKE_KMH_S;

    if (g_plant_speed_kmh > 0.1f) {
        accel_kmh_s -= (PLANT_DRAG_COEFF * g_plant_speed_kmh + PLANT_ROLL_LOSS_KMH_S);
    }

    g_prev_speed_kmh  = g_plant_speed_kmh;
    g_plant_speed_kmh = clampf(g_plant_speed_kmh + (accel_kmh_s * ASW_PID_DT_S),
                               0.0f,
                               (float)ASW_MAX_VEHICLE_SPEED_KMH);

    uint8_t new_speed_u8 = (uint8_t)(g_plant_speed_kmh + 0.5f);

    /* Corta la alarma en el instante exacto en que el vehículo llega a 0 km/h */
    if (new_speed_u8 == 0U) {
        g_collision_alarm = false;
    }

    /* Generador de pulso intermitente para la bocina (ti-ti-ti-ti) */
    bool buzzer_pulse = false;
    if (g_collision_alarm) {
        buzzer_pulse = (g_beep_tick < ASW_BEEP_ON_TICKS);
        g_beep_tick  = (uint8_t)((g_beep_tick + 1U) % ASW_BEEP_PERIOD_TICKS);
    } else {
        g_beep_tick = 0U;
    }

    /* ==================== MANDO FÍSICO L298N (IN1 ON/OFF) ==================== */
    if (hard_stop_zone || g_collision_alarm || (brake_pct > 1.0f)) {
        g_motor_in1_on = false;
    } else if (!g_motor_in1_on && (throttle_pct >= (float)ASW_ACC_MOTOR_ON_THR_PCT)) {
        g_motor_in1_on = true;
    } else if (g_motor_in1_on && (throttle_pct <= (float)ASW_ACC_MOTOR_OFF_THR_PCT)) {
        g_motor_in1_on = false;
    }

    out->vehicle_speed_kmh    = new_speed_u8;
    out->effective_target_kmh = (uint8_t)(target_speed_kmh + 0.5f);
    out->set_speed_active_kmh = set_speed;
    out->throttle_cmd_pct     = (uint8_t)(throttle_pct + 0.5f);
    out->brake_cmd_pct        = (uint8_t)(brake_pct + 0.5f);
    out->motor_in1_cmd        = g_motor_in1_on;
    out->collision_alarm      = g_collision_alarm;
    out->buzzer_cmd           = buzzer_pulse;
    out->following_active     = following;
}