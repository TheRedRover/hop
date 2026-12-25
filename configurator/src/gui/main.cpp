#include "gui/main_window.hpp"
#include <QApplication>

/** Show the configurator window until the user closes it. */
int main(int argc, char* argv[]) {
    QApplication application(argc, argv);
    hop::configurator::gui::MainWindow window;
    window.show();
    return QApplication::exec();
}
