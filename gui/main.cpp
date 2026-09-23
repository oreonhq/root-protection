#include "MainWindow.h"
#include <QApplication>
#include <QStyleFactory>

int main(int argc, char* argv[]) {
  QApplication app(argc, argv);
  app.setApplicationName("Oreon Root Protection");
  app.setOrganizationName("Oreon");
  app.setApplicationDisplayName("Root Protection");
  app.setDesktopFileName("org.oreon.RootProtection");

  QStyle* style = QStyleFactory::create("Breeze");
  if (!style) style = QStyleFactory::create("Fusion");
  if (style) app.setStyle(style);

  MainWindow w;
  w.show();
  return app.exec();
}
