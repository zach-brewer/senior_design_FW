/* USER CODE BEGIN Header */
/**
 ******************************************************************************
 * @file           : main.c
 * @brief          : TDOA four-mic capture firmware — TCP edition (DaughterBoard REV2)
 ******************************************************************************
 *
 * Merged from IC_Firmware_complete (working ethernet) + DaughterBoard_REV2 IOC
 * -------------------------------------------------------------------------
 * Changes vs. IC_Firmware_complete (working board)
 * -------------------------------------------------------------------------
 * 1. Peripheral inits updated for REV2 pinout:
 *      - COMP1, COMP4, COMP5, COMP6  (was COMP1, COMP2, COMP3, COMP4)
 *      - DAC3 + DAC4                 (was DAC3 only)
 *      - TIM2 only                   (TIM5 removed)
 * 2. DAC4 channels started in USER CODE BEGIN 2 so COMP5/COMP6 have
 *    their comparator reference voltage from power-on.
 * 3. HAL_COMP_Start called for hcomp1/4/5/6.
 * 4. BSP_COM_Init / BSP_LED_Init removed — COM_TERMINAL is 0 in
 *    cmd_ctrl.h, all I/O goes over Ethernet/TCP.
 *
 * Ethernet code is UNCHANGED from working firmware.
 ******************************************************************************
 */
/* USER CODE END Header */

/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "comp.h"
#include "dac.h"
#include "spi.h"
#include "tim.h"
#include "gpio.h"

/* USER CODE BEGIN Includes */
#include "app_fsm.h"
#include "capture.h"
#include "network.h"   /* Network_Init, Network_ConnectBlocking, Network_Poll */
#include "protocol.h"  /* Protocol_SendLine                                   */
#include "result.h"
#include <stdio.h>     /* snprintf                                             */
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */
/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN PV */
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/**
 * @brief Send a human-readable log message to the backend terminal.
 *
 * Prefixes the message with "log " so tcp_listener.py routes it to the
 * on_log callback, which emits a "nucleo_log" Socket.IO event displayed in
 * the website's terminal panel.  Safe to call before Network_Connect() —
 * Protocol_SendLine() returns false silently when the socket is not yet open.
 */
static void net_log(const char *msg)
{
    char buf[128];
    snprintf(buf, sizeof(buf), "log %s", msg);
    Protocol_SendLine(buf);
}

/**
 * @brief Send a formatted log message to the backend terminal.
 *
 * Convenience wrapper for a single uint32 value appended to a prefix string.
 * e.g. net_log_u32("Event stored: ", count)  →  "log Event stored: 3"
 */
static void net_log_u32(const char *prefix, uint32_t value)
{
    char buf[128];
    snprintf(buf, sizeof(buf), "log %s%lu", prefix, (unsigned long)value);
    Protocol_SendLine(buf);
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{
  /* USER CODE BEGIN 1 */
  /* USER CODE END 1 */

  /* MCU Configuration -------------------------------------------------------*/
  HAL_Init();

  /* USER CODE BEGIN Init */
  /* USER CODE END Init */

  SystemClock_Config();

  /* USER CODE BEGIN SysInit */
  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_COMP1_Init();
  MX_COMP4_Init();
  MX_COMP5_Init();
  MX_COMP6_Init();
  MX_DAC3_Init();
  MX_DAC4_Init();
  MX_SPI3_Init();
  MX_TIM2_Init();

  /* USER CODE BEGIN 2 */

  /* Start DAC3 — provides VREF for COMP1 (BL) and COMP4 (TL) */
  if (HAL_DAC_Start(&hdac3, DAC_CHANNEL_1) != HAL_OK) Error_Handler();
  if (HAL_DAC_Start(&hdac3, DAC_CHANNEL_2) != HAL_OK) Error_Handler();

  /* Start DAC4 — provides VREF for COMP5 (TR) and COMP6 (BR) */
  if (HAL_DAC_Start(&hdac4, DAC_CHANNEL_1) != HAL_OK) Error_Handler();
  if (HAL_DAC_Start(&hdac4, DAC_CHANNEL_2) != HAL_OK) Error_Handler();

  /* Apply threshold to all four comparator references (1750 mV) */
  if (DAC_SetThreshold_mV(1750U) != R_Ok) Error_Handler();

  if (HAL_COMP_Start(&hcomp1) != HAL_OK) Error_Handler();
  if (HAL_COMP_Start(&hcomp4) != HAL_OK) Error_Handler();
  if (HAL_COMP_Start(&hcomp5) != HAL_OK) Error_Handler();
  if (HAL_COMP_Start(&hcomp6) != HAL_OK) Error_Handler();

  /* Note: BSP_COM_Init / BSP_LED_Init intentionally removed.
   * COM_TERMINAL is 0; all I/O goes over Ethernet/TCP. */

  if (AppFSM_Initialize() != R_Ok) Error_Handler();

  /* Initialise the W5500 Ethernet chip.
   * Network_Init() returns false if VERSIONR != 0x04 — meaning SPI isn't
   * reaching the chip (wrong wiring, chip absent, etc.).  Spin forever so
   * a debugger can catch it rather than silently failing. */
  if (!Network_Init()) Error_Handler();

  /* Connect to the PC backend.  Retries indefinitely — safe to power the
   * Nucleo before starting the Python server. */
  Network_ConnectBlocking();

  /* USER CODE END 2 */

  /* USER CODE BEGIN WHILE */

  /* Announce startup over TCP — these appear in the website terminal */
  net_log("TDOA firmware -- TCP mode (DaughterBoard REV2)");
  net_log("Connected to backend. Waiting for arm command.");

  FSMState_t last_state = AppFSM_GetState();

  while (1)
  {
    /* Poll the TCP socket for incoming commands */
    Network_Poll();

    /* Advance the capture / trigger state machine */
    AppFSM_Update();

    /* React to FSM state transitions */
    FSMState_t current_state = AppFSM_GetState();
    if (current_state != last_state)
    {
      /* ----------------------------------------------------------------
       * STATE_REFRACTORY — capture just completed and the event was stored.
       *
       * NOTE: STATE_TRIGGERED is defined in the FSM enum but is NEVER
       * entered — the FSM transitions directly WAIT_FOR_TRIGGER →
       * REFRACTORY.  Shot data must be sent here, not on TRIGGERED.
       *
       * Read timestamps from the event buffer (not Capture_GetStatus,
       * which is zeroed by the next Capture_Start call).
       *
       * Send a bare "<m1> <m2> <m3> <m4>\n" line so the backend's
       * tcp_listener._handle_shot() can parse it and feed the correlator.
       * ---------------------------------------------------------------- */
      if (current_state == STATE_REFRACTORY)
      {
        uint8_t count = AppFSM_GetEventCount();
        CaptureEvent_t shot_event = {0};
        if (count > 0U &&
            AppFSM_GetEvent((uint8_t)(count - 1U), &shot_event) == R_Ok)
        {
          char shot_line[64];
          snprintf(shot_line, sizeof(shot_line),
                   "%lu %lu %lu %lu",
                   (unsigned long)shot_event.timestamps[0],
                   (unsigned long)shot_event.timestamps[1],
                   (unsigned long)shot_event.timestamps[2],
                   (unsigned long)shot_event.timestamps[3]);
          Protocol_SendLine(shot_line);
          net_log_u32("Event stored: ", (uint32_t)count);
        }
        else
        {
          net_log("Capture complete but event read failed");
        }
      }
      else if (current_state == STATE_IDLE && AppFSM_IsBufferFull())
      {
        net_log("Buffer full. Acquisition stopped.");
      }
      else if (current_state == STATE_IDLE && last_state != STATE_IDLE)
      {
        net_log("DISARMED");
      }
      else if (current_state == STATE_ERROR)
      {
        char err_buf[64];
        snprintf(err_buf, sizeof(err_buf),
                 "log ERROR FSM=%d", (int)AppFSM_GetLastError());
        Protocol_SendLine(err_buf);
      }

      last_state = current_state;
    }

    /* USER CODE END WHILE */
    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1_BOOST);

  RCC_OscInitStruct.OscillatorType      = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState            = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState        = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource       = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM            = RCC_PLLM_DIV4;
  RCC_OscInitStruct.PLL.PLLN            = 85;
  RCC_OscInitStruct.PLL.PLLP            = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ            = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR            = RCC_PLLR_DIV2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK) Error_Handler();

  RCC_ClkInitStruct.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK
                                   | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider  = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;
  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
    Error_Handler();
}

/* USER CODE BEGIN 4 */
/* USER CODE END 4 */

/**
  * @brief  Error handler — disable interrupts and spin forever.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  __disable_irq();
  while (1) {}
  /* USER CODE END Error_Handler_Debug */
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  (void)file; (void)line;
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
