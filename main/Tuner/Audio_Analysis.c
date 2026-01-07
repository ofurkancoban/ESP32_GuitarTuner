#include "Audio_Analysis.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "esp_heap_caps.h"

static const char *TAG = "Tuner";

#define I2S_NUM         I2S_NUM_1 
#define SAMPLE_RATE     22050 // Requested SR
#define BUFFER_SIZE     2048  // 2048 Samples (~92ms)
#define MIN_FREQ        75.0f  // Standard Tuning Only (Min E2=82Hz). Filters D2 (73Hz) & A1 (55Hz).
#define MAX_FREQ        400.0f // Optimized (High E ~330Hz, margin up to 450Hz)

// Globals
float tuner_frequency = 0.0f;
char tuner_note_name[4] = "";
int tuner_cents = 0;
tuner_mode_t tuner_mode = TUNER_MODE_AUTO;
float tuner_target_freq = 0.0f;
char tuner_target_name[4] = "";

static i2s_chan_handle_t rx_handle = NULL;
static TaskHandle_t tuner_task_handle = NULL;
static bool tuner_active = false; // Default OFF per user request

// Low Pass Filter State
static float lpf_prev = 0.0f;
// Alpha for ~1400Hz cutoff at 22050Hz: Alpha ~= 0.35
// Reduced to 0.15f to aggressively filter highs (helps A2 vs B3/Noise)
#define LPF_ALPHA 0.15f 

// Noise Gate Hysteresis (Schmitt Trigger)
// HIGH: Must exceed this to START detection (Blocks B3 Ghost)
// LOW: Must drop below this to STOP detection (Allows Sustain)
#define MAGNITUDE_THRESHOLD_HIGH 40000.0f // Slightly less sensitive
#define MAGNITUDE_THRESHOLD_LOW  13000.0f // Moderate sustain 

// Guitar Frequencies (Standard Tuning with ±10 cents tolerance)
#define FREQ_E2 82.41f
#define FREQ_A2 110.00f
#define FREQ_D3 146.83f
#define FREQ_G3 196.00f
#define FREQ_B3 246.94f
#define FREQ_E4 329.63f

void Tuner_Set_Mode(tuner_mode_t mode) {
    tuner_mode = mode;
    switch (mode) {
        case TUNER_MODE_E2: tuner_target_freq = FREQ_E2; strcpy(tuner_target_name, "E2"); break;
        case TUNER_MODE_A2: tuner_target_freq = FREQ_A2; strcpy(tuner_target_name, "A2"); break;
        case TUNER_MODE_D3: tuner_target_freq = FREQ_D3; strcpy(tuner_target_name, "D3"); break;
        case TUNER_MODE_G3: tuner_target_freq = FREQ_G3; strcpy(tuner_target_name, "G3"); break;
        case TUNER_MODE_B3: tuner_target_freq = FREQ_B3; strcpy(tuner_target_name, "B3"); break;
        case TUNER_MODE_E4: tuner_target_freq = FREQ_E4; strcpy(tuner_target_name, "E4"); break;
        default: tuner_target_freq = 0; strcpy(tuner_target_name, ""); break; // AUTO
    }
}

// EMA Filter State
static float ema_freq = 0.0f;
static float ema_cents = 0.0f;
#define ALPHA_FREQ 0.03f // Very smooth tracking
#define ALPHA_CENTS 0.05f // "Heavy" needle feel (less jitter)

// Debounce State (Anti-Glitch)
static int current_string_idx = -1;
static int pending_string_idx = -1;
static int debounce_counter = 0;
#define DEBOUNCE_THRESHOLD 5 // ~50ms stability requirement

// Dynamic Alpha: Adjusts responsiveness based on signal strength
void analyze_pitch(float freq, int64_t mag) {
    if (freq < MIN_FREQ || freq >= MAX_FREQ) {
        if (tuner_mode == TUNER_MODE_AUTO) {
            strcpy(tuner_note_name, "");
            current_string_idx = -1;
            pending_string_idx = -1;
            debounce_counter = 0;
        }
        return; 
    }


    // G3 REMAP LOGIC:
    // With Reverse Search, G3 (196Hz) often drops to G2 (98Hz).
    // G2 range (90-103Hz) is safely between E2 (82Hz) and A2 (110Hz).
    // If we see 90-103Hz, we force it to G3.
    if (freq > 90.0f && freq < 103.0f) {
        freq *= 2.0f; // 98Hz -> 196Hz
    }

    // B3 REMAP LOGIC:
    // B3 (247Hz) drops to B2 (123Hz).
    // B2 range (118-129Hz) is safely between A2 (110Hz) and D3 (147Hz).
    if (freq > 118.0f && freq < 129.0f) {
        freq *= 2.0f; // 123Hz -> 246Hz
    }

    if (ema_freq == 0.0f) ema_freq = freq; 
    // Dynamic Alpha Logic
    float current_alpha = ALPHA_FREQ;
    
    // 1. Attack / Strong Signal -> Faster Response
    if (mag > MAGNITUDE_THRESHOLD_HIGH * 2) {
        current_alpha = 0.08f; // Fast tracking for new notes
    } 
    // 2. Sustain / Weak Signal -> Slower Response (Stability)
    else if (mag < MAGNITUDE_THRESHOLD_HIGH) {
        // Linearly scale down alpha: 25k mag -> ~0.015 alpha
        // Linearly scale down alpha: 25k mag -> ~0.02 alpha
        float ratio = (float)mag / MAGNITUDE_THRESHOLD_HIGH;
        current_alpha = (ALPHA_FREQ * ratio) + 0.01f; // Add base responsiveness
        if (current_alpha < 0.015f) current_alpha = 0.015f; // Raise floor (prev 0.005 was too slow)
    }

    if (ema_freq == 0.0f) ema_freq = freq; 
    else ema_freq = (ema_freq * (1.0f - current_alpha)) + (freq * current_alpha);
    
    tuner_frequency = ema_freq;

    // Smart Auto Lock
    if (tuner_mode == TUNER_MODE_AUTO) {
        float guitar_freqs[] = {FREQ_E2, FREQ_A2, FREQ_D3, FREQ_G3, FREQ_B3, FREQ_E4};
        const char *guitar_names[] = {"E2", "A2", "D3", "G3", "B3", "E4"};
        
        float min_diff = 10000.0f;
        int detected_idx = -1;

        // Find nearest string
        for (int i=0; i<6; i++) {
             float diff = 1200.0f * log2f(freq / guitar_freqs[i]);
             if (diff < 0) diff = -diff; 

             if (diff < min_diff) {
                 min_diff = diff;
                 detected_idx = i;
             }
        }

        // Harmonic Correction (Modify detected_idx BEFORE Debounce)
        if (detected_idx != -1) {
             // Check E2 (0) -> B3 (4) [3rd Harmonic ~ +19 semitones]
            if (current_string_idx == 0 && detected_idx == 4) {
                 detected_idx = 0; // Fake E2
                 tuner_frequency = tuner_frequency / 3.0f; 
                 ema_freq = tuner_frequency;
            }
            // Check A2 (1) -> E4 (5) [3rd Harmonic]
            else if (current_string_idx == 1 && detected_idx == 5) {
                 detected_idx = 1; // Fake A2
                 tuner_frequency = tuner_frequency / 3.0f;
                 ema_freq = tuner_frequency;
            }
        }

        // Debounce Logic
        if (current_string_idx == -1) {
            // First lock - Instant
            current_string_idx = detected_idx;
        } else {
            if (detected_idx != current_string_idx && detected_idx != -1) {
                // Potential switch?
                if (detected_idx == pending_string_idx) {
                    debounce_counter++;
                    if (debounce_counter >= DEBOUNCE_THRESHOLD) {
                        current_string_idx = detected_idx; // Switch confirmed
                        debounce_counter = 0;
                    }
                } else {
                    // New candidate
                    pending_string_idx = detected_idx;
                    debounce_counter = 0;
                }
            } else {
                // Still same string (or detected became -1) - reset debounce
                debounce_counter = 0;
                pending_string_idx = -1;
            }
        }

        if (current_string_idx != -1) { 
            tuner_target_freq = guitar_freqs[current_string_idx];
            strcpy(tuner_target_name, guitar_names[current_string_idx]); 
        }
    }

    if (tuner_target_freq > 0.0f) {
        float cents_float = 1200.0f * log2f(tuner_frequency / tuner_target_freq);
        
        if (ema_cents == 0.0f) ema_cents = cents_float;
        else ema_cents = (ema_cents * (1.0f - ALPHA_CENTS)) + (cents_float * ALPHA_CENTS);

        if (ema_cents > 99) ema_cents = 99;
        if (ema_cents < -99) ema_cents = -99;
        
        tuner_cents = (int)ema_cents;
        strcpy(tuner_note_name, tuner_target_name); 
    }
}

// AMDF Algo
// AMDF Algo (Optimized V4.0)
// Returns detected frequency or 0.0f if failed
// Accepts pre-allocated 'amdf_values' buffer to avoid heap fragmentation
float AMDF_Detect_Pitch(int16_t *samples, int len, int32_t *amdf_values) {
    int min_period = SAMPLE_RATE / MAX_FREQ; // 22050 / 500 = 44
    int max_period = SAMPLE_RATE / MIN_FREQ; // 22050 / 40 = 551

    if (max_period > len / 2) max_period = len / 2;

    int32_t min_amdf_global = 2147483647; // Max int
    // V4.0 Memory Fix: Buffer provided by caller (Static Allocation)
    if (!amdf_values) return 0.0f;

    // 1. Calculate AMDF for all lags and find Global Min
    for (int k = min_period; k <= max_period; k++) {
        int64_t current_amdf_sum = 0;
        int comparisons = 0;
        // Optimization: step 4
        for (int i = 0; i < len - k; i += 4) { 
            int16_t delta = samples[i] - samples[i+k];
            current_amdf_sum += (delta < 0 ? -delta : delta); // abs
            comparisons++;
        }
        // Normalize
        if (comparisons > 0) {
            amdf_values[k] = (int32_t)((current_amdf_sum * 1000) / comparisons);
        } else {
            amdf_values[k] = 2147483647; // Effectively infinity
        }

        if (amdf_values[k] < min_amdf_global) {
            min_amdf_global = amdf_values[k];
        }
    }

    // 2. Use Global Minimum (Simplest Robust Method)
    // Removed "First Dip" logic as it might be causing misses on thick strings.
    int best_lag = -1;
    // We already found min_amdf_global above. Find the index.
    // Ideally we want the first occurrence of something close to global min if duplicates exist.
    
    // Bias towards larger lags (Lower Freq) or Smaller Lags (Higher Freq)?
    // Global Min is usually the fundamental.
    
    // 2. Use Global Minimum
    // V4.0 LOGIC FIX: Scan from MAX_PERIOD (Low Freq / Fundamental) down to MIN_PERIOD
    // This prioritizes the Fundamental frequency over Harmonics (which have smaller periods).
    
    for (int k = max_period; k >= min_period; k--) {
        if (amdf_values[k] == min_amdf_global) {
            best_lag = k;
            break; // Found the fundamental!
        }
    }
    
    // Cleanup
    // Cleanup handled by caller (Static Buffer)
    
    if (best_lag == -1) return 0.0f;

    // Parabolic Interpolation
    // Recalculate neighbors precisely for interp logic
    
    // Calculate y1 (lag - 1)
    int64_t sum_y1 = 0; int cnt_y1 = 0;
    int k_prev = best_lag - 1;
    if (k_prev < min_period) k_prev = min_period; // Ensure k_prev is within bounds
    for(int i=0; i<len-k_prev; i+=4) { int d=samples[i]-samples[i+k_prev]; sum_y1+=abs(d); cnt_y1++; }
    float y1 = (cnt_y1 > 0) ? (float)((sum_y1*1000)/cnt_y1) : 2147483647.0f;

    // Calculate y2 (best_lag)
    int64_t sum_y2 = 0; int cnt_y2 = 0;
    for(int i=0; i<len-best_lag; i+=4) { int d=samples[i]-samples[i+best_lag]; sum_y2+=abs(d); cnt_y2++; }
    float y2 = (cnt_y2 > 0) ? (float)((sum_y2*1000)/cnt_y2) : 2147483647.0f;

    // Calculate y3 (lag + 1)
    int64_t sum_y3 = 0; int cnt_y3 = 0;
    int k_next = best_lag + 1;
    if (k_next > max_period) k_next = max_period; // Ensure k_next is within bounds
    for(int i=0; i<len-k_next; i+=4) { int d=samples[i]-samples[i+k_next]; sum_y3+=abs(d); cnt_y3++; }
    float y3 = (cnt_y3 > 0) ? (float)((sum_y3*1000)/cnt_y3) : 2147483647.0f;
    
    float denom = 2.0f * (y1 - 2.0f * y2 + y3);
    float d = 0.0f;
    if (fabsf(denom) > 0.0001f) { // Avoid division by zero or very small numbers
        d = (y1 - y3) / denom;
    }

    float true_period = (float)best_lag + d;
    return (float)SAMPLE_RATE / true_period;
}

void Tuner_Task(void *arg) {
    // 1. Initialize I2S
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM, I2S_ROLE_MASTER);
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, NULL, &rx_handle));
    
    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = GPIO_NUM_15,
            .ws = GPIO_NUM_2,
            .dout = I2S_GPIO_UNUSED,
            .din = GPIO_NUM_39,
        },
    };
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_RIGHT; 
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx_handle, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(rx_handle));

    // Buffers
    // Raw I2S buffer (32-bit)
    int32_t *i2s_raw = (int32_t *)heap_caps_calloc(BUFFER_SIZE, sizeof(int32_t), MALLOC_CAP_SPIRAM);
    // Processed buffer (16-bit for AMDF efficiency)
    int16_t *process_buff = (int16_t *)heap_caps_calloc(BUFFER_SIZE, sizeof(int16_t), MALLOC_CAP_SPIRAM);
    // V4.0: Pre-allocate AMDF buffer (Max period ~551) - Round up to 1024 for safety
    int32_t *amdf_static_buff = (int32_t *)heap_caps_calloc(1024, sizeof(int32_t), MALLOC_CAP_SPIRAM);

    if (!i2s_raw || !process_buff || !amdf_static_buff) {
        ESP_LOGE(TAG, "Failed to allocate buffers");
        vTaskDelete(NULL);
    }

    size_t bytes_read = 0;
    int log_div = 0;
    
    while (1) {
        if (!tuner_active) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        if (i2s_channel_read(rx_handle, i2s_raw, BUFFER_SIZE * sizeof(int32_t), &bytes_read, pdMS_TO_TICKS(1000)) == ESP_OK) {
            
            int64_t total_mag = 0;
            
            // 1. Preprocessing: LPF & Downscale
            for (int i = 0; i < BUFFER_SIZE; i++) {
                // Shift >> 14 (Safe gain). >> 13 was causing E2->E4 clipping harmonics.
                float s = (float)(i2s_raw[i] >> 14); 
                
                // IIR LPF Enabled (CRITICAL for E2 detection)
                lpf_prev = lpf_prev + LPF_ALPHA * (s - lpf_prev);
                // lpf_prev = s; // Disabled raw pass

                // Clamp to int16 (Just in case)

                // Clamp to int16 (Just in case, though >>15 should be safe for 24-bit mic)
                
                // Clamp to int16 to prevent overflow before casting
                if (lpf_prev > 32700.0f) lpf_prev = 32700.0f;
                if (lpf_prev < -32700.0f) lpf_prev = -32700.0f;

                // Store as int16 for AMDF
                process_buff[i] = (int16_t)lpf_prev;
                
                // Magnitude Calc
                total_mag += (process_buff[i] < 0 ? -process_buff[i] : process_buff[i]);
            }

            // 2. Magnitude Gate
            static int64_t prev_mag = 0;
            int64_t mag_delta = total_mag - prev_mag;
            bool is_attack = (mag_delta > 50000); // Sudden increase = string pluck
            prev_mag = total_mag;
            
            static bool is_listening = false;

            if (is_listening) {
                // Currently listening - check if we should STOP
                if (total_mag < MAGNITUDE_THRESHOLD_LOW) {
                    is_listening = false; // Drop below LOW threshold -> Silence
                }
            } else {
                // Currently silent - check if we should START
                if (total_mag > MAGNITUDE_THRESHOLD_HIGH) {
                    is_listening = true; // Exceed HIGH threshold -> Note detected
                }
            }

            if (is_listening) {
                // 3. AMDF
                float detected_freq = AMDF_Detect_Pitch(process_buff, BUFFER_SIZE, amdf_static_buff);
                if (detected_freq > 0.0f) {
                    // Attack Detection: Bypass/Speed up EMA on initial pluck
                    if (is_attack) {
                        // Direct assignment for immediate response
                        ema_freq = detected_freq;
                        tuner_frequency = detected_freq;
                    }
                    
                    analyze_pitch(detected_freq, total_mag);
                    if(++log_div % 2 == 0) ESP_LOGI(TAG, "Pitch: %.1f Hz (Mag: %lld)%s", detected_freq, total_mag, is_attack ? " [ATTACK]" : "");
                }
            } else {
                 // Silence - Reset note name immediately to prevent false LOCK
                 // Previously: tuner_cents=0 caused "Perfect" lock if note name persisted
                 strcpy(tuner_note_name, ""); // Empty per user request
                 tuner_cents = 0; // Reset cents to avoid confusion
                 ema_cents = 0.0f;
                 // tuner_frequency gradually decays via EMA
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1)); 
    }
}

void Tuner_Init(void) {
    // Pin to Core 0 (Audio Analysis) as requested
    xTaskCreatePinnedToCore(Tuner_Task, "Tuner_Task", 4096 * 2, NULL, 5, &tuner_task_handle, 0);
}

void Tuner_Pause(void) { tuner_active = false; }
void Tuner_Resume(void) { tuner_active = true; }
