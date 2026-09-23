#pragma once
#include <QMainWindow>
class QStackedWidget;
class CliRunner;

class MainWindow : public QMainWindow {
  Q_OBJECT
public:
  explicit MainWindow(QWidget* parent = nullptr);
private:
  QStackedWidget* m_stack = nullptr;
  CliRunner* m_cli = nullptr;
};
