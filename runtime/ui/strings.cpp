#include "ui/strings.h"

static const char* const kText[] = {
#define KI_UI_TEXT(id, text) text,
    KI_UI_STRINGS(KI_UI_TEXT)
#undef KI_UI_TEXT
};
static_assert(sizeof kText / sizeof kText[0] == (int)S::Count, "tabla de textos incompleta");

const char* tr(S id) {
    int i = (int)id;
    return i >= 0 && i < (int)S::Count ? kText[i] : "";
}
