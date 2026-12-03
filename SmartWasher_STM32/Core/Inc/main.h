/* main.h - Smart Washing Machine, STM32F103C6 (Proteus 8 / STM32CubeIDE 2.x)
 * Khai báo chân theo đúng tên đặt trong STM32CubeMX (User Label). */
#ifndef __MAIN_H
#define __MAIN_H
#ifdef __cplusplus
extern "C" {
#endif

#include "stm32f1xx_hal.h"

/* USER CODE BEGIN EM */
extern ADC_HandleTypeDef hadc1;
extern TIM_HandleTypeDef htim3;
extern UART_HandleTypeDef huart1;
void app_setup(void);   /* washer_app (C++) */
void app_loop(void);
/* USER CODE END EM */

void HAL_TIM_MspPostInit(TIM_HandleTypeDef *htim);
void Error_Handler(void);

/* Private defines -----------------------------------------------------------*/
#define BTN_ADC_Pin     GPIO_PIN_0   /* PA0  ADC1_IN0  thang 5 nut          */
#define LM35_Pin        GPIO_PIN_1   /* PA1  ADC1_IN1  LM35                 */
#define POT_Pin         GPIO_PIN_2   /* PA2  ADC1_IN2  bien tro toc do      */
#define DOOR_Pin        GPIO_PIN_3   /* PA3  GPIO_Input pull-up: cong tac cua */
#define MOTOR_PWM_Pin   GPIO_PIN_6   /* PA6  TIM3_CH1  -> L293D EN1         */
#define LCD_RS_Pin      GPIO_PIN_0   /* PB0 */
#define LCD_E_Pin       GPIO_PIN_1   /* PB1 */
#define VALVE_Pin       GPIO_PIN_5   /* PB5  LED van nuoc   */
#define PUMP_Pin        GPIO_PIN_6   /* PB6  LED bom xa     */
#define HEATER_Pin      GPIO_PIN_7   /* PB7  LED dien tro   */
#define FAN_Pin         GPIO_PIN_8   /* PB8  LED quat       */
#define BUZZER_Pin      GPIO_PIN_9   /* PB9  coi            */
#define LED_GREEN_Pin   GPIO_PIN_10  /* PB10 LED xanh       */
#define LED_RED_Pin     GPIO_PIN_11  /* PB11 LED do (loi)   */
#define LCD_D4_Pin      GPIO_PIN_12  /* PB12 */
#define LCD_D5_Pin      GPIO_PIN_13  /* PB13 */
#define LCD_D6_Pin      GPIO_PIN_14  /* PB14 */
#define LCD_D7_Pin      GPIO_PIN_15  /* PB15 */

#ifdef __cplusplus
}
#endif
#endif /* __MAIN_H */
