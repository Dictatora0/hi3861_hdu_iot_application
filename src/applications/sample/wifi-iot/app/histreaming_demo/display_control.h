/*
 * Copyright (c) 2026.
 */

#ifndef HISTREAMING_DISPLAY_CONTROL_H
#define HISTREAMING_DISPLAY_CONTROL_H

typedef enum {
    DISPLAY_MODE_STOP = 0,
    DISPLAY_MODE_BATTERY,
    DISPLAY_MODE_IMU,
    DISPLAY_MODE_RTC,
} hi_display_mode;

void DisplayControlInit(void);
void DisplayControlSetMode(hi_display_mode mode);
void DisplayControlProcess(void);

#endif
