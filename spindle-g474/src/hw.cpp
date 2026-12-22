#include "hw.h"
#include "board.h"
#include "config.h"
#include "link.h"   // BOOT_TRACE_POINT
#include <math.h>

// All peripheral handles are file-local.  HAL is used for initialisation only; the interrupt
// and the duty writes touch the registers directly.

namespace hw {
    const char* g_update_phase = "unknown";
#if PWM_CARRIER_MULT > 1
    volatile uint32_t g_adc_isr_cyc = 0;
#endif

    namespace {
        TIM_HandleTypeDef  htim[2];      // TIM1 = motor 1, TIM8 = motor 2
        TIM_HandleTypeDef  htimFan;      // TIM4 CH1 on PB6
        OPAMP_HandleTypeDef hopamp[6];
        ADC_HandleTypeDef  hadc[5];      // ADC1..ADC5
        COMP_HandleTypeDef hcomp[6];
        DAC_HandleTypeDef  hdac3, hdac4;

        TIM_TypeDef* const TIMS[2] = { TIM1, TIM8 };

        // ---------------------------------------------------------------- GPIO
        void gpioOut(GPIO_TypeDef* port, uint32_t pin, uint32_t af) {
            GPIO_InitTypeDef g = {};
            g.Pin       = pin;
            g.Mode      = GPIO_MODE_AF_PP;
            g.Pull      = GPIO_NOPULL;   // never a pull-up on a gate input (the board has 4.7k pull-downs)
            g.Speed     = GPIO_SPEED_FREQ_HIGH;
            g.Alternate = af;
            HAL_GPIO_Init(port, &g);
        }

        void gpioAnalog(GPIO_TypeDef* port, uint32_t pin) {
            GPIO_InitTypeDef g = {};
            g.Pin  = pin;
            g.Mode = GPIO_MODE_ANALOG;
            g.Pull = GPIO_NOPULL;
            HAL_GPIO_Init(port, &g);
        }

        // ---------------------------------------------------------------- U9 sync clock pin
        bool     g_sync_on   = false;
        uint32_t g_sync_rise = SYNC_RISE_TICKS;

        void syncPinLow() {
            GPIOB->BRR = GPIO_PIN_4;
            GPIO_InitTypeDef g = {};
            g.Pin   = GPIO_PIN_4;
            g.Mode  = GPIO_MODE_OUTPUT_PP;
            g.Pull  = GPIO_NOPULL;
            g.Speed = GPIO_SPEED_FREQ_LOW;
            HAL_GPIO_Init(GPIOB, &g);
        }

        // ---------------------------------------------------------------- PWM timers
        uint32_t deadtimeTicks() {
            // DTG[7:5] = 0xx: DT = DTG * tDTS, tDTS = 1/170 MHz = 5.9 ns, up to 127 ticks (747 ns)
            uint32_t t = (uint32_t)((uint64_t)DEADTIME_NS * TIMER_CLOCK_HZ / 1000000000ULL);
            return t > 127 ? 127 : t;
        }

        bool initPwmTimer(int m, const char** why) {
            TIM_HandleTypeDef& h = htim[m];
            h.Instance               = TIMS[m];
            h.Init.Prescaler         = 0;
            h.Init.CounterMode       = TIM_COUNTERMODE_CENTERALIGNED1;   // compare flags while counting down
            h.Init.Period            = PWM_ARR;
            h.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
            h.Init.RepetitionCounter = 2 * PWM_CARRIER_MULT - 1;          // one update per control period
            h.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
            if (HAL_TIM_PWM_Init(&h) != HAL_OK) { *why = "TIM PWM init"; return false; }

            // TRGO2 = OC4REF: channel 4 in PWM mode 2 goes active as the counter passes
            // ARR - SAMPLE_LEAD_TICKS on its way up, i.e. just before the peak, when every low side of
            // BOTH bridges is on.  All five
            // ADCs start their injected conversion on TIM1's TRGO2 rising edge.
            TIM_MasterConfigTypeDef mc = {};
            // A PWM_CARRIER_MULT build samples once per control period: OC4REF comes every carrier period, the
            // update event (TRGO) only at the peak the duties load on.
            mc.MasterOutputTrigger  = PWM_CARRIER_MULT > 1 ? TIM_TRGO_UPDATE : TIM_TRGO_RESET;
            mc.MasterOutputTrigger2 = TIM_TRGO2_OC4REF;
            mc.MasterSlaveMode      = TIM_MASTERSLAVEMODE_DISABLE;
            if (HAL_TIMEx_MasterConfigSynchronization(&h, &mc) != HAL_OK) { *why = "TIM master config"; return false; }

            TIM_OC_InitTypeDef oc = {};
            oc.OCMode       = TIM_OCMODE_PWM1;          // high side on while CNT < CCR (around the valley)
            oc.Pulse        = 0;                        // 0 = low side on all period
            oc.OCPolarity   = TIM_OCPOLARITY_HIGH;
            oc.OCNPolarity  = TIM_OCNPOLARITY_HIGH;     // DRV8300 MODE open: non-inverted INL
            oc.OCFastMode   = TIM_OCFAST_DISABLE;
            oc.OCIdleState  = TIM_OCIDLESTATE_RESET;    // MOE = 0: INH low ...
            oc.OCNIdleState = TIM_OCNIDLESTATE_RESET;   // ... and INL low: every FET off, motor coasts
            const uint32_t ch[3] = { TIM_CHANNEL_1, TIM_CHANNEL_2, TIM_CHANNEL_3 };
            for (int i = 0; i < 3; i++) {
                if (HAL_TIM_PWM_ConfigChannel(&h, &oc, ch[i]) != HAL_OK) { *why = "TIM channel"; return false; }
            }
            oc.OCMode = TIM_OCMODE_PWM2;
            oc.Pulse  = PWM_ARR - SAMPLE_LEAD_TICKS;
            if (HAL_TIM_PWM_ConfigChannel(&h, &oc, TIM_CHANNEL_4) != HAL_OK) { *why = "TIM channel 4"; return false; }

            TIM_BreakDeadTimeConfigTypeDef bd = {};
            bd.OffStateRunMode  = TIM_OSSR_ENABLE;
            bd.OffStateIDLEMode = TIM_OSSI_ENABLE;      // MOE = 0 drives the idle levels (low), not Hi-Z
            bd.LockLevel        = TIM_LOCKLEVEL_OFF;
            bd.DeadTime         = deadtimeTicks();
            bd.BreakState       = TIM_BREAK_ENABLE;
            bd.BreakPolarity    = TIM_BREAKPOLARITY_HIGH;
            bd.BreakFilter      = 0xC;                  // fDTS/16, N = 8: 0.75 us of a steady trip (config.h HW_TRIP_A)
            bd.BreakAFMode      = TIM_BREAK_AFMODE_INPUT;
            bd.Break2State      = TIM_BREAK2_DISABLE;
            bd.Break2Polarity   = TIM_BREAK2POLARITY_HIGH;
            bd.Break2Filter     = 0;
            bd.Break2AFMode     = TIM_BREAK_AFMODE_INPUT;
            bd.AutomaticOutput  = TIM_AUTOMATICOUTPUT_DISABLE;   // a break stays latched until firmware acts
            if (HAL_TIMEx_ConfigBreakDeadTime(&h, &bd) != HAL_OK) { *why = "TIM break/dead time"; return false; }

            // Comparators into the break input: motor 1 = COMP1/2/4, motor 2 = COMP6/7/5.
            const uint32_t src[2][3] = {
                { TIM_BREAKINPUTSOURCE_COMP1, TIM_BREAKINPUTSOURCE_COMP2, TIM_BREAKINPUTSOURCE_COMP4 },
                { TIM_BREAKINPUTSOURCE_COMP6, TIM_BREAKINPUTSOURCE_COMP7, TIM_BREAKINPUTSOURCE_COMP5 },
            };
            for (int i = 0; i < 3; i++) {
                TIMEx_BreakInputConfigTypeDef bi = {};
                bi.Source   = src[m][i];
                bi.Enable   = TIM_BREAKINPUTSOURCE_ENABLE;
                bi.Polarity = TIM_BREAKINPUTSOURCE_POLARITY_HIGH;
                if (HAL_TIMEx_ConfigBreakInput(&h, TIM_BREAKINPUT_BRK, &bi) != HAL_OK) { *why = "TIM break input"; return false; }
            }
            // The BKIN pin is not wired: keep its input off so a floating pad cannot trip the timer.
            TIMS[m]->AF1 &= ~TIM1_AF1_BKINE;

            // Output enables on, MOE still off: with OSSI the six outputs are now actively low.
            TIM_TypeDef* t = TIMS[m];
            t->CCER |= TIM_CCER_CC1E | TIM_CCER_CC1NE | TIM_CCER_CC2E | TIM_CCER_CC2NE | TIM_CCER_CC3E | TIM_CCER_CC3NE;
            t->BDTR &= ~TIM_BDTR_MOE;
            t->SR = 0;
            return true;
        }

        void initPwmPins() {
            // Motor 1 (TIM1): PC0-PC2 CH1-3 AF2, PA11/PA12 CH1N/CH2N AF6, PB15 CH3N AF4.
            gpioOut(GPIOC, GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2, GPIO_AF2_TIM1);
            gpioOut(GPIOA, GPIO_PIN_11 | GPIO_PIN_12, GPIO_AF6_TIM1);
            gpioOut(GPIOB, GPIO_PIN_15, GPIO_AF4_TIM1);
            // Motor 2 (TIM8): PC6-PC8 CH1-3, PC10-PC12 CH1N-3N, all AF4.
            gpioOut(GPIOC, GPIO_PIN_6 | GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_10 | GPIO_PIN_11 | GPIO_PIN_12, GPIO_AF4_TIM8);
        }

        // Make the update event (where the preloaded duties load) land on the peak, right after the
        // sample: whatever the interrupt writes after a peak sample (it takes up to ~37 us of the 50 us
        // period) loads at the next peak and is in force for the whole period after it, whose pulses
        // centre on its valley - 1.5 periods after the sample the angle came from (foc.cpp
        // PWM_DELAY_PERIODS).  On the valley, board 1's closed loop missed it with every write (~26-35 us
        // into a 25 us half period) and ran a period late; a shorter interrupt would have made it
        // sometimes.  With RCR = 1 the parity of the repetition counter decides which extreme carries
        // the update; a single RCR = 0 update shifts it by half a period.
        bool alignUpdateToPeak(TIM_TypeDef* t) {
            for (int attempt = 0; attempt < 4; attempt++) {
                t->SR = ~TIM_SR_UIF;
                uint32_t t0 = micros();
                while (!(t->SR & TIM_SR_UIF)) {
                    if (micros() - t0 > 1000) return false;
                }
                uint32_t cnt = t->CNT;
                bool     up  = !(t->CR1 & TIM_CR1_DIR);
                if (cnt > PWM_ARR * 3 / 4 && !up) return true;   // just past the peak, counting down: right phase
                // Shift by one half period.
                t->RCR = 2 * PWM_CARRIER_MULT - 2;
                t->SR  = ~TIM_SR_UIF;
                t0     = micros();
                while (!(t->SR & TIM_SR_UIF)) {
                    if (micros() - t0 > 1000) return false;
                }
                t->RCR = 2 * PWM_CARRIER_MULT - 1;
            }
            return false;
        }

#if PWM_CARRIER_MULT > 1
        // With two carrier periods per update each timer could load its duties on either peak: put TIM8's on
        // TIM1's (the one the samples are taken on).  TIM8's next update after TIM1's comes a whole control
        // period later when they coincide, one carrier period later when they do not.
        bool alignUpdatesTogether() {
            const uint32_t carrier = SystemCoreClock / (PWM_FREQUENCY_HZ * PWM_CARRIER_MULT);   // CPU cycles
            for (int attempt = 0; attempt < 4; attempt++) {
                uint32_t t0 = micros();
                TIM1->SR = ~TIM_SR_UIF;
                while (!(TIM1->SR & TIM_SR_UIF)) {
                    if (micros() - t0 > 1000) return false;
                }
                uint32_t c0 = DWT->CYCCNT;
                TIM8->SR = ~TIM_SR_UIF;
                while (!(TIM8->SR & TIM_SR_UIF)) {
                    if (DWT->CYCCNT - c0 > 4 * carrier) return false;
                }
                if (DWT->CYCCNT - c0 > carrier + carrier / 2) return true;
                // One update interval of a single carrier period moves TIM8's update to the other peak.
                TIM8->RCR = 1;
                TIM8->SR  = ~TIM_SR_UIF;
                t0        = micros();
                while (!(TIM8->SR & TIM_SR_UIF)) {
                    if (micros() - t0 > 1000) return false;
                }
                TIM8->RCR = 2 * PWM_CARRIER_MULT - 1;
            }
            return false;
        }
#endif

        // ---------------------------------------------------------------- OPAMP PGAs
        bool initOpamps(const char** why) {
            OPAMP_TypeDef* const inst[6] = { OPAMP1, OPAMP2, OPAMP3, OPAMP4, OPAMP5, OPAMP6 };
            // VINP index per OPAMP, from the HAL's own table (stm32g4xx_hal_opamp.h):
            //   OPAMP1 IO0 = PA1 (ISA1), OPAMP2 IO0 = PA7 (ISB1), OPAMP3 IO0 = PB0 (ISC1),
            //   OPAMP4 IO2 = PB11 (ISA2), OPAMP5 IO0 = PB14 (ISB2), OPAMP6 IO2 = PB13 (ISC2).
            const uint32_t vinp[6] = { OPAMP_NONINVERTINGINPUT_IO0, OPAMP_NONINVERTINGINPUT_IO0, OPAMP_NONINVERTINGINPUT_IO0,
                                       OPAMP_NONINVERTINGINPUT_IO2, OPAMP_NONINVERTINGINPUT_IO0, OPAMP_NONINVERTINGINPUT_IO2 };
            for (int i = 0; i < 6; i++) {
                OPAMP_HandleTypeDef& h = hopamp[i];
                h.Instance                    = inst[i];
                h.Init.PowerMode              = OPAMP_POWERMODE_HIGHSPEED;
                h.Init.Mode                   = OPAMP_PGA_MODE;
                h.Init.NonInvertingInput      = vinp[i];
                h.Init.InternalOutput         = ENABLE;   // to the ADC; the VOUT pins stay free (OPAMP1 VOUT = PA2 = link TX)
                h.Init.TimerControlledMuxmode = OPAMP_TIMERCONTROLLEDMUXMODE_DISABLE;
                h.Init.PgaConnect             = OPAMP_PGA_CONNECT_INVERTINGINPUT_NO;
                h.Init.PgaGain                = OPAMP_PGA_GAIN_16_OR_MINUS_15;
                h.Init.UserTrimming           = OPAMP_TRIMMING_FACTORY;
                if (HAL_OPAMP_Init(&h) != HAL_OK || HAL_OPAMP_Start(&h) != HAL_OK) { *why = "OPAMP"; return false; }
            }
            return true;
        }

        // ---------------------------------------------------------------- ADCs
        bool initAdc(int idx, ADC_TypeDef* inst, const char** why) {
            ADC_HandleTypeDef& h = hadc[idx];
            h.Instance                   = inst;
            h.Init.ClockPrescaler        = ADC_CLOCK_SYNC_PCLK_DIV4;   // 42.5 MHz, fixed latency to the trigger
            h.Init.Resolution            = ADC_RESOLUTION_12B;
            h.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
            h.Init.GainCompensation      = 0;
            h.Init.ScanConvMode          = ADC_SCAN_ENABLE;            // ADC5 converts two injected ranks
            h.Init.EOCSelection          = ADC_EOC_SINGLE_CONV;
            h.Init.LowPowerAutoWait      = DISABLE;
            h.Init.ContinuousConvMode    = DISABLE;
            h.Init.NbrOfConversion       = 1;
            h.Init.DiscontinuousConvMode = DISABLE;
            h.Init.ExternalTrigConv      = ADC_SOFTWARE_START;
            h.Init.ExternalTrigConvEdge  = ADC_EXTERNALTRIGCONVEDGE_NONE;
            h.Init.DMAContinuousRequests = DISABLE;
            h.Init.Overrun               = ADC_OVR_DATA_OVERWRITTEN;
            h.Init.OversamplingMode      = DISABLE;
            if (HAL_ADC_Init(&h) != HAL_OK) { *why = "ADC init"; return false; }
            if (HAL_ADCEx_Calibration_Start(&h, ADC_SINGLE_ENDED) != HAL_OK) { *why = "ADC calibration"; return false; }
            return true;
        }

        bool injected(int idx, uint32_t channel, uint32_t rank, uint32_t nranks, const char** why) {
            ADC_InjectionConfTypeDef j = {};
            j.InjectedChannel               = channel;
            j.InjectedRank                  = rank;
            j.InjectedSamplingTime          = ADC_SAMPLETIME_12CYCLES_5;   // 0.29 us
            j.InjectedSingleDiff            = ADC_SINGLE_ENDED;
            j.InjectedOffsetNumber          = ADC_OFFSET_NONE;
            j.InjectedOffset                = 0;
            j.InjectedNbrOfConversion       = nranks;
            j.InjectedDiscontinuousConvMode = DISABLE;
            j.AutoInjectedConv              = DISABLE;
            j.QueueInjectedContext          = DISABLE;
            j.ExternalTrigInjecConv         = PWM_CARRIER_MULT > 1 ? ADC_EXTERNALTRIGINJEC_T1_TRGO : ADC_EXTERNALTRIGINJEC_T1_TRGO2;
            j.ExternalTrigInjecConvEdge     = ADC_EXTERNALTRIGINJECCONV_EDGE_RISING;
            j.InjecOversamplingMode         = DISABLE;
            if (HAL_ADCEx_InjectedConfigChannel(&hadc[idx], &j) != HAL_OK) { *why = "ADC injected channel"; return false; }
            return true;
        }

        bool regularSampleTime(uint32_t channel, uint32_t time, const char** why) {
            ADC_ChannelConfTypeDef c = {};
            c.Channel      = channel;
            c.Rank         = ADC_REGULAR_RANK_1;
            c.SamplingTime = time;
            c.SingleDiff   = ADC_SINGLE_ENDED;
            c.OffsetNumber = ADC_OFFSET_NONE;
            c.Offset       = 0;
            if (HAL_ADC_ConfigChannel(&hadc[1], &c) != HAL_OK) { *why = "ADC2 regular channel"; return false; }
            return true;
        }

        // ---------------------------------------------------------------- comparators
        uint32_t dacCodeForAmps(float amps) {
            float v = VINP_ZERO_V + amps * VINP_V_PER_A;
            float code = v / ADC_VREF * 4095.0f;
            if (code < 0) code = 0;
            if (code > 4095) code = 4095;
            return (uint32_t)code;
        }

        bool initDac(DAC_HandleTypeDef& h, DAC_TypeDef* inst, const char** why) {
            h.Instance = inst;
            if (HAL_DAC_Init(&h) != HAL_OK) { *why = "DAC init"; return false; }
            DAC_ChannelConfTypeDef c = {};
            c.DAC_HighFrequency           = DAC_HIGH_FREQUENCY_INTERFACE_MODE_AUTOMATIC;
            c.DAC_DMADoubleDataMode       = DISABLE;
            c.DAC_SignedFormat            = DISABLE;
            c.DAC_SampleAndHold           = DAC_SAMPLEANDHOLD_DISABLE;
            c.DAC_Trigger                 = DAC_TRIGGER_NONE;
            c.DAC_Trigger2                = DAC_TRIGGER_NONE;
            c.DAC_OutputBuffer            = DAC_OUTPUTBUFFER_DISABLE;
            c.DAC_ConnectOnChipPeripheral = DAC_CHIPCONNECT_INTERNAL;
            c.DAC_UserTrimming            = DAC_TRIMMING_FACTORY;
            for (uint32_t ch : { DAC_CHANNEL_1, DAC_CHANNEL_2 }) {
                if (HAL_DAC_ConfigChannel(&h, &c, ch) != HAL_OK) { *why = "DAC channel"; return false; }
                HAL_DAC_SetValue(&h, ch, DAC_ALIGN_12B_R, dacCodeForAmps(HW_TRIP_A));
                if (HAL_DAC_Start(&h, ch) != HAL_OK) { *why = "DAC start"; return false; }
            }
            return true;
        }

        bool initComparators(const char** why) {
            // INP = IO1 for all six (COMP1 PA1, COMP2 PA7, COMP4 PB0, COMP6 PB11, COMP7 PB14, COMP5 PB13);
            // INM = a DAC3/DAC4 channel the HAL allows for that comparator.  Order = motor 1 a,b,c,
            // motor 2 a,b,c, matching comparatorOutputs().
            COMP_TypeDef* const inst[6] = { COMP1, COMP2, COMP4, COMP6, COMP7, COMP5 };
            const uint32_t inm[6] = { COMP_INPUT_MINUS_DAC3_CH1, COMP_INPUT_MINUS_DAC3_CH2, COMP_INPUT_MINUS_DAC3_CH2,
                                      COMP_INPUT_MINUS_DAC4_CH2, COMP_INPUT_MINUS_DAC4_CH1, COMP_INPUT_MINUS_DAC4_CH1 };
            for (int i = 0; i < 6; i++) {
                COMP_HandleTypeDef& h = hcomp[i];
                h.Instance          = inst[i];
                h.Init.InputPlus    = COMP_INPUT_PLUS_IO1;
                h.Init.InputMinus   = inm[i];
                h.Init.OutputPol    = COMP_OUTPUTPOL_NONINVERTED;   // high = VINP above the threshold
                h.Init.Hysteresis   = COMP_HYSTERESIS_20MV;
                h.Init.BlankingSrce = COMP_BLANKINGSRC_NONE;
                h.Init.TriggerMode  = COMP_TRIGGERMODE_NONE;
                if (HAL_COMP_Init(&h) != HAL_OK || HAL_COMP_Start(&h) != HAL_OK) { *why = "COMP"; return false; }
            }
            return true;
        }

        // ---------------------------------------------------------------- slow analog
        struct Slow {
            uint32_t channel;
            float    filtered;
            bool     valid;
        };
        Slow     slow[3] = { { ADC_CHANNEL_1, 0, false }, { ADC_CHANNEL_5, 0, false }, { ADC_CHANNEL_11, 0, false } };
        int      slowIdx = 0;
        bool     slowBusy = false;
        volatile bool slowRequest = false;   // set by the main loop, started by the ADC interrupt
        int           slowMode    = 1;       // #SLOW: 0 free-running (old), 1 started by the ADC interrupt, 2 off

        float ntcCelsius(float frac) {
            // frac = Vntc / 3V3A; NTC to GND under a 10k pull-up.
            if (frac < 0.01f || frac > 0.99f) return NAN;
            float r = NTC_PULLUP * frac / (1.0f - frac);
            float invT = 1.0f / 298.15f + logf(r / NTC_R25) / NTC_B;
            return 1.0f / invT - 273.15f;
        }
    }

    // ==================================================================== public

    bool init(const char** why) {
        __HAL_RCC_GPIOA_CLK_ENABLE();
        __HAL_RCC_GPIOB_CLK_ENABLE();
        __HAL_RCC_GPIOC_CLK_ENABLE();
        __HAL_RCC_SYSCFG_CLK_ENABLE();   // OPAMPs and comparators
        __HAL_RCC_TIM1_CLK_ENABLE();
        __HAL_RCC_TIM8_CLK_ENABLE();
        __HAL_RCC_TIM4_CLK_ENABLE();
        __HAL_RCC_ADC12_CLK_ENABLE();
        __HAL_RCC_ADC345_CLK_ENABLE();
        __HAL_RCC_DAC3_CLK_ENABLE();
        __HAL_RCC_DAC4_CLK_ENABLE();
        __HAL_RCC_TIM3_CLK_ENABLE();
        __HAL_RCC_PWR_CLK_ENABLE();

        // PB4 (U9 sync clock) low, as a push-pull output, until #SYNC starts the clock.  After reset it is
        // JTRST with a pull-up, and also UCPD1's CC2: the dead-battery pull-down must be off first.
        PWR->CR3 |= PWR_CR3_UCPD_DBDIS;
        syncPinLow();

        // A debugger halt stops the PWM timers, which turns the bridges off.
        __HAL_DBGMCU_FREEZE_TIM1();
        __HAL_DBGMCU_FREEZE_TIM8();
        __HAL_DBGMCU_FREEZE_IWDG();

        // Timers first, so the gate pins are driven low the moment they become timer outputs.
        for (int m = 0; m < 2; m++) {
            if (!initPwmTimer(m, why)) return false;
        }
        BOOT_TRACE_POINT("PWM timers");
        initPwmPins();
        BOOT_TRACE_POINT("PWM pins");

        // Sense pins: analog (OPAMP VINP and COMP INP share them).  Slow analog too.
        gpioAnalog(GPIOA, GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_7);
        gpioAnalog(GPIOB, GPIO_PIN_0 | GPIO_PIN_11 | GPIO_PIN_13 | GPIO_PIN_14);
        gpioAnalog(GPIOC, GPIO_PIN_4 | GPIO_PIN_5);
        BOOT_TRACE_POINT("analog pins");

        if (!initOpamps(why)) return false;
        BOOT_TRACE_POINT("OPAMPs");

        ADC_TypeDef* const adcs[5] = { ADC1, ADC2, ADC3, ADC4, ADC5 };
        for (int i = 0; i < 5; i++) {
            if (!initAdc(i, adcs[i], why)) return false;
            BOOT_TRACE_POINT(i == 0 ? "ADC1" : i == 1 ? "ADC2" : i == 2 ? "ADC3" : i == 3 ? "ADC4" : "ADC5");
        }
        // Motor 1: OPAMP1 -> ADC1, OPAMP2 -> ADC2, OPAMP3 -> ADC3.  Motor 2: OPAMP4 + OPAMP5 -> ADC5
        // (two ranks), OPAMP6 -> ADC4.
        if (!injected(0, ADC_CHANNEL_VOPAMP1, ADC_INJECTED_RANK_1, 1, why)) return false;
        if (!injected(1, ADC_CHANNEL_VOPAMP2, ADC_INJECTED_RANK_1, 1, why)) return false;
        if (!injected(2, ADC_CHANNEL_VOPAMP3_ADC3, ADC_INJECTED_RANK_1, 1, why)) return false;
        if (!injected(3, ADC_CHANNEL_VOPAMP6, ADC_INJECTED_RANK_1, 1, why)) return false;
        if (!injected(4, ADC_CHANNEL_VOPAMP4, ADC_INJECTED_RANK_1, 2, why)) return false;
        if (!injected(4, ADC_CHANNEL_VOPAMP5, ADC_INJECTED_RANK_2, 2, why)) return false;
        // ADC2's regular group reads VBUS (IN1) and the NTCs (IN5, IN11) between the injected samples.
        // Sampling times can only be set while nothing converts, so set them all now.
        if (!regularSampleTime(ADC_CHANNEL_5, ADC_SAMPLETIME_247CYCLES_5, why)) return false;
        if (!regularSampleTime(ADC_CHANNEL_11, ADC_SAMPLETIME_247CYCLES_5, why)) return false;
        if (!regularSampleTime(ADC_CHANNEL_1, ADC_SAMPLETIME_47CYCLES_5, why)) return false;
        BOOT_TRACE_POINT("ADC channels");

        if (!initDac(hdac3, DAC3, why)) return false;
        if (!initDac(hdac4, DAC4, why)) return false;
        BOOT_TRACE_POINT("DACs");
        delayMicroseconds(20);   // DAC settling before the comparators can see a threshold
        if (!initComparators(why)) return false;
        BOOT_TRACE_POINT("comparators");

        // Fan: TIM4 CH1 on PB6, 25 kHz, off.
        htimFan.Instance               = TIM4;
        htimFan.Init.Prescaler         = 0;
        htimFan.Init.CounterMode       = TIM_COUNTERMODE_UP;
        htimFan.Init.Period            = TIMER_CLOCK_HZ / FAN_PWM_HZ - 1;
        htimFan.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
        htimFan.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
        if (HAL_TIM_PWM_Init(&htimFan) != HAL_OK) { *why = "fan timer"; return false; }
        TIM_OC_InitTypeDef oc = {};
        oc.OCMode     = TIM_OCMODE_PWM1;
        oc.Pulse      = 0;
        oc.OCPolarity = TIM_OCPOLARITY_HIGH;
        if (HAL_TIM_PWM_ConfigChannel(&htimFan, &oc, TIM_CHANNEL_1) != HAL_OK) { *why = "fan channel"; return false; }
        gpioOut(GPIOB, GPIO_PIN_6, GPIO_AF2_TIM4);
        HAL_TIM_PWM_Start(&htimFan, TIM_CHANNEL_1);
        BOOT_TRACE_POINT("fan timer");

        pinMode(PIN_BEAM_LED, OUTPUT);
        digitalWrite(PIN_BEAM_LED, HIGH);   // beam on for good, as the ESP32 board did
        pinMode(PIN_BEAM_DETECT, INPUT);    // 10k pull-up on the board
        pinMode(PIN_STATUS_LED, OUTPUT);
        digitalWrite(PIN_STATUS_LED, LOW);
        return true;
    }

    bool start(const char** why) {
        // Start the injected conversions (they wait for the trigger), interrupt on ADC5's end of
        // sequence: ADC5 converts two ranks, so it finishes last.
        for (int i = 0; i < 5; i++) {
            if (HAL_ADCEx_InjectedStart(&hadc[i]) != HAL_OK) { *why = "ADC injected start"; return false; }
        }
        BOOT_TRACE_POINT("ADC injected start");
        ADC5->ISR = ADC_ISR_JEOS | ADC_ISR_JEOC;
        ADC5->IER |= ADC_IER_JEOSIE;
        HAL_NVIC_SetPriority(ADC5_IRQn, 0, 0);

        // Start both PWM counters back to back (a few ns apart) so both bridges sample and switch in
        // step: the peak sample then sees neither bridge switching.
        __disable_irq();
        TIM1->CNT = 0;
        TIM8->CNT = 0;
        TIM1->CR1 |= TIM_CR1_CEN;
        TIM8->CR1 |= TIM_CR1_CEN;
        __enable_irq();

        BOOT_TRACE_POINT("PWM counters running");
        bool ok1 = alignUpdateToPeak(TIM1);
        bool ok8 = alignUpdateToPeak(TIM8);
#if PWM_CARRIER_MULT > 1
        ok8 = ok8 && alignUpdatesTogether();
#endif
        g_update_phase = (ok1 && ok8) ? "peak" : "NOT ALIGNED";
        if (!ok1 || !ok8) { *why = "PWM update event not on the peak"; return false; }

        HAL_NVIC_EnableIRQ(ADC5_IRQn);
        return true;
    }

    bool enableOutputs(int m) {
        TIM_TypeDef* t = TIMS[m];
        if (t->SR & TIM_SR_BIF) return false;
        t->BDTR |= TIM_BDTR_MOE;
        // MOE reads back set only after a short resynchronisation (board 1: clear at once, set 1 us later,
        // with the break filter at fDTS/8 x 8).  Reading it straight away made every enable fail.
        uint32_t c0 = DWT->CYCCNT;
        while (!(t->BDTR & TIM_BDTR_MOE)) {
            if (t->SR & TIM_SR_BIF) return false;                            // a break cleared it
            if (DWT->CYCCNT - c0 > SystemCoreClock / 200000) return false;   // 5 us: a break input still high
        }
        return true;
    }

    void disableOutputs(int m) {
        TIMS[m]->BDTR &= ~TIM_BDTR_MOE;
    }

    bool outputsEnabled(int m) {
        return (TIMS[m]->BDTR & TIM_BDTR_MOE) != 0;
    }

    void writeDuty(int m, uint16_t a, uint16_t b, uint16_t c) {
        TIM_TypeDef* t = TIMS[m];
        t->CCR1 = a;
        t->CCR2 = b;
        t->CCR3 = c;
    }

    bool breakLatched(int m) {
        return (TIMS[m]->SR & TIM_SR_BIF) != 0;
    }

    bool clearBreak(int m) {
        TIMS[m]->SR = ~TIM_SR_BIF;
        return !breakLatched(m);
    }

    uint8_t comparatorOutputs() {
        COMP_TypeDef* const inst[6] = { COMP1, COMP2, COMP4, COMP6, COMP7, COMP5 };
        uint8_t             bits    = 0;
        for (int i = 0; i < 6; i++)
            if (inst[i]->CSR & COMP_CSR_VALUE) bits |= 1u << i;
        return bits;
    }

    void comparatorHighCounts(uint16_t counts[6], int reads) {
        COMP_TypeDef* const inst[6] = { COMP1, COMP2, COMP4, COMP6, COMP7, COMP5 };
        for (int i = 0; i < 6; i++) counts[i] = 0;
        for (int r = 0; r < reads; r++)
            for (int i = 0; i < 6; i++)
                if (inst[i]->CSR & COMP_CSR_VALUE) counts[i]++;
    }

    uint32_t timerStatus(int m) {
        return TIMS[m]->SR;
    }

    float hardwareTripAmps() {
        uint32_t code = DAC3->DHR12R1 & 0xFFF;
        return ((float)code / 4095.0f * ADC_VREF - VINP_ZERO_V) / VINP_V_PER_A;
    }

    void setHardwareTripAmps(int motor, float amps) {
        uint32_t           code = dacCodeForAmps(amps);
        DAC_HandleTypeDef& h    = motor ? hdac4 : hdac3;
        HAL_DAC_SetValue(&h, DAC_CHANNEL_1, DAC_ALIGN_12B_R, code);
        HAL_DAC_SetValue(&h, DAC_CHANNEL_2, DAC_ALIGN_12B_R, code);
    }

    void setHardwareTripAmps(float amps) {
        setHardwareTripAmps(0, amps);
        setHardwareTripAmps(1, amps);
    }

    float hardwareTripAmps(int motor) {
        uint32_t code = (motor ? DAC4->DHR12R1 : DAC3->DHR12R1) & 0xFFF;
        return ((float)code / 4095.0f * ADC_VREF - VINP_ZERO_V) / VINP_V_PER_A;
    }

    void setBreakFilter(uint32_t bkf) {
        // With MOE clear only (the caller refuses while driving).  Board 1 ignored a plain read-modify-write
        // of BDTR with BKE set; this clears BKE for the write, then sets it again with the new filter.
        for (int m = 0; m < 2; m++) {
            uint32_t v = (TIMS[m]->BDTR & ~(TIM_BDTR_BKF | TIM_BDTR_MOE)) | ((bkf & 0xFu) << TIM_BDTR_BKF_Pos);
            TIMS[m]->BDTR = v & ~TIM_BDTR_BKE;
            TIMS[m]->BDTR = v;
        }
    }

    uint32_t breakFilter() {
        return (TIM1->BDTR & TIM_BDTR_BKF) >> TIM_BDTR_BKF_Pos;
    }

    uint16_t rawCurrent(int m, int p) {
        if (m == 0) {
            switch (p) {
                case 0: return ADC1->JDR1;
                case 1: return ADC2->JDR1;
                default: return ADC3->JDR1;
            }
        }
        switch (p) {
            case 0: return ADC5->JDR1;
            case 1: return ADC5->JDR2;
            default: return ADC4->JDR1;
        }
    }

    void serviceSlowAnalog() {
        if (slowBusy) {
            if (!(ADC2->ISR & ADC_ISR_EOC)) return;   // still converting
            uint32_t raw = ADC2->DR;                  // reading DR clears EOC
            slowBusy = false;
            Slow& s = slow[slowIdx];
            float v = raw * (ADC_VREF / ADC_FULL_SCALE);
            if (!s.valid) {
                s.filtered = v;
                s.valid    = true;
            } else {
                s.filtered += (v - s.filtered) * 0.2f;
            }
            slowIdx = (slowIdx + 1) % 3;
        }
        if (slowMode == 2) return;
        if (slowRequest || (ADC2->CR & ADC_CR_ADSTART)) return;
        // One regular conversion of the next channel.  The ADC interrupt starts it just after the
        // current samples (slowKickFromIsr), so it is over long before the next PWM-peak trigger: a
        // regular conversion still running at the trigger corrupts motor 1's phase B sample on ADC2.
        // The HAL's ADC_CHANNEL_n constants are bitfield encodings, not plain numbers: (ADC_CHANNEL_1 & 0x1F)
        // is 2 (PA1, motor 1's phase A shunt input) and ADC_CHANNEL_5/11 give 0.  SQ1 needs the number.
        uint32_t ch = __LL_ADC_CHANNEL_TO_DECIMAL_NB(slow[slowIdx].channel);
        ADC2->SQR1  = (ch & 0x1F) << ADC_SQR1_SQ1_Pos;   // L = 0: one conversion
        ADC2->ISR   = ADC_ISR_EOC | ADC_ISR_EOS | ADC_ISR_OVR;
        slowBusy    = true;
        if (slowMode == 0) {
            ADC2->CR |= ADC_CR_ADSTART;
        } else {
            slowRequest = true;
        }
    }

    void setSlowMode(int mode) {
        slowMode = mode < 0 ? 0 : mode > 2 ? 2 : mode;
    }

    void slowKickFromIsr() {
        if (slowRequest) {
            slowRequest = false;
            ADC2->CR |= ADC_CR_ADSTART;
        }
    }

    float vbus() {
        return slow[0].valid ? slow[0].filtered * VBUS_DIVIDER : 0.0f;
    }

    float slowPinVolts(int i) {
        return (i >= 0 && i < 3 && slow[i].valid) ? slow[i].filtered : NAN;
    }

    float temperature(int n) {
        const Slow& s = slow[n == 0 ? 1 : 2];
        if (!s.valid) return NAN;
        return ntcCelsius(s.filtered / ADC_VREF);
    }

    void setFanDuty(uint8_t duty) {
        uint32_t arr = TIM4->ARR + 1;
        TIM4->CCR1   = (uint32_t)duty * arr / 255u;
    }


    // ---------------------------------------------------------------- U9 sync clock
    uint32_t tim3ClockHz() {
        // APB1 timers run at PCLK1, or twice it when APB1 is divided.
        uint32_t pclk1 = HAL_RCC_GetPCLK1Freq();
        return (RCC->CFGR & RCC_CFGR_PPRE1_2) ? 2 * pclk1 : pclk1;
    }

    bool syncStart(uint32_t rise, const char** why) {
        if (!SYNC_AVAILABLE) { *why = "the PWM period is not 25 sync periods (PWM frequency override)"; return false; }
        if (!(TIM1->CR1 & TIM_CR1_CEN)) { *why = "PWM timers not running"; return false; }
        if (tim3ClockHz() != TIMER_CLOCK_HZ) { *why = "TIM3 clock differs from TIM1's"; return false; }
        syncStop();
        rise %= SYNC_PERIOD_TICKS;
        TIM3->CR1   = 0;
        TIM3->SMCR  = 0;
        TIM3->PSC   = 0;
        TIM3->ARR   = SYNC_PERIOD_TICKS - 1;
        TIM3->CCMR1 = (6u << TIM_CCMR1_OC1M_Pos) | TIM_CCMR1_OC1PE;   // PWM mode 1: high while CNT < CCR1
        TIM3->CCR1  = SYNC_HIGH_TICKS;
        TIM3->EGR   = TIM_EGR_UG;                                     // load ARR/CCR1 (clears CNT)
        // The counter wraps to 0 (rising edge) `rise` ticks after it starts.
        TIM3->CNT   = (SYNC_PERIOD_TICKS - rise) % SYNC_PERIOD_TICKS;
        TIM3->SR    = 0;
        TIM3->CCER  = TIM_CCER_CC1E;
        // TIM1 TRGO = update event, once per PWM period at the peak (RCR = 1, start() aligned it).  TIM3 in
        // trigger mode on ITR0 (= TIM1 TRGO): the first event sets CEN; later ones change nothing.  Both
        // timers count the same 170 MHz clock, so the phase then never drifts.
        TIM1->CR2  = (TIM1->CR2 & ~TIM_CR2_MMS) | TIM_CR2_MMS_1;
        TIM3->SMCR = (0u << TIM_SMCR_TS_Pos) | TIM_SMCR_SMS_2 | TIM_SMCR_SMS_1;
        GPIO_InitTypeDef g = {};
        g.Pin       = GPIO_PIN_4;
        g.Mode      = GPIO_MODE_AF_PP;
        g.Pull      = GPIO_NOPULL;
        g.Speed     = GPIO_SPEED_FREQ_HIGH;
        g.Alternate = GPIO_AF2_TIM3;
        HAL_GPIO_Init(GPIOB, &g);
        uint32_t t0 = micros();
        while (!(TIM3->CR1 & TIM_CR1_CEN)) {
            if (micros() - t0 > 1000) {
                syncStop();
                *why = "TIM3 never triggered from TIM1";
                return false;
            }
        }
        g_sync_on   = true;
        g_sync_rise = rise;
        // The trigger starts TIM3 from 0 at the peak whatever CNT was preset to (board 2: the first start put the
        // rising edge on the peak).  So measure the phase against TIM1 and move the counter.  A move lands L ticks
        // after the read it is based on, so the first move (k = 0) leaves an error of -L; the next uses k = L.
        int32_t k = 0;
        for (int i = 0; i < 5; i++) {
            int32_t spread, e = syncPhaseError(&spread);
            if (e >= -1 && e <= 1) break;
            if (i > 0) k -= e;
            const int32_t P     = (int32_t)SYNC_PERIOD_TICKS;
            uint32_t      delta = (uint32_t)((((k - e) % P) + P) % P);
            __disable_irq();
            uint32_t c = TIM3->CNT + delta;
            if (c >= SYNC_PERIOD_TICKS) c -= SYNC_PERIOD_TICKS;
            TIM3->CNT = c;
            __enable_irq();
        }
        return true;
    }

    void syncStop() {
        TIM3->CR1  = 0;
        TIM3->SMCR = 0;
        TIM3->CCER = 0;
        syncPinLow();
        g_sync_on = false;
    }

    bool     syncRunning() { return g_sync_on && (TIM3->CR1 & TIM_CR1_CEN); }
    uint32_t syncRise() { return g_sync_rise; }

    int32_t syncPhaseError(int32_t* spread) {
        // Read both counters back to back and work out TIM3's count expected from TIM1's position.
        int32_t lo = 1 << 30, hi = -(1 << 30), sum = 0;
        const int N = 16;
#if PWM_CARRIER_MULT > 1
        int tries = 0;
#endif
        for (int i = 0; i < N; i++) {
            __disable_irq();
            uint32_t c1  = TIM1->CNT;
            uint32_t dir = TIM1->CR1 & TIM_CR1_DIR;
            uint32_t c3  = TIM3->CNT;
#if PWM_CARRIER_MULT > 1
            uint32_t el = DWT->CYCCNT - g_adc_isr_cyc;   // since the control interrupt began, ~200 ticks after its peak
#endif
            __enable_irq();
            // Ticks since the peak: counting down from ARR, or up again after the valley.
            uint32_t since = dir ? (PWM_ARR - c1) : (PWM_ARR + c1);
#if PWM_CARRIER_MULT > 1
            // The clock's phase is against the peak the samples are taken on, every second one.  Right after a
            // peak its interrupt may not have run yet: read again.
            if (since < 400 && ++tries < 64) {
                i--;
                delayMicroseconds(5);
                continue;
            }
            if (el + 200 > since + PWM_ARR) since += 2 * PWM_ARR;
#endif
            int32_t  want  = (int32_t)((since + SYNC_PERIOD_TICKS - g_sync_rise) % SYNC_PERIOD_TICKS);
            int32_t  e     = (int32_t)c3 - want;
            if (e > (int32_t)SYNC_PERIOD_TICKS / 2) e -= SYNC_PERIOD_TICKS;
            if (e < -(int32_t)SYNC_PERIOD_TICKS / 2) e += SYNC_PERIOD_TICKS;
            lo = e < lo ? e : lo;
            hi = e > hi ? e : hi;
            sum += e;
            delayMicroseconds(7);
        }
        if (spread) *spread = hi - lo;
        return sum / N;
    }

    uint32_t pinRiseCycles(char port, int pin, int reps, uint32_t* maxCycles) {
        GPIO_TypeDef* gp = port == 'B' ? GPIOB : port == 'D' ? GPIOD : nullptr;
        if (!gp || pin < 0 || pin > 15) return 0;
        if (port == 'D') __HAL_RCC_GPIOD_CLK_ENABLE();
        bool resume = port == 'B' && pin == 4 && g_sync_on;
        if (port == 'B' && pin == 4) syncStop();
        const uint32_t sh = 2 * pin, bit = 1u << pin;
        uint32_t moder = gp->MODER, pupdr = gp->PUPDR, otyper = gp->OTYPER, odr = gp->ODR;
        gp->OTYPER &= ~bit;
        gp->PUPDR = (gp->PUPDR & ~(3u << sh)) | (1u << sh);   // pull-up
        const uint32_t limit = SystemCoreClock / 50000;       // 20 us
        uint64_t total = 0;
        uint32_t worst = 0, good = 0;
        for (int r = 0; r < reps; r++) {
            gp->BRR   = bit;
            gp->MODER = (gp->MODER & ~(3u << sh)) | (1u << sh);   // output, low
            delayMicroseconds(50);                                 // discharge whatever hangs on the pin
            __disable_irq();
            uint32_t c0 = DWT->CYCCNT;
            gp->MODER &= ~(3u << sh);                              // input: the pull-up takes over
            uint32_t dt;
            while (!(gp->IDR & bit)) {
                if (DWT->CYCCNT - c0 > limit) break;
            }
            dt = DWT->CYCCNT - c0;
            __enable_irq();
            if (dt > limit) continue;
            total += dt;
            worst = dt > worst ? dt : worst;
            good++;
            delayMicroseconds(20);
            watchdogKick();   // 500 reps x 4 pins is ~150 ms
        }
        gp->MODER  = moder;
        gp->PUPDR  = pupdr;
        gp->OTYPER = otyper;
        gp->ODR    = odr;
        if (port == 'B' && pin == 4) {
            syncPinLow();
            if (resume) {
                const char* why;
                syncStart(g_sync_rise, &why);
            }
        }
        if (maxCycles) *maxCycles = worst;
        return good ? (uint32_t)(total / good) : 0;
    }

    void watchdogStart() {
        // LSI ~32 kHz / 32 = 1 kHz: reload = WATCHDOG_MS.
        IWDG->KR  = 0xCCCC;   // start
        IWDG->KR  = 0x5555;   // unlock PR/RLR
        IWDG->PR  = 3;        // /32
        IWDG->RLR = WATCHDOG_MS;
        uint32_t t0 = millis();
        while (IWDG->SR && millis() - t0 < 50) {}
        IWDG->KR = 0xAAAA;
    }

    void watchdogKick() {
        IWDG->KR = 0xAAAA;
    }
}
