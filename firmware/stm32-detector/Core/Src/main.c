/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "secrets.h"        /* HMAC_KEY — tajna, nikad u git (vidi secrets.example.h) */
#include "hmac_sha256.h"    /* eids_mac_trunc_hex() — Core/Inc */
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define EXPECTED_DEVICE_ID "01"
#define RATE_WINDOW_MS 1000
#define RATE_MAX_MSGS 5
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
UART_HandleTypeDef huart1;
UART_HandleTypeDef huart2;

/* USER CODE BEGIN PV */
static uint8_t rx_byte;
static char line[96];
static uint8_t line_len = 0;
static volatile uint8_t line_ready = 0;
static char ready_buf[96];

static uint32_t last_seq = 0;
static uint8_t seq_known = 0;
static uint32_t rate_window_start = 0;
static uint16_t rate_window_count = 0;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_USART1_UART_Init(void);
static void MX_USART2_UART_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
static uint16_t crc16(const char *s) {
  uint16_t crc = 0xFFFF;
  while (*s) {
    crc ^= (uint16_t)(*s++) << 8;
    for (uint8_t i = 0; i < 8; i++)
      crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : (crc << 1);
  }
  return crc;
}

static void send_event(const char *txt) {
  HAL_UART_Transmit(&huart2, (uint8_t *)txt, strlen(txt), 100);
}

static int split_fields(char *msg, char *fields[], int max_fields) {
  int n = 0;
  char *cur = msg;
  for (;;) {
    char *semi = strchr(cur, ';');
    if (semi) { *semi = 0; }
    if (n < max_fields) { fields[n] = cur; }
    n++;
    if (!semi) { break; }
    cur = semi + 1;
  }
  return n;
}

/* Potpisuje event liniju: MAC = HMAC-SHA256(key, deo_linije_pre_"MAC=")[:4 bajta]
   -> 8 hex karaktera. Isti rezultat daju tools/crc16_hmac_ref.py (Python),
   ESP32 eidsVerifyMac() i Go backend macMatches(). */
static void send_event_signed(const char *body) {
  char out[160];
  char mac[9];
  eids_mac_trunc_hex(HMAC_KEY, body, mac);
  snprintf(out, sizeof(out), "%s;MAC=%s\n", body, mac);
  send_event(out);
}

static void process_line(char *msg) {
  char out[160];
  char *p = strstr(msg, ";CRC=");
  if (!p) {
    HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_8);
    send_event_signed("EVT=REJECT;REASON=MALFORMED");
    return;
  }
  uint16_t rx_crc = (uint16_t)strtoul(p + 5, NULL, 16);
  *p = 0;

  if (crc16(msg) != rx_crc) {
    HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_8);
    snprintf(out, sizeof(out), "EVT=REJECT;REASON=CRC;MSG=%s", msg);
    send_event_signed(out);
    return;
  }

  char tmp[96];
  strncpy(tmp, msg, sizeof(tmp) - 1);
  tmp[sizeof(tmp) - 1] = 0;
  char *fields[4];
  int nfields = split_fields(tmp, fields, 4);
  if (nfields < 4) {
    HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_8);
    send_event_signed("EVT=REJECT;REASON=MALFORMED");
    return;
  }

  /* Faza 3: provera ID-ja */
  if (strncmp(fields[0], "ID=", 3) != 0 || strcmp(fields[0] + 3, EXPECTED_DEVICE_ID) != 0) {
    HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_8);
    snprintf(out, sizeof(out), "EVT=REJECT;REASON=UNKNOWN_ID;MSG=%s", msg);
    send_event_signed(out);
    return;
  }

  /* Faza 3: detekcija replay-a preko SEQ-a */
  uint32_t seq = (uint32_t)strtoul(fields[1] + 4, NULL, 10);
  if (seq_known && seq <= last_seq) {
    HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_8);
    snprintf(out, sizeof(out), "EVT=REJECT;REASON=REPLAY;MSG=%s", msg);
    send_event_signed(out);
    return;
  }

  /* Faza 3: ogranicenje ucestalosti (flooding) */
  uint32_t tick = HAL_GetTick();
  if (tick - rate_window_start >= RATE_WINDOW_MS) {
    rate_window_start = tick;
    rate_window_count = 0;
  }
  rate_window_count++;
  if (rate_window_count > RATE_MAX_MSGS) {
    HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_8);
    snprintf(out, sizeof(out), "EVT=REJECT;REASON=RATE_LIMIT;MSG=%s", msg);
    send_event_signed(out);
    return;
  }

  /* Poruka je validna -> prihvatiti */
  last_seq = seq;
  seq_known = 1;
  HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_9);
  snprintf(out, sizeof(out), "EVT=ACCEPT;MSG=%s", msg);
  send_event_signed(out);
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart) {
  if (huart->Instance == USART1) {
    char c = (char)rx_byte;
    if (c == '\n') {
      if (line_len > 0 && !line_ready) {
        line[line_len] = 0;
        memcpy(ready_buf, line, line_len + 1);
        line_ready = 1;
      }
      line_len = 0;
    } else if (c != '\r') {
      if (line_len < sizeof(line) - 1) line[line_len++] = c;
      else line_len = 0;
    }
    HAL_UART_Receive_IT(&huart1, &rx_byte, 1);
  }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart) {
  if (huart->Instance == USART1) {
    __HAL_UART_CLEAR_OREFLAG(huart);
    HAL_UART_Receive_IT(&huart1, &rx_byte, 1);
  }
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

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_USART1_UART_Init();
  MX_USART2_UART_Init();
  /* USER CODE BEGIN 2 */
  HAL_UART_Receive_IT(&huart1, &rx_byte, 1);
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    if (line_ready) {
      process_line(ready_buf);
      line_ready = 0;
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

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL3;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_0) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief USART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 115200;  /* MORA biti isti kao BAUD u attacker.ino */
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

}

/**
  * @brief USART2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART2_UART_Init(void)
{

  /* USER CODE BEGIN USART2_Init 0 */

  /* USER CODE END USART2_Init 0 */

  /* USER CODE BEGIN USART2_Init 1 */

  /* USER CODE END USART2_Init 1 */
  huart2.Instance = USART2;
  huart2.Init.BaudRate = 115200;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = UART_PARITY_NONE;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART2_Init 2 */

  /* USER CODE END USART2_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOC, GPIO_PIN_8|GPIO_PIN_9, GPIO_PIN_RESET);

  /*Configure GPIO pins : PC8 PC9 */
  GPIO_InitStruct.Pin = GPIO_PIN_8|GPIO_PIN_9;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
