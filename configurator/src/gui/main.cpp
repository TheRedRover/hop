#include "gui/main_window.hpp"
#include "gui/theme.hpp"
#include <QApplication>

/** Show the configurator window until the user closes it. */
int main(int argc, char* argv[]) {
    QApplication application(argc, argv);
    // Lets the desktop match the window to the installed menu entry and its icon.
    QGuiApplication::setDesktopFileName(QStringLiteral("hop-configurator"));
    hop::configurator::gui::theme::apply(application);
    hop::configurator::gui::MainWindow window;
    window.show();
    return QApplication::exec();
}
