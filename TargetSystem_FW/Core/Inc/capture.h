/**
  ******************************************************************************
  * @file    capture.h
  * @brief   Input Capture Helper File
  ******************************************************************************
  *          Author: Zach Brewer
  *             
  ******************************************************************************
  */
#ifndef CAPTURE_H
#define CAPTURE_H

#include <stdint.h>
#include "result.h"
#include "tim.h"


#define NUM_CHANNELS    4U
#define MAX_SHOTS       16U

#define CAPTURE_CH1_MASK 0x01U
#define CAPTURE_CH2_MASK 0x02U
#define CAPTURE_CH3_MASK 0x04U
#define CAPTURE_CH4_MASK 0x08U
#define CAPTURE_MASK     0x0FU

/**
 * @brief Stores the status of the capture for easy access
 * 
 */
typedef struct
{
    volatile uint8_t capture_armed;
    volatile uint8_t capture_complete;
    volatile uint32_t timestamps[NUM_CHANNELS];
    volatile uint8_t captured;
    volatile uint8_t active_mask;
    volatile uint8_t error;

} CaptureStatus_t;


/**
 * @brief Initializes capture
 * 
 * @return Result_t 
 */
Result_t Capture_Initialize(void);
/**
 * @brief Starts capture
 * 
 * @param channel_mask sets the channel mask to determine the number of microphones
 * @return Result_t 
 */
Result_t Capture_Start(uint8_t channel_mask);

/**
 * @brief stops the capture
 * 
 * @return Result_t 
 */
Result_t Capture_Stop(void);

/**
 * @brief query if the capture is complete
 * 
 * @return uint8_t 
 */
uint8_t Capture_IsComplete(void);
/**
 * @brief Copy status_t into pointer reference
 * 
 * @param stat external status reference
 * @return Result_t 
 */
Result_t Capture_GetStatus(CaptureStatus_t *stat);

/**
 * @brief Overwrite TIM2 ISR to handle callback
 * 
 * @param htim Timer that caused the interupt. Should always be TIM2
 */
void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim);


#endif