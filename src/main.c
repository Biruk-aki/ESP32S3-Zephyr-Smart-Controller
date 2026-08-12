#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/pwm.h>
#include <stdbool.h>

#define DEBOUNCE_TIME_MS 50
#define BUTTON_NODE DT_ALIAS(sw0)
#define POT_NODE DT_PATH(zephyr_user)

/* Hardware Instances */
static const struct pwm_dt_spec pwm = PWM_DT_SPEC_GET(DT_ALIAS(pwm_led0));
static const struct adc_dt_spec pot = ADC_DT_SPEC_GET(POT_NODE);
static const struct gpio_dt_spec button = GPIO_DT_SPEC_GET(BUTTON_NODE, gpios);

static struct gpio_callback button_cb_data;
static struct k_work_delayable button_debounce_work;

/* FSM Definition */
typedef enum {
    STATE_MANUAL = 0,
    STATE_BREATHE,
    STATE_STROBE,
    STATE_COUNT
} fsm_state_t;

/* Shared Inter-Thread Variables */
static volatile fsm_state_t current_state = STATE_MANUAL;
static volatile int32_t filtered_adc = 0;

/* --- Moving Average Filter --- */
#define FILTER_SIZE 8
static int32_t adc_buffer[FILTER_SIZE] = {0};
static uint8_t buffer_idx = 0;

static int32_t apply_moving_average(int32_t raw_sample) {
    adc_buffer[buffer_idx] = raw_sample;
    buffer_idx = (buffer_idx + 1) % FILTER_SIZE;

    int32_t sum = 0;
    for (int i = 0; i < FILTER_SIZE; i++) {
        sum += adc_buffer[i];
    }
    return sum / FILTER_SIZE;
}

/* --- Button Debounce Handler --- */
static void button_debounce_handler(struct k_work *work) {
    ARG_UNUSED(work);
    int val = gpio_pin_get_dt(&button);
    if (val == 1) {
        current_state = (current_state + 1) % STATE_COUNT;

        switch (current_state) {
            case STATE_MANUAL:
                printk("\n>>> MODE CHANGED: [1/3] MANUAL DIMMER <<<\n");
                break;
            case STATE_BREATHE:
                printk("\n>>> MODE CHANGED: [2/3] AUTOMATIC BREATHE <<<\n");
                break;
            case STATE_STROBE:
                printk("\n>>> MODE CHANGED: [3/3] EMERGENCY STROBE <<<\n");
                break;
            default:
                break;
        }
    }
}

void button_pressed_callback(const struct device *dev, struct gpio_callback *cb, uint32_t pins) {
    ARG_UNUSED(dev); ARG_UNUSED(cb); ARG_UNUSED(pins);
    k_work_reschedule(&button_debounce_work, K_MSEC(DEBOUNCE_TIME_MS));
}

/* --- THREAD 1: ADC Sampling & Signal Processing --- */
#define ADC_THREAD_STACK_SIZE 1024
#define ADC_THREAD_PRIORITY 7

K_THREAD_STACK_DEFINE(adc_stack_area, ADC_THREAD_STACK_SIZE);
static struct k_thread adc_thread_data;

void adc_thread_entry(void *p1, void *p2, void *p3) {
    ARG_UNUSED(p1); ARG_UNUSED(p2); ARG_UNUSED(p3);
    int16_t sample;
    int ret;

    struct adc_sequence sequence = {
        .buffer = &sample,
        .buffer_size = sizeof(sample),
    };
    adc_sequence_init_dt(&pot, &sequence);

    while (1) {
        ret = adc_read_dt(&pot, &sequence);
        if (ret == 0) {
            int32_t raw = sample;
            if (raw < 0) raw = 0;
            if (raw > 2918) raw = 2918;

            filtered_adc = apply_moving_average(raw);
        }
        k_msleep(50); /* 20 Hz Sampling Rate */
    }
}

/* --- THREAD 2: FSM Execution & PWM Output --- */
#define FSM_THREAD_STACK_SIZE 1024
#define FSM_THREAD_PRIORITY 5

K_THREAD_STACK_DEFINE(fsm_stack_area, FSM_THREAD_STACK_SIZE);
static struct k_thread fsm_thread_data;

void fsm_thread_entry(void *p1, void *p2, void *p3) {
    ARG_UNUSED(p1); ARG_UNUSED(p2); ARG_UNUSED(p3);

    uint32_t breathe_step = 0;
    bool breathe_up = true;

    while (1) {
        switch (current_state) {

            case STATE_MANUAL: {
                uint32_t pulse = (uint32_t)((uint64_t)filtered_adc * pwm.period / 2918);
                pwm_set_pulse_dt(&pwm, pulse);
                k_msleep(20);
                break;
            }

            case STATE_BREATHE: {
                uint32_t speed_delay = 10 + ((2918 - filtered_adc) * 90 / 2918);

                if (breathe_up) {
                    breathe_step += 5;
                    if (breathe_step >= 100) breathe_up = false;
                } else {
                    if (breathe_step <= 5) breathe_up = true;
                    else breathe_step -= 5;
                }

                uint32_t pulse = (pwm.period * breathe_step) / 100;
                pwm_set_pulse_dt(&pwm, pulse);
                k_msleep(speed_delay);
                break;
            }

            case STATE_STROBE: {
                uint32_t flash_delay = 30 + ((2918 - filtered_adc) * 270 / 2918);

                pwm_set_pulse_dt(&pwm, pwm.period);
                k_msleep(flash_delay);

                pwm_set_pulse_dt(&pwm, 0);
                k_msleep(flash_delay);
                break;
            }

            default:
                k_msleep(100);
                break;
        }
    }
}

/* --- MAIN FUNCTION --- */
int main(void) {
    /* Initialize Hardware Drivers */
    if (!gpio_is_ready_dt(&button)) return 0;
    gpio_pin_configure_dt(&button, GPIO_INPUT);
    k_work_init_delayable(&button_debounce_work, button_debounce_handler);
    gpio_init_callback(&button_cb_data, button_pressed_callback, BIT(button.pin));
    gpio_add_callback(button.port, &button_cb_data);
    gpio_pin_interrupt_configure_dt(&button, GPIO_INT_EDGE_BOTH);

    if (!adc_is_ready_dt(&pot)) return 0;
    adc_channel_setup_dt(&pot);

    if (!pwm_is_ready_dt(&pwm)) return 0;

    printk("\n==================================================\n");
    printk("   Zephyr Multi-Threaded FSM Controller Ready!\n");
    printk("==================================================\n\n");

    /* Launch Threads */
    k_thread_create(&adc_thread_data, adc_stack_area,
                    K_THREAD_STACK_SIZEOF(adc_stack_area),
                    adc_thread_entry, NULL, NULL, NULL,
                    ADC_THREAD_PRIORITY, 0, K_NO_WAIT);

    k_thread_create(&fsm_thread_data, fsm_stack_area,
                    K_THREAD_STACK_SIZEOF(fsm_stack_area),
                    fsm_thread_entry, NULL, NULL, NULL,
                    FSM_THREAD_PRIORITY, 0, K_NO_WAIT);

    return 0;
}