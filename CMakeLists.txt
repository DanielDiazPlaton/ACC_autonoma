# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.28.0)
set(DTC_OVERLAY_FILE "${CMAKE_CURRENT_SOURCE_DIR}/boards/frdm_mcxw71.overlay")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project(blinky)

target_include_directories(app PRIVATE
    ASW
    ASW/DIAG
    RTE
    BSW/Comm
    BSW/MCAL
    BSW/MOTOR
    BSW/Direccion
    BSW/DCM/DSL
    BSW/NVM
    BSW/DCM/DSD
    BSW/DCM/DSP
    BSW/IO
    BSW/Sensors
)

target_sources(app PRIVATE
    src/main.c
    ASW/controles.c
    ASW/ASW_AccPid.c
    RTE/Rte_OS.c
    RTE/Acc_Signals.c
    BSW/Comm/Can_mis.c
    BSW/DCM/Dcm.c
    BSW/MCAL/gpio_mcal.c
    BSW/IO/IoHwAb_Acc.c
    BSW/MOTOR/motor.c
    BSW/MCAL/pwm_mcal.c
    BSW/Direccion/Direccion.c
    BSW/DCM/DSL/DSL.c
    BSW/Comm/CanIf.c
    BSW/NVM/Nvm_Manager.c
    BSW/DCM/DSD/DSD.c
    BSW/DCM/DSP/DSP.c
    ASW/DIAG/diag_read.c
    BSW/IO/Ignition_Drv.c
    BSW/Sensors/Ultrasonic_Drv.c
    BSW/Sensors/Lidar_Drv.c
    BSW/Sensors/Lidar_Sim_Drv.c
    BSW/Sensors/Sensors_Mgr.c
)
