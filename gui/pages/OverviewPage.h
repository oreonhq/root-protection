#pragma once
#include <QWidget>
class CliRunner;
class QLabel;
class QPushButton;

class OverviewPage : public QWidget {
  Q_OBJECT
public:
  explicit OverviewPage(CliRunner* cli, QWidget* parent = nullptr);
signals:
  void openSnapshots();
private:
  void refresh();
  CliRunner* m_cli;
  QLabel* m_status;
  QLabel* m_lastSnap;
  QPushButton* m_toggle;
  bool m_enabled = false;
};
