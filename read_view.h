#pragma once

#include <gui/view.h>

// Read result: "Label: value" rows with bold labels, scrolled with UP/DOWN when
// there are more than fit above the Retry / Edit & Write buttons

#define READ_VIEW_MAX_ROWS  10
#define READ_VIEW_VALUE_LEN 24

typedef enum {
    ReadViewActionRetry,
    ReadViewActionEdit,
} ReadViewAction;

typedef void (*ReadViewCallback)(ReadViewAction action, void* context);

typedef struct ReadView ReadView;

ReadView* read_view_alloc(void);
void      read_view_free(ReadView* read_view);
View*     read_view_get_view(ReadView* read_view);

void read_view_set_callback(ReadView* read_view, ReadViewCallback cb, void* context);

// Drops all rows and scrolls to the top; editable shows the Edit & Write button
void read_view_reset(ReadView* read_view, bool editable);
// The label is kept as a pointer (use a literal), the value is copied
void read_view_add_row(ReadView* read_view, const char* label, const char* value);
