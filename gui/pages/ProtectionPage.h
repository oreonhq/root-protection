#pragma once
#include <QWidget>
class CliRunner;
class QCheckBox;
class QTextEdit;
class QLabel;

class ProtectionPage : public QWidget {
  Q_OBJECT
public:
  explicit ProtectionPage(CliRunner* cli, QWidget* parent = nullptr);
private:
  void reload();
  CliRunner* m_cli;
  QCheckBox* m_enabled;
  QCheckBox* m_guard;
  QCheckBox* m_watch;
  QCheckBox* m_dnf;
  QTextEdit* m_patterns;
  QLabel* m_hint;
};
