#include "flipbox.h"

#include <storage/storage.h>
#include <toolbox/saved_struct.h>

#define SETTINGS_PATH    APP_DATA_PATH("settings.bin")
#define SETTINGS_MAGIC   0xFB
#define SETTINGS_VERSION 1

typedef struct {
    uint8_t printer; // QidiPrinter
} FlipBoxSettings;

static QidiPrinter flipbox_settings_load(void) {
    FlipBoxSettings s;
    if(saved_struct_load(SETTINGS_PATH, &s, sizeof(s), SETTINGS_MAGIC, SETTINGS_VERSION) &&
       s.printer < QidiPrinterCount) {
        return s.printer;
    }
    return QidiPrinterQ2;
}

static void flipbox_settings_save(QidiPrinter printer) {
    FlipBoxSettings s = {.printer = printer};
    saved_struct_save(SETTINGS_PATH, &s, sizeof(s), SETTINGS_MAGIC, SETTINGS_VERSION);
}

// Single worker callback — routes NFC events to view_dispatcher as custom events
static void flipbox_worker_cb(NfcWorkerResult result, void* context) {
    FlipBoxApp* app = context;

    FlipBoxCustomEvent ev;
    switch(result.event) {
    case NfcWorkerEventReadSuccess:
        app->last_read       = result.tag_data;
        app->last_uid        = result.uid;
        app->last_spool      = result.spool;
        app->last_read_valid = true;
        ev = FlipBoxCustomEventReadSuccess;
        break;
    case NfcWorkerEventReadFail:
        ev = FlipBoxCustomEventReadFail;
        break;
    case NfcWorkerEventWriteSuccess:
        ev = FlipBoxCustomEventWriteSuccess;
        break;
    default:
        ev = FlipBoxCustomEventWriteFail;
        break;
    }

    view_dispatcher_send_custom_event(app->view_dispatcher, ev);
}

static bool flipbox_custom_event_cb(void* context, uint32_t event) {
    FlipBoxApp* app = context;
    return scene_manager_handle_custom_event(app->scene_manager, event);
}

static bool flipbox_back_event_cb(void* context) {
    FlipBoxApp* app = context;
    return scene_manager_handle_back_event(app->scene_manager);
}

static FlipBoxApp* flipbox_app_alloc(void) {
    FlipBoxApp* app = malloc(sizeof(FlipBoxApp));
    memset(app, 0, sizeof(FlipBoxApp));

    // Default config: saved printer, its first material (PLA) / White / QIDI
    app->printer = flipbox_settings_load();
    app->mat_idx = qidi_material_first_idx(app->printer);
    app->col_idx = 0;
    app->mfr_idx = 0;

    // GUI
    app->gui = furi_record_open(RECORD_GUI);
    app->notification = furi_record_open(RECORD_NOTIFICATION);

    app->view_dispatcher = view_dispatcher_alloc();
    view_dispatcher_set_event_callback_context(app->view_dispatcher, app);
    view_dispatcher_set_custom_event_callback(app->view_dispatcher, flipbox_custom_event_cb);
    view_dispatcher_set_navigation_event_callback(app->view_dispatcher, flipbox_back_event_cb);

    app->scene_manager = scene_manager_alloc(&flipbox_scene_handlers, app);

    // Views
    app->submenu = submenu_alloc();
    view_dispatcher_add_view(
        app->view_dispatcher, FlipBoxViewSubmenu, submenu_get_view(app->submenu));

    app->popup = popup_alloc();
    view_dispatcher_add_view(
        app->view_dispatcher, FlipBoxViewPopup, popup_get_view(app->popup));

    app->var_item_list = variable_item_list_alloc();
    view_dispatcher_add_view(
        app->view_dispatcher,
        FlipBoxViewVariableItemList,
        variable_item_list_get_view(app->var_item_list));

    app->read_view = read_view_alloc();
    view_dispatcher_add_view(
        app->view_dispatcher, FlipBoxViewReadResult, read_view_get_view(app->read_view));

    // NFC worker
    app->worker = nfc_worker_alloc();
    nfc_worker_start(app->worker, flipbox_worker_cb, app);

    return app;
}

static void flipbox_app_free(FlipBoxApp* app) {
    furi_assert(app);

    flipbox_settings_save(app->printer);

    nfc_worker_stop(app->worker);
    nfc_worker_free(app->worker);

    view_dispatcher_remove_view(app->view_dispatcher, FlipBoxViewSubmenu);
    submenu_free(app->submenu);

    view_dispatcher_remove_view(app->view_dispatcher, FlipBoxViewPopup);
    popup_free(app->popup);

    view_dispatcher_remove_view(app->view_dispatcher, FlipBoxViewVariableItemList);
    variable_item_list_free(app->var_item_list);

    view_dispatcher_remove_view(app->view_dispatcher, FlipBoxViewReadResult);
    read_view_free(app->read_view);

    scene_manager_free(app->scene_manager);
    view_dispatcher_free(app->view_dispatcher);

    furi_record_close(RECORD_NOTIFICATION);
    furi_record_close(RECORD_GUI);

    free(app);
}

int32_t flipbox_app(void* p) {
    UNUSED(p);
    FlipBoxApp* app = flipbox_app_alloc();

    view_dispatcher_attach_to_gui(app->view_dispatcher, app->gui, ViewDispatcherTypeFullscreen);
    scene_manager_next_scene(app->scene_manager, FlipBoxSceneMenu);
    view_dispatcher_run(app->view_dispatcher);

    flipbox_app_free(app);
    return 0;
}
