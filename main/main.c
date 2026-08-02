#include <math.h>
#include <stdio.h>

#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_err.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/*
 * GPIO7 на ESP32-S3 відповідає:
 * ADC1_CHANNEL_6
 */
#define ADC_UNIT           ADC_UNIT_1
#define ADC_CHANNEL        ADC_CHANNEL_6
#define ADC_GPIO_NUMBER    7

/*
 * Налаштування АЦП.
 */
#define ADC_BIT_WIDTH      ADC_BITWIDTH_12
#define ADC_ATTENUATION    ADC_ATTEN_DB_12

/*
 * При 12 бітах існує 4096 рівнів:
 * від 0 до 4095 включно.
 */
#define ADC_RESOLUTION_BITS 12
#define ADC_MAX_RAW         ((1U << ADC_RESOLUTION_BITS) - 1U)

/*
 * Номінальна внутрішня опорна напруга ESP32-S3.
 * Вона виводиться для інформації.
 */
#define ADC_NOMINAL_VREF_MV 1100

/*
 * Для ручної формули домашнього завдання
 * приймаємо вхідний діапазон 0...3300 мВ.
 */
#define MANUAL_FULL_SCALE_MV 3300.0f

/*
 * Один вимір кожні приблизно 100 мс.
 */
#define SAMPLE_PERIOD_MS 100


void app_main(void)
{
	 /*
     * Вимикаємо буферизацію stdout.
     * Кожен printf одразу надходитиме в Serial Monitor.
     */
    setvbuf(stdout, NULL, _IONBF, 0);

    printf("\n\n=== APPLICATION STARTED ===\n");
    /*
     * handle — це змінна, через яку ми надалі
     * звертатимемося до створеного блока ADC1.
     */
    adc_oneshot_unit_handle_t adc_handle = NULL;

    /*
     * Структура з налаштуваннями блока ADC.
     */
    adc_oneshot_unit_init_cfg_t unit_config = {
        .unit_id = ADC_UNIT,
    };

    /*
     * Створюємо блок ADC1.
     *
     * Символ & означає:
     * передати адресу змінної adc_handle,
     * щоб функція могла записати в неї результат.
     */
    ESP_ERROR_CHECK(
        adc_oneshot_new_unit(&unit_config, &adc_handle)
    );

    /*
     * Налаштування конкретного каналу:
     * 12 біт та атенюація 12 dB.
     */
    adc_oneshot_chan_cfg_t channel_config = {
        .bitwidth = ADC_BIT_WIDTH,
        .atten = ADC_ATTENUATION,
    };

    /*
     * Прив'язуємо ці налаштування до ADC1_CHANNEL_6.
     */
    ESP_ERROR_CHECK(
        adc_oneshot_config_channel(
            adc_handle,
            ADC_CHANNEL,
            &channel_config
        )
    );

    /*
     * handle для калібрування.
     *
     * Поки калібрування не створене,
     * значення дорівнює NULL.
     */
    adc_cali_handle_t calibration_handle = NULL;

    /*
     * Налаштування калібрування Curve Fitting.
     *
     * Вони мають точно збігатися з налаштуваннями ADC:
     * той самий блок, канал, attenuation і bitwidth.
     */
    adc_cali_curve_fitting_config_t calibration_config = {
        .unit_id = ADC_UNIT,
        .chan = ADC_CHANNEL,
        .atten = ADC_ATTENUATION,
        .bitwidth = ADC_BIT_WIDTH,
    };

    /*
     * Створюємо об'єкт калібрування.
     */
    esp_err_t calibration_result =
        adc_cali_create_scheme_curve_fitting(
            &calibration_config,
            &calibration_handle
        );

    /*
     * Якщо калібрування не створилося,
     * не можна викликати adc_cali_raw_to_voltage().
     */
    if (calibration_result != ESP_OK) {
        printf("\nERROR: ADC calibration initialization failed.\n");
        printf("ESP-IDF error: %s\n",
               esp_err_to_name(calibration_result));
        printf("Calibrated measurements cannot be performed.\n");

        return;
    }
    
	

    /*
     * Інформація про налаштування.
     * Друкується один раз перед таблицею.
     */
    printf("\n");
    printf("ESP32-S3 ADC calibration\n");
    printf("GPIO:                  %d\n", ADC_GPIO_NUMBER);
    printf("ADC unit:              ADC1\n");
    printf("ADC channel:           ADC1_CHANNEL_6\n");
    printf("Resolution:            %d bit\n", ADC_RESOLUTION_BITS);
    printf("RAW range:             0...%u\n", ADC_MAX_RAW);
    printf("Attenuation:           12 dB\n");
    printf("Nominal internal Vref: %d mV\n", ADC_NOMINAL_VREF_MV);
    printf("Manual full scale:     %.0f mV\n", MANUAL_FULL_SCALE_MV);
    printf("Sample period:         %d ms\n", SAMPLE_PERIOD_MS);
    printf("\n");

    /*
     * Заголовок таблиці.
     *
     * %% використовується, щоб printf надрукував
     * звичайний символ відсотка.
     */
    printf("%-6s %-14s %-12s %-10s\n",
           "RAW",
           "U_manual(mV)",
           "U_cali(mV)",
           "Error(%)");

    printf("------------------------------------------------\n");
	fflush(stdout);
    /*
     * Нескінченний цикл вимірювань.
     */
    while (1) {
        /*
         * Сюди функція adc_oneshot_read()
         * запише сире значення ADC.
         */
        int raw = 0;

        /*
         * Виконуємо один вимір.
         */
        esp_err_t read_result =
            adc_oneshot_read(
                adc_handle,
                ADC_CHANNEL,
                &raw
            );

        /*
         * Якщо ADC не вдалося прочитати,
         * виводимо помилку і переходимо
         * до наступного циклу.
         */
        if (read_result != ESP_OK) {
            printf("ADC read error: %s\n",
                   esp_err_to_name(read_result));

            vTaskDelay(pdMS_TO_TICKS(SAMPLE_PERIOD_MS));
            continue;
        }

        /*
         * Ручне обчислення напруги:
         *
         * U = RAW / 4095 * 3300
         *
         * Переставляємо множення вперед:
         *
         * U = RAW * 3300 / 4095
         */
        float manual_voltage_mv =
            ((float)raw * MANUAL_FULL_SCALE_MV) /
            (float)ADC_MAX_RAW;

        /*
         * Сюди драйвер запише
         * калібровану напругу в мілівольтах.
         */
        int calibrated_voltage_mv = 0;

        esp_err_t convert_result =
            adc_cali_raw_to_voltage(
                calibration_handle,
                raw,
                &calibrated_voltage_mv
            );

        /*
         * Перевіряємо, чи вдалося виконати
         * каліброване перетворення.
         */
        if (convert_result != ESP_OK) {
            printf("Calibration conversion error: %s\n",
                   esp_err_to_name(convert_result));

            vTaskDelay(pdMS_TO_TICKS(SAMPLE_PERIOD_MS));
            continue;
        }

        /*
         * При U_cali = 0 не можна рахувати похибку,
         * тому що буде ділення на нуль.
         */
        if (calibrated_voltage_mv > 0) {
            /*
             * fabsf() повертає абсолютне значення.
             *
             * Наприклад:
             * fabsf(-3.5) дасть 3.5.
             */
            float error_percent =
                fabsf(
                    manual_voltage_mv -
                    (float)calibrated_voltage_mv
                )
                /
                (float)calibrated_voltage_mv
                *
                100.0f;

			/*Друкування без переходу на наступну строку*/
			printf("%-6d %-14.2f %-12d %-10.2f\n          ",
			       raw,
			       manual_voltage_mv,
			       calibrated_voltage_mv,
			       error_percent);
        } else {
            /*
             * Біля нуля замість похибки друкуємо N/A.
             */
			printf("%-6d %-14.2f %-12d %-10s\n          ",
			       raw,
			       manual_voltage_mv,
			       calibrated_voltage_mv,
			       "N/A");
        }

        /*
         * Гарантуємо, що рядок одразу
         * піде в серійну консоль.
         */
        fflush(stdout);

        /*
         * Затримка приблизно 100 мс.
         *
         * pdMS_TO_TICKS перетворює мілісекунди
         * в тики планувальника FreeRTOS.
         */
        vTaskDelay(pdMS_TO_TICKS(SAMPLE_PERIOD_MS));
    }
}