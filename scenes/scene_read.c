#include "../flipbox.h"
#include <datetime/datetime.h>
#include <furi_hal_rtc.h>
#include <stdio.h>

// Unknown codes are shown as "#<code>" so foreign tags still say something
static const char* name_or_code(const char* name, uint8_t code, char* buf, size_t size) {
    if(name) return name;
    snprintf(buf, size, "#%u", code);
    return buf;
}

// "A0 73 2C 36" as the NFC app shows it; longer UIDs drop the spaces to fit
// one 128 px line
static void uid_to_str(const NfcTagUid* uid, char* buf, size_t size) {
    size_t pos = 0;
    buf[0] = '\0';
    for(uint8_t i = 0; i < uid->len && pos < size; i++) {
        pos += snprintf(buf + pos, size - pos, (i && uid->len <= 4) ? " %02X" : "%02X", uid->data[i]);
    }
}

// Unix time in UTC: the Flipper keeps no time zone, its clock is just the
// local time it was last synced to. "10-16 19:00 UTC" for this year (by that
// clock), the date alone for any other year
static void time_to_str(uint32_t timestamp, char* buf, size_t size) {
    DateTime t, now;
    datetime_timestamp_to_datetime(timestamp, &t);
    furi_hal_rtc_get_datetime(&now);
    if(t.year == now.year) {
        snprintf(buf, size, "%02u-%02u %02u:%02u UTC", t.month, t.day, t.hour, t.minute);
    } else {
        snprintf(buf, size, "%04u-%02u-%02u", t.year, t.month, t.day);
    }
}

// Each field only when known; net only when both weights are
static void add_spool_rows(ReadView* rv, const SpoolState* s) {
    char buf[READ_VIEW_VALUE_LEN];
    bool gross = s->gross_g != SPOOL_STATE_NO_WEIGHT;
    bool tare  = s->tare_g != SPOOL_STATE_NO_WEIGHT;
    if(gross && tare) {
        snprintf(buf, sizeof(buf), "%d g", (int)s->gross_g - (int)s->tare_g);
        read_view_add_row(rv, "Net:", buf);
    }
    if(gross) {
        snprintf(buf, sizeof(buf), "%u g", s->gross_g);
        read_view_add_row(rv, "Gross:", buf);
    }
    if(tare) {
        snprintf(buf, sizeof(buf), "%u g", s->tare_g);
        read_view_add_row(rv, "Tare:", buf);
    }
    if(s->weighed_at) {
        time_to_str(s->weighed_at, buf, sizeof(buf));
        read_view_add_row(rv, "Weighed:", buf);
    }
    if(s->dried_at) {
        time_to_str(s->dried_at, buf, sizeof(buf));
        read_view_add_row(rv, "Dried:", buf);
    }
}

static void read_view_cb(ReadViewAction action, void* context) {
    FlipBoxApp* app = context;
    view_dispatcher_send_custom_event(
        app->view_dispatcher,
        action == ReadViewActionEdit ? FlipBoxCustomEventReadEditTag : FlipBoxCustomEventReadRetry);
}

void flipbox_scene_read_on_enter(void* context) {
    FlipBoxApp* app = context;

    popup_reset(app->popup);
    popup_set_header(app->popup, "Read Tag", 64, 10, AlignCenter, AlignTop);
    popup_set_text(app->popup, "Hold tag\nnear Flipper...", 64, 36, AlignCenter, AlignCenter);
    view_dispatcher_switch_to_view(app->view_dispatcher, FlipBoxViewPopup);

    nfc_worker_read(app->worker);
}

bool flipbox_scene_read_on_event(void* context, SceneManagerEvent event) {
    FlipBoxApp* app = context;
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == FlipBoxCustomEventReadSuccess) {
            const QidiTagData* d = &app->last_read;
            const char* mat_name = qidi_material_name(app->printer, d->material_code);
            const char* col_name = qidi_color_name(d->color_code);
            char mat[8], col[8], mfr[8], uid[3 * ISO14443_3A_MAX_UID_SIZE];
            uid_to_str(&app->last_uid, uid, sizeof(uid));

            // Editing would silently replace a code the selected printer's
            // table doesn't know, so only offer it when both are known.
            // Short labels keep the longest names ("Support For PET/PA") on one line
            ReadView* rv = app->read_view;
            read_view_reset(rv, mat_name && col_name);
            read_view_set_callback(rv, read_view_cb, app);
            read_view_add_row(rv, "UID:", uid);
            read_view_add_row(
                rv, "Mat:", name_or_code(mat_name, d->material_code, mat, sizeof(mat)));
            read_view_add_row(
                rv, "Color:", name_or_code(col_name, d->color_code, col, sizeof(col)));
            read_view_add_row(
                rv,
                "Mfr:",
                name_or_code(
                    qidi_mfr_name(d->manufacturer_code), d->manufacturer_code, mfr, sizeof(mfr)));
            if(app->last_spool.valid) add_spool_rows(rv, &app->last_spool);

            view_dispatcher_switch_to_view(app->view_dispatcher, FlipBoxViewReadResult);
            notification_message(app->notification, &sequence_success);
            consumed = true;
        } else if(event.event == FlipBoxCustomEventReadRetry) {
            popup_reset(app->popup);
            popup_set_header(app->popup, "Read Tag", 64, 10, AlignCenter, AlignTop);
            popup_set_text(app->popup, "Hold tag\nnear Flipper...", 64, 36, AlignCenter, AlignCenter);
            view_dispatcher_switch_to_view(app->view_dispatcher, FlipBoxViewPopup);
            nfc_worker_read(app->worker);
            consumed = true;
        } else if(event.event == FlipBoxCustomEventReadFail) {
            popup_set_header(app->popup, "Read Tag", 64, 10, AlignCenter, AlignTop);
            popup_set_text(app->popup, "No tag found.\nHold closer...", 64, 36, AlignCenter, AlignCenter);
            nfc_worker_read(app->worker);
            consumed = true;
        } else if(event.event == FlipBoxCustomEventReadEditTag) {
            const QidiTagData* d = &app->last_read;

            // The button exists only when material and color are known
            int mi = qidi_material_idx_by_code(app->printer, d->material_code);
            int ci = qidi_color_idx_by_code(d->color_code);
            int ri = qidi_mfr_idx_by_code(d->manufacturer_code);
            furi_check(mi >= 0 && ci >= 0);
            app->mat_idx = (uint8_t)mi;
            app->col_idx = (uint8_t)ci;
            app->mfr_idx = (ri >= 0) ? (uint8_t)ri : 0;

            // Fresh entry starts on the top row, never one OK away from writing
            scene_manager_set_scene_state(app->scene_manager, FlipBoxSceneWriteCfg, 0);
            scene_manager_next_scene(app->scene_manager, FlipBoxSceneWriteCfg);
            consumed = true;
        }
    } else if(event.type == SceneManagerEventTypeBack) {
        scene_manager_previous_scene(app->scene_manager);
        consumed = true;
    }

    return consumed;
}

void flipbox_scene_read_on_exit(void* context) {
    FlipBoxApp* app = context;
    nfc_worker_cancel(app->worker);
    popup_reset(app->popup);
}
