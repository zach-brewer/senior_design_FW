#include "app_fsm.h"
#include "capture.h"
#include "dac.h"
#include "main.h"
#include "result.h"
#include "stm32g4xx_hal.h"

static FSMState_t current_state = STATE_IDLE;
static Result_t last_error = R_Ok;
//static uint32_t capture_start_tick = 0U;

static CaptureEvent_t event_buffer[MAX_SHOTS];

static uint8_t event_count = 0U;
static uint8_t event_buffer_full = 0U;

static uint8_t active_channel_mask = 0U;

static uint32_t last_event_tick = 0U;
static uint32_t refractory_start_tick = 0U;

static uint32_t arm_start_tick = 0U;

static uint8_t first_event_received = 0U;

static Result_t store_event(const CaptureStatus_t *capture)
{
  if(capture == NULL)
    return R_InvalidArgument;
  if (event_count >= MAX_SHOTS)
    return R_Busy;
  if (capture->capture_complete == 0 || capture->active_mask == 0
      || (capture->captured & capture->active_mask) != capture->active_mask)
      {
        return R_InvalidState;
      }
  CaptureEvent_t *event = &event_buffer[event_count];
  event->active_mask = capture->active_mask;
  for(uint8_t i = 0; i< NUM_CHANNELS; i++)
  {
    event->timestamps[i] = capture->timestamps[i];
  }
  event_count++;
  return R_Ok;
}

static Result_t enter_error(Result_t error) {
  Result_t stop_res = Capture_Stop();

  current_state = STATE_ERROR;

  if (stop_res != R_Ok)
    last_error = stop_res;
  else
    last_error = error;

  return last_error;
}

static Result_t recover_to_idle() {
  Result_t res = Capture_Stop();
  if (res != R_Ok)
    return enter_error(res);
  res = AppFSM_Initialize();
  return res;
}

Result_t AppFSM_Initialize(void) {
  current_state = STATE_IDLE;
  last_error = R_Ok;
  //capture_start_tick = 0U;
  event_count = 0;
  event_buffer_full = 0;
  active_channel_mask = 0;
  last_event_tick = 0;
  refractory_start_tick = 0;
  arm_start_tick = 0;
  first_event_received = 0;

  Result_t res = Capture_Initialize();
  if (res != R_Ok) {
    current_state = STATE_ERROR;
    last_error = res;
  }
  return res;
}

Result_t AppFSM_Update(void) {
  CaptureStatus_t capture_status;
  Result_t res;
  uint32_t now = HAL_GetTick();
  if (current_state != STATE_WAIT_FOR_TRIGGER && current_state != STATE_REFRACTORY)
    return R_Ok;


  switch(current_state){
    case STATE_WAIT_FOR_TRIGGER:
      res = Capture_GetStatus(&capture_status);
      if (res != R_Ok)
        return enter_error(res);
      if (capture_status.error != 0U)
        return enter_error(R_TimerError);
      if (capture_status.capture_complete != 0U &&
          capture_status.active_mask != 0U &&
          (capture_status.captured & capture_status.active_mask) ==
              capture_status.active_mask) {
        res = store_event(&capture_status);
        if (res != R_Ok)
          return enter_error(res);
        first_event_received = 1;
        last_event_tick = now;
        res = Capture_Stop();
        if (res != R_Ok)
                return enter_error(res);
        if (event_count >= MAX_SHOTS)
        {
          event_buffer_full = 1;
          current_state = STATE_IDLE;
          return R_Ok;
        }
        refractory_start_tick = now;
        current_state = STATE_REFRACTORY;
      }
      break;
    case STATE_REFRACTORY:
      if ((uint32_t)(now - refractory_start_tick) >= CAPTURE_REFRACTORY_MS)
      {
        res = Capture_Start(active_channel_mask);
        if(res != R_Ok)
          return enter_error(res);
        current_state = STATE_WAIT_FOR_TRIGGER;
      }
      break;
    default:
      return enter_error(R_InvalidState);
    
  }
  if (first_event_received == 0)
  {
    if ((uint32_t)(now -arm_start_tick) >= CAPTURE_FIRST_SHOT_TIMEOUT_MS)
    {
      res = Capture_Stop();

      if(res != R_Ok)
        return enter_error(res);
      current_state = STATE_IDLE;
      return R_Ok;
    }
  }
  else 
  {
    if ((uint32_t)(now - last_event_tick) >= CAPTURE_TIMEOUT_MS)
    {
      res = Capture_Stop();
      if(res != R_Ok)
        return enter_error(res);

      current_state = STATE_IDLE;

      return R_Ok;
    }
  }
  return R_Ok;
}

Result_t AppFSM_ProcessCommand(scpiCommand_t cmd, uint32_t arg) {
  Result_t res = AppFSM_Update();

  if (res != R_Ok && cmd != CMD_STATUS && cmd != CMD_QUERY_DAC &&
      cmd != CMD_RECOVER && cmd != CMD_RESET) {
    return res;
  }
  /* Diagnostic commands are available in every state. */
  if (cmd == CMD_STATUS)
    return R_Ok;

  /* Recovery and reboot must be available in the error state. */
  if (cmd == CMD_RECOVER)
    return recover_to_idle();

  if (cmd == CMD_RESET) {
    NVIC_SystemReset();
    return R_Ok; /* Normally never reached. */
  }

  /* Permit DAC queries, but block state-changing commands on error. */
  if (current_state == STATE_ERROR && cmd != CMD_QUERY_DAC)
    return R_InvalidState;

  if (cmd == CMD_NONE)
    return R_InvalidCMD;

  switch (cmd) {
  case CMD_ARM_SYSTEM:
    if (current_state != STATE_IDLE) {
      return R_InvalidState;
    }
    if (event_count != 0U)
    {
      return R_Busy;
    }
    if (arg == 0U || (arg & ~((uint32_t)CAPTURE_MASK)) != 0U) {
      return R_InvalidArgument;
    }
    active_channel_mask = (uint8_t)arg;
    event_buffer_full = 0;
    res = Capture_Start(active_channel_mask);


    if (res != R_Ok)
      return enter_error(res);

    arm_start_tick = HAL_GetTick();
    last_event_tick = arm_start_tick;
    first_event_received = 0;

    current_state = STATE_WAIT_FOR_TRIGGER;
    last_error = R_Ok;

    return R_Ok;

  case CMD_SEND_TIME:
    if (event_count == 0)
      return R_InvalidState;
    return R_Ok;
  case CMD_SET_DAC:
    if (current_state != STATE_IDLE)
      return R_Busy;
    return DAC_SetThreshold_mV(arg);
  case CMD_QUERY_DAC:
    return R_Ok;
  case CMD_STATUS:
    return R_Ok;
  default:
    return R_InvalidCMD;
  }
}
FSMState_t AppFSM_GetState(void) { return current_state; }

Result_t AppFSM_GetLastError(void) { return last_error; }

uint8_t AppFSM_GetEventCount(void) { return event_count; }

Result_t AppFSM_GetEvent(uint8_t index, CaptureEvent_t *event)
{
  if (event == NULL)
    return R_InvalidArgument;

  if (index >= event_count)
    return R_InvalidArgument;
  *event = event_buffer[index];
  return R_Ok;
}

Result_t AppFSM_ClearEvents(void)
{
  event_count = 0;
  event_buffer_full = 0;
  return R_Ok;

}
uint8_t AppFSM_IsBufferFull(void)
{
  return event_buffer_full;
}