# ESP32-S3 Multi-Threaded Smart Actuator Controller (Zephyr RTOS)

An embedded C application running on **Zephyr RTOS** (v4.x) and the **ESP32-S3**. The firmware processes analog sensor signals in real time and manages a 3-State Finite State Machine (FSM) driving a PWM LED actuator.

---

## 🎯 Architecture Overview

Instead of a single blocking loop, the system decouples signal processing, application state logic, and hardware input through a **multi-threaded RTOS design**:

```text
  [Physical Button] ---> GPIO Interrupt ---> Workqueue (Debounce 50ms)
                                                     │
                                                     ▼
                                        Cycles State (0 -> 1 -> 2)
                                                     │
                                                     ▼
  [Potentiometer]  ---> ADC Thread @ 20Hz ---> [Shared Memory] ---> FSM Thread ---> Hardware PWM
  (Analog Voltage)      (Moving Avg Filter)    (volatile vars)      (Execution)    (LED Brightness/Speed)
```

### Key Technical Features

1. **Multi-Threaded Architecture (`k_thread`):**
   * **Thread 1 (`adc_thread` - Priority 7):** Samples the ESP32-S3 ADC at 20 Hz (50 ms interval) in the background.
   * **Thread 2 (`fsm_thread` - Priority 5):** Higher priority thread executing state-dependent mathematical models to drive hardware PWM.
2. **Digital Signal Processing (DSP):**
   * Implements an **8-sample Circular Buffer Moving Average Filter** to eliminate high-frequency electrical noise and potentiometer jitter.
3. **Non-Blocking Debouncing:**
   * Uses **GPIO Interrupt Service Routines (ISRs)** offloaded to a Zephyr delayable workqueue (`k_work_delayable`) to prevent CPU blocking during switch contact bounce.
4. **Finite State Machine (FSM):**
   * **Mode 0 (Manual Dimmer):** Potentiometer directly adjusts PWM duty cycle (0–100%).
   * **Mode 1 (Auto-Breathe):** Autonomous triangle-wave LED pulsing; potentiometer dynamically controls breathing frequency (10 ms – 100 ms per step).
   * **Mode 2 (Emergency Strobe):** 10 Hz hazard flash; potentiometer adjusts flash frequency (30 ms – 300 ms delay).

---

## 🛠️ Hardware & Tools

* **Microcontroller:** ESP32-S3 (Espressif ESP32-S3-DevKitC-1)
* **RTOS Framework:** Zephyr RTOS v4.x / West build system
* **Peripherals:** ESP32 LEDC PWM, ADC1 Channel 3, GPIO Interrupts
* **Toolchain:** Zephyr SDK 0.17.x / `dtc` compiler

---

## 🚀 How to Build and Flash

1. **Clone the repository:**
   ```bash
   git clone [https://github.com/Biruk-aki/ESP32S3-Zephyr-Smart-Controller.git](https://github.com/Biruk-aki/ESP32S3-Zephyr-Smart-Controller.git)
  cd ESP32S3-Zephyr-Smart-Controller
   ```

2. **Build the firmware using West:**
   ```bash
   west build -p always -b esp32s3_devkitc/esp32s3/procpu
   ```

3. **Flash to ESP32-S3:**
   ```bash
   west flash
   ```

4. **Open Serial Monitor:**
   ```bash
   west express-term
   ```