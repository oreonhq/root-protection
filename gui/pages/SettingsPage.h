#pragma once
#include <QWidget>
class CliRunner;
class QCheckBox;
class QSpinBox;
class QLabel;

class SettingsPage : public QWidget {
  Q_OBJECT
public:
  explicit SettingsPage(CliRunner* cli, QWidget* parent = nullptr);
private:
  void reload();
  CliRunner* m_cli;
  QCheckBox* m_enabled;
  QCheckBox* m_guard;
  QCheckBox* m_dnf;
  QSpinBox* m_daily;
  QSpinBox* m_weekly;
  QSpinBox* m_number;
  QLabel* m_note;
};
