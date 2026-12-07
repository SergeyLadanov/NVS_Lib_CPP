# NVS_Lib_CPP
Библиотека для хранения настроек, используя встроенную FLASH память микроконтроллера

Исходные файлы библиотеки находятся в Components/NVS_Lib


## Версия и выпуск релиза

Версия библиотеки хранится в файле `VERSION` в корне репозитория в формате `x.y.z` и является единственным источником версии. CMake-проект `NVS_Lib` читает её при конфигурации, а релизный архив содержит копию `VERSION`.

Релиз и сборка запускаются вручную в GitHub Actions:

1. Укажите новую версию в `VERSION` и закоммитьте изменение.
2. Откройте вкладку **Actions**, выберите workflow **Release project** и нажмите **Run workflow**.
3. Workflow проверит формат версии и отсутствие одноимённого тега, соберёт `NVS_Test` для Linux и Windows, упакует библиотеку, создаст тег с именем версии и опубликует GitHub Release с файлами `NVS_Lib_<версия>.zip`, `NVS_Test_amd64_Windows_<версия>.exe` и `NVS_Test_amd64_Linux_<версия>`.

Workflow **Cmake Build** также запускается только вручную и используется для обычной проверки сборки.

Библиотека и пример требуют C++23 и CMake 3.20 или новее. Пример в `Core/Src/main.cpp` эмулирует flash в ОЗУ и проверяет чтение после повторной инициализации. После сборки проекта запустите `ctest --test-dir build --output-on-failure`.

## Подключение релизного архива через CPM.cmake

В проекте прошивки подключите CPM.cmake и задайте `NVS_RELEASE_TAG` равным тегу релиза с поддержкой CPM. Пакет берётся из прикреплённого файла `NVS_Lib_<тег>.zip`. В примере `firmware` — существующая цель прошивки.

```cmake
include(cmake/CPM.cmake)

CPMAddPackage(
    NAME NVS_Lib
    URL "https://github.com/SergeyLadanov/NVS_Lib_CPP/releases/download/${NVS_RELEASE_TAG}/NVS_Lib_${NVS_RELEASE_TAG}.zip"
    OPTIONS
        "NVS_CONF_DEBUG OFF"
        "NVS_CONF_USE_STRING_KEY OFF"
)
target_link_libraries(firmware PRIVATE NVS::NVS)
```

Для локальной проверки укажите в `URL` полный путь к ZIP. Цель `NVS::NVS` передаёт прошивке путь к `NVS.hpp` и те же определения, с которыми собрана библиотека. Без `OPTIONS` используются прежние значения.

| Параметр | По умолчанию | Назначение |
| --- | --- | --- |
| `NVS_CONF_DEBUG` | `ON` | Сообщения диагностики через Tinylog в `stdout` |
| `NVS_CONF_USE_STRING_KEY` | `ON` | Строковые ключи при `ON`, ключи типа `uint16_t` при `OFF` |
| `NVS_CONF_KEY_SIZE` | `14` | Размер поля строкового ключа в байтах с учётом завершающего нуля |
| `NVS_CONF_MAXSIZE_OF_CELL_VALUES` | `8` | Размер поля скалярного значения в байтах (2, 4 или 8) |
| `NVS_CONF_MAXBINARYCELLS_COUNT` | `2` | Максимальное число дополнительных ячеек для двоичных данных |
| `NVS_CONF_TYPEOF_STATE` | `uint32_t` | Беззнаковый тип состояния и начального маркера |
| `NVS_CONF_TAG_START_VALUE` | `0x35353535` | Начальный маркер страницы и ячейки |
| `NVS_CONF_ERASED_STATE_VALUE` | `0xFFFFFFFF` | Состояние после стирания FLASH |
| `NVS_CONF_VALID_STATE_VALUE` | `0xAAAAAAAA` | Состояние действительной записи |
| `NVS_CONF_RELEASED_STATE_VALUE` | `0x00000000` | Состояние освобождённой записи |

Тип и размер ключа, размер скалярного значения, тип состояния и маркеры определяют формат данных во FLASH. Сохраняйте эти параметры при обновлении прошивки, которая должна читать прежние записи. Размер заголовка ячейки должен быть кратен размеру типа состояния. Библиотека проверяет это при компиляции.

Цель `NVS::NVS` передаёт требование C++23 потребителю. При включённой диагностике NVS использует цель `tinylog` из родительского проекта или загружает Tinylog v0.1.0 через CPM с проверкой SHA-256. Для ручной сборки с диагностикой добавьте в пути поиска каталог с `tinylog.hpp`. При `NVS_CONF_DEBUG=OFF` сама библиотека собирается без Tinylog. Пример использует Tinylog в обеих конфигурациях.

## Переход на API C++23

- Передайте массив дескрипторов в `storage.Init(pages)` и проверьте результат. Ноль означает успех, `-1` — ошибку. Дескрипторы, адреса страниц и драйвер должны оставаться действительными весь срок работы хранилища. Каждая страница должна соответствовать отдельной области стирания. Обращения к одним и тем же страницам сериализует приложение.
- `SetValue` принимает скаляр поддерживаемого типа, строку или `std::span<const uint8_t>`. Слишком длинный ключ или значение возвращают ошибку. Для строки в максимальный размер входит завершающий ноль. `GetValue(key, out)` проверяет точный тип перед чтением.
- `GetArray(key)` возвращает `std::optional<std::span<const uint8_t>>`, `GetString(key)` — `std::optional<std::string_view>`. Пустой `optional` означает отсутствие подходящей записи. Представление действительно до изменения хранилища. Строки и массивы используют прежний общий тег. Для чтения строки необходим завершающий ноль внутри сохранённого значения.
- Для копирования используйте `storage.GetArray(key, std::span{buffer}, &size)`. При недостаточной ёмкости метод возвращает `-1`, сообщает требуемый размер и сохраняет содержимое буфера. Указатель на буфер передавайте вместе с его фактической ёмкостью через `std::span{ptr, capacity}`.
- Методы драйвера `PageErase` и `WriteData` возвращают `bool`. Возвращайте `true` только после успешного завершения всей операции. При отказе драйвера текущая операция возвращает `-1`. Перед дальнейшей работой снова вызовите `Init()` и прочитайте значение, поскольку новая версия могла успеть зафиксироваться. `RemoveValue` и `Clear` также возвращают `0` при успехе и `-1` при ошибке.
- Если другой экземпляр переключил активную страницу, устаревший экземпляр отклоняет операции до повторного `Init()`. Приложение должно сериализовать весь вызов каждого метода для общего раздела.

Корректные записи прежнего формата читаются при прежних настройках формата и порядке байтов, в том числе массивы с дополнительным блоком заполнения. После прерванной записи библиотека сохраняет доступ к подтверждённым данным. Если размер незавершённой записи определить невозможно, для следующей записи нужна резервная страница. При противоречивых метаданных подтверждённой записи `Init` возвращает ошибку. Для явного форматирования используйте `Clear()`.

Тесты восстановления моделируют последовательное программирование и стирание страницы с отключением после любого байта. При выборе активной страницы библиотека доверяет маркеру и номеру поколения в заголовке. Если прерванное аппаратное стирание может оставить действующий маркер с изменённым номером поколения, формат не позволяет надёжно выбрать последнюю страницу.

## Расход FLASH и RAM на ARM Cortex-M

Исторические измерения до перехода на C++23. Сравнение с версией `9fdfec4` на примере `NVS_Test` со строковыми ключами. Все значения в байтах.

| Ядро | Диагностика NVS | FLASH до | Tinylog только в NVS | Tinylog в NVS и примере | Общая разница FLASH | Статическая RAM до и после |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Cortex-M0+ | Включена | 9504 | 9517 | 9353 | −151 | 1228 |
| Cortex-M0+ | Выключена | 9012 | 9012 | 8848 | −164 | 1228 |
| Cortex-M4 | Включена | 9216 | 9229 | 9073 | −143 | 1228 |
| Cortex-M4 | Выключена | 8716 | 8716 | 8560 | −156 | 1228 |

Все варианты собраны xPack Arm GCC 13.2.1 в режиме C++20 с `-Os -mthumb -mfloat-abi=soft -ffunction-sections -fdata-sections -fno-rtti -fno-exceptions`, `--gc-sections`, `nano.specs` и `nosys.specs`. Использован стандартный скрипт линковки тулчейна. Пример эмулирует две страницы по 256 байт в RAM и печатает результаты своих проверок при обоих значениях `NVS_CONF_DEBUG`.

FLASH рассчитана по `arm-none-eabi-size` как `text + data`, статическая RAM как `data + bss`. Пиковый расход стека и кучи не измерялся.

## Пример для STM32F303VCT6

```cpp
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "NVS.hpp"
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
static void MX_GPIO_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
class SettingsFlash_If : public NVS_IFlash
{
private:
    bool PageErase(uint8_t *mem_ptr, uint16_t sector, uint32_t sector_size) override
    {
    	FLASH_EraseInitTypeDef EraseDescr =
    	{
    		.TypeErase = FLASH_TYPEERASE_PAGES,
			.PageAddress = (uint32_t ) mem_ptr,
			.NbPages = 1
    	};

    	uint32_t Status = 0;
        //memset(mem_ptr, 0xFF, sector_size);
        if (HAL_FLASH_Unlock() != HAL_OK)
            return false;

	    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_EOP);
	    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_WRPERR);
	    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_PGERR);

        const bool erased = HAL_FLASHEx_Erase(&EraseDescr, &Status) == HAL_OK;
        return HAL_FLASH_Lock() == HAL_OK && erased;
    }


    bool WriteData(uint8_t *mem_ptr, const uint8_t *data_ptr, uint32_t len) override
    {
        if (len % sizeof(uint32_t) || reinterpret_cast<uintptr_t>(mem_ptr) % sizeof(uint32_t))
            return false;
        if (HAL_FLASH_Unlock() != HAL_OK)
            return false;
        for (uint32_t i = 0; i < len; i += sizeof(uint32_t))
        {
            uint32_t word;
            std::memcpy(&word, data_ptr + i, sizeof(word));
            if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, reinterpret_cast<uintptr_t>(mem_ptr + i), word) != HAL_OK) {
                HAL_FLASH_Lock();
                return false;
            }
        }
        return HAL_FLASH_Lock() == HAL_OK;
    }
public:
    SettingsFlash_If()
    {
//        memset(PageBuffer1, 0xFF, sizeof(PageBuffer1));
//        memset(PageBuffer2, 0xFF, sizeof(PageBuffer2));
    }
};


static const NVS::FlashDesc_t FlashDescriptor[] =
{
    {.MemPtr = (uint8_t *) 0x0803F000, .Size = 2048, .Sector = 126},
    {.MemPtr = (uint8_t *) 0x0803F800, .Size = 2048, .Sector = 127},
};

static SettingsFlash_If FlashInterface;
static NVS Storage(FlashInterface);


static uint16_t ProbeU16 = 0x35;
static uint32_t ProbeU32 = 0x35;
uint32_t AvalibleSpace = 0;

#if NVS_CONF_USE_STRING_KEY != 0
NVS_Key_t u16_key = "test_u16";
NVS_Key_t u32_key = "test_u32";
#else
NVS_Key_t u16_key = 1;
NVS_Key_t u32_key = 2;
#endif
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
  /* USER CODE BEGIN 2 */
  if (Storage.Init(FlashDescriptor) != 0)
      Error_Handler();
  AvalibleSpace = Storage.GetAvaliableSpaceInBytes();




  if (!Storage.GetValue(u16_key, ProbeU16))
  {
	  printf("Value was found!\r\n");
  }

  if (!Storage.GetValue(u32_key, ProbeU32))
  {
	  printf("Value was found!\r\n");
  }

  printf("Value u32: %lu\r\n", ProbeU32);
  printf("Value u16: %u\r\n", ProbeU16);

  ProbeU16++;
  ProbeU32++;

  if (!Storage.SetValue(u16_key, ProbeU16))
  {
	printf("Write u16 success!\r\n");
  }
  else
  {
	printf("Write u16 failed!\r\n");
  }


  if (!Storage.SetValue(u32_key, ProbeU32))
  {
	printf("Write u32 success!\r\n");
  }
  else
  {
	printf("Write u32 failed!\r\n");
  }


  HAL_Delay(800);

  NVIC_SystemReset();



  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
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
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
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
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
/* USER CODE BEGIN MX_GPIO_Init_1 */
/* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOF_CLK_ENABLE();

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
```

