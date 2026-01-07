#include "LVGL_Welcome.h"
#include "LVGL_Example.h"
#include "esp_timer.h"
#include "Wireless.h"
#include "Tuner/Audio_Analysis.h" // Tuner Globals

// --- Font Declaration ---
LV_FONT_DECLARE(parkinsans);
// --- Globals ---
lv_obj_t * tileview;
lv_obj_t * tile1; // Dashboard
lv_obj_t * tile2; // Tuner

// Dashboard Elements
// Custom WiFi Icon Elements (Geometric)
lv_obj_t * wifi_cont;
lv_obj_t * wifi_dot;
lv_obj_t * wifi_arc_mid;
lv_obj_t * wifi_arc_out;




// Tuner Elements
lv_obj_t * tuner_note_label;
lv_obj_t * tuner_freq_label;
lv_obj_t * tuner_gauge; // Linear Slider/Bar
lv_obj_t * tuner_cents_label;
lv_obj_t * tuner_instruction_label;
lv_obj_t * tuner_mode_btn;
lv_obj_t * tuner_mode_label;
lv_obj_t * tuner_halo; // Round Screen Border

static uint32_t last_click_time = 0;
static bool tuner_power_state = false; // Default OFF per user request

static void screen_event_cb(lv_event_t * e) {
    lv_event_code_t code = lv_event_get_code(e);
    if(code == LV_EVENT_CLICKED) {
        uint32_t now = lv_tick_get();
        if(now - last_click_time < 500) { // Double tap detect (500ms)
            screen_asleep = !screen_asleep;
            Sync_Backlight(); // Use unified sync (respects night mode)
            last_click_time = 0; // Reset to avoid triple tap issues
        } else {
            last_click_time = now;
        }
    }
}

static void tile_event_cb(lv_event_t * e) {
    lv_event_code_t code = lv_event_get_code(e);
    if(code == LV_EVENT_VALUE_CHANGED) {
        lv_obj_t * tv = lv_event_get_target(e);
        lv_obj_t * active_tile = lv_tileview_get_tile_act(tv);

        if (active_tile == tile2) {
            // Only resume if user hasn't explicitly turned it off
            if (tuner_power_state) Tuner_Resume();
        } else {
            Tuner_Pause();
        }
    }
}

static void ui_update_timer_cb(lv_timer_t * timer) {
    if(screen_asleep) return; 

    // --- 1. Update WiFi Dashboard (Generic/Global) ---
    // Minimalist Logic: Only Update the Large Icon based on status
    
    // Check "CONNECTED" status from Wireless.c
    lv_color_t color;
    if (strcmp(wifi_status_msg, "CONNECTED") == 0) {
        color = lv_palette_main(LV_PALETTE_LIME);
    } else if (strstr(wifi_status_msg, "CONNECT") != NULL) { // Connecting...
         color = lv_palette_main(LV_PALETTE_AMBER);
    } else {
        color = lv_palette_main(LV_PALETTE_RED);
    }
    
    // Update geometric parts
    if(wifi_dot && wifi_arc_mid && wifi_arc_out) {
        lv_obj_set_style_bg_color(wifi_dot, color, 0);
        lv_obj_set_style_arc_color(wifi_arc_mid, color, LV_PART_MAIN);
        lv_obj_set_style_arc_color(wifi_arc_out, color, LV_PART_MAIN);
        lv_obj_invalidate(wifi_dot);
    } 

    // --- 2. Update Tuner (Tile 2) ---
    // Only update Tuner visuals if we are actually looking at it (CPU optimize)
    if (lv_tileview_get_tile_act(tileview) == tile2) {
        // Stop UI updates if Tuner is OFF (Prevents freezing on last note)
        if (!tuner_power_state) return;

        // --- Hold & Lock Logic ---
        static int hold_counter = 0;
        static int lock_timer = 0;
        static int cooldown_timer = 0; // Prevent re-lock immediately
        static int in_tune_counter = 0; // Stability funnel
        static char last_note_buf[4] = ""; // Note optimization buffer

        // Cooldown: Don't allow HOLD for a short period after lock expires
        if (cooldown_timer > 0) {
            cooldown_timer--;
            // If cooldown active, force READY state (clear hold)
            lv_obj_set_style_border_color(tuner_halo, lv_palette_darken(LV_PALETTE_GREY, 3), 0);
        }

        if (lock_timer > 0) {
            lock_timer--;
            
            // On last cycle of lock, start cooldown
            if (lock_timer == 0) {
                cooldown_timer = 10; // 10 cycles = 500ms cooldown
            }
            
            // Ensure Success UI is maintained
            lv_label_set_text(tuner_instruction_label, "PERFECT!"); 
            lv_obj_set_style_text_color(tuner_instruction_label, lv_palette_main(LV_PALETTE_LIME), 0);
            
            lv_obj_set_style_bg_color(tuner_gauge, lv_palette_main(LV_PALETTE_LIME), LV_PART_KNOB);
            lv_obj_set_style_border_color(tuner_halo, lv_palette_main(LV_PALETTE_LIME), 0);
            lv_obj_set_style_border_width(tuner_halo, 10, 0); // Bold
            lv_obj_set_style_text_color(tuner_note_label, lv_palette_main(LV_PALETTE_LIME), 0);
            return; // FREEZE UI while locked
        }

        // --- Normal Operation (Not Locked) ---
        
        // Get Audio Analysis Results (Globals)
        float freq = tuner_frequency;
        
        // 0. Silence Check (PRIORITY)
        // If frequency is 0/low OR note is empty -> RESET UI to Idle
        // Fix: Check note name too, because freq might be decaying slowly
        if (freq < 50.0 || strcmp(tuner_note_name, "") == 0) {
            lv_label_set_text(tuner_note_label, ""); 
            lv_obj_set_style_text_color(tuner_note_label, lv_palette_main(LV_PALETTE_GREY), 0);
             
             // Reset Halo
             lv_obj_set_style_border_color(tuner_halo, lv_palette_darken(LV_PALETTE_GREY, 3), 0);
             lv_obj_set_style_border_width(tuner_halo, 2, 0);
             lv_obj_invalidate(tuner_halo); // Force Redraw
             
             lv_label_set_text(tuner_instruction_label, "READY"); 
             lv_obj_set_style_text_color(tuner_instruction_label, lv_palette_main(LV_PALETTE_GREY), 0); // Force Grey
             
             // RESET GAUGE TO GREY & CENTER
             lv_obj_set_style_bg_color(tuner_gauge, lv_palette_main(LV_PALETTE_GREY), LV_PART_KNOB);
             lv_slider_set_value(tuner_gauge, 50, LV_ANIM_ON);
             
             // Reset Optimization Buffer to ensure note reappears
             strcpy(last_note_buf, "");
             return;
        }

        // Use globals logic below
        
        // 1. Update Gauge (Needle)
        // Map -100..+100 cents to 0..100% on slider
        // Center (0 cents) = 50%
        int meter_val = 50 + (tuner_cents / 2); // +/- 50 range mapping logic? 
        if (meter_val < 0) meter_val = 0;
        if (meter_val > 100) meter_val = 100;
        lv_slider_set_value(tuner_gauge, meter_val, LV_ANIM_ON);

        // Color Logic for Gauge
        if (abs(tuner_cents) <= 5) { // In Tune (Strict 5 cents)
             lv_obj_set_style_bg_color(tuner_gauge, lv_palette_main(LV_PALETTE_CYAN), LV_PART_KNOB);
        } else {
             lv_obj_set_style_bg_color(tuner_gauge, lv_palette_main(LV_PALETTE_AMBER), LV_PART_KNOB);
        }

        // 2. Update Note Label
        // (Silence check handled above)

        // Optimization: Only update string if note changed.
        if (strcmp(last_note_buf, tuner_note_name) != 0) {
            lv_label_set_text(tuner_note_label, tuner_note_name);
            strcpy(last_note_buf, tuner_note_name);
        }

        // Debug Label removed per user request
        lv_label_set_text_fmt(tuner_cents_label, "%+d cents", tuner_cents);

        // --- FUNNEL LOGIC FOR STABILITY ---
        // Require signal to stay within ±2 cents (Strict Funnel) for a few frames
        if (abs(tuner_cents) < 2 && strcmp(tuner_note_name, "") != 0) {
             if (in_tune_counter < 100) in_tune_counter++;
        } else {
             in_tune_counter = 0;
        }

        // Check for Hold Condition (valid note + close to 0 + STABLE)
        // Only allow HOLD if not in cooldown period
        if (cooldown_timer == 0 && strcmp(tuner_note_name, "") != 0 && abs(tuner_cents) < 2 && in_tune_counter > 5) {
             hold_counter++;
             // Color Text CYAN indicating precision
             lv_obj_set_style_text_color(tuner_note_label, lv_palette_main(LV_PALETTE_CYAN), 0);
             
             if (hold_counter > 6) { // 6 * 50ms = 300ms (Faster response)
                 // TRIGGER LOCK
                 // PCM5101_Beep(); // DISABLED: Causes I2S Driver Conflict/Crash
                 lock_timer = 40; // Lock for 2 seconds (40 * 50ms)
                 hold_counter = 0;
                 // Visuals handled in next frame by lock_timer check
             } else {
                 // HOLDING state (Visual feedback before lock)
                 lv_label_set_text(tuner_instruction_label, "HOLD...");
                 lv_obj_set_style_text_color(tuner_instruction_label, lv_palette_main(LV_PALETTE_CYAN), 0); // Cyan for HOLD state
                 // Greenish Knob
                 lv_obj_set_style_bg_color(tuner_gauge, lv_palette_main(LV_PALETTE_LIME), LV_PART_KNOB);
                 // Standard Green Halo
                 lv_obj_set_style_border_color(tuner_halo, lv_palette_main(LV_PALETTE_LIME), 0);
                 lv_obj_set_style_border_width(tuner_halo, 6, 0);
             }
        } else {
             hold_counter = 0;
             // Default Text Color
             lv_obj_set_style_text_color(tuner_note_label, lv_color_white(), 0);
             
             // Any deviation > 2 cents is OFF (User requested gap removal)
             if (tuner_cents > 2.0f) {
                 lv_label_set_text(tuner_instruction_label, "> LOOSEN");
                 lv_obj_set_style_text_color(tuner_instruction_label, lv_palette_main(LV_PALETTE_RED), 0);
                 lv_obj_set_style_border_color(tuner_halo, lv_palette_main(LV_PALETTE_RED), 0);
                 lv_obj_set_style_border_width(tuner_halo, 6, 0);
             } else if (tuner_cents < -2.0f) {
                 lv_label_set_text(tuner_instruction_label, "TIGHTEN <");
                 lv_obj_set_style_text_color(tuner_instruction_label, lv_palette_main(LV_PALETTE_RED), 0);
                 lv_obj_set_style_border_color(tuner_halo, lv_palette_main(LV_PALETTE_RED), 0);
                 lv_obj_set_style_border_width(tuner_halo, 6, 0);
             } else {
                 // In range (-2..2) but not stable enough for HOLD yet
                 lv_label_set_text(tuner_instruction_label, "...");
                 lv_obj_set_style_text_color(tuner_instruction_label, lv_palette_main(LV_PALETTE_GREY), 0);
             }
        }
    }
}

static void tuner_mode_event_cb(lv_event_t * e) {
    lv_event_code_t code = lv_event_get_code(e);
    if(code == LV_EVENT_CLICKED) {
        // Cycle Mode
        tuner_mode_t next_mode = (tuner_mode + 1);
        if (next_mode > TUNER_MODE_E4) next_mode = TUNER_MODE_AUTO;
        
        Tuner_Set_Mode(next_mode);

        // Update Label
        switch(next_mode) {
            case TUNER_MODE_AUTO: lv_label_set_text(tuner_mode_label, "AUTO"); break;
            case TUNER_MODE_E2:   lv_label_set_text(tuner_mode_label, "E2"); break;
            case TUNER_MODE_A2:   lv_label_set_text(tuner_mode_label, "A2"); break;
            case TUNER_MODE_D3:   lv_label_set_text(tuner_mode_label, "D3"); break;
            case TUNER_MODE_G3:   lv_label_set_text(tuner_mode_label, "G3"); break;
            case TUNER_MODE_B3:   lv_label_set_text(tuner_mode_label, "B3"); break;
            case TUNER_MODE_E4:   lv_label_set_text(tuner_mode_label, "E4"); break;
        }
    }

}

static void tuner_power_event_cb(lv_event_t * e) {
    lv_event_code_t code = lv_event_get_code(e);
    if(code == LV_EVENT_CLICKED) {
        lv_obj_t * btn = lv_event_get_target(e);
        lv_obj_t * label = lv_obj_get_child(btn, 0);

        tuner_power_state = !tuner_power_state;

        if (tuner_power_state) {
            // ON -> Listening
            Tuner_Resume();
            lv_label_set_text(label, "ON");
            lv_obj_set_style_bg_color(btn, lv_palette_main(LV_PALETTE_CYAN), 0);
            lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(btn, 0, 0);
            lv_obj_set_style_text_color(label, lv_color_white(), 0);
            lv_obj_set_style_shadow_width(btn, 20, 0);
            lv_obj_set_style_shadow_color(btn, lv_palette_main(LV_PALETTE_CYAN), 0);
        } else {
            // OFF -> Paused
            Tuner_Pause();
            lv_label_set_text(label, "OFF"); 
            // Aesthetic OFF: Transparent with Red Border
            lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_color(btn, lv_palette_main(LV_PALETTE_RED), 0);
            lv_obj_set_style_border_width(btn, 2, 0);
            lv_obj_set_style_text_color(label, lv_palette_main(LV_PALETTE_RED), 0);
            lv_obj_set_style_shadow_width(btn, 0, 0);
            
            // Visual Pause State -> Looks like Ready Mode but says PAUSED
            lv_label_set_text(tuner_instruction_label, "PAUSED");
            lv_obj_set_style_text_color(tuner_instruction_label, lv_palette_main(LV_PALETTE_GREY), 0);
            
            lv_label_set_text(tuner_note_label, ""); // Empty
            lv_obj_set_style_text_color(tuner_note_label, lv_palette_main(LV_PALETTE_GREY), 0);
            
            // Set Knob to Grey and Center it
            lv_obj_set_style_bg_color(tuner_gauge, lv_palette_main(LV_PALETTE_GREY), LV_PART_KNOB);
            lv_slider_set_value(tuner_gauge, 50, LV_ANIM_ON); // Center (50 is mid of 0-100)
            
            // Reset Halo
            lv_obj_set_style_border_color(tuner_halo, lv_palette_darken(LV_PALETTE_GREY, 3), 0);
            lv_obj_set_style_border_width(tuner_halo, 2, 0);
        }
    }
}

void Lvgl_Welcome(void) {
    lv_obj_t * screen = lv_scr_act();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x05080F), 0);
    lv_obj_add_event_cb(screen, screen_event_cb, LV_EVENT_ALL, NULL); // Global Double Tap
    
    // Create TileView
    tileview = lv_tileview_create(screen);
    lv_obj_set_style_bg_opa(tileview, 0, 0); // Transparent to see background color
    lv_obj_set_scrollbar_mode(tileview, LV_SCROLLBAR_MODE_OFF); // Disable scrollbar per user request
    lv_obj_add_event_cb(tileview, tile_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(tileview, screen_event_cb, LV_EVENT_ALL, NULL); // Catch taps on tileview

    tile1 = lv_tileview_add_tile(tileview, 0, 0, LV_DIR_RIGHT);
    lv_obj_add_event_cb(tile1, screen_event_cb, LV_EVENT_ALL, NULL); // Catch taps on Dashboard

    tile2 = lv_tileview_add_tile(tileview, 1, 0, LV_DIR_LEFT);
    lv_obj_add_event_cb(tile2, screen_event_cb, LV_EVENT_ALL, NULL); // Catch taps on Tuner

    // --- TILE 1: TECH DASHBOARD ---

    // SIMPLE DASHBOARD: JUST ONE BIG ICON
    // SIMPLE DASHBOARD: GEOMETRIC BIG ICON
    // Container to hold the shape
    wifi_cont = lv_obj_create(tile1);
    lv_obj_set_size(wifi_cont, 150, 150);
    lv_obj_center(wifi_cont);
    lv_obj_set_style_bg_opa(wifi_cont, 0, 0); // Transparent
    lv_obj_set_style_border_width(wifi_cont, 0, 0);
    lv_obj_clear_flag(wifi_cont, LV_OBJ_FLAG_SCROLLABLE);

    // 1. Central Dot
    wifi_dot = lv_obj_create(wifi_cont);
    lv_obj_set_size(wifi_dot, 20, 20);
    lv_obj_align(wifi_dot, LV_ALIGN_BOTTOM_MID, 0, -10);
    lv_obj_set_style_radius(wifi_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(wifi_dot, lv_palette_main(LV_PALETTE_AMBER), 0);
    lv_obj_set_style_border_width(wifi_dot, 0, 0);

    // 2. Middle Arc
    wifi_arc_mid = lv_arc_create(wifi_cont);
    lv_obj_set_size(wifi_arc_mid, 80, 80);
    lv_obj_align(wifi_arc_mid, LV_ALIGN_CENTER, 0, 30); // Center on dot (approx)
    lv_arc_set_bg_angles(wifi_arc_mid, 225, 315); // Top Quarter
    lv_obj_set_style_arc_width(wifi_arc_mid, 8, LV_PART_MAIN);
    lv_obj_set_style_arc_color(wifi_arc_mid, lv_palette_main(LV_PALETTE_AMBER), LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(wifi_arc_mid, true, LV_PART_MAIN);
    lv_obj_remove_style(wifi_arc_mid, NULL, LV_PART_KNOB); // No Knob
    lv_obj_remove_style(wifi_arc_mid, NULL, LV_PART_INDICATOR); // No Indicator
    lv_obj_clear_flag(wifi_arc_mid, LV_OBJ_FLAG_CLICKABLE);

    // 3. Outer Arc
    wifi_arc_out = lv_arc_create(wifi_cont);
    lv_obj_set_size(wifi_arc_out, 140, 140);
    lv_obj_align(wifi_arc_out, LV_ALIGN_CENTER, 0, 30); // Center on dot (approx)
    lv_arc_set_bg_angles(wifi_arc_out, 225, 315); // Top Quarter
    lv_obj_set_style_arc_width(wifi_arc_out, 8, LV_PART_MAIN);
    lv_obj_set_style_arc_color(wifi_arc_out, lv_palette_main(LV_PALETTE_AMBER), LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(wifi_arc_out, true, LV_PART_MAIN);
    lv_obj_remove_style(wifi_arc_out, NULL, LV_PART_KNOB);
    lv_obj_remove_style(wifi_arc_out, NULL, LV_PART_INDICATOR); 
    lv_obj_clear_flag(wifi_arc_out, LV_OBJ_FLAG_CLICKABLE);





    // --- TILE 2: GUITAR TUNER ---
    
    // Halo (Round Screen Border) - BEHIND everything
    tuner_halo = lv_obj_create(tile2);
    lv_obj_set_size(tuner_halo, lv_pct(100), lv_pct(100));
    lv_obj_center(tuner_halo);
    lv_obj_set_style_radius(tuner_halo, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(tuner_halo, 0, 0); // Transparent BG
    lv_obj_set_style_border_width(tuner_halo, 6, 0);
    lv_obj_set_style_border_color(tuner_halo, lv_palette_darken(LV_PALETTE_GREY, 3), 0); // Default dark
    lv_obj_clear_flag(tuner_halo, LV_OBJ_FLAG_CLICKABLE);

    // Mode Button (Replaces Header)
    tuner_mode_btn = lv_btn_create(tile2);
    lv_obj_set_size(tuner_mode_btn, 160, 40);
    lv_obj_align(tuner_mode_btn, LV_ALIGN_TOP_MID, 0, 40);
    lv_obj_set_style_bg_color(tuner_mode_btn, lv_color_hex(0x202020), 0);
    lv_obj_set_style_bg_opa(tuner_mode_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(tuner_mode_btn, 20, 0);
    lv_obj_set_style_border_width(tuner_mode_btn, 1, 0);
    lv_obj_set_style_border_color(tuner_mode_btn, lv_palette_main(LV_PALETTE_GREY), 0);
    lv_obj_add_event_cb(tuner_mode_btn, tuner_mode_event_cb, LV_EVENT_CLICKED, NULL);

    tuner_mode_label = lv_label_create(tuner_mode_btn);
    lv_label_set_text(tuner_mode_label, "MODE: AUTO");
    lv_obj_set_style_text_font(tuner_mode_label, &lv_font_montserrat_14, 0); // 14 fits better in button
    lv_obj_center(tuner_mode_label);

    // Main Note Display (CENTER)
    tuner_note_label = lv_label_create(tile2);
    lv_label_set_text(tuner_note_label, ""); // Empty initial state
    lv_obj_set_style_text_font(tuner_note_label, &parkinsans, 0); // Custom Parkinsans 64px
    lv_obj_set_style_text_color(tuner_note_label, lv_color_white(), 0);
    lv_obj_align(tuner_note_label, LV_ALIGN_TOP_MID, 0, 100); // Between Button (80) and Slider (150)

    // Linear Gauge (Slider)
    tuner_gauge = lv_slider_create(tile2);
    lv_obj_set_size(tuner_gauge, 280, 20); // Wide and thin
    lv_obj_center(tuner_gauge);
    lv_obj_set_style_bg_color(tuner_gauge, lv_palette_darken(LV_PALETTE_GREY, 3), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(tuner_gauge, LV_OPA_COVER, LV_PART_MAIN);
    // Remove "indicator" (blue part) - we want just the knob moving on a track
    lv_obj_set_style_bg_opa(tuner_gauge, LV_OPA_TRANSP, LV_PART_INDICATOR); 
    
    // Custom Knob (Needle - Thinner & Taller)
    lv_obj_set_style_bg_color(tuner_gauge, lv_palette_main(LV_PALETTE_AMBER), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(tuner_gauge, LV_OPA_COVER, LV_PART_KNOB);
    
    // Thin Vertical Line Look
    lv_obj_set_style_pad_all(tuner_gauge, 0, LV_PART_KNOB); // Reset padding
    lv_obj_set_style_pad_hor(tuner_gauge, -5, LV_PART_KNOB); // Compress width (make thin)
    lv_obj_set_style_pad_ver(tuner_gauge, 4, LV_PART_KNOB); // Extend height (make tall)
    lv_obj_set_style_radius(tuner_gauge, 0, LV_PART_KNOB); // Rectangle

    // Center Line Indicator
    static lv_point_t line_points[] = {{140, -5}, {140, 25}}; // Vertical Line at Center
    lv_obj_t * center_line = lv_line_create(tuner_gauge);
    lv_line_set_points(center_line, line_points, 2);
    lv_obj_set_style_line_width(center_line, 2, 0);
    lv_obj_set_style_line_color(center_line, lv_color_white(), 0);
    lv_obj_add_flag(center_line, LV_OBJ_FLAG_FLOATING); // Ensure it stays on top/independent
    // For now, a square knob is fine as a needle.
    
    lv_slider_set_range(tuner_gauge, 0, 100);
    lv_slider_set_value(tuner_gauge, 50, LV_ANIM_OFF); // Center
    lv_obj_clear_flag(tuner_gauge, LV_OBJ_FLAG_CLICKABLE); // Read only

    // Debug Frequency Label Removed
    // tuner_freq_label = lv_label_create(tile2);
    // ...

    // Instruction Label (Bottom, BIG Guidance)
    tuner_instruction_label = lv_label_create(tile2);
    lv_label_set_text(tuner_instruction_label, "");
    lv_obj_set_style_text_font(tuner_instruction_label, &lv_font_montserrat_24, 0); // Larger (prev 18)
    lv_obj_set_style_text_color(tuner_instruction_label, lv_palette_main(LV_PALETTE_AMBER), 0);
    lv_obj_align(tuner_instruction_label, LV_ALIGN_CENTER, 0, 80);

    // Cents Label (Small, very bottom)
    tuner_cents_label = lv_label_create(tile2);
    lv_label_set_text(tuner_cents_label, "0 cents");
    lv_obj_set_style_text_font(tuner_cents_label, &lv_font_montserrat_18, 0); // Larger (prev 12)
    lv_obj_align(tuner_cents_label, LV_ALIGN_CENTER, 0, 105);

    // Filter/Power Button (Bottom)
    lv_obj_t * power_btn = lv_btn_create(tile2);
    lv_obj_set_size(power_btn, 120, 40); // Wider for style
    lv_obj_align(power_btn, LV_ALIGN_BOTTOM_MID, 0, -50);
    lv_obj_set_style_radius(power_btn, 20, 0);
    lv_obj_add_event_cb(power_btn, tuner_power_event_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t * power_label = lv_label_create(power_btn);
    lv_label_set_text(power_label, "OFF"); // Initial State
    lv_obj_set_style_text_font(power_label, &lv_font_montserrat_14, 0);
    lv_obj_center(power_label);

    // Initial Aesthetic State (OFF)
    lv_obj_set_style_bg_opa(power_btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(power_btn, lv_palette_main(LV_PALETTE_RED), 0);
    lv_obj_set_style_border_width(power_btn, 2, 0);
    lv_obj_set_style_text_color(power_label, lv_palette_main(LV_PALETTE_RED), 0);
    
    // Initial Instruction for OFF state
    lv_label_set_text(tuner_instruction_label, "PAUSED");
    lv_obj_set_style_text_color(tuner_instruction_label, lv_palette_main(LV_PALETTE_GREY), 0);
    
    // Initial Knob State (Grey & Centered)
    lv_obj_set_style_bg_color(tuner_gauge, lv_palette_main(LV_PALETTE_GREY), LV_PART_KNOB);
    lv_slider_set_value(tuner_gauge, 50, LV_ANIM_OFF);

    lv_timer_create(ui_update_timer_cb, 50, NULL); // Slower timer (20Hz)
}
