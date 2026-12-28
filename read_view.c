#include "read_view.h"

#include <furi.h>
#include <gui/elements.h>

// Same geometry as the text box this view replaced: four bold rows 12 px apart
// (FontPrimary leading), centered in the 52 px above the button row
#define ROWS_VISIBLE   4
#define ROW_PITCH      12
#define FIRST_BASELINE 10
#define LIST_HEIGHT    52
#define SCROLLBAR_W    3

struct ReadView {
    View*            view;
    ReadViewCallback cb;
    void*            cb_ctx;
};

typedef struct {
    const char* label[READ_VIEW_MAX_ROWS];
    char        value[READ_VIEW_MAX_ROWS][READ_VIEW_VALUE_LEN];
    uint8_t     count;
    uint8_t     top; // first visible row
    bool        editable;
} ReadViewModel;

// Sum of glyph advances, as the text box measured lines; canvas_string_width
// leaves out the last glyph's spacing, which closes up "Label:value"
static int32_t advance_width(Canvas* canvas, const char* str) {
    int32_t w = 0;
    for(; *str; str++) w += canvas_glyph_width(canvas, *str);
    return w;
}

static void read_view_draw(Canvas* canvas, void* model) {
    ReadViewModel* m = model;
    canvas_clear(canvas);

    bool    scroll = m->count > ROWS_VISIBLE;
    int32_t width  = canvas_width(canvas) - (scroll ? SCROLLBAR_W : 0);

    for(uint8_t i = 0; i < ROWS_VISIBLE && m->top + i < m->count; i++) {
        uint8_t r = m->top + i;
        canvas_set_font(canvas, FontPrimary);
        int32_t label_w = advance_width(canvas, m->label[r]);
        canvas_set_font(canvas, FontSecondary);
        int32_t gap_w   = canvas_glyph_width(canvas, ' ');
        int32_t value_w = advance_width(canvas, m->value[r]);

        int32_t x = (width - (label_w + gap_w + value_w)) / 2;
        if(x < 0) x = 0;
        int32_t y = FIRST_BASELINE + i * ROW_PITCH;
        canvas_set_font(canvas, FontPrimary);
        canvas_draw_str(canvas, x, y, m->label[r]);
        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str(canvas, x + label_w + gap_w, y, m->value[r]);
    }

    if(scroll) {
        elements_scrollbar_pos(
            canvas, canvas_width(canvas), 0, LIST_HEIGHT, m->top, m->count - ROWS_VISIBLE + 1);
    }

    canvas_set_font(canvas, FontSecondary);
    elements_button_left(canvas, "Retry");
    if(m->editable) elements_button_right(canvas, "Edit & Write");
}

static bool read_view_input(InputEvent* event, void* context) {
    ReadView* rv = context;
    bool consumed = false;

    if(event->key == InputKeyUp || event->key == InputKeyDown) {
        if(event->type == InputTypeShort || event->type == InputTypeRepeat) {
            with_view_model(
                rv->view,
                ReadViewModel * m,
                {
                    uint8_t max_top = m->count > ROWS_VISIBLE ? m->count - ROWS_VISIBLE : 0;
                    if(event->key == InputKeyUp && m->top > 0) m->top--;
                    if(event->key == InputKeyDown && m->top < max_top) m->top++;
                },
                true);
        }
        consumed = true;
    } else if(event->key == InputKeyLeft || event->key == InputKeyRight) {
        bool editable = false;
        with_view_model(rv->view, ReadViewModel * m, { editable = m->editable; }, false);
        if(event->type == InputTypeShort && rv->cb) {
            if(event->key == InputKeyLeft) {
                rv->cb(ReadViewActionRetry, rv->cb_ctx);
            } else if(editable) {
                rv->cb(ReadViewActionEdit, rv->cb_ctx);
            }
        }
        consumed = true;
    }

    return consumed;
}

ReadView* read_view_alloc(void) {
    ReadView* rv = malloc(sizeof(ReadView));
    memset(rv, 0, sizeof(ReadView));
    rv->view = view_alloc();
    view_allocate_model(rv->view, ViewModelTypeLocking, sizeof(ReadViewModel));
    view_set_context(rv->view, rv);
    view_set_draw_callback(rv->view, read_view_draw);
    view_set_input_callback(rv->view, read_view_input);
    return rv;
}

void read_view_free(ReadView* rv) {
    furi_assert(rv);
    view_free(rv->view);
    free(rv);
}

View* read_view_get_view(ReadView* rv) {
    furi_assert(rv);
    return rv->view;
}

void read_view_set_callback(ReadView* rv, ReadViewCallback cb, void* context) {
    furi_assert(rv);
    rv->cb     = cb;
    rv->cb_ctx = context;
}

void read_view_reset(ReadView* rv, bool editable) {
    furi_assert(rv);
    with_view_model(
        rv->view,
        ReadViewModel * m,
        {
            memset(m, 0, sizeof(*m));
            m->editable = editable;
        },
        true);
}

void read_view_add_row(ReadView* rv, const char* label, const char* value) {
    furi_assert(rv);
    with_view_model(
        rv->view,
        ReadViewModel * m,
        {
            furi_check(m->count < READ_VIEW_MAX_ROWS);
            m->label[m->count] = label;
            strlcpy(m->value[m->count], value, READ_VIEW_VALUE_LEN);
            m->count++;
        },
        true);
}
