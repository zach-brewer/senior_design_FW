/**
  ******************************************************************************
  * @file    cmd_ctrl.h
  * @brief   Command/control definitions shared by app_fsm and protocol layers.
  ******************************************************************************
  *          Author: Zach Brewer
  *
  * CHANGE: COM_TERMINAL set to 0.
  *   The UART/serial terminal (Terminal_Init, Terminal_Poll, printf replies) is
  *   now completely disabled.  All command processing and responses go over the
  *   W5500 Ethernet/TCP link via network.c / protocol.c.
  ******************************************************************************
  */

#ifndef __CMD_CTRL_H__
#define __CMD_CTRL_H__

#include "result.h"
#include <stdint.h>

/* Set to 0 — UART terminal is disabled; Ethernet/TCP is the only interface. */
#define COM_TERMINAL 0

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CMD_NONE          = 0x00,
    CMD_ARM_SYSTEM    = 0x01,
    CMD_SET_DAC       = 0x02,
    CMD_QUERY_DAC     = 0x03,
    CMD_SEND_TIME     = 0x04,
    CMD_STATUS        = 0x05,
    CMD_RECOVER       = 0x06,
    CMD_RESET         = 0x07,
} scpiCommand_t;

#if COM_TERMINAL
Result_t Terminal_Init(void);
void Terminal_Poll(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* __CMD_CTRL_H__ */
