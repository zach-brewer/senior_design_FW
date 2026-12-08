/**
  ******************************************************************************
  * @file    app_fsm.h
  * @brief   finite state machine application
  ******************************************************************************
  *          Author: Zach Brewer
  *             
  ******************************************************************************
  */
  /**
----- STATE MACHINE LOGIC -----
STATE_IDLE: 
    - Wait system to be armed    
    - transition to STATE_WAIT_FOR_TRIGGER
STATE_WAIT_FOR_TRIGGER:
    - Wait for all microphones to trigger
    - When all microphones have triggered, transition to STATE_TRIGGERED
STATE_TRIGGERED:
    - Wait for command to send timestamps
    - If command received, send timestamps and transition to STATE_IDLE (or maybe wait for trigger)
STATE_ERROR:
    - Still able to poll status,
    - if maybe able to recover and transistion to idle
    - maybe also just reset system to recover
  */

#ifndef __APP_FSM_H__
#define __APP_FSM_H__

#include "result.h"  
#include <stdint.h>
#include "cmd_ctrl.h"
#include "capture.h"

#ifdef __cplusplus
extern "C" {
#endif


#define CAPTURE_FIRST_SHOT_TIMEOUT_MS  60000U
#define CAPTURE_TIMEOUT_MS              5000U
#define CAPTURE_REFRACTORY_MS             45U
#define CAPUTURE_NOISE_GATE              300U

typedef enum{
    STATE_IDLE = 0,
    STATE_WAIT_FOR_TRIGGER = 1,
    STATE_TRIGGERED = 2,
    STATE_REFRACTORY = 3,
    STATE_ERROR = -1,
} FSMState_t;

typedef struct
{
    uint32_t timestamps[NUM_CHANNELS];
    uint8_t active_mask;

} CaptureEvent_t;




Result_t AppFSM_Initialize(void);
Result_t AppFSM_Update(void);
Result_t AppFSM_ProcessCommand(scpiCommand_t cmd, uint32_t arg);
FSMState_t AppFSM_GetState(void);
Result_t AppFSM_GetLastError(void);

uint8_t AppFSM_GetEventCount(void);

Result_t AppFSM_GetEvent(uint8_t index, CaptureEvent_t *event);
Result_t AppFSM_ClearEvents(void);
uint8_t AppFSM_IsBufferFull(void);


#ifdef __cplusplus
}
#endif

#endif /* __APP_FSM_H__ */