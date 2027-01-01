#include "syncflow/ui/main_window.hpp"
#include <clocale>
#include <cstdio>
#include <X11/Xlib.h>

int main() {
    std::setlocale(LC_CTYPE, "");
    XSetLocaleModifiers("");
    syncflow::ui_native::MainWindow app;
    return app.run();
}
