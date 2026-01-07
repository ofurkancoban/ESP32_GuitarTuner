#ifndef AUDIO_ANALYSIS_H
#define AUDIO_ANALYSIS_H

#include <stdint.h>
#include <stdbool.h>

// Global Tuner// Globals
extern float tuner_frequency;
extern char tuner_note_name[4];
extern int tuner_cents;

typedef enum {
    TUNER_MODE_AUTO = 0,
    TUNER_MODE_E2,
    TUNER_MODE_A2,
    TUNER_MODE_D3,
    TUNER_MODE_G3,
    TUNER_MODE_B3,
    TUNER_MODE_E4
} tuner_mode_t;

extern tuner_mode_t tuner_mode;
extern float tuner_target_freq;
extern char tuner_target_name[4];

void Tuner_Set_Mode(tuner_mode_t mode);

// Initialize the dedicated Tuner Audio Task
void Tuner_Init(void);

// Pause/Resume Tuner to save CPU when not on the Tuner page
void Tuner_Pause(void);
void Tuner_Resume(void);

#endif
