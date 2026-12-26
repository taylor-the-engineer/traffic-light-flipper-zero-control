// Stoplight: runs a 433.92 MHz remote-controlled stoplight lamp.
// Each code toggles one light, so all lights must be off when the app starts.

#include <furi.h>
#include <furi_hal_power.h>
#include <gui/gui.h>
#include <input/input.h>
#include <lib/subghz/devices/devices.h>
#include <lib/toolbox/level_duration.h>

#define TAG "Stoplight"

// ---- Settings ----

#define FREQUENCY   433920000
#define GREEN_CODE  0x551578
#define YELLOW_CODE 0x551579
#define RED_CODE    0x551572
#define ALL_CODE    0x551571

// Time for each light in the cycle. Yellow is also timed when stepping by hand.
#define GREEN_MS  5000
#define YELLOW_MS 3000
#define RED_MS    5000

// Blink modes: time on, and time off
#define BLINK_MS      500
#define BLINK_SLOW_MS 1000

// Copies of each code, 40 ms each. Raise if a light misses a change.
#define FRAMES 5

// Quiet time needed before the same code is sent again. Without it, the light
// can read two presses as one long press.
#define REPEAT_GAP_MS 200

// ---- Princeton encoding ----

#define CODE_BITS   24
#define TE_US       308
#define GUARD_US    (TE_US * 32)
#define CODE_GAP_US 40000 // pause after the last copy of a code
#define TX_MAX      (2 * FRAMES * (CODE_BITS * 2 + 2))

typedef enum {
    LampNone = -1,
    LampGreen,
    LampYellow,
    LampRed,
    LampCount,
} Lamp;

typedef enum {
    ModeCycle,
    ModeBlink,
    ModeBlinkSlow,
    ModeCount,
} Mode;

static const uint32_t light_codes[LampCount] = {GREEN_CODE, YELLOW_CODE, RED_CODE};
static const uint32_t light_ms[LampCount] = {GREEN_MS, YELLOW_MS, RED_MS};
static const char* const light_names[LampCount] = {"GREEN", "YELLOW", "RED"};
static const char* const mode_names[ModeCount] = {"Cycle", "Yellow Blink", "Slow Blink"};

typedef struct {
    FuriMutex* mutex; // guards the fields that the draw callback reads
    FuriMessageQueue* queue;
    ViewPort* view_port;
    Gui* gui;

    const SubGhzDevice* radio;
    LevelDuration tx[TX_MAX];
    size_t tx_size;
    volatile size_t tx_pos;
    uint32_t last_code; // last code sent, and the tick when it ended
    uint32_t last_end;

    Lamp light;
    Mode mode;
    bool running;
    bool tx_failed;
    uint32_t deadline; // tick of the next timed change
} App;

// ---- Radio ----

static void tx_add_code(App* app, uint32_t code) {
    for(size_t frame = 0; frame < FRAMES; frame++) {
        for(int bit = CODE_BITS - 1; bit >= 0; bit--) {
            bool one = (code >> bit) & 1;
            app->tx[app->tx_size++] = level_duration_make(true, one ? TE_US * 3 : TE_US);
            app->tx[app->tx_size++] = level_duration_make(false, one ? TE_US : TE_US * 3);
        }
        app->tx[app->tx_size++] = level_duration_make(true, TE_US);
        app->tx[app->tx_size++] =
            level_duration_make(false, frame == FRAMES - 1 ? CODE_GAP_US : GUARD_US);
    }
}

static LevelDuration tx_yield(void* context) {
    App* app = context;
    if(app->tx_pos >= app->tx_size) return level_duration_reset();
    return app->tx[app->tx_pos++];
}

// first and last are the first and last codes in the transmission
static bool tx_send(App* app, uint32_t first, uint32_t last) {
    uint32_t quiet = furi_get_tick() - app->last_end;
    uint32_t gap = furi_ms_to_ticks(REPEAT_GAP_MS);
    if(first == app->last_code && quiet < gap) furi_delay_tick(gap - quiet);

    app->tx_pos = 0;
    subghz_devices_idle(app->radio);
    subghz_devices_set_frequency(app->radio, FREQUENCY);

    furi_hal_power_suppress_charge_enter();
    bool started = subghz_devices_start_async_tx(app->radio, tx_yield, app);
    if(started) {
        while(!subghz_devices_is_async_complete_tx(app->radio)) {
            furi_delay_ms(5);
        }
        subghz_devices_stop_async_tx(app->radio);
        app->last_code = last;
        app->last_end = furi_get_tick();
    } else {
        FURI_LOG_E(TAG, "Transmission blocked");
    }
    subghz_devices_idle(app->radio);
    furi_hal_power_suppress_charge_exit();
    return started;
}

// ---- Light control ----

static void set_state(App* app, Lamp light, bool tx_ok) {
    furi_mutex_acquire(app->mutex, FuriWaitForever);
    if(tx_ok) {
        app->light = light;
    } else {
        app->running = false;
    }
    app->tx_failed = !tx_ok;
    furi_mutex_release(app->mutex);
    view_port_update(app->view_port);
}

static void set_mode(App* app, Mode mode, bool running) {
    furi_mutex_acquire(app->mutex, FuriWaitForever);
    app->mode = mode;
    app->running = running;
    furi_mutex_release(app->mutex);
    view_port_update(app->view_port);
}

// Turns the lit light off, then the next one on, in one transmission
static void change_light(App* app, Lamp next) {
    if(next == app->light) return;
    uint32_t off_code = app->light == LampNone ? 0 : light_codes[app->light];
    uint32_t on_code = next == LampNone ? 0 : light_codes[next];
    app->tx_size = 0;
    if(off_code) tx_add_code(app, off_code);
    if(on_code) tx_add_code(app, on_code);
    set_state(
        app, next, tx_send(app, off_code ? off_code : on_code, on_code ? on_code : off_code));
}

static void send_all(App* app) {
    app->tx_size = 0;
    tx_add_code(app, ALL_CODE);
    set_state(app, LampNone, tx_send(app, ALL_CODE, ALL_CODE));
}

static Lamp next_in_cycle(Lamp light) {
    return (light + 1) % LampCount;
}

static bool is_timed(const App* app) {
    return app->running || (app->mode == ModeCycle && app->light == LampYellow);
}

static uint32_t step_ms(const App* app, Lamp light) {
    if(app->mode == ModeBlink) return BLINK_MS;
    if(app->mode == ModeBlinkSlow) return BLINK_SLOW_MS;
    return light == LampNone ? 0 : light_ms[light];
}

// Starts the time for the next light, then changes to it
static void step_to(App* app, Lamp next, uint32_t start) {
    app->deadline = start + furi_ms_to_ticks(step_ms(app, next));
    change_light(app, next);
}

static void start_mode(App* app, Mode mode) {
    set_mode(app, mode, true);
    step_to(app, mode == ModeCycle ? LampGreen : LampYellow, furi_get_tick());
}

static void timed_step(App* app) {
    Lamp next;
    if(app->mode == ModeCycle) {
        next = next_in_cycle(app->light);
    } else {
        next = app->light == LampYellow ? LampNone : LampYellow;
    }
    // Count from the previous deadline so the timing does not drift
    step_to(app, next, app->deadline);
}

// Returns false to exit
static bool handle_key(App* app, InputKey key) {
    switch(key) {
    case InputKeyOk:
        if(app->running) {
            set_mode(app, app->mode, false);
            change_light(app, LampNone);
        } else {
            start_mode(app, app->mode);
        }
        break;
    case InputKeyLeft:
    case InputKeyRight: {
        Mode mode = (app->mode + (key == InputKeyRight ? 1 : ModeCount - 1)) % ModeCount;
        if(app->running) {
            start_mode(app, mode);
        } else {
            set_mode(app, mode, false);
            change_light(app, LampNone);
        }
        break;
    }
    case InputKeyUp:
        set_mode(app, ModeCycle, false);
        step_to(app, next_in_cycle(app->light), furi_get_tick());
        break;
    case InputKeyDown:
        set_mode(app, app->mode, false);
        send_all(app);
        break;
    case InputKeyBack:
        change_light(app, LampNone);
        return false;
    default:
        break;
    }
    return true;
}

// ---- Screen ----

static void draw_callback(Canvas* canvas, void* context) {
    App* app = context;
    furi_mutex_acquire(app->mutex, FuriWaitForever);
    Lamp light = app->light;
    Mode mode = app->mode;
    bool running = app->running;
    bool tx_failed = app->tx_failed;
    furi_mutex_release(app->mutex);

    canvas_clear(canvas);

    // Stoplight, red at the top. A filled circle is lit.
    canvas_draw_rframe(canvas, 0, 0, 24, 64, 4);
    static const Lamp rows[LampCount] = {LampRed, LampYellow, LampGreen};
    for(int i = 0; i < LampCount; i++) {
        int y = 12 + i * 20;
        canvas_draw_circle(canvas, 12, y, 8);
        if(light == rows[i]) canvas_draw_disc(canvas, 12, y, 6);
    }

    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str_aligned(canvas, 77, 2, AlignCenter, AlignTop, mode_names[mode]);
    canvas_draw_str_aligned(canvas, 29, 2, AlignLeft, AlignTop, "<");
    canvas_draw_str_aligned(canvas, 126, 2, AlignRight, AlignTop, ">");
    canvas_draw_line(canvas, 28, 13, 127, 13);

    canvas_set_font(canvas, FontSecondary);
    if(tx_failed) {
        canvas_draw_str(canvas, 29, 25, "TX blocked: region");
    } else {
        canvas_draw_str(canvas, 29, 25, light == LampNone ? "All off" : light_names[light]);
        canvas_draw_str_aligned(
            canvas, 126, 25, AlignRight, AlignBottom, running ? "Running" : "Stopped");
    }
    canvas_draw_str(canvas, 29, 39, running ? "OK: stop" : "OK: start");
    canvas_draw_str(canvas, 29, 50, "Up: next light");
    canvas_draw_str(canvas, 29, 61, "Down: all on/off");
}

static void input_callback(InputEvent* event, void* context) {
    App* app = context;
    if(event->type == InputTypeShort) {
        furi_message_queue_put(app->queue, &event->key, 0);
    }
}

// ---- App ----

int32_t stoplight_app(void* p) {
    UNUSED(p);

    App* app = malloc(sizeof(App));
    app->mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    app->queue = furi_message_queue_alloc(8, sizeof(InputKey));
    app->light = LampNone;
    app->mode = ModeCycle;
    app->running = false;
    app->tx_failed = false;
    app->last_code = 0;
    app->last_end = 0;

    subghz_devices_init();
    app->radio = subghz_devices_get_by_name("cc1101_int");
    furi_check(app->radio);
    subghz_devices_begin(app->radio);
    subghz_devices_reset(app->radio);
    subghz_devices_idle(app->radio);
    subghz_devices_load_preset(app->radio, FuriHalSubGhzPresetOok650Async, NULL);

    app->view_port = view_port_alloc();
    view_port_draw_callback_set(app->view_port, draw_callback, app);
    view_port_input_callback_set(app->view_port, input_callback, app);
    app->gui = furi_record_open(RECORD_GUI);
    gui_add_view_port(app->gui, app->view_port, GuiLayerFullscreen);

    bool open = true;
    while(open) {
        uint32_t timeout = FuriWaitForever;
        if(is_timed(app)) {
            int32_t left = (int32_t)(app->deadline - furi_get_tick());
            timeout = left > 0 ? (uint32_t)left : 0;
        }

        InputKey key;
        if(furi_message_queue_get(app->queue, &key, timeout) == FuriStatusOk) {
            open = handle_key(app, key);
        } else if(is_timed(app)) {
            timed_step(app);
        }
        // A blocked transmission must not leave a hand-stepped yellow retrying
        if(app->tx_failed && !app->running && app->light == LampYellow) {
            app->light = LampNone;
        }
    }

    gui_remove_view_port(app->gui, app->view_port);
    view_port_free(app->view_port);
    furi_record_close(RECORD_GUI);

    subghz_devices_idle(app->radio);
    subghz_devices_sleep(app->radio);
    subghz_devices_end(app->radio);
    subghz_devices_deinit();

    furi_message_queue_free(app->queue);
    furi_mutex_free(app->mutex);
    free(app);
    return 0;
}
