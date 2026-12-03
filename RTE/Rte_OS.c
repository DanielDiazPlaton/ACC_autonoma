#include <stdio.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include "Rte_OS.h"
#include "Can_mis.h"
#include "CanIf.h"
#include "Acc_Signals.h"
#include "Nvm_Manager.h"
#include "controles.h"
#include "Sensors_Mgr.h"
#include "IoHwAb_Acc.h"
#include "ASW_AccPid.h"
#include "Ignition_Drv.h"

/* Tamaños de stack (2048 bytes para hilos con ISO-TP/printk) */
#define STACK_SIZE_diagnostic   1024
#define STACK_SIZE_control      1536
#define STACK_SIZE_RX           2048
#define STACK_SIZE_TX           2048
#define STACK_SIZE_sensors      1024
#define STACK_SIZE_NVM          1024

/* Prioridades (menor número = mayor prioridad) */
#define PRIORIDAD_RX            2
#define PRIO_TASK_control       4
#define PRIORIDAD_TX            5
#define PRIO_TASK_diagnostic    6
#define PRIO_TASK_sensors       7
#define PRIO_TASK_NVM           8

K_THREAD_STACK_DEFINE(stack_diagnostic, STACK_SIZE_diagnostic);
K_THREAD_STACK_DEFINE(stack_control, STACK_SIZE_control);
K_THREAD_STACK_DEFINE(stack_comm_rx, STACK_SIZE_RX);
K_THREAD_STACK_DEFINE(stack_comm_tx, STACK_SIZE_TX);
K_THREAD_STACK_DEFINE(stack_sensors, STACK_SIZE_sensors);
K_THREAD_STACK_DEFINE(stack_nvm, STACK_SIZE_NVM);

static struct k_thread thread_diagnostic_data;
static struct k_thread thread_control_data;
static struct k_thread thread_comm_rx_data;
static struct k_thread thread_comm_tx_data;
static struct k_thread thread_sensors_data;
static struct k_thread thread_nvm_data;

/* Cola IPC del RTE entre Control (ASW) y TX (BSW) */
#define ACC_MSG_MAX_LEN 64
struct acc_tx_msg {
    uint8_t payload[ACC_MSG_MAX_LEN];
    size_t len;
};

K_MSGQ_DEFINE(rte_acc_tx_msgq, sizeof(struct acc_tx_msg), 4, 4);

/* Hilo 1: Diagnóstico UDS */
void OsTask_diagnostic(void *p1, void *p2, void *p3)
{
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    while (1) {
        k_msleep(500);
    }
}

/* Hilo 2: Control ACC con PID en ASW (50 ms) */
void OsTask_control(void *p1, void *p2, void *p3)
{
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    static uint8_t alive_cnt = 0U;
    static uint8_t diag_div  = 0U;

    while (1) {
        /* 1. Botón ACC (PTD1 condicionado a Ignición en PTB1) */
        Controles_ProcesarBotonAcc();

        /* 2. Entradas de hardware: potenciómetro y sensores fusionados */
        uint16_t pot_raw = 0U;
        uint8_t manual_speed_kmh = IoHwAb_ReadManualSpeedKmh(&pot_raw);

        bool real_target = false;
        uint16_t fused_cm = Sensors_GetFusedDistanceCm(&real_target);
        uint8_t dist_m = real_target ? (uint8_t)((fused_cm + 50U) / 100U) : 0U;

        /* 3. Paso del controlador PID en el ASW (condicionado a Ignición ON) */
        bool ign_on = Ignition_IsOn();
        Asw_AccInputs_t asw_in = {
            .ignition_on       = ign_on,
            .acc_active        = (g_AccToClusterSignals.acc_state == ACC_STATE_ACTIVE),
            .manual_speed_kmh  = manual_speed_kmh,
            .set_speed_req_kmh = g_ClusterToAccCommands.set_speed_req_kmh,
            .gap_level_req     = g_ClusterToAccCommands.gap_level_req,
            .target_detected   = real_target,
            .fused_dist_cm     = fused_cm,
        };
        Asw_AccOutputs_t asw_out;
        ASW_AccPid_Step(&asw_in, &asw_out);

        /* 4. Actuación sobre hardware físico (bocina PTB3 y L298N IN1 en PTC1) */
        IoHwAb_SetAlarmBuzzer(asw_out.buzzer_cmd);
        IoHwAb_SetCruiseMotorEnable(asw_out.motor_in1_cmd);

        /* 5. Empaquetado de señales CAN 0x180 y telemetría 0x181 */
        uint8_t flags = real_target ? ACC_FLAG_TARGET_DETECTED : 0U;
        if (asw_out.collision_alarm) {
            flags |= ACC_FLAG_FCW_BRAKE_ALERT;
        }

        g_AccToClusterSignals.vehicle_speed_kmh = asw_out.vehicle_speed_kmh;
        g_AccToClusterSignals.set_speed_kmh     = asw_out.set_speed_active_kmh;
        g_AccToClusterSignals.target_distance_m = dist_m;
        g_AccToClusterSignals.time_gap_level    = g_ClusterToAccCommands.gap_level_req;
        g_AccToClusterSignals.motor_pwm_duty    = asw_out.throttle_cmd_pct;
        g_AccToClusterSignals.warning_flags     = flags;

        g_AccSensorTelemetry.throttle_cmd_pct   = asw_out.throttle_cmd_pct;
        g_AccSensorTelemetry.brake_cmd_pct      = asw_out.brake_cmd_pct;

        alive_cnt = (uint8_t)((alive_cnt + 1U) & 0x0FU);
        g_AccToClusterSignals.alive_crc = Acc_ComputeAliveCrc(
            (const Acc_ClusterSignals_t *)&g_AccToClusterSignals, alive_cnt);

        /* Log de telemetría PID cada 500 ms */
        if (++diag_div >= 10U) {
            diag_div = 0U;
            printk("[ACC-PID] IGN:%u | Pot:%4u(%3u) | Vel:%3u/Ref:%3u | Thr:%3u%% Brk:%3u%% | Dist:%4u cm | ACC:%u IN1:%u Buz:%u\n",
                   ign_on ? 1U : 0U,
                   pot_raw,
                   manual_speed_kmh,
                   asw_out.vehicle_speed_kmh,
                   asw_out.effective_target_kmh,
                   asw_out.throttle_cmd_pct,
                   asw_out.brake_cmd_pct,
                   real_target ? fused_cm : 9999U,
                   g_AccToClusterSignals.acc_state,
                   asw_out.motor_in1_cmd ? 1U : 0U,
                   asw_out.collision_alarm ? 1U : 0U);
        }

        k_msleep(50);
    }
}

/* Hilo 3: Comunicación CAN RX */
void OsTask_comm_rx(void *p1, void *p2, void *p3)
{
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    while (1) {
        CanIf_PollUdsRx();
    }
}

/* Hilo 4: Comunicación CAN TX */
void OsTask_comm_tx(void *p1, void *p2, void *p3)
{
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    uint8_t tx_snapshot[8];
    PduInfoType acc_pdu = {
        .SduDataPtr = tx_snapshot,
        .SduLength  = 8
    };
    uint8_t telem_div = 0U;

    while (1) {
        /* 0x180 cada 50 ms */
        memcpy(tx_snapshot, (const void *)&g_AccToClusterSignals, 8);
        CanIf_Transmit(PDU_ID_TX_ACC_CLUSTER_STATUS, &acc_pdu);

        /* 0x181 cada 100 ms */
        if ((telem_div++ % 2U) == 0U) {
            uint8_t telem_buf[sizeof(Acc_Sensor_Telemetry_Msg_t)];
            memcpy(telem_buf, (const void *)&g_AccSensorTelemetry, sizeof(telem_buf));

            PduInfoType telem_pdu = {
                .SduDataPtr = telem_buf,
                .SduLength  = sizeof(telem_buf)
            };
            CanIf_Transmit(PDU_ID_TX_ACC_SENSOR_TELEMETRY, &telem_pdu);
        }

        k_msleep(50);
    }
}

/* Hilo 5: Lectura y fusión de sensores (TFmini Plus + JSN-SR04T cada 50 ms) */
void OsTask_sensors(void *p1, void *p2, void *p3)
{
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    while (1) {
        Sensors_UpdateFusion_50ms();
        k_msleep(50);
    }
}

/* Hilo 6: Memoria No Volátil (NVM) */
void OsTask_Nvm(void *p1, void *p2, void *p3)
{
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    while (1) {
        k_msleep(500);
    }
}

void Rte_Start(void)
{
    if (Nvm_InitAndLoadVIN() != 0) {
        printk("[RTE] Advertencia: No se pudo montar NVS, usando VIN default en RAM\n");
    }

    if (CanIf_Init() != 0) {
        printk("[RTE] Fallo critico al inicializar CanIf\n");
        return;
    }

    Sensors_And_Ignition_Init();
    Controles_Init();
    IoHwAb_Init();
    ASW_AccPid_Init();

    k_tid_t tid_diagnostic = k_thread_create(&thread_diagnostic_data, stack_diagnostic,
                                             K_THREAD_STACK_SIZEOF(stack_diagnostic),
                                             OsTask_diagnostic, NULL, NULL, NULL,
                                             PRIO_TASK_diagnostic, 0, K_NO_WAIT);
    k_thread_name_set(tid_diagnostic, "Task_diagnostic");

    k_tid_t tid_control = k_thread_create(&thread_control_data, stack_control,
                                          K_THREAD_STACK_SIZEOF(stack_control),
                                          OsTask_control, NULL, NULL, NULL,
                                          PRIO_TASK_control, 0, K_NO_WAIT);
    k_thread_name_set(tid_control, "Task_control");

    k_tid_t tid_rx = k_thread_create(&thread_comm_rx_data, stack_comm_rx,
                                     K_THREAD_STACK_SIZEOF(stack_comm_rx),
                                     OsTask_comm_rx, NULL, NULL, NULL,
                                     PRIORIDAD_RX, 0, K_NO_WAIT);
    k_thread_name_set(tid_rx, "Task_RX");

    k_tid_t tid_tx = k_thread_create(&thread_comm_tx_data, stack_comm_tx,
                                     K_THREAD_STACK_SIZEOF(stack_comm_tx),
                                     OsTask_comm_tx, NULL, NULL, NULL,
                                     PRIORIDAD_TX, 0, K_NO_WAIT);
    k_thread_name_set(tid_tx, "Task_TX");

    k_tid_t tid_sensors = k_thread_create(&thread_sensors_data, stack_sensors,
                                          K_THREAD_STACK_SIZEOF(stack_sensors),
                                          OsTask_sensors, NULL, NULL, NULL,
                                          PRIO_TASK_sensors, 0, K_NO_WAIT);
    k_thread_name_set(tid_sensors, "Task_sensors");

    k_tid_t tid_nvm = k_thread_create(&thread_nvm_data, stack_nvm,
                                      K_THREAD_STACK_SIZEOF(stack_nvm),
                                      OsTask_Nvm, NULL, NULL, NULL,
                                      PRIO_TASK_NVM, 0, K_NO_WAIT);
    k_thread_name_set(tid_nvm, "Task_NVM");
}