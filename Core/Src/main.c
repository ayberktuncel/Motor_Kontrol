/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Ultimate Final V25 - Dual Stall Detection
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "ssd1306_fonts.h"
#include "ssd1306.h"
#include "stdio.h"
#include "stdlib.h" // abs() fonksiyonu icin eklendi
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
ADC_HandleTypeDef hadc1;

I2C_HandleTypeDef hi2c1;

TIM_HandleTypeDef htim1;
TIM_HandleTypeDef htim2;
TIM_HandleTypeDef htim3;

/* USER CODE BEGIN PV */
typedef enum { STATE_MENU, STATE_RUNNING } SystemState;
SystemState currentSysState = STATE_MENU;
uint8_t menu_index = 0;
uint8_t view_start_index = 0; // Scrolling icin baslangic indexi

typedef enum {
    MOD_1_CW,
    MOD_2_CCW,
    MOD_3_AUTO,
    MOD_4_4Q,
    MOD_5_RESET,
    MOD_HATA
} SystemMode;

SystemMode currentMode = MOD_1_CW;
SystemMode previousMode = MOD_1_CW;

typedef enum { CW, CCW, STOP } MotorDir;
MotorDir currentDir = STOP;

uint32_t target_pwm = 0;
uint32_t current_pwm = 0;
uint32_t auto_mode_counter = 0;

uint32_t sensor_adc_value = 0;
float current_motor_amps = 0.0f;
float kilitlenme_akimi = 0.0f;
uint32_t adc_zero_offset = 2048;

volatile uint32_t son_basilma_zamani = 0;
uint32_t hata_baslangic_zamani = 0;

int16_t last_encoder_val = 0;
int16_t sanal_encoder = 0;

// Kusursuz 128 Adımlı 2 Tam Periyot Sinüs Tablosu
const int8_t sin_table_128[128] = {
    0,  1,  3,  4,  6,  7,  8, 10, 11, 12, 13, 14, 14, 15, 15, 15,
   15, 15, 15, 14, 14, 13, 12, 11, 10,  8,  7,  6,  4,  3,  1,  0,
    0, -1, -3, -4, -6, -7, -8,-10,-11,-12,-13,-14,-14,-15,-15,-15,
  -15,-15,-15,-14,-14,-13,-12,-11,-10, -8, -7, -6, -4, -3, -1,  0,
    0,  1,  3,  4,  6,  7,  8, 10, 11, 12, 13, 14, 14, 15, 15, 15,
   15, 15, 15, 14, 14, 13, 12, 11, 10,  8,  7,  6,  4,  3,  1,  0,
    0, -1, -3, -4, -6, -7, -8,-10,-11,-12,-13,-14,-14,-15,-15,-15,
  -15,-15,-15,-14,-14,-13,-12,-11,-10, -8, -7, -6, -4, -3, -1,  0
};
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_ADC1_Init(void);
static void MX_I2C1_Init(void);
static void MX_TIM1_Init(void);
static void MX_TIM2_Init(void);
static void MX_TIM3_Init(void);

/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

// giriş animasyonu
void Vektor_Ciz(int x0, int y0, int x1, int y1) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, e2;
    while (1) {
        ssd1306_DrawPixel(x0, y0, White);
        if (x0 == x1 && y0 == y1) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void Kutu_Doldur(int x, int y, int w, int h, SSD1306_COLOR color) {
    for(int i = x; i < x + w; i++) {
        for(int j = y; j < y + h; j++) {
            ssd1306_DrawPixel(i, j, color);
        }
    }
}


//Akım okuma fonksiyonu
float Gercek_Akim_Oku(uint32_t adc_sensor_degeri) {
    int32_t fark = (int32_t)adc_sensor_degeri - (int32_t)adc_zero_offset;
    if (fark < 0) fark = -fark;

    if (fark < 10) fark = 0; // V14 Kuralı: 10 birim ölü bölge

    float pin_voltaj = (float)fark * (3.3f / 4095.0f);
    float gercek_voltaj = pin_voltaj * 2.0f;
    float anlik_akim = gercek_voltaj / 0.185f;

    static float ema_akim = 0.0f;

    if (target_pwm == 0 || current_pwm < 100) {
        ema_akim = 0.0f;
        return 0.0f;
    }

    // --- KRİTİK İLAVE: SPIKE REJECTION (GÜRÜLTÜ REDDİ) ---
    // Eğer okunan anlık değer 2.5A'den büyükse, bu fiziksel olarak motor değil gürültüdür.
    if (anlik_akim > 2.5f) {
        anlik_akim = ema_akim;
    }

    // V14 Kuralı: Orijinal Hızlı EMA Filtresi (0.80 / 0.20)
    ema_akim = (ema_akim * 0.80f) + (anlik_akim * 0.20f);

    if (ema_akim < 0.05f) return 0.0f;
    return ema_akim;
}

// motor yönü ayarlama
void Set_Motor_Direction(MotorDir dir) {
    currentDir = dir;
    if (dir == CW) {
        // Fiziksel olarak ters bağlı motoru CW döndürmek için:
        HAL_GPIO_WritePin(MOTOR_IN1_GPIO_Port, MOTOR_IN1_Pin, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(MOTOR_IN2_GPIO_Port, MOTOR_IN2_Pin, GPIO_PIN_SET);
    } else if (dir == CCW) {
        // Fiziksel olarak ters bağlı motoru CCW döndürmek için:
        HAL_GPIO_WritePin(MOTOR_IN1_GPIO_Port, MOTOR_IN1_Pin, GPIO_PIN_SET);
        HAL_GPIO_WritePin(MOTOR_IN2_GPIO_Port, MOTOR_IN2_Pin, GPIO_PIN_RESET);
    } else {
        HAL_GPIO_WritePin(MOTOR_IN1_GPIO_Port, MOTOR_IN1_Pin, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(MOTOR_IN2_GPIO_Port, MOTOR_IN2_Pin, GPIO_PIN_RESET);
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
  HAL_Init();
  SystemClock_Config();
  MX_GPIO_Init();
  MX_ADC1_Init();
  MX_I2C1_Init();
  MX_TIM1_Init();
  MX_TIM2_Init();
  MX_TIM3_Init();

  /* USER CODE BEGIN 2 */
  ssd1306_Init();

  HAL_Delay(500);

  uint32_t toplam_adc = 0;
  for(int i = 0; i < 50; i++) {
      HAL_ADC_Start(&hadc1);
      if (HAL_ADC_PollForConversion(&hadc1, 10) == HAL_OK) {
          toplam_adc += HAL_ADC_GetValue(&hadc1);
      }
      HAL_Delay(10);
  }
  adc_zero_offset = toplam_adc / 50;

  char perfbuf[8];
  int sin_offset = 0;

  for(int progress = 0; progress <= 100; progress += 2) {
      ssd1306_Fill(Black);

      int last_x = -1, last_y = -1;
      for(int x = 0; x <= 128; x++) {
          int y = 22 + sin_table_128[(x + sin_offset) % 128];

          if(last_x >= 0) {
              Vektor_Ciz(last_x, last_y, x, y);
              Vektor_Ciz(last_x, last_y + 1, x, y + 1);
          }
          last_x = x;
          last_y = y;
      }
      sin_offset += 6;

      Kutu_Doldur(5, 48, 90, 10, White);
      Kutu_Doldur(6, 49, 88, 8, Black);

      int bar_width = (progress * 86) / 100;
      if (bar_width > 0) {
          Kutu_Doldur(7, 50, bar_width, 6, White);
      }

      ssd1306_SetCursor(98, 48);
      sprintf(perfbuf, "%d%%", progress);
      ssd1306_WriteString(perfbuf, Font_7x10, White);

      ssd1306_UpdateScreen();
      HAL_Delay(15);
  }
  HAL_Delay(300);

  // Geçiş animasyonu
  ssd1306_Fill(White); ssd1306_UpdateScreen(); HAL_Delay(80);
  ssd1306_Fill(Black); ssd1306_UpdateScreen(); HAL_Delay(150);

  // Proje Bilgilendirmesi
  ssd1306_Fill(Black);
  ssd1306_SetCursor(0, 10);
  ssd1306_WriteString("POWER ELECTRONIC-I", Font_7x10, White);
  ssd1306_SetCursor(35, 25);
  ssd1306_WriteString("PROJECT", Font_7x10, White);
  ssd1306_SetCursor(18, 45);
  ssd1306_WriteString("Mutlu Boztepe", Font_7x10, White);
  ssd1306_UpdateScreen();
  HAL_Delay(2500);

  ssd1306_Fill(White); ssd1306_UpdateScreen(); HAL_Delay(50);
  ssd1306_Fill(Black); ssd1306_UpdateScreen(); HAL_Delay(200);

  //Tasarım bilgilendirme
  ssd1306_Fill(Black);
  ssd1306_SetCursor(15, 5);
  ssd1306_WriteString("Tasarlayanlar:", Font_7x10, White);
  ssd1306_SetCursor(40, 20);
  ssd1306_WriteString("ESLEM", Font_7x10, White);
  ssd1306_SetCursor(40, 35);
  ssd1306_WriteString("ZELIHA", Font_7x10, White);
  ssd1306_SetCursor(40, 50);
  ssd1306_WriteString("AYBERK", Font_7x10, White);
  ssd1306_UpdateScreen();
  HAL_Delay(2500);

  ssd1306_Fill(White); ssd1306_UpdateScreen(); HAL_Delay(50);
  ssd1306_Fill(Black); ssd1306_UpdateScreen(); HAL_Delay(200);

  // Motor Hakkında bilgilendirme
  ssd1306_Fill(Black);
  ssd1306_SetCursor(10, 0);
  ssd1306_WriteString("-- DONANIM INFO --", Font_7x10, White);
  ssd1306_SetCursor(0, 15);
  ssd1306_WriteString("MOTOR: JGY-370", Font_7x10, White);
  ssd1306_SetCursor(0, 30);
  ssd1306_WriteString("GUC  : UTP3704 12V", Font_7x10, White);
  ssd1306_SetCursor(0, 45);
  ssd1306_WriteString("LIMIT: 1.20 A", Font_7x10, White);
  ssd1306_UpdateScreen();
  HAL_Delay(3000);

  ssd1306_Fill(White); ssd1306_UpdateScreen(); HAL_Delay(50);
  ssd1306_Fill(Black); ssd1306_UpdateScreen(); HAL_Delay(200);

  HAL_TIM_PWM_Start(&htim2, TIM_CHANNEL_1);
  HAL_TIM_Base_Start_IT(&htim3);
  HAL_TIM_Encoder_Start(&htim1, TIM_CHANNEL_ALL);
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */

  uint32_t last_oled_update = 0;
  uint32_t last_adc_update = 0;
  uint32_t asiri_akim_baslangic = 0;

  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
      uint32_t current_tick = HAL_GetTick();

      if (current_tick - last_adc_update >= 5) {
          last_adc_update = current_tick;
          uint32_t toplam_adc = 0;
          const int ORNEK_SAYISI = 32;

          for(int i = 0; i < ORNEK_SAYISI; i++) {
              HAL_ADC_Start(&hadc1);
              if (HAL_ADC_PollForConversion(&hadc1, 1) == HAL_OK) {
                  toplam_adc += HAL_ADC_GetValue(&hadc1);
              }
          }
          HAL_ADC_Stop(&hadc1);

          sensor_adc_value = toplam_adc / ORNEK_SAYISI;
          current_motor_amps = Gercek_Akim_Oku(sensor_adc_value);
      }

      // --- MÜHENDİSLİK DOKUNUŞU: DUAL STALL DETECTION ---
      uint8_t kilitlendi_mi = 0; // bool hatasini onlemek icin uint8_t kullanildi

      // 1. Normal CW Kilitlenmesi (Çöken voltaj ile artan akım toplanıp 1.50A'i aşar)
      if (current_motor_amps > 1.20f) {
          kilitlendi_mi = 1;
      }
      // 2. CCW Donanımsal İptal Kilitlenmesi (Sag Cancellation)
      // Motor güçlüyken (PWM > 400) akımın artması gerekirken donanım zafiyetinden 0'a inmesi
      else if (currentDir == CCW && current_pwm > 400 && current_motor_amps < 0.05f) {
          kilitlendi_mi = 1;
      }

      // Her iki fiziksel fenomeni de yakalayan tetikleyici blok:
      if (current_pwm > 150 && kilitlendi_mi == 1 && currentMode != MOD_HATA && currentSysState == STATE_RUNNING) {
          if (asiri_akim_baslangic == 0) {
              asiri_akim_baslangic = current_tick;
          } else if (current_tick - asiri_akim_baslangic > 150) {
              kilitlenme_akimi = current_motor_amps;
              previousMode = currentMode;
              currentMode = MOD_HATA;
              Set_Motor_Direction(STOP);
              target_pwm = 0; current_pwm = 0;
              __HAL_TIM_SET_COMPARE(&htim2, TIM_CHANNEL_1, 0);
              hata_baslangic_zamani = current_tick;
              asiri_akim_baslangic = 0;
          }
      } else {
          asiri_akim_baslangic = 0;
      }

    if (currentMode == MOD_HATA) {
        if (current_tick - hata_baslangic_zamani > 2000) {
            currentMode = previousMode;
        }
    }

    int16_t encoder_raw = __HAL_TIM_GET_COUNTER(&htim1);
    int16_t diff = encoder_raw - last_encoder_val;

    if (diff >= 4 || diff <= -4) {
        if (diff > 0) sanal_encoder++;
        else sanal_encoder--;
        last_encoder_val = encoder_raw;
    }

    if (current_tick - last_oled_update >= 50) {
        last_oled_update = current_tick;

        if (currentSysState == STATE_MENU) {
            if (sanal_encoder > 4) sanal_encoder = 0;
            if (sanal_encoder < 0) sanal_encoder = 4;

            menu_index = sanal_encoder;

            if (menu_index < view_start_index) {
                view_start_index = menu_index;
            }
            else if (menu_index >= view_start_index + 4) {
                view_start_index = menu_index - 3;
            }

            ssd1306_Fill(Black);
            ssd1306_SetCursor(10, 0); ssd1306_WriteString("- ANA MENU -", Font_7x10, White);

            char menubuf[20];
            const char *menu_items[] = {"1.ILERI(CW)", "2.GERI(CCW)", "3.OTONOM", "4.4Q TEST", "5.REBOOT"};

            for(int i = 0; i < 4; i++) {
                int absolute_index = view_start_index + i;
                int y_pos = 15 + (i * 12);
                ssd1306_SetCursor(0, y_pos);

                if (absolute_index == menu_index) {
                    sprintf(menubuf, "> %s", menu_items[absolute_index]);
                    ssd1306_WriteString(menubuf, Font_7x10, White);
                } else {
                    sprintf(menubuf, "  %s", menu_items[absolute_index]);
                    ssd1306_WriteString(menubuf, Font_7x10, White);
                }
            }

            if (view_start_index > 0) {
                ssd1306_SetCursor(120, 15); ssd1306_WriteString("^", Font_7x10, White);
            }
            if (view_start_index < 1) {
                ssd1306_SetCursor(120, 52); ssd1306_WriteString("v", Font_7x10, White);
            }

            ssd1306_UpdateScreen();
        }
        else {
            if (currentMode == MOD_5_RESET) {
                Set_Motor_Direction(STOP);
                __HAL_TIM_SET_COMPARE(&htim2, TIM_CHANNEL_1, 0);

                ssd1306_Fill(White); ssd1306_UpdateScreen(); HAL_Delay(80);
                ssd1306_Fill(Black);
                ssd1306_SetCursor(15, 20);
                ssd1306_WriteString("SISTEM KAPATILIP", Font_7x10, White);
                ssd1306_SetCursor(10, 35);
                ssd1306_WriteString("YENIDEN ACILIYOR...", Font_7x10, White);
                ssd1306_UpdateScreen();

                HAL_Delay(1500);

                ssd1306_Fill(White); ssd1306_UpdateScreen(); HAL_Delay(50);
                NVIC_SystemReset();
            }

            if (sanal_encoder > 100) sanal_encoder = 100;
            if (sanal_encoder < 0) sanal_encoder = 0;

            uint32_t hedef_hiz_yuzde = sanal_encoder;

            switch (currentMode) {
                case MOD_1_CW:
                    Set_Motor_Direction(CW);
                    target_pwm = hedef_hiz_yuzde * 8;
                    break;
                case MOD_2_CCW:
                    Set_Motor_Direction(CCW);
                    target_pwm = hedef_hiz_yuzde * 8;
                    break;
                case MOD_3_AUTO:
                case MOD_4_4Q:
                case MOD_5_RESET:
                    break;
                case MOD_HATA:
                    Set_Motor_Direction(STOP);
                    target_pwm = 0;
                    break;
            }

            char buffer[32];

            if (currentMode == MOD_HATA) {
                ssd1306_Fill(White);
                ssd1306_SetCursor(10, 5);
                ssd1306_WriteString("! KILITLENME !", Font_7x10, Black);
                ssd1306_SetCursor(5, 25);
                ssd1306_WriteString("KORUMA MODU AKTIF", Font_7x10, Black);

                int akim_tam = (int)kilitlenme_akimi;
                int akim_kusurat = (int)((kilitlenme_akimi - akim_tam) * 100);
                sprintf(buffer, "[ AKIM: %d.%02d A ]", akim_tam, akim_kusurat);

                ssd1306_SetCursor(5, 45);
                ssd1306_WriteString(buffer, Font_7x10, Black);

                ssd1306_UpdateScreen();
            }
            else if (currentMode != MOD_5_RESET) {
                ssd1306_Fill(Black);
                ssd1306_SetCursor(0, 0);
                if (currentMode == MOD_1_CW) ssd1306_WriteString(">> MOD: ILERI CW", Font_7x10, White);
                else if (currentMode == MOD_2_CCW) ssd1306_WriteString(">> MOD: GERI CCW", Font_7x10, White);
                else if (currentMode == MOD_3_AUTO) ssd1306_WriteString(">> MOD: OTONOM", Font_7x10, White);
                else if (currentMode == MOD_4_4Q) ssd1306_WriteString(">> MOD: 4Q TEST", Font_7x10, White);

                uint32_t gercek_rpm = (current_pwm * 150) / 1000;
                sprintf(buffer, "HIZ : %lu RPM", gercek_rpm);
                ssd1306_SetCursor(0, 15);
                ssd1306_WriteString(buffer, Font_7x10, White);

                float efektif_voltaj = ((float)current_pwm / 1000.0f) * 12.0f;
                int volt_tam = (int)efektif_voltaj;
                int volt_kusurat = (int)((efektif_voltaj - volt_tam) * 100);
                sprintf(buffer, "VOLT: %d.%02d V", volt_tam, volt_kusurat);
                ssd1306_SetCursor(0, 27);
                ssd1306_WriteString(buffer, Font_7x10, White);

                int akim_tam = (int)current_motor_amps;
                int akim_kusurat = (int)((current_motor_amps - akim_tam) * 100);
                sprintf(buffer, "[ AKIM: %d.%02d A ]", akim_tam, akim_kusurat);
                ssd1306_SetCursor(0, 40);
                ssd1306_WriteString(buffer, Font_7x10, White);

                ssd1306_SetCursor(0, 54);
                ssd1306_WriteString("[Cikmak Icin Bas]", Font_7x10, White);

                ssd1306_UpdateScreen();
            }
        }
    }
  }
  /* USER CODE END 3 */
}

void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_ADC;
  PeriphClkInit.AdcClockSelection = RCC_ADCPCLK2_DIV6;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }
}

static void MX_ADC1_Init(void)
{
  ADC_ChannelConfTypeDef sConfig = {0};
  hadc1.Instance = ADC1;
  hadc1.Init.ScanConvMode = ADC_SCAN_DISABLE;
  hadc1.Init.ContinuousConvMode = DISABLE;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
  hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc1.Init.NbrOfConversion = 1;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }
  sConfig.Channel = ADC_CHANNEL_2;
  sConfig.Rank = ADC_REGULAR_RANK_1;
  sConfig.SamplingTime = ADC_SAMPLETIME_1CYCLE_5;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
}

static void MX_I2C1_Init(void)
{
  hi2c1.Instance = I2C1;
  hi2c1.Init.ClockSpeed = 100000;
  hi2c1.Init.DutyCycle = I2C_DUTYCYCLE_2;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }
}

static void MX_TIM1_Init(void)
{
  TIM_Encoder_InitTypeDef sConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};
  htim1.Instance = TIM1;
  htim1.Init.Prescaler = 0;
  htim1.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim1.Init.Period = 65535;
  htim1.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim1.Init.RepetitionCounter = 0;
  htim1.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  sConfig.EncoderMode = TIM_ENCODERMODE_TI12;
  sConfig.IC1Polarity = TIM_ICPOLARITY_RISING;
  sConfig.IC1Selection = TIM_ICSELECTION_DIRECTTI;
  sConfig.IC1Prescaler = TIM_ICPSC_DIV1;
  sConfig.IC1Filter = 0;
  sConfig.IC2Polarity = TIM_ICPOLARITY_RISING;
  sConfig.IC2Selection = TIM_ICSELECTION_DIRECTTI;
  sConfig.IC2Prescaler = TIM_ICPSC_DIV1;
  sConfig.IC2Filter = 0;
  if (HAL_TIM_Encoder_Init(&htim1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim1, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
}

static void MX_TIM2_Init(void)
{
  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};
  TIM_OC_InitTypeDef sConfigOC = {0};
  htim2.Instance = TIM2;
  htim2.Init.Prescaler = 72-1;
  htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim2.Init.Period = 1000-1;
  htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim2, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_TIM_PWM_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sConfigOC.OCMode = TIM_OCMODE_PWM1;
  sConfigOC.Pulse = 0;
  sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
  sConfigOC.OCFastMode = TIM_OCFAST_DISABLE;
  if (HAL_TIM_PWM_ConfigChannel(&htim2, &sConfigOC, TIM_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  HAL_TIM_MspPostInit(&htim2);
}

static void MX_TIM3_Init(void)
{
  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};
  htim3.Instance = TIM3;
  htim3.Init.Prescaler = 72-1;
  htim3.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim3.Init.Period = 1000-1;
  htim3.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim3) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim3, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim3, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
}

static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  HAL_GPIO_WritePin(GPIOA, MOTOR_IN1_Pin|MOTOR_IN2_Pin, GPIO_PIN_RESET);

  GPIO_InitStruct.Pin = BUTTON_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(BUTTON_GPIO_Port, &GPIO_InitStruct);

  GPIO_InitStruct.Pin = MOTOR_IN1_Pin|MOTOR_IN2_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  HAL_NVIC_SetPriority(EXTI3_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(EXTI3_IRQn);
}

/* USER CODE BEGIN 4 */

//Buton Ayarlaması
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin) {
    if (GPIO_Pin == BUTTON_Pin) {
        uint32_t su_an = HAL_GetTick();

        if (su_an - son_basilma_zamani > 300) {
            son_basilma_zamani = su_an;

            if (currentSysState == STATE_MENU) {
                currentMode = (SystemMode)menu_index;
                currentSysState = STATE_RUNNING;
                target_pwm = 0; current_pwm = 0;
                auto_mode_counter = 0;
                __HAL_TIM_SET_COMPARE(&htim2, TIM_CHANNEL_1, 0);

                last_encoder_val = __HAL_TIM_GET_COUNTER(&htim1);
                sanal_encoder = 0;

            } else if (currentSysState == STATE_RUNNING) {
                Set_Motor_Direction(STOP);
                target_pwm = 0; current_pwm = 0;
                currentMode = MOD_1_CW;
                __HAL_TIM_SET_COMPARE(&htim2, TIM_CHANNEL_1, 0);
                currentSysState = STATE_MENU;

                last_encoder_val = __HAL_TIM_GET_COUNTER(&htim1);
                sanal_encoder = menu_index;
            }
        }
    }
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim) {
    if (htim->Instance == TIM3) {

        if (current_pwm < target_pwm) {
            current_pwm += 2;
            if (current_pwm > target_pwm) current_pwm = target_pwm;
        } else if (current_pwm > target_pwm) {
            if (current_pwm >= 2) current_pwm -= 2;
            else current_pwm = 0;
        }
        __HAL_TIM_SET_COMPARE(&htim2, TIM_CHANNEL_1, current_pwm);

        if ((currentMode == MOD_4_4Q || currentMode == MOD_3_AUTO) && currentSysState == STATE_RUNNING) {
            auto_mode_counter++;
            if (auto_mode_counter < 350) target_pwm = 800;
            else if (auto_mode_counter < 500) target_pwm = 0;
            else {
                auto_mode_counter = 0;
                if (currentDir == CW) Set_Motor_Direction(CCW); else Set_Motor_Direction(CW);
                target_pwm = 800;
            }
        }
    }
}

/* USER CODE END 4 */

void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
}
#endif /* USE_FULL_ASSERT */
