#pragma once
#include <QWidget>
class CliRunner;
class QSpinBox;
class QCheckBox;
class QTextEdit;

class SchedulePage : public QWidget {
  Q_OBJECT
public:
  explicit SchedulePage(CliRunner* cli, QWidget* parent = nullptr);
private:
  CliRunner* m_cli;
  QSpinBox* m_daily;
  QSpinBox* m_weekly;
  QSpinBox* m_number;
  QSpinBox* m_dnf;
  QTextEdit* m_log;
};
